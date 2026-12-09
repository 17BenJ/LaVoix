#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

/** Tells breaths from the rest, step by step.

    A breath is noise without a note, not hissing like an "s", quieter than
    the singing, that lasts. The judge is handed the sound in steps of a few
    milliseconds - how loud each was, how much it hissed, and, a little
    later, whether it had a pitch - and learns two levels by itself: that of
    the singing and that of the room. A stretch of quiet noise between the
    two, long enough, is a breath - unless it touches a word: what comes
    right after the voice is the end of a word, and a noise that swells just
    before a note is the consonant that begins it.

    Each step is decided a little more than a tenth of a second after it was
    handed in, once what follows it is known.

    The judge keeps no sound and reads no clock: handed the same steps, it
    decides the same. It can be copied, with what it has learnt. */
class BreathJudge
{
public:
    static constexpr float maxReductionDb = 80.0f;

    /** What was decided for a step. */
    struct Decision
    {
        float weight = 0.0f;     // 0: not a breath; up to 1: all of the reduction
        float underVoice = 0.0f; // its level next to the singing's, in dB: negative, it is quieter
        float aboveRoom = 0.0f;  // its level above the room's, in dB
    };

    /** Forgets everything, what was learnt included. `foresightSamples`:
        how long a step may wait for its decision. */
    void prepare (double sampleRate, int stepSamples, int foresightSamples);

    /** Forgets the steps; the levels learnt of the voice and of the room stay. */
    void reset() noexcept;

    /** 0 to 1. What counts as a breath: low, only the long and obvious
        ones; high, short and faint ones too, closer to the words. */
    void setSensitivity (float sensitivity) noexcept;

    /** The next step: the mean square of what it holds above 300 Hz, and
        how much it hissed (0 to 1). `pitchedAt (std::int64_t step)` is
        asked once per step, in order, getSortDelaySteps() steps after that
        step was handed in: whether it had a pitch. */
    template <typename PitchedAt>
    void push (float energy, float sibilance, PitchedAt&& pitchedAt) noexcept
    {
        const std::int64_t newest = add (energy, sibilance);

        if (newest >= voiceKnownSteps)
            sort (newest - voiceKnownSteps, pitchedAt (newest - voiceKnownSteps));

        if (lookSteps > 0 && newest >= hindsightSteps)
            decide (newest - hindsightSteps);
    }

    /** Steps handed in since reset(). */
    std::int64_t getStepCount() const noexcept { return stepCount; }

    /** The last step decided; -1 if none is. */
    std::int64_t getDecidedUpTo() const noexcept { return decidedUpTo; }

    /** Nothing for a step not decided yet, or no longer remembered. */
    Decision getDecision (std::int64_t step) const noexcept;

    float getEnergy (std::int64_t step) const noexcept { return energyAt (step); }
    float getSibilance (std::int64_t step) const noexcept;

    /** How many steps after a step it is asked whether it had a pitch. */
    int getSortDelaySteps() const noexcept { return voiceKnownSteps; }

    /** How many steps after a step it is decided. */
    int getDecisionDelaySteps() const noexcept { return hindsightSteps; }

    bool isVoiceKnown() const noexcept { return voiceKnown; }
    float getVoiceDb() const noexcept { return voiceDb; }
    float getRoomDb() const noexcept { return roomDb; }

    /** How far under the singing Quantité (0 to 1) puts the ceiling, in dB. */
    static float dropFor (float amount) noexcept;

    /** What is taken off a step so decided, in dB: down to the ceiling,
        never under the room. */
    static float reductionDb (const Decision& decision, float drop) noexcept;

private:
    static constexpr int stepMemory = 256; // half a second
    static constexpr int roomBlocks = 12;

    /** A step, and what is known of it. */
    struct Step
    {
        // Handed in
        float energy = 0.0f;    // mean square of what lies above 300 Hz: no hum, no rumble
        float sibilance = 0.0f; // 0 to 1

        // Sorted, once it is known whether it had a pitch
        float levelDb = -300.0f;        // over the 30 ms around it
        float voiceDb = 0.0f, roomDb = 0.0f; // what was known then of the singing and of the room
        bool voiced = false;
        bool candidate = false;         // quiet noise that could be part of a breath
        std::int64_t run = -1;          // the first step of the stretch of candidates it belongs to; -1: none
        std::int64_t lastBump = -1;     // the latest step of that stretch that stood out; -1: none
        float runPeakDb = -300.0f;      // the loudest of that stretch so far
        float runMeanDb = -300.0f;      // its level so far, as a whole
        int runLoud = 0;                // how many steps of that stretch, so far, stood above the room by themselves
        std::int64_t sinceVoice = 0;    // steps since the last one with a note

        // Decided
        float weight = 0.0f;
        float underVoice = 0.0f;
        float aboveRoom = 0.0f;
    };

    Step& stepAt (std::int64_t index) noexcept { return steps[(std::size_t) (index & (stepMemory - 1))]; }
    const Step& stepAt (std::int64_t index) const noexcept { return steps[(std::size_t) (index & (stepMemory - 1))]; }
    float energyAt (std::int64_t index) const noexcept;

    std::int64_t add (float energy, float sibilance) noexcept;
    void sort (std::int64_t index, bool pitched) noexcept;
    void decide (std::int64_t index) noexcept;

    double sampleRate = 48000.0;
    int stepLength = 96;
    float sensitivity = 0.5f;

    std::int64_t stepCount = 0; // steps since reset()
    std::array<Step, stepMemory> steps;
    int voiceKnownSteps = 15, hindsightSteps = 0, lookSteps = 0;
    int gapSteps = 5, nearNoteSteps = 5, fadeSteps = 20, touchFirstSteps = 20, touchLastSteps = 8, wordSteps = 10;
    float voiceFallsDb = 0.0f, voiceRise = 1.0f;

    // The stretch of candidates in progress
    std::int64_t runStart = -1, runLastCandidate = -1, runLastBump = -1;
    double runEnergy = 0.0;
    int runLength = 0, runLoud = 0;
    float runPeakDb = -300.0f;
    std::int64_t lastVoiced = 0;   // the last step of the last word
    std::int64_t lastNothing = -1; // the last step where nothing at all was recorded; before the first, nothing is known
    int sungSteps = 0;             // how long the singing in progress has lasted
    std::int64_t decidedUpTo = -1;

    // Learnt, and kept through reset()
    bool voiceKnown = false;
    float voiceDb = 0.0f;
    float roomDb = -300.0f;                        // the quietest of the last seconds without singing...
    std::array<float, roomBlocks> roomBlockMin {}; // ...kept as the quietest of each quarter of a second
    int roomBlock = 0, roomInBlock = 0, roomBlockLength = 125;
    int roomTrustSteps = 1250; // pauses heard for this long since nothing at all: what is heard is the room
    int sinceNothing = 1250;
};
