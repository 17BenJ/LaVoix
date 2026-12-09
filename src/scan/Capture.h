#pragma once

#include "Fingerprint.h"
#include "Scan.h"
#include "dsp/BreathJudge.h"
#include "dsp/Findings.h"

#include <juce_core/juce_core.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

/** From the sound the host plays to passages of a scan.

    The audio thread keeps nothing: a Recorder says what happens - each
    block, each cell of the fingerprint, each thing the cleaners find - into
    a queue. Away from the sound, a TakeBuilder makes passages of it, and a
    Digester is the thread that hands it the queue. */
namespace scan
{
/** One thing said by the audio thread. What the fields hold depends on the type:
    - block: `time` input time of its first sample, `other` its position in
      the song, `count` its length, `flag` whether it is to be kept, `a`
      where the hiss of the voice lies, `small` the generation (low 16 bits);
    - reset: the path starts again from zero: what is open closes as it stands;
    - lost: events were lost: what is open is given up. `count`: how many
      events have not fitted in the queue so far;
    - cell: `time` its rank, `small` its level and, eight bits up, its tilt;
    - breathStep: `time` its rank, `a` energy, `b` hiss, `flag` pitched;
    - mouthSpike: `time` and `other` first and last sample, `a` amount,
      `b` the lowest Sensibilité, `flag` under a note;
    - popStrength: `time`, `a` strength. */
struct Event
{
    enum class Type : std::uint8_t { block, reset, lost, cell, breathStep, mouthSpike, popStrength };

    Type type;
    std::uint8_t flag;
    std::uint16_t small;
    std::uint32_t count;
    std::int64_t time, other;
    float a, b;
};

static_assert (sizeof (Event) == 32, "an event is 32 bytes long");

/** Events from one thread to another, in order, without a lock. */
class EventQueue
{
public:
    explicit EventQueue (int capacity = 1 << 16);

    /** False, and nothing is kept, when the queue is full. Writer's side. */
    bool push (const Event& event) noexcept;

    /** Up to `most` events, oldest first; how many there were. Reader's side. */
    int pop (Event* into, int most) noexcept;

    int getNumWaiting() const noexcept { return fifo.getNumReady(); }
    int getFreeSpace() const noexcept { return fifo.getFreeSpace(); }
    int getCapacity() const noexcept { return fifo.getTotalSize() - 1; }

    /** How many events did not fit, ever. Any thread. */
    std::uint32_t getOverflowCount() const noexcept { return overflows.load (std::memory_order_acquire); }

private:
    juce::AbstractFifo fifo;
    std::vector<Event> events;
    std::atomic<std::uint32_t> overflows { 0 };
};

/** What a capture is made with: the numbers of the path it listens to. */
struct CaptureFormat
{
    double sampleRate = 0.0;
    int stepSamples = 0;      // a step of the breath control
    int foresightSamples = 0; // how long the sound waits in the path
    int popInterval = 0;      // how often a pop's strength is told
    int findingsDelay = 0;    // how long after an instant the cleaners have said everything about it
};

//==============================================================================
/** The audio thread's side: says into the queue what a capture is made of.
    No allocation, no lock.

    The queue stays open for `findingsDelay` after a capture ends, for what
    the cleaners say late. When an event does not fit, nothing more is said;
    at the start of the first block that finds room again, a `lost` goes
    first, then everything resumes. */
class Recorder final : public CleanerFindings
{
public:
    explicit Recorder (EventQueue& queueToFill) : queue (queueToFill) {}

    /** Not while the audio thread runs. */
    void prepare (const CaptureFormat& format);

    /** Before the path works on a block: where it is in input time and in
        the song, and whether it is to be kept. */
    void block (std::int64_t inputTime, int numSamples, std::int64_t position, bool capture, float sibilantHz,
                std::uint32_t generation) noexcept;

    /** A cell of the fingerprint that the block just announced completed.
        Kept only during a capture. */
    void cell (std::int64_t cellIndex, Cell heard) noexcept;

    /** The path was reset: input time starts again from zero. */
    void pathWasReset() noexcept;

    /** True from the first block of a capture until everything about its
        last one has been said. Any thread. */
    bool isOpen() const noexcept { return open.load (std::memory_order_relaxed); }

    /** True once after the queue overflowed. Any thread. */
    bool takeOverflow() noexcept { return overflowed.exchange (false, std::memory_order_acq_rel); }

    void breathStep (std::int64_t step, float energy, float sibilance, bool pitched) noexcept override;
    void mouthSpike (std::int64_t firstSample, std::int64_t lastSample, float amount, float leastSensitivity,
                     bool underVoice) noexcept override;
    void popStrength (std::int64_t time, float strength) noexcept override;

private:
    void say (const Event& event) noexcept;

