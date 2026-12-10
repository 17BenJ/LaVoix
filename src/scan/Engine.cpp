#include "Engine.h"

#include <algorithm>
#include <cmath>

namespace scan
{
namespace
{
constexpr int verdictsKept = 4096;

// Ticks come twenty times a second. The host is taken to have stopped
// calling after this many without a block - or the time of three of its
// blocks, when they are that long.
constexpr double ticksPerSecond = 20.0;
constexpr int quietTicksForStopped = 6;
constexpr double quietBlocksForStopped = 3.0;
} // namespace

Engine::Engine()
    : verdicts (verdictsKept),
      digester (queue, [this] (Finished finished) { publish (finished); })
{
}

Engine::~Engine() = default;

bool Engine::isAtThisRate (const Scan& scan) const noexcept
{
    return std::abs (scan.getSampleRate() - sampleRate.load (std::memory_order_relaxed)) < 1.0e-6;
}

/** What may still be kept, in samples: thirty minutes, less what the scan holds. */
std::int64_t Engine::roomFor (const Scan& scan) const noexcept
{
    if (! scan.isEmpty() && ! isAtThisRate (scan))
        return 0;

    const double left = juce::jmax (0.0, maxScanSeconds - scan.getScannedSeconds());
    return (std::int64_t) std::floor (left * sampleRate.load (std::memory_order_relaxed));
}

int Engine::toMilliseconds (int samples) const noexcept
{
    return (int) std::lround (1000.0 * (double) samples / sampleRate.load (std::memory_order_relaxed));
}

//==============================================================================
void Engine::prepare (double newSampleRate, const CaptureFormat& format)
{
    armed.store (false);

    // What was heard so far becomes a passage as it stands.
    digester.wake();
    digester.waitUntilIdle (2000);

    // Whatever is still on its way was heard in the old format: it is dropped.
    handover.change ([this] (const Scan&)
    {
        generation.fetch_add (1);
        return std::shared_ptr<const Scan>();
    });

    sampleRate.store (newSampleRate);
    recorder.prepare (format);
    digester.setFormat (format);
    fingerprinter.prepare (newSampleRate);
    recognizer.prepare (newSampleRate);

    captured = unpublished = running = 0;
    room = roomFor (*handover.latest());
    nextPosition = exportPosition = 0;
    wasPlaying = wasListening = wasRendering = false;
    lastHostPosition = -1;
    hostWasPlaying = stuck = pathRestarted = false;
    capturedUpTo = notCaptured;
    hissTold = false;

    playing.store (false);
    unlocated.store (false);
    scanning.store (false);
    lastVerdict.store ((int) Verdict::none);
    shiftKnown.store (false);
    shiftSamples.store (0);
}

void Engine::setScanMode (bool shouldScan)
{
    scanMode.store (shouldScan);

    if (! shouldScan)
    {
        armed.store (false);
        lastVerdict.store ((int) Verdict::none);
    }
}

void Engine::setArmed (bool shouldBeArmed)
{
    if (! shouldBeArmed)
    {
        armed.store (false);
        return;
    }

    if (! scanMode.load())
        return;

    // A scan made at another sample rate is not replaced behind anybody's
    // back: it is erased first.
    const auto scan = handover.latest();

    if (! scan->isEmpty() && ! isAtThisRate (*scan))
        return;

    full.store (false);
    forgetDropped();
    armCount.fetch_add (1);
    armed.store (true);
}

double Engine::getRoomSeconds() const
{
    const auto scan = handover.latest();

    if (! scan->isEmpty() && ! isAtThisRate (*scan))
        return 0.0;

    return juce::jmax (0.0, maxScanSeconds - scan->getScannedSeconds());
}

void Engine::forgetDropped() noexcept
{
    recorder.takeOverflow();
    dropped.store (false);
}

void Engine::erase()
{
    armed.store (false);
    full.store (false);
    forgetDropped();

    // The generation moves on with every other change shut out: a passage
    // on its way either got in before, and goes now, or finds itself outdated.
    handover.change ([this] (const Scan& erased)
    {
        generation.fetch_add (1);

        // Erasing nothing changes nothing the project would save.
        if (! erased.isEmpty())
            edits.fetch_add (1, std::memory_order_relaxed);

        return std::make_shared<const Scan>();
    });

    scanHasChanged();
}

void Engine::setScan (Scan loaded)
{
    armed.store (false);
    full.store (false);
    forgetDropped();

    auto next = std::make_shared<const Scan> (std::move (loaded));

    handover.change ([this, &next] (const Scan&)
    {
        generation.fetch_add (1);
        return next;
    });

    scanHasChanged();
}

/** A choice made by hand: the same take, told otherwise. Nothing that was
    held against the take, and nothing the last render said, is forgotten. */
void Engine::setChoice (Kind kind, std::int64_t start, Choice choice)
{
    bool changed = false;

    handover.change ([&] (const Scan& latestOne) -> std::shared_ptr<const Scan>
    {
        for (const auto& mark : latestOne.getMarks())
        {
            if (mark.kind != kind || mark.start != start)
                continue;

            // What it was already: nothing the project would save.
            if (mark.choice == choice)
                return nullptr;

            changed = true;
            return std::make_shared<const Scan> (latestOne.withChoice (kind, start, choice));
        }

        return nullptr;
    });

    if (changed)
        edits.fetch_add (1, std::memory_order_relaxed);
}

void Engine::clearChoices()
{
    bool changed = false;

    handover.change ([&changed] (const Scan& latestOne) -> std::shared_ptr<const Scan>
    {
        if (! latestOne.hasChoices())
            return nullptr;

        changed = true;
        return std::make_shared<const Scan> (latestOne.withoutChoices());
    });

    if (changed)
        edits.fetch_add (1, std::memory_order_relaxed);
}

/** The digester's thread: one more passage for the scan. */
void Engine::publish (const Finished& finished)
{
    const auto outdated = [this, &finished]
    {
        return ((generation.load() ^ finished.generation) & 0xffff) != 0;
    };

    for (;;)
    {
        if (outdated())
            return;

        // Made away from everybody else: a long scan takes a while to write
        // down. If the scan changed meanwhile, it is made again.
        const auto base = handover.latest();
        const double rate = sampleRate.load();
        const auto next = std::make_shared<const Scan> (base->with (rate, finished.passage));
        bool done = false, again = false;

        handover.change ([&] (const Scan& latestOne) -> std::shared_ptr<const Scan>
        {
            if (outdated())
                return nullptr;

            if (&latestOne != base.get())
            {
                again = true;
                return nullptr;
            }

            done = true;
            return next;
        });

        if (done)
        {
            edits.fetch_add (1, std::memory_order_relaxed);
            scanHasChanged();
        }

        if (! again)
            return;
    }
}

void Engine::clearExport() noexcept
{
    exportRecognised.store (0, std::memory_order_relaxed);
    exportChanged.store (0, std::memory_order_relaxed);
    exportOutside.store (0, std::memory_order_relaxed);
    exportShiftKnown.store (false, std::memory_order_relaxed);
    exportShiftSamples.store (0, std::memory_order_relaxed);
    exportOtherRate.store (false, std::memory_order_relaxed);
}

/** Whoever changed the scan: what was held against the take was held
    against another scan, and what the last render said was said of it. */
void Engine::scanHasChanged()
{
    clearExport();

    const juce::ScopedLock locked (spansLock);
    Event events[64];

    while (verdicts.pop (events, 64) > 0)
    {
    }

    changedCells.clear();
}

//==============================================================================
/** The audio thread: a verdict has fallen. */
void Engine::say (Recognizer::Judged judged, Tally& tally) noexcept
{
    if (judged.verdict == Verdict::none)
        return;

    tally.recognised += judged.verdict == Verdict::recognised ? 1 : 0;
    tally.changed += judged.verdict == Verdict::changed ? 1 : 0;
    tally.outside += judged.verdict == Verdict::outside ? 1 : 0;
    lastVerdict.store ((int) judged.verdict, std::memory_order_relaxed);

    Event told {};
    told.type = Event::Type::cell;
    told.time = judged.cell;
    told.flag = (std::uint8_t) judged.verdict;
    verdicts.push (told);
}

void Engine::addToExport (const Tally& tally) noexcept
{
    exportRecognised.fetch_add (tally.recognised, std::memory_order_relaxed);
    exportChanged.fetch_add (tally.changed, std::memory_order_relaxed);
    exportOutside.fetch_add (tally.outside, std::memory_order_relaxed);
}

/** A verdict has fallen. Where the take is recognised at its place, the
    cleaners are told what the scan remembers of the cell - and of the bit
    of a cell the reading began with, when this is its first whole cell.
    Returns whether they were told. */
bool Engine::tell (const Scan& scan, Recognizer::Judged judged) noexcept
{
    if (judged.verdict != Verdict::recognised || orders == nullptr)
        return false;

    const std::int64_t length = fingerprinter.getCellSamples();
    std::int64_t first = judged.cell * length;
    const std::int64_t last = first + length - 1;

    if (first > readingStart && first - readingStart <= length)
        first = readingStart;

    // Nothing of what was being scanned: while a scan is made, the sound
    // is the Live's.
    if (first < capturedUpTo)
        return false;

    replay (scan, first, last, readingOffset, sensitivitiesThen[(size_t) (judged.cell & (sensitivitiesKept - 1))], *orders);

    if (! hissTold)
    {
        // An analysis that has not heard this voice yet starts from where the scan heard it hiss.
        hissTold = true;

        if (const auto* passage = scan.passageAt (judged.cell))
            orders->voiceHisses (passage->sibilantHz);
    }

    return true;
}

/** The reading ended after `lastCell`, which was recognised: the bit of a
    cell that followed goes with it, if it lies in the same passage. */
void Engine::tellEnd (const Scan& scan, std::int64_t lastCell) noexcept
{
    const std::int64_t length = fingerprinter.getCellSamples();
    const std::int64_t first = (lastCell + 1) * length, last = nextPosition - 1;

    if (last < first || last - first >= length || scan.passageAt (lastCell + 1) != scan.passageAt (lastCell))
        return;

    replay (scan, first, last, readingOffset, sensitivitiesThen[(size_t) (lastCell & (sensitivitiesKept - 1))], *orders);
}

void Engine::hostBlock (const Transport& transport, int numSamples) noexcept
{
    blocksSeen.fetch_add (1, std::memory_order_relaxed);

    if (numSamples <= 0)
        return;

    lastBlockSamples.store (numSamples, std::memory_order_relaxed);

    // A host that says it plays and does not move does not say where it is.
    const bool hasPlace = transport.hasPosition && transport.position >= 0;
    stuck = hostWasPlaying && transport.playing && hasPlace && transport.position == lastHostPosition;
    hostWasPlaying = transport.playing;
    lastHostPosition = hasPlace ? transport.position : -1;
}

void Engine::process (const float* const* channels, int numChannels, int numSamples, std::int64_t inputTime,
                      const Transport& transport, bool realtime, float sibilantHz, const Sensitivities& now) noexcept
{
    if (numSamples <= 0)
        return;

    const Scan& scan = handover.read();

    if (handover.getTakeCount() != takesSeen)
    {
        takesSeen = handover.getTakeCount();

        if (scan.getTakeSerial() != serialSeen)
        {
            // Another take: nothing said so far holds. (The same take with
            // other choices made by hand: everything does.)
            serialSeen = scan.getTakeSerial();
            recognizer.forget();
            lastVerdict.store ((int) Verdict::none, std::memory_order_relaxed);
            shiftKnown.store (false, std::memory_order_relaxed);
            shiftSamples.store (0, std::memory_order_relaxed);

            Event marker {};
            marker.type = Event::Type::reset;
            verdicts.push (marker);

            // What it may still take; of what was kept, only what is being
            // kept right now can be missing from it.
            room = roomFor (scan);
            unpublished = running;
        }
    }

    // Where the piece lies in the song.
    const bool hasPlace = transport.hasPosition && transport.position >= 0;
    const bool located = transport.playing && hasPlace && ! stuck;
    const bool inScanMode = scanMode.load (std::memory_order_relaxed);
    const bool listening = inScanMode && located;
    const bool jumped = listening && wasListening && transport.position != nextPosition;

    // The path started its time again: what was heard before is gone from
    // it, and nothing more can be said of it.
    const bool restarted = pathRestarted;
    pathRestarted = false;

    // The reading that was going on ends here: its last cells are judged
    // with what they had, and counted with the reading they belong to.
    if (wasListening && (jumped || restarted || ! listening))
    {
        if (inScanMode)
        {
            Recognizer::Judged last[Recognizer::lookAheadCells];
            const int count = recognizer.finish (last);
            Tally tally;
            bool lastWasTold = false;

            for (int i = 0; i < count; ++i)
            {
                say (last[i], tally);
                lastWasTold = ! restarted && tell (scan, last[i]);
            }

            if (lastWasTold)
                tellEnd (scan, last[count - 1].cell);

            if (wasRendering)
                addToExport (tally);
        }

        if (listening)
        {
            // A new reading of the take.
            recognizer.reset();
        }
        else
        {
            // The host stopped, or no longer says where it is: whatever
            // comes next may be something else altogether.
            fingerprinter.reset();
            recognizer.forget();
            shiftKnown.store (false, std::memory_order_relaxed);
            shiftSamples.store (0, std::memory_order_relaxed);
        }
    }

    // Scanner
    const auto arms = armCount.load (std::memory_order_relaxed);

    if (arms != armsSeen)
    {
        armsSeen = arms;
        captured = 0;
        unpublished = running;
    }

    if (listening && (! wasListening || jumped || restarted))
    {
        // A reading begins: from here on the song and the path's time go together.
        readingOffset = inputTime - transport.position;
        readingStart = transport.position;
        capturedUpTo = notCaptured;
        hissTold = false;
    }

    bool capture = inScanMode && realtime && located && armed.load (std::memory_order_relaxed);

    if (capture && numSamples > room - unpublished)
    {
        // Thirty minutes are scanned: no more.
        capture = false;
        armed.store (false, std::memory_order_relaxed);
        full.store (true, std::memory_order_relaxed);
    }

    if (capture)
    {
        // Kept in a row: a jump starts another passage.
        if (jumped)
            running = 0;

        captured += numSamples;
        unpublished += numSamples;
        running += numSamples;
        capturedUpTo = transport.position + numSamples;
    }
    else
    {
        running = 0;

        if (captured > 0 && wasPlaying && ! transport.playing)
            armed.store (false, std::memory_order_relaxed); // the playback that was scanned has ended
    }

    recorder.block (inputTime, numSamples, located ? transport.position : 0, capture, sibilantHz,
                    generation.load (std::memory_order_relaxed));

    // A render made in Scan mode: its own figures, from its first block on.
    const bool rendering = inScanMode && ! realtime;

    if (rendering)
    {
        if (! wasRendering || (located && transport.position < exportPosition))
            clearExport();

        if (located)
            exportPosition = transport.position;

        if (! scan.isEmpty() && ! isAtThisRate (scan))
        {
            // Nothing of this scan can be used.
            exportRenderRate.store (sampleRate.load (std::memory_order_relaxed), std::memory_order_relaxed);
            exportScanRate.store (scan.getSampleRate(), std::memory_order_relaxed);
            exportOtherRate.store (true, std::memory_order_relaxed);
        }
    }

    if (listening)
    {
        Tally tally;

        fingerprinter.push (channels, numChannels, numSamples, transport.position, [&] (std::int64_t subCell)
        {
            if (subCell % subCellsPerCell == subCellsPerCell - 1)
            {
                const std::int64_t cell = subCell / subCellsPerCell;

                // What the Sensibilités were when the cell came in: asked for when its verdict falls.
                sensitivitiesThen[(size_t) (cell & (sensitivitiesKept - 1))] = now;

                if (fingerprinter.hasCellEndingAt (subCell))
                    recorder.cell (cell, fingerprinter.cellEndingAt (subCell));
            }

            const auto judged = recognizer.push (fingerprinter, subCell, scan);
            say (judged, tally);
            tell (scan, judged);
        });

        nextPosition = transport.position + numSamples;
        shiftKnown.store (recognizer.isShiftKnown(), std::memory_order_relaxed);
        shiftSamples.store (recognizer.getShiftSamples(), std::memory_order_relaxed);

        if (rendering)
        {
            addToExport (tally);

            if (recognizer.isShiftKnown())
            {
                exportShiftSamples.store (recognizer.getShiftSamples(), std::memory_order_relaxed);
                exportShiftKnown.store (true, std::memory_order_relaxed);
            }
        }
    }

    wasListening = listening;
    wasPlaying = transport.playing;
    wasRendering = rendering;

    playing.store (transport.playing, std::memory_order_relaxed);
    unlocated.store (transport.playing && ! located, std::memory_order_relaxed);
    scanning.store (capture, std::memory_order_relaxed);
    playPosition.store (hasPlace ? transport.position + (transport.playing ? numSamples : 0) : -1,
                        std::memory_order_relaxed);
}

//==============================================================================
Status Engine::getStatus() const noexcept
{
    if (scanning.load())
        return Status::scanning;

    if (armed.load())
        return unlocated.load() ? Status::noPosition : Status::waiting;

    // The capture stays open a moment for what the cleaners say late - as
    // long as the host calls: if it does not, nothing more will be said.
    if (digester.isBusy() || (recorder.isOpen() && calling.load()))
        return Status::digesting;

    const auto scan = handover.latest();

    if (scan->isEmpty())
        return Status::noScan;

    if (! isAtThisRate (*scan))
        return Status::otherRate;

    // Thirty minutes are scanned: said at rest, where it can be acted
    // upon. While the host plays, the take is what matters.
    if (! playing.load())
        return full.load() ? Status::full : Status::stopped;

    if (unlocated.load())
        return Status::noPosition;

    switch ((Verdict) lastVerdict.load())
    {
        case Verdict::recognised: return Status::recognised;
        case Verdict::outside:    return Status::outside;
        case Verdict::changed:    return shiftKnown.load() ? Status::shifted : Status::changed;
        case Verdict::none:       break;
    }

    return Status::stopped;
}

int Engine::getShiftMs() const noexcept
{
    return shiftKnown.load() ? toMilliseconds (shiftSamples.load()) : 0;
}

Summary Engine::getExportSummary() const noexcept
{
    Summary summary;
    const int recognised = exportRecognised.load(), changed = exportChanged.load(), outside = exportOutside.load();
    const int total = recognised + changed + outside;

    if (exportOtherRate.load())
    {
        summary.known = summary.otherRate = true;
        summary.renderRate = exportRenderRate.load();
        summary.scanRate = exportScanRate.load();
        return summary;
    }

    if (total <= 0)
        return summary;

    summary.known = true;

    // Never rounded up: "100 %" is all of it, and what is not there is not shown.
    summary.recognised = (int) ((100LL * recognised) / total);

    if (outside == 0)
    {
        summary.changed = 100 - summary.recognised;
    }
    else if (changed == 0)
    {
        summary.outside = 100 - summary.recognised;
    }
    else
    {
        summary.recognised = juce::jmin (summary.recognised, 98);
        summary.changed = juce::jlimit (1, 99 - summary.recognised, (int) std::lround (100.0 * changed / total));
        summary.outside = 100 - summary.recognised - summary.changed;
    }

    summary.shiftKnown = exportShiftKnown.load();
    summary.shiftMs = summary.shiftKnown ? toMilliseconds (exportShiftSamples.load()) : 0;
    return summary;
}

std::vector<std::pair<std::int64_t, std::int64_t>> Engine::getChangedSpans() const
{
    const std::int64_t cell = cellSamples (sampleRate.load());
    const juce::ScopedLock locked (spansLock);

    auto spans = changedCells;

    for (auto& span : spans)
    {
        span.first *= cell;
        span.second = (span.second + 1) * cell;
    }

    return spans;
}

/** A verdict on a cell: held against the take, or no longer. */
void Engine::note (std::int64_t cell, Verdict verdict)
{
    auto& spans = changedCells;

    if (verdict == Verdict::changed)
    {
        // The first stretch that ends on the cell before this one, or later.
        auto touching = std::lower_bound (spans.begin(), spans.end(), cell,
                                          [] (const auto& span, std::int64_t c) { return span.second < c - 1; });

        if (touching == spans.end() || touching->first > cell + 1)
        {
            spans.insert (touching, { cell, cell });
            return;
        }

        touching->first = std::min (touching->first, cell);
        touching->second = std::max (touching->second, cell);

        const auto next = touching + 1;

        if (next != spans.end() && next->first <= touching->second + 1)
        {
            touching->second = std::max (touching->second, next->second);
            spans.erase (next);
        }

        return;
    }

    auto holding = std::lower_bound (spans.begin(), spans.end(), cell,
                                     [] (const auto& span, std::int64_t c) { return span.second < c; });

    if (holding == spans.end() || holding->first > cell)
        return;

    if (holding->first == cell && holding->second == cell)
    {
        spans.erase (holding);
    }
    else if (holding->first == cell)
    {
        ++holding->first;
    }
    else if (holding->second == cell)
    {
        --holding->second;
    }
    else
    {
        const std::pair<std::int64_t, std::int64_t> after { cell + 1, holding->second };
        holding->second = cell - 1;
        spans.insert (holding + 1, after);
    }
}

void Engine::tick()
{
    {
        const juce::ScopedLock locked (spansLock);
        Event events[256];

        for (;;)
        {
            const int count = verdicts.pop (events, 256);

            if (count == 0)
                break;

            for (int i = 0; i < count; ++i)
            {
                if (events[i].type == Event::Type::reset)
                    changedCells.clear();
                else
                    note (events[i].time, (Verdict) events[i].flag);
            }
        }
    }

    const auto blocks = blocksSeen.load();

    if (blocks != blocksAtLastTick)
    {
        blocksAtLastTick = blocks;
        quietTicks = 0;
        calling.store (true);
    }
    else if (calling.load())
    {
        // A host with very long blocks calls seldom: it is given the time
        // of three of them.
        const double blockSeconds = (double) lastBlockSamples.load() / sampleRate.load();
        const int patience = juce::jmax (quietTicksForStopped,
                                         (int) std::ceil (quietBlocksForStopped * blockSeconds * ticksPerSecond));

        if (++quietTicks >= patience)
        {
            // The host no longer calls: it plays nothing, and what was
            // being scanned has ended.
            calling.store (false);
            playing.store (false);
            unlocated.store (false);

            if (scanning.exchange (false))
                armed.store (false);
        }
    }

    // A passage was given up: the plugin could not keep up with what it heard.
    if (recorder.takeOverflow())
        dropped.store (true);

    if (queue.getNumWaiting() > 0 || recorder.isOpen())
        digester.wake();
}

bool Engine::waitForDigestion (int timeoutMs)
{
    digester.wake();
    return digester.waitUntilIdle (timeoutMs);
}
} // namespace scan
