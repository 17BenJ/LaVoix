#pragma once

#include "Capture.h"
#include "Fingerprint.h"
#include "Handover.h"
#include "Recognizer.h"
#include "Replay.h"
#include "Scan.h"

#include <juce_core/juce_core.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

namespace scan
{
/** Where the host says it is in the song when it hands a block over. */
struct Transport
{
    bool playing = false, hasPosition = false;
    std::int64_t position = 0; // of the block's first sample
};

/** What the window says of the Scan mode: one thing at a time. */
enum class Status { noScan, waiting, scanning, digesting, stopped, recognised, outside, changed, shifted, noPosition, otherRate, full };

/** What the last render was made of, in percent of what was rendered. */
struct Summary
{
    bool known = false;
    int recognised = 0, changed = 0, outside = 0;
    bool shiftKnown = false;
    int shiftMs = 0;

    /** The render was made at another sample rate than the scan: nothing
        of the scan was used. */
    bool otherRate = false;
    double renderRate = 0.0, scanRate = 0.0;
};

/** The Scan mode inside the plugin: listens to the take while the host
    plays it, keeps what was found in a scan, and tells whether what is
    played later is that take. It never touches the sound itself: where
    the take is recognised, it tells the cleaners what the scan remembers. */
class Engine
{
public:
    Engine();
    ~Engine();

    //==========================================================================
    // Not for the audio thread

    /** Not while the audio thread runs. Scanner is released; what was being
        digested is finished first (two seconds at most). */
    void prepare (double sampleRate, const CaptureFormat& format);

    /** Leaving the Scan mode releases Scanner. */
    void setScanMode (bool shouldScan);

    /** Scanner: armed, the next playback is scanned. Means nothing in Live,
        and is refused while a scan made at another sample rate is there:
        nothing is replaced unless Effacer was pressed. */
    bool isArmed() const noexcept { return armed.load (std::memory_order_relaxed); }
    void setArmed (bool shouldBeArmed);

    /** Effacer: nothing is scanned any more, and nothing that was heard
        before comes back. */
    void erase();

    std::shared_ptr<const Scan> getScan() const { return handover.latest(); }

    /** A noise of the take is kept or removed by hand, or handed back to
        the settings: the mark of this kind that starts at this sample of
        the song. Nothing happens when there is no such mark, or when that
        was its choice already. The take is the same one: what is being
        played stays recognised, and the new choice is heard a tenth of a
        second later. */
    void setChoice (Kind kind, std::int64_t start, Choice choice);

    /** Every noise back to what the settings make of it. */
    void clearChoices();

    /** The sample rate the plugin runs at. */
    double getSampleRate() const noexcept { return sampleRate.load (std::memory_order_relaxed); }

    /** How much more may be scanned: thirty minutes, less what the scan
        holds. None while a scan made at another sample rate is there. */
    double getRoomSeconds() const;

    /** Whether a passage was given up since Scanner was last pressed: the
        plugin could not keep up with what it heard. */
    bool hasDroppedPassage() const noexcept { return dropped.load (std::memory_order_relaxed); }

    /** Moves each time the scan is changed from within - a passage scanned,
        Effacer, a choice made by hand - and not when a project brings its
        own: what the host must hear about, since the project now has
        something else to save. */
    std::uint32_t getScanEdits() const noexcept { return edits.load (std::memory_order_relaxed); }

    /** The scan of a project being opened. Scanner is released. */
    void setScan (Scan loaded);

    Status getStatus() const noexcept;

    /** How far from where it was scanned the take was found, in
        milliseconds; positive: later. 0 when not known. */
    int getShiftMs() const noexcept;

    Summary getExportSummary() const noexcept;

    bool isPlaying() const noexcept { return playing.load (std::memory_order_relaxed); }

    /** Where the host is in the song, in samples; -1 when it does not say. */
    std::int64_t getPlayPosition() const noexcept { return playPosition.load (std::memory_order_relaxed); }

    /** The stretches of the song, in samples, where the take has not been
        recognised since the scan last changed. */
    std::vector<std::pair<std::int64_t, std::int64_t>> getChangedSpans() const;

    /** Twenty times a second: the verdicts are put away, and a host that
        has stopped calling is taken to have stopped playing. */
    void tick();

    /** Finishes what is open as it stands and waits until it is in the
        scan. False if that took too long. */
    bool waitForDigestion (int timeoutMs);

    //==========================================================================
    // The audio thread's

    /** Where the cleaners say what they find. */
    CleanerFindings& getFindings() noexcept { return recorder; }

    /** The path was reset: its input time starts again from zero. */
    void pathWasReset() noexcept
    {
        recorder.pathWasReset();
        pathRestarted = true;
    }

    /** Whether process() listens for the take. */
    bool isScanMode() const noexcept { return scanMode.load (std::memory_order_relaxed); }

    /** Once for each block the host hands over, before process(): where
        the host says it is when the block begins, and how long the block
        is. process() may then take the block in several pieces. */
    void hostBlock (const Transport& transport, int numSamples) noexcept;

