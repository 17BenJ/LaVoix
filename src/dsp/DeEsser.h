#pragma once

#include <array>
#include <cstdint>
#include <vector>

/** Turns the sibilants down, and nothing else.

    It does not listen for itself: VoiceAnalyzer says, for every sample, how
    much the sound is an "s" and where this voice's sibilants sit. The
    de-esser then lowers a bell-shaped zone around that frequency, by up to
    18 dB. The sound comes out 5 ms late, which lets the reduction be in
    place before the first sample of the "s" goes by.

    With no reduction in progress the output is the delayed input, bit for
    bit. */
class DeEsser
{
public:
    static constexpr float maxReductionDb = 18.0f;
    static constexpr int maxChannels = 2;

    struct Settings
    {
        bool on = true;
        float amount = 0.5f;   // 0 to 1: share of the 18 dB
        float softness = 0.5f; // 0: all or nothing, fast. 1: gradual, slow.
        bool listen = false;   // hear only what is being removed
    };

    void prepare (double sampleRate, int numChannels);
    void reset() noexcept;
    void setSettings (const Settings&) noexcept;

    int getDelaySamples() const noexcept { return delaySamples; }

    /** One sample per channel in, one out: the input of getDelaySamples()
        ago, sibilants reduced. `sibilance` (0 to 1) and `sibilantHz`
        describe the sample going in. */
    void process (const float* input, float* output, int numChannels, float sibilance, float sibilantHz) noexcept;

    /** The reduction being applied at the centre of the bell, in dB (0 or more). */
    float getReductionDb() const noexcept { return reductionDb; }

private:
    /** Second-order band-pass with a gain of exactly 1 at its centre.
        Subtracting k times its output from its input carves a bell of
        depth 1 - k. Safe to retune while running. */
    struct BandPass
    {
        void reset() noexcept { s1 = s2 = 0.0f; }

        float process (float x, float a1, float a2, float a3, float damping) noexcept
        {
            const float v3 = x - s2;
            const float v1 = a1 * s1 + a2 * v3;
            const float v2 = s2 + a2 * s1 + a3 * v3;
            s1 = 2.0f * v1 - s1;
            s2 = 2.0f * v2 - s2;
            return damping * v1;
        }

        float s1 = 0.0f, s2 = 0.0f;
    };

    struct Held
    {
        float value = 0.0f;
        std::int64_t time = 0;
    };

    void tune (float centreHz) noexcept;
    float holdHighest (float target) noexcept;

    double sampleRate = 48000.0;
    Settings settings;

    // Look-ahead
    int delaySamples = 0;
    std::array<std::vector<float>, maxChannels> delayed;
    int delayPosition = 0;

    // The highest target of the last delaySamples + 1 samples
    std::vector<Held> held;
    int heldFirst = 0, heldCount = 0;
    std::int64_t time = 0;

    // Reduction
    float thresholdLow = 0.0f, thresholdHigh = 1.0f;
    float attack = 1.0f, release = 1.0f, releaseWhenOff = 1.0f;
    float reductionDb = 0.0f;

    // The bell
    std::array<BandPass, maxChannels> bands;
    float centreHz = 0.0f;
    float a1 = 0.0f, a2 = 0.0f, a3 = 0.0f;

    // Listen
    float listenMix = 0.0f, listenStep = 1.0f;
};
