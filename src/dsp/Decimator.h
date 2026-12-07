#pragma once

#include <vector>

/** Keeps the low part of a signal and one sample out of every 2, 4, 8…

    The note of a voice lives below a few kilohertz, so the analysis can run
    on far fewer samples than the sound itself, at the same cost whatever
    the session's sample rate. */
class Decimator
{
public:
    /** Chooses the largest power-of-two factor that keeps the output rate at
        20 kHz or more (no decimation below 40 kHz). */
    void prepare (double sampleRate);
    void reset() noexcept;

    int getFactor() const noexcept { return factor; }
    double getOutputRate() const noexcept { return outputRate; }

    /** How late the output is, in input samples. Always a whole number of
        output samples: 6 of them. */
    int getDelaySamples() const noexcept { return 6 * factor; }

    /** Takes one input sample. Returns true, with a new output sample, once
        every getFactor() calls, starting with the first call. */
    bool push (float input, float& output) noexcept;

private:
    static constexpr double cutoffHz = 4500.0;

    int factor = 1;
    double outputRate = 0.0;
    std::vector<float> taps;
    std::vector<float> history; // each sample is stored twice so the newest run is contiguous
    int writeIndex = 0;
    int phase = 0;
};
