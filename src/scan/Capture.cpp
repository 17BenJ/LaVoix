#include "Capture.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace scan
{
namespace
{
// Reports of a pop's strength that lie no further apart than this many
// intervals belong to the same pop.
constexpr int samePopIntervals = 20;

// How long the host may go without handing a block before it is taken to
// have stopped: this long, or three of its blocks if that is longer.
constexpr int stoppedAfterMs = 250;

// While a long portion is judged, how often it is asked whether to go on.
constexpr std::int64_t askEverySteps = 4096;

std::int64_t floorDivide (std::int64_t value, std::int64_t by) noexcept
{
    return value >= 0 ? value / by : -((-value + by - 1) / by);
}

std::int64_t ceilDivide (std::int64_t value, std::int64_t by) noexcept
{
    return -floorDivide (-value, by);
}

float finiteOr (float value, float otherwise) noexcept
{
    return std::isfinite (value) ? value : otherwise;
}

Event eventOf (Event::Type type) noexcept
{
    Event event {};
    event.type = type;
    return event;
}
} // namespace

//==============================================================================
// One more place than it holds: the fifo keeps one free to tell full from empty.
EventQueue::EventQueue (int capacity)
    : fifo (juce::jmax (1, capacity) + 1), events ((size_t) juce::jmax (1, capacity) + 1)
{
}

bool EventQueue::push (const Event& event) noexcept
{
    int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
    fifo.prepareToWrite (1, start1, size1, start2, size2);

    if (size1 + size2 < 1)
    {
        overflows.fetch_add (1, std::memory_order_release);
        return false;
    }

    events[(size_t) (size1 > 0 ? start1 : start2)] = event;
    fifo.finishedWrite (1);
    return true;
}

int EventQueue::pop (Event* into, int most) noexcept
{
    int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
    fifo.prepareToRead (juce::jmax (0, most), start1, size1, start2, size2);

    std::copy_n (events.begin() + start1, size1, into);
    std::copy_n (events.begin() + start2, size2, into + size1);

    fifo.finishedRead (size1 + size2);
    return size1 + size2;
}

//==============================================================================
void Recorder::prepare (const CaptureFormat& format)
{
    findingsDelay = juce::jmax (0, format.findingsDelay);
    capturing = silenced = false;
    closeAt = 0;
    open.store (false, std::memory_order_relaxed);
}

void Recorder::say (const Event& event) noexcept
{
    if (silenced)
        return;

    if (! queue.push (event))
    {
        silenced = true;
        overflowed.store (true, std::memory_order_release);
    }
}

void Recorder::block (std::int64_t inputTime, int numSamples, std::int64_t position, bool capture, float sibilantHz,
                      std::uint32_t generation) noexcept
{
    if (numSamples <= 0)
        return;

    capturing = false;

    if (silenced)
    {
        // Not a word until there is room for a good while: a capture that
        // starts again must not be lost at once.
        if (queue.getFreeSpace() < juce::jmin (queue.getCapacity() / 2, 1024))
            return;

        silenced = false;
        open.store (false, std::memory_order_relaxed);

        auto lost = eventOf (Event::Type::lost);
        lost.count = queue.getOverflowCount();
        say (lost);
    }

    if (capture)
    {
        capturing = true;
        closeAt = inputTime + numSamples + findingsDelay;
        open.store (true, std::memory_order_relaxed);
    }
    else if (! open.load (std::memory_order_relaxed))
    {
        return;
    }

    auto said = eventOf (Event::Type::block);
    said.flag = capture ? 1 : 0;
    said.small = (std::uint16_t) (generation & 0xffff);
    said.count = (std::uint32_t) numSamples;
    said.time = inputTime;
    said.other = position;
    said.a = sibilantHz;
    say (said);

    // The block that starts once everything has been said about the last
    // one kept: it is announced, so that whoever listens knows, and nothing
    // of what it holds is told.
    if (! capture && inputTime >= closeAt)
        open.store (false, std::memory_order_relaxed);
}

void Recorder::cell (std::int64_t cellIndex, Cell heard) noexcept
{
    if (! capturing)
        return;

    auto said = eventOf (Event::Type::cell);
    said.time = cellIndex;
    said.small = (std::uint16_t) (heard.level | (heard.tilt << 8));
    say (said);
}

void Recorder::pathWasReset() noexcept
{
    if (! open.load (std::memory_order_relaxed))
        return;

    say (eventOf (Event::Type::reset));

    // Nothing more will be told of what came before.
    closeAt = 0;
}

void Recorder::breathStep (std::int64_t step, float energy, float sibilance, bool pitched) noexcept
{
    if (! open.load (std::memory_order_relaxed))
        return;

    auto said = eventOf (Event::Type::breathStep);
    said.time = step;
    said.a = energy;
    said.b = sibilance;
    said.flag = pitched ? 1 : 0;
    say (said);
}

void Recorder::mouthSpike (std::int64_t firstSample, std::int64_t lastSample, float amount, float leastSensitivity,
                           bool underVoice) noexcept
{
    if (! open.load (std::memory_order_relaxed))
        return;

    auto said = eventOf (Event::Type::mouthSpike);
    said.time = firstSample;
    said.other = lastSample;
    said.a = amount;
    said.b = leastSensitivity;
    said.flag = underVoice ? 1 : 0;
    say (said);
}

void Recorder::popStrength (std::int64_t time, float strength) noexcept
{
    if (! open.load (std::memory_order_relaxed))
        return;

    auto said = eventOf (Event::Type::popStrength);
    said.time = time;
    said.a = strength;
    say (said);
}

//==============================================================================
TakeBuilder::TakeBuilder (const CaptureFormat& captureFormat) : format (captureFormat)
{
    format.sampleRate = format.sampleRate > 0.0 ? format.sampleRate : 48000.0;
    format.stepSamples = juce::jmax (1, format.stepSamples);
    format.popInterval = juce::jmax (1, format.popInterval);
    format.findingsDelay = juce::jmax (0, format.findingsDelay);
    format.foresightSamples = juce::jmax (0, format.foresightSamples);
    cellLength = cellSamples (format.sampleRate);
}

void TakeBuilder::push (const Event& event)
{
    switch (event.type)
    {
        case Event::Type::block:
            block (event);
            break;

        case Event::Type::reset:
            endStream();
            break;

        case Event::Type::lost:
            forget();
            break;

        case Event::Type::cell:
            cell (event);
            break;

        case Event::Type::breathStep:
            if (streaming)
            {
                // Steps are told once each, in order: anything else starts afresh.
                if (steps.empty() || event.time != firstStep + (std::int64_t) steps.size())
                {
                    steps.clear();
                    firstStep = event.time;
                }

                steps.push_back ({ event.a, event.b, event.flag != 0 });
            }
            break;

        case Event::Type::mouthSpike:
            if (streaming && event.other >= event.time)
                spikes.push_back ({ event.time, event.other, event.a, event.b, event.flag != 0 });
            break;

        case Event::Type::popStrength:
            if (streaming && (strengths.empty() || event.time > strengths.back().time))
                strengths.push_back ({ event.time, event.a });
            break;

        default:
            break;
    }
}

void TakeBuilder::block (const Event& event)
{
    const std::int64_t time = event.time, length = event.count;

    // A hole in time: what was going on ended there.
    if (streaming && time != streamEnd)
        endStream();

    streaming = true;

    // What is known of the voice's hiss when a portion ends is carried by
    // the block that follows it; failing one, by its own last block.
    if (! portions.empty() && portions.back().to == time)
        portions.back().sibilantHz = event.a;

    if (event.flag != 0)
    {
        const bool goesOn = ! portions.empty() && ! portions.back().ended && portions.back().to == time
                            && portions.back().position + (time - portions.back().from) == event.other
                            && portions.back().generation == event.small;

        if (! goesOn)
        {
            if (! portions.empty())
                portions.back().ended = true;

            Portion next;
            next.from = next.to = time;
            next.position = event.other;
            next.generation = event.small;
            next.sibilantHz = event.a;
            portions.push_back (std::move (next));
        }

        portions.back().to = time + length;
    }
    else if (! portions.empty())
    {
        portions.back().ended = true;
    }

    streamEnd = time + length;

    // Everything before this block has been worked on: what the cleaners
    // had to say of what lies `findingsDelay` back, they have said.
    settle (time - format.findingsDelay);
}

void TakeBuilder::cell (const Event& event)
{
    if (! streaming || portions.empty() || portions.back().ended)
        return;

    auto& portion = portions.back();
    const std::int64_t rank = event.time;

    // A cell that began before the portion did is not all of it.
    if (rank < 0 || rank * cellLength < portion.position)
        return;

    if (portion.cells.empty() || rank != portion.firstCell + (std::int64_t) portion.cells.size())
    {
        portion.cells.clear();
        portion.firstCell = rank;
    }

    Cell heard;
    heard.level = (std::uint8_t) (event.small & 0xff);
    heard.tilt = (std::uint8_t) (event.small >> 8);
    portion.cells.push_back (heard);
}

void TakeBuilder::flush()
{
    endStream();
}

std::vector<Finished> TakeBuilder::takeFinished()
{
    std::vector<Finished> taken;
    taken.swap (finished);
    return taken;
}

/** No more blocks follow: each portion is finished with what was told of it. */
void TakeBuilder::endStream()
{
    if (streaming)
        for (const auto& portion : portions)
            finish (portion, juce::jmin (portion.to, streamEnd - format.findingsDelay));

    forget();
}

void TakeBuilder::forget()
{
    portions.clear();
    steps.clear();
    spikes.clear();
    strengths.clear();
    streaming = false;
}

/** Finishes the portions that ended at or before `settled`, in full. */
void TakeBuilder::settle (std::int64_t settled)
{
    size_t done = 0;

    while (done < portions.size() && portions[done].ended && portions[done].to <= settled)
    {
        finish (portions[done], portions[done].to);
        ++done;
    }

    if (done > 0)
    {
        portions.erase (portions.begin(), portions.begin() + (std::ptrdiff_t) done);
        tidy();
    }
}

/** Lets go of what no portion to come can need. */
void TakeBuilder::tidy()
{
    if (portions.empty())
    {
        steps.clear();
        spikes.clear();
        strengths.clear();
        return;
    }

    const std::int64_t firstNeeded = ceilDivide (portions.front().from, format.stepSamples);

    if (firstNeeded > firstStep && ! steps.empty())
    {
        const auto gone = juce::jmin ((std::int64_t) steps.size(), firstNeeded - firstStep);
        steps.erase (steps.begin(), steps.begin() + (std::ptrdiff_t) gone);
        firstStep += gone;
    }
}

void TakeBuilder::finish (const Portion& portion, std::int64_t usableEnd)
{
    if (portion.cells.empty() || usableEnd <= portion.from)
        return;

    // From its first whole cell to the last one that ends in time.
    const std::int64_t endPosition = portion.position + (usableEnd - portion.from);
    const std::int64_t numCells = juce::jmin ((std::int64_t) portion.cells.size(),
                                              floorDivide (endPosition, cellLength) - portion.firstCell,
                                              (std::int64_t) (std::numeric_limits<std::int32_t>::max() / cellLength));

    if (numCells < 1 || ! isLongEnough (format.sampleRate, numCells))
        return;

    // The same stretch, in input time.
    const std::int64_t from = portion.from + (portion.firstCell * cellLength - portion.position);
    const std::int64_t to = from + numCells * cellLength;

    Finished done;
    done.generation = portion.generation;

    auto& passage = done.passage;
    passage.firstCell = portion.firstCell;
    passage.cells.assign (portion.cells.begin(), portion.cells.begin() + (std::ptrdiff_t) numCells);
    passage.stepSamples = format.stepSamples;
    passage.popInterval = format.popInterval;
    passage.sibilantHz = finiteOr (portion.sibilantHz, 0.0f);

    if (! judgeBreaths (portion, from, to, passage))
        return;

    gatherClicks (from, to, passage);
    gatherPops (from, to, passage);
    finished.push_back (std::move (done));
}

/** The breaths of [from, to[, in input time. A judge hears the whole portion
    first, to learn the voice and the room; then, for each Sensibilité, a
    copy of it that knows them hears it again from the start. False: given up. */
bool TakeBuilder::judgeBreaths (const Portion& portion, std::int64_t from, std::int64_t to, Passage& passage) const
{
    const std::int64_t step = format.stepSamples;

    // The passage's step 0: the first whose middle lies in it.
    const std::int64_t stepZero = ceilDivide (from - step / 2, step);
    passage.firstStepMiddle = (std::int32_t) (stepZero * step + step / 2 - from);

    BreathJudge learner;
    learner.prepare (format.sampleRate, format.stepSamples, format.foresightSamples);
    learner.setSensitivity (0.5f);

    // The steps that lie in the passage in full, and the ones the judge is
    // handed: the portion from its first whole step, then what followed for
    // as long as a decision waits.
    const std::int64_t firstInside = ceilDivide (from, step), endInside = floorDivide (to, step);
    const std::int64_t begin = juce::jmax (firstStep, ceilDivide (portion.from, step));
    const std::int64_t end = juce::jmin (firstStep + (std::int64_t) steps.size(),
                                         endInside + learner.getDecisionDelaySteps());

    const auto hear = [&] (BreathJudge& judge, const auto& decided)
    {
        for (std::int64_t rank = begin; rank < end; ++rank)
        {
            if ((rank - begin) % askEverySteps == 0 && giveUp != nullptr && giveUp())
                return false;

            const auto& heard = steps[(size_t) (rank - firstStep)];
            const std::int64_t before = judge.getDecidedUpTo();

            judge.push (heard.energy, heard.sibilance, [&] (std::int64_t asked)
            {
                return steps[(size_t) (begin + asked - firstStep)].pitched;
            });

            const std::int64_t now = judge.getDecidedUpTo();

            if (now != before)
                decided (begin + now, judge.getDecision (now));
        }

        return true;
    };

    if (! hear (learner, [] (std::int64_t, const BreathJudge::Decision&) {}))
        return false;

    passage.voiceKnown = learner.isVoiceKnown();
    passage.voiceDb = finiteOr (learner.getVoiceDb(), 0.0f);
    passage.roomDb = finiteOr (learner.getRoomDb(), 0.0f);

    const std::int64_t count = endInside - firstInside;

    if (count <= 0 || begin >= end)
        return true;

    std::array<std::vector<std::uint8_t>, numSensitivities> weights;
    std::vector<std::uint8_t> underVoice ((size_t) count, 0), aboveRoom ((size_t) count, 0), found ((size_t) count, 0);

    for (int s = 0; s < numSensitivities; ++s)
    {
        auto& weightsHere = weights[(size_t) s];
        weightsHere.assign ((size_t) count, 0);

        BreathJudge judge = learner;
        judge.reset();
        judge.setSensitivity ((float) s / (float) (numSensitivities - 1));

        const bool heardAll = hear (judge, [&] (std::int64_t rank, const BreathJudge::Decision& decision)
        {
            if (rank < firstInside || rank >= endInside)
                return;

            const auto i = (size_t) (rank - firstInside);
            const auto weight = packWeight (decision.weight);
            weightsHere[i] = weight;

            // Where a step stands next to the voice and to the room does
            // not depend on the Sensibilité: the first to take it says it.
            if (weight > 0 && found[i] == 0)
            {
                found[i] = 1;
                underVoice[i] = packBreathDb (-decision.underVoice);
                aboveRoom[i] = packBreathDb (decision.aboveRoom);
            }
        });

        if (! heardAll)
            return false;
    }

    // A breath: steps in a row that at least one Sensibilité takes.
    for (size_t i = 0; i < (size_t) count;)
    {
        if (found[i] == 0)
        {
            ++i;
            continue;
        }

        size_t next = i;

        while (next < (size_t) count && found[next] != 0)
            ++next;

        const auto first = (std::ptrdiff_t) i, last = (std::ptrdiff_t) next;

        Breath breath;
        breath.firstStep = (std::int32_t) (firstInside + (std::int64_t) i - stepZero);
        breath.underVoice.assign (underVoice.begin() + first, underVoice.begin() + last);
        breath.aboveRoom.assign (aboveRoom.begin() + first, aboveRoom.begin() + last);

        for (size_t s = 0; s < weights.size(); ++s)
            breath.weight[s].assign (weights[s].begin() + first, weights[s].begin() + last);

        passage.breaths.push_back (std::move (breath));
        i = next;
    }

    return true;
}

/** The mouth noises that lie in [from, to[ in full. */
void TakeBuilder::gatherClicks (std::int64_t from, std::int64_t to, Passage& passage) const
{
    for (const auto& spike : spikes)
    {
        if (spike.first < from || spike.last >= to)
            continue;

        Click click;
        click.first = (std::int32_t) (spike.first - from);
        click.last = (std::int32_t) (spike.last - from);
        click.amount = packWeight (spike.amount);
        click.leastSensitivity = packLeastSensitivity (spike.leastSensitivity);
        click.underVoice = spike.underVoice;
        passage.clicks.push_back (click);
    }

    std::stable_sort (passage.clicks.begin(), passage.clicks.end(),
                      [] (const Click& a, const Click& b) { return a.first < b.first; });
}

/** The pops that lie in [from, to[ in full: strengths told close to one another make one. */
void TakeBuilder::gatherPops (std::int64_t from, std::int64_t to, Passage& passage) const
{
    const std::int64_t interval = format.popInterval;

    for (size_t i = 0; i < strengths.size();)
    {
        size_t next = i + 1;

        while (next < strengths.size() && strengths[next].time - strengths[next - 1].time <= samePopIntervals * interval)
            ++next;

        const std::int64_t start = strengths[i].time;
        const std::int64_t count = (strengths[next - 1].time - start) / interval + 1;

        if (start >= from && start + count * interval <= to)
        {
            Pop pop;
            pop.start = (std::int32_t) (start - from);
            pop.strengths.assign ((size_t) count, 0);

            for (size_t k = i; k < next; ++k)
            {
                auto& place = pop.strengths[(size_t) ((strengths[k].time - start) / interval)];
                place = juce::jmax (place, packWeight (strengths[k].strength));
            }

            passage.pops.push_back (std::move (pop));
        }

        i = next;
    }
}

//==============================================================================
Digester::Digester (EventQueue& queueToEmpty, std::function<void (Finished)> publishFunction)
    : juce::Thread ("LaVoix scan"), queue (queueToEmpty), publish (std::move (publishFunction))
{
    startThread (juce::Thread::Priority::low);
}

Digester::~Digester()
{
    // A portion being judged is given up: nobody waits for it any more.
    signalThreadShouldExit();
    notify();
    stopThread (-1);
}

void Digester::setFormat (const CaptureFormat& format)
{
    const juce::ScopedLock locked (builderLock);

    // What was said in the old format is not for the new builder.
    Event events[256];

    while (queue.pop (events, 256) > 0)
    {
    }

    builder = std::make_unique<TakeBuilder> (format);
    builder->setGiveUp ([this] { return threadShouldExit(); });
    sampleRate = format.sampleRate > 0.0 ? format.sampleRate : 48000.0;
    overflowsAnswered = queue.getOverflowCount();
    patienceMs = stoppedAfterMs;
}

void Digester::wake()
{
    notify();
}

bool Digester::isBusy() const noexcept
{
    return busy.load (std::memory_order_acquire) || queue.getNumWaiting() > 0;
}

bool Digester::waitUntilIdle (int timeoutMs)
{
    const int mine = flushesAsked.fetch_add (1, std::memory_order_acq_rel) + 1;
    const auto start = juce::Time::getMillisecondCounter();
    notify();

    while (flushesDone.load (std::memory_order_acquire) - mine < 0)
    {
        const int waited = (int) (juce::Time::getMillisecondCounter() - start);

        if (waited >= timeoutMs)
            return false;

        flushed.wait (juce::jmin (20, timeoutMs - waited));
    }

    return true;
}

void Digester::run()
{
    bool something = false;

    while (! threadShouldExit())
    {
        // While something is open the queue is looked at often; otherwise
        // the thread sleeps until it is told that something may be there.
        wait (something ? 20 : -1);

        if (threadShouldExit())
            break;

        something = work();
    }
}

/** Empties the queue into the builder and publishes what is finished.
    True while something is still open or waiting. */
bool Digester::work()
{
    // Read before the queue is: what was said before a flush was asked for
    // is in the builder by the time it is flushed.
    const int asked = flushesAsked.load (std::memory_order_acquire);
    std::vector<Finished> done;
    bool open = false;

    {
        const juce::ScopedLock locked (builderLock);
        Event events[256];

        // Busy from the moment something is taken out of the queue until
        // what it opened is closed and published - never for a look at an
        // empty queue, which is all a wake-up for nothing is.
        while (queue.getNumWaiting() > 0)
        {
            busy.store (true, std::memory_order_release);
            const int count = queue.pop (events, 256);

            if (count == 0 || threadShouldExit())
                break;

            for (int i = 0; i < count; ++i)
            {
                const auto& event = events[i];

                if (event.type == Event::Type::block)
                {
                    lastBlockAt = juce::Time::getMillisecondCounter();
                    patienceMs = juce::jmax (stoppedAfterMs, (int) std::ceil (3000.0 * (double) event.count / sampleRate));
                }
                else if (event.type == Event::Type::lost && (std::int32_t) (event.count - overflowsAnswered) > 0)
                {
                    overflowsAnswered = event.count;
                }

                if (builder != nullptr)
                    builder->push (event);
            }
        }

        if (builder != nullptr && ! threadShouldExit())
        {
            const bool stopped = builder->isBusy()
                                 && (int) (juce::Time::getMillisecondCounter() - lastBlockAt) >= patienceMs;

            if (stopped || asked != flushesDone.load (std::memory_order_acquire))
            {
                // The queue overflowed and no `lost` has come for it yet:
                // how what is open went on was never said. It is given up.
                const auto overflows = queue.getOverflowCount();

                if (overflows != overflowsAnswered)
                {
                    overflowsAnswered = overflows;
                    Event lost {};
                    lost.type = Event::Type::lost;
                    builder->push (lost);
                }

                builder->flush();
            }

            done = builder->takeFinished();
            open = builder->isBusy();
        }
    }

    for (auto& one : done)
    {
        if (threadShouldExit())
            return false;

        publish (std::move (one));
    }

    // Said before the flush is answered: whoever waited for it finds the
    // thread at rest.
    if (! open)
        busy.store (false, std::memory_order_release);

    if (asked != flushesDone.load (std::memory_order_acquire))
    {
        flushesDone.store (asked, std::memory_order_release);
        flushed.signal();
    }

    return open || queue.getNumWaiting() > 0;
}
} // namespace scan
