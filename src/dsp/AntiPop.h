#pragma once

#include "Ahead.h"
#include "Findings.h"
#include "VoiceAnalyzer.h"

#include <array>
#include <cstdint>

/** Turns down the thump of a "p" or a "b" blown into the microphone.

    A pop is a burst of very low sound, lower than any note a voice can
    sing. hear() looks for such bursts in the sound as it comes in;
    process(), which works on the sound a little later, lowers the bottom of
    the spectrum while the burst goes by: the cut is in place before its
    first sample and gone a few hundredths of a second after its last.

    The sung note is left alone: under a note the cut stays below its
    fundamental, and a held low note or a steady hum starts nothing.

    Off, or with nothing to remove, the output is the input, bit for bit. */
class AntiPop
{
public:
    static constexpr float maxReductionDb = 24.0f;
    static constexpr int maxChannels = 2;

    struct Settings
    {
        bool on = true;
        float amount = 0.5f; // 0 to 1: share of the 24 dB
        bool listen = false; // hear only what is being removed
    };

    /** `foresightSamples`: how long after hear() a sample comes to process(). */
    void prepare (double sampleRate, int numChannels, int foresightSamples);
    void reset() noexcept;
    void setSettings (const Settings&) noexcept;

    /** Once per input sample, right after analyzer.push(). */
    void hear (float monoSample, const VoiceAnalyzer& analyzer) noexcept;

    /** The samples heard `foresight` ago in; the same out, pops lowered. */
    void process (const float* input, float* output, int numChannels, const VoiceAnalyzer& analyzer) noexcept;

    /** The cut being applied below the pop, in dB (0 or more). */
    float getReductionDb() const noexcept;

    /** Whoever wants to be told how strong a pop is while it goes by;
        nullptr: nobody. Not while hear() runs. */
    void setFindings (CleanerFindings* newFindings) noexcept { findings = newFindings; }

    /** A pop's strength is told every so many samples (a millisecond). */
    int getPopInterval() const noexcept { return popInterval; }

    /** How long after an instant its strength has been told. */
    int getFindingsDelaySamples() const noexcept { return seenLate + popInterval; }

    /** What somebody who knows the sound already has to say about it,
        while it is still waiting: from `first` to `last` (input times),
        the pops are those told with orderPop(), and what hear() found is
        left alone. Out of reach - not heard yet, or the cut for it already
        decided - nothing happens. Not while hear() or process() runs. */
    void claim (std::int64_t first, std::int64_t last) noexcept;

    /** The pop going by at `time` is this strong (0 to 1). `inFull`: all
        of it goes, whatever Quantité says - unless it says 0. */
    void orderPop (std::int64_t time, float strength, bool inFull) noexcept;

private:
    /** Second-order low-pass, steady however low it is tuned. */
    struct LowPass
    {
        void tune (double sampleRate, double frequencyHz, double q) noexcept;
        void reset() noexcept { s1 = s2 = 0.0; }

        double process (double x) noexcept
        {
            const double v3 = x - s2;
            const double v1 = a1 * s1 + a2 * v3;
            const double v2 = s2 + a2 * s1 + a3 * v3;
            s1 = 2.0 * v1 - s1;
            s2 = 2.0 * v2 - s2;
            return v2;
        }

        double a1 = 0.0, a2 = 0.0, a3 = 0.0;
        double s1 = 0.0, s2 = 0.0;
    };

    /** What was ordered for a sample. */
    struct Told
    {
        bool claimed = false, inFull = false;
        float strength = 0.0f;
    };

    static float towards (float value, float target, float up, float down) noexcept;
    float cutoffCoefficient (float frequencyHz) const noexcept;
    void follow (const VoiceAnalyzer& analyzer) noexcept;

    double sampleRate = 48000.0;
    int foresight = 0;
    Settings settings;

    // Listening: the sound below every sung note, and everything
    std::array<LowPass, 4> depths;
    float fastCoefficient = 1.0f, slowCoefficient = 1.0f, lingerFactor = 0.0f;
    float deepEnergy = 0.0f, allEnergy = 0.0f, recentEnergy = 0.0f, usualDeepEnergy = 0.0f;

    // The burst being followed
    bool bursting = false;
    float burstPeak = 0.0f, burstBase = 0.0f;
    int burstAge = 0, longestBurst = 0;

    // What hear() found, by input time
    Ahead strengths;
    int seenLate = 0; // how long after an instant its strength is known
    int lead = 0;     // how long before a burst the cut must be in place
    int popInterval = 48;
    CleanerFindings* findings = nullptr;

    // What was ordered, by input time
    AheadOf<Told> told;
    int fullLeft = 0;        // samples for which all of the pop still goes
    float fullDepth = 0.0f;  // the depth of Quantité all the way up

    // Applying
    float heldStrength = 0.0f;
    int holdLeft = 0;
    float opening = 0.0f, openStep = 1.0f, closeStep = 1.0f;
    float depth = 0.0f, depthTarget = 0.0f, depthStep = 1.0f;
    float onMix = 1.0f, onStep = 1.0f;
    float listenMix = 0.0f, listenStep = 1.0f;
    float cutoff = 0.0f, cutoffTarget = 0.0f, cutoffGlide = 1.0f, openCutoff = 0.0f;
    int untilFrame = 0, frameEvery = 1;
    std::array<float, maxChannels> first {}, second {};
    float gainBelow = 1.0f;
};
