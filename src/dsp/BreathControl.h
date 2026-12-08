#pragma once

#include "VoiceAnalyzer.h"

#include <array>
#include <cstdint>

/** Turns breaths down.

    A breath is noise without a note, not hissing like an "s", quieter than
    the singing, that lasts. hear() follows the sound as it comes in, in
    steps of 2 ms, and learns two levels by itself: that of the singing and
    that of the room. A stretch of quiet noise between the two, long
    enough, is a breath - unless it touches a word: what comes right after
    the voice is the end of a word, and a noise that swells just before a
    note is the consonant that begins it.

    Each step is judged a little more than a tenth of a second after it was
    heard, while the sound is still waiting, so process() can turn a breath
    down from its first instant to its last. Quantité is a ceiling, set
    from the level of the singing: breaths louder than it are brought down
    to it, quieter ones are left alone; all the way up, every breath goes
    down to the level of the room, and no lower.

    Outside a breath, the sound comes out bit for bit. */
class BreathControl
{
public:
    static constexpr float maxReductionDb = 80.0f;
    static constexpr int maxChannels = 2;

    struct Settings
    {
        bool on = true;
        float amount = 0.4f; // Quantité, 0 to 1
        bool listen = false; // hear only what is being removed
    };

    /** `foresightSamples`: how long after hear() a sample goes through process(). */
    void prepare (double sampleRate, int numChannels, int foresightSamples);

    /** Forgets the sound in progress; the levels learnt of the voice and of the room stay. */
    void reset() noexcept;

    void setSettings (const Settings&) noexcept;

    /** 0 to 1; read by hear(). What counts as a breath: low, only the long
        and obvious ones; high, short and faint ones too, closer to the words. */
    void setSensitivity (float sensitivity) noexcept;

    /** Once per input sample, right after analyzer.push(). */
    void hear (float monoSample, const VoiceAnalyzer& analyzer) noexcept;

    /** One sample per channel, heard `foresightSamples` ago. */
    void process (const float* input, float* output, int numChannels) noexcept;

    /** The reduction being applied, in dB (0 or more). */
    float getReductionDb() const noexcept { return shownReductionDb; }

private:
    static constexpr int stepMemory = 256; // half a second
    static constexpr int roomBlocks = 12;

    /** Second-order filter keeping what lies above its frequency. */
    struct HighPass
    {
        void tune (double sampleRate, double frequencyHz, double damping) noexcept;
        void reset() noexcept { s1 = s2 = 0.0f; }

        float process (float x) noexcept
        {
            const float v3 = x - s2;
            const float v1 = a1 * s1 + a2 * v3;
            const float v2 = s2 + a2 * s1 + a3 * v3;
            s1 = 2.0f * v1 - s1;
            s2 = 2.0f * v2 - s2;
            return x - damping * v1 - v2;
        }

        float a1 = 0.0f, a2 = 0.0f, a3 = 0.0f, damping = 0.0f;
        float s1 = 0.0f, s2 = 0.0f;
    };

    /** 2 ms of sound, and what is known of it. */
    struct Step
    {
        // Heard
        float energy = 0.0f;    // mean square of what lies above 300 Hz: no hum, no rumble
        float sibilance = 0.0f; // 0 to 1

        // Sorted, once the analysis has reached it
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
        float weight = 0.0f;     // 0: not a breath; up to 1: all of the reduction
        float underVoice = 0.0f; // its level next to the singing's, in dB
        float aboveRoom = 0.0f;  // its level above the room's, in dB
    };

    Step& stepAt (std::int64_t index) noexcept { return steps[(size_t) (index & (stepMemory - 1))]; }
    const Step& stepAt (std::int64_t index) const noexcept { return steps[(size_t) (index & (stepMemory - 1))]; }
    float energyAt (std::int64_t index) const noexcept;

    void sort (std::int64_t index, const VoiceAnalyzer& analyzer) noexcept;
    void decide (std::int64_t index) noexcept;
    float knot (std::int64_t index) const noexcept;

    double sampleRate = 48000.0;
    int foresight = 0;
    Settings settings;
    float sensitivity = 0.5f;

    // Listening
    std::array<HighPass, 2> highPass;
    int stepLength = 96, inStep = 0;
    double energySum = 0.0, sibilanceSum = 0.0;
    std::int64_t heard = 0;     // samples since reset()
    std::int64_t stepCount = 0; // whole steps since reset()
    std::array<Step, stepMemory> steps;
    int voiceKnownSteps = 15, hindsightSteps = 0, lookSteps = 0;
    int gapSteps = 5, nearNoteSteps = 5, fadeSteps = 20, touchFirstSteps = 20, touchLastSteps = 8, wordSteps = 10;
    float voiceFallsDb = 0.0f, voiceRise = 1.0f;

    // The stretch of candidates in progress
    std::int64_t runStart = -1, runLastCandidate = -1, runLastBump = -1;
    double runEnergy = 0.0;
    int runLength = 0, runLoud = 0;
    float runPeakDb = -300.0f;
    std::int64_t lastVoiced = 0; // the last step of the last word
    std::int64_t lastNothing = -1; // the last step where nothing at all was recorded; before the first, nothing is known
    int sungSteps = 0;           // how long the singing in progress has lasted
    std::int64_t decidedUpTo = -1;

    // Learnt, and kept through reset()
    bool voiceKnown = false;
    float voiceDb = 0.0f;
    float roomDb = -300.0f;                    // the quietest of the last seconds without singing...
    std::array<float, roomBlocks> roomBlockMin {}; // ...kept as the quietest of each quarter of a second
    int roomBlock = 0, roomInBlock = 0, roomBlockLength = 125;
    int roomTrustSteps = 1250;       // pauses heard for this long since nothing at all: what is heard is the room
    int sinceNothing = 1250;

    // Applying
    float depth = 0.4f, depthStep = 1.0f;
    float drop = 0.0f; // how far under the singing the ceiling is, in dB
    float onMix = 1.0f, onStep = 1.0f;
    float listenMix = 0.0f, listenStep = 1.0f;
    std::int64_t knotStep = -1;
    float knotDrop = -1.0f, knotHere = 0.0f, knotNext = 0.0f;
    float shownReductionDb = 0.0f;
};