    /** Where the cleaners are told what the scan remembers of the sound
        that waits in the path. */
    void setOrders (CleanerOrders* newOrders) noexcept { orders = newOrders; }

    /** Before the path works on a piece of a block: the sound as it goes
        in, the path's input time, where the host is at the first sample of
        the piece, whether it plays for the ear (and not for a render),
        where the hiss of the voice lies, and what the Sensibilités are for
        the sound that comes in now.

        Where the take is recognised at its place, the cleaners are told
        what the scan remembers of it: a tenth of a second after the sound
        came in, while it still waits in the path. The path must not be
        handed more than a few milliseconds of sound between two calls, or
        it would work on sound nothing was said of yet. */
    void process (const float* const* channels, int numChannels, int numSamples, std::int64_t inputTime,
                  const Transport& transport, bool realtime, float sibilantHz, const Sensitivities& now) noexcept;

private:
    struct Tally
    {
        int recognised = 0, changed = 0, outside = 0;
    };

    static constexpr int sensitivitiesKept = 16; // cells: more than a verdict waits for
    static constexpr std::int64_t notCaptured = std::numeric_limits<std::int64_t>::min();
    static constexpr std::uint64_t noTake = std::numeric_limits<std::uint64_t>::max();

    void publish (const Finished& finished);
    void scanHasChanged();
    void note (std::int64_t cell, Verdict verdict);
    void say (Recognizer::Judged judged, Tally& tally) noexcept;
    bool tell (const Scan& scan, Recognizer::Judged judged) noexcept;
    void tellEnd (const Scan& scan, std::int64_t lastCell) noexcept;
    void addToExport (const Tally& tally) noexcept;
    void clearExport() noexcept;
    void forgetDropped() noexcept;
    bool isAtThisRate (const Scan& scan) const noexcept;
    std::int64_t roomFor (const Scan& scan) const noexcept;
    int toMilliseconds (int samples) const noexcept;

    EventQueue queue;
    Recorder recorder { queue };
    Handover<Scan> handover;
    EventQueue verdicts;

    std::atomic<double> sampleRate { 48000.0 };
    std::atomic<bool> scanMode { false }, armed { false }, full { false }, dropped { false };
    std::atomic<std::uint32_t> generation { 0 }; // of what is captured: Effacer, a project opened or prepare() start another
    std::atomic<std::uint32_t> armCount { 0 };   // how many times Scanner was pressed
    std::atomic<std::uint32_t> edits { 0 };      // how many times the scan was changed from within

    // What the audio thread tells
    std::atomic<std::uint32_t> blocksSeen { 0 };
    std::atomic<int> lastBlockSamples { 0 };
    std::atomic<bool> playing { false }, unlocated { false }, scanning { false }, calling { true };
    std::atomic<std::int64_t> playPosition { -1 };
    std::atomic<int> lastVerdict { (int) Verdict::none };
    std::atomic<bool> shiftKnown { false };
    std::atomic<int> shiftSamples { 0 };
    std::atomic<int> exportRecognised { 0 }, exportChanged { 0 }, exportOutside { 0 }, exportShiftSamples { 0 };
    std::atomic<bool> exportShiftKnown { false }, exportOtherRate { false };
    std::atomic<double> exportRenderRate { 0.0 }, exportScanRate { 0.0 };

    // The audio thread's own
    CleanerOrders* orders = nullptr;
    Fingerprinter fingerprinter;
    Recognizer recognizer;
    std::uint32_t takesSeen = 0, armsSeen = 0;
    std::uint64_t serialSeen = noTake; // of the take that is being recognised
    std::int64_t captured = 0;      // samples kept since Scanner was pressed
    std::int64_t room = 0;          // samples the scan in hand may still take
    std::int64_t unpublished = 0;   // samples kept that the scan in hand does not hold yet
    std::int64_t running = 0;       // samples kept in a row, up to now
    std::int64_t nextPosition = 0;  // where the piece that follows the last one listened to begins
    std::int64_t exportPosition = 0;
    bool wasPlaying = false, wasListening = false, wasRendering = false;

    // The host's blocks
    std::int64_t lastHostPosition = -1; // where the block before said it was; -1: it did not say
    bool hostWasPlaying = false, stuck = false, pathRestarted = false;

    // The reading in progress, for what the cleaners are told of it
    std::int64_t readingOffset = 0;                     // the path's input time, less the position in the song
    std::int64_t readingStart = 0;                      // where it began in the song
    std::int64_t capturedUpTo = notCaptured;            // the end of what was scanned of it
    std::array<Sensitivities, sensitivitiesKept> sensitivitiesThen {}; // what they were when each of the last cells came in
    bool hissTold = false;

    // The window's
    mutable juce::CriticalSection spansLock; // the cells below, and the reading end of `verdicts`
    std::vector<std::pair<std::int64_t, std::int64_t>> changedCells; // first and last cell of each stretch, in order, apart
    std::uint32_t blocksAtLastTick = 0;
    int quietTicks = 0;

    Digester digester; // last: its thread uses all of the above
};
} // namespace scan