    EventQueue& queue;
    int findingsDelay = 0;
    bool capturing = false;   // the block in progress is one to keep
    bool silenced = false;    // an event did not fit: nothing is said until there is room again
    std::int64_t closeAt = 0; // input time
    std::atomic<bool> open { false }, overflowed { false };
};

//==============================================================================
/** A passage made, and the generation of the blocks it was made from. */
struct Finished
{
    Passage passage;
    std::uint32_t generation = 0;
};

/** Makes passages of what a Recorder said. Not for the audio thread.

    Blocks to keep that follow one another in input time and in the song
    make a portion; a jump, a stop, a reset or another generation ends it.
    A portion that has ended waits for what the cleaners still have to say
    about it, then becomes a passage: from its first whole cell to its last.
    If nothing more comes - flush() - it ends `findingsDelay` earlier.
    Shorter than half a second, it is dropped.

    Breaths are judged again here, by a judge that has heard the whole
    portion first: its first breath is told with the voice already known. */
class TakeBuilder
{
public:
    explicit TakeBuilder (const CaptureFormat& format);

    void push (const Event& event);

    /** Nothing more will come: what is open is finished as it stands. */
    void flush();

    /** The passages made since the last call, in the order they were made. */
    std::vector<Finished> takeFinished();

    /** Whether a portion is still waiting to become a passage. */
    bool isBusy() const noexcept { return ! portions.empty(); }

    /** Asked now and then while a long portion is judged: true, and the
        portion is given up. */
    void setGiveUp (std::function<bool()> shouldGiveUp) { giveUp = std::move (shouldGiveUp); }

private:
    struct Step
    {
        float energy = 0.0f, sibilance = 0.0f;
        bool pitched = false;
    };

    struct Spike
    {
        std::int64_t first = 0, last = 0;
        float amount = 0.0f, leastSensitivity = 0.0f;
        bool underVoice = false;
    };

    struct Strength
    {
        std::int64_t time = 0;
        float strength = 0.0f;
    };

    struct Portion
    {
        std::int64_t from = 0, to = 0; // input time
        std::int64_t position = 0;     // in the song, at `from`
        std::uint32_t generation = 0;
        float sibilantHz = 0.0f;
        std::int64_t firstCell = 0;
        std::vector<Cell> cells;
        bool ended = false;
    };

    void block (const Event& event);
    void cell (const Event& event);
    void endStream();
    void forget();
    void settle (std::int64_t settled);
    void tidy();
    void finish (const Portion& portion, std::int64_t usableEnd);
    bool judgeBreaths (const Portion& portion, std::int64_t from, std::int64_t to, Passage& passage) const;
    void gatherClicks (std::int64_t from, std::int64_t to, Passage& passage) const;
    void gatherPops (std::int64_t from, std::int64_t to, Passage& passage) const;

    CaptureFormat format;
    int cellLength = 480;
    std::function<bool()> giveUp;

    // The blocks that follow one another in input time, and what was found in them
    bool streaming = false;
    std::int64_t streamEnd = 0;
    std::int64_t firstStep = 0; // the rank of steps[0]
    std::vector<Step> steps;
    std::vector<Spike> spikes;
    std::vector<Strength> strengths;

    std::vector<Portion> portions; // in order; only the last one may still be going on
    std::vector<Finished> finished;
};

//==============================================================================
/** The thread that empties the queue into a TakeBuilder and hands out the
    passages. It sleeps while nothing is open, until wake(). */
class Digester : private juce::Thread
{
public:
    /** `publish` is called on the digester's thread. */
    Digester (EventQueue& queueToEmpty, std::function<void (Finished)> publish);
    ~Digester() override;

    /** The format of what will come next. What was in progress is dropped,
        what waits in the queue too: to be called while the audio thread
        says nothing. */
    void setFormat (const CaptureFormat& format);

    /** Something may be waiting in the queue. Not for the audio thread. */
    void wake();

    /** Whether something is waiting, being digested or being published. Any thread. */
    bool isBusy() const noexcept;

    /** Finishes what is open as it stands, and waits until everything said
        before the call has been published. False if that took too long. */
    bool waitUntilIdle (int timeoutMs);

private:
    void run() override;
    bool work();

    EventQueue& queue;
    std::function<void (Finished)> publish;

    juce::CriticalSection builderLock; // the builder, and the reading end of the queue
    std::unique_ptr<TakeBuilder> builder;
    double sampleRate = 48000.0;
    std::uint32_t overflowsAnswered = 0; // how many of the queue's overflows a `lost` has come for

    std::atomic<bool> busy { false };
    std::atomic<int> flushesAsked { 0 }, flushesDone { 0 };
    juce::WaitableEvent flushed;

    // Under the lock: when a block last came out of the queue, and how long
    // without one means that the host has stopped calling
    juce::uint32 lastBlockAt = 0;
    int patienceMs = 250;
};
} // namespace scan
