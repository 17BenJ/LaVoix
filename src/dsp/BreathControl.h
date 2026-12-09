#pragma once

#include "Ahead.h"
#include "BreathJudge.h"
#include "Findings.h"
#include "VoiceAnalyzer.h"

#include <array>
#include <cstdint>

/** Turns breaths down.

    hear() follows the sound as it comes in, in steps of 2 ms, and hands
    each to a BreathJudge, which says which ones are part of a breath: noise
    without a note, not hissing like an "s", quieter than the singing, that
    lasts, and does not touch a word.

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
    static constexpr float maxReductionDb = BreathJudge::maxReductionDb;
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

    /** How long a step is, in samples. Step `n` holds the samples heard
        from `n * getStepSamples()` on, counted since reset(). */
    int getStepSamples() const noexcept { return stepLength; }

    /** The judge at work, with what it has learnt. */
    const BreathJudge& getJudge() const noexcept { return judge; }

    /** Whoever wants to be told of each step as hear() hands it to the
        judge; nullptr: nobody. Not while hear() runs. */
    void setFindings (CleanerFindings* newFindings) noexcept { findings = newFindings; }

    /** How long after an instant everything has been told that a judge
        needs to decide about it. */
    int getFindingsDelaySamples() const noexcept;

    /** What somebody who knows the sound already has to say about it,
        while it is still waiting: from `first` to `last` (input times),
        the breaths are those told with orderBreath(), and what the judge
        decided is left alone. Out of reach - not heard yet, or already
        played - nothing happens. Not while hear() or process() runs. */
    void claim (std::int64_t first, std::int64_t last) noexcept;

    /** How much of a breath the sample at `time` is (0 to 1), its level
        next to the singing's (dB, negative: quieter) and above the room's:
        what the judge decides for a step. `inFull`: down to the room,
        whatever Quantité says - unless it says 0. */
    void orderBreath (std::int64_t time, float weight, float underVoiceDb, float aboveRoomDb, bool inFull) noexcept;

private:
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

    /** What was ordered for a sample. */
    struct Told
    {
        bool claimed = false, inFull = false;
        float weight = 0.0f, underVoice = 0.0f, aboveRoom = 0.0f;
    };

    float knot (std::int64_t index) const noexcept;

    double sampleRate = 48000.0;
    int foresight = 0;
    Settings settings;

    // Listening
    std::array<HighPass, 2> highPass;
    int stepLength = 96, inStep = 0;
    double energySum = 0.0, sibilanceSum = 0.0;
    std::int64_t heard = 0; // samples since reset()
    BreathJudge judge;
    CleanerFindings* findings = nullptr;

    // Applying
    float depth = 0.4f, depthStep = 1.0f;
    float drop = 0.0f; // how far under the singing the ceiling is, in dB
    float onMix = 1.0f, onStep = 1.0f;
    float listenMix = 0.0f, listenStep = 1.0f;
    std::int64_t knotStep = -1;
    float knotDrop = -1.0f, knotHere = 0.0f, knotNext = 0.0f;
    float shownReductionDb = 0.0f;

    // What was ordered, by input time, and how much of the say it has now
    AheadOf<Told> told;
    float scanMix = 0.0f, scanStep = 1.0f;
    float toldReduction = 0.0f; // the last one ordered, in dB
    float fullMix = 1.0f;       // 0 while Quantité says 0: then nothing goes "in full" either
};
