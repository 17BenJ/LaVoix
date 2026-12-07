#pragma once

#include <juce_dsp/juce_dsp.h>

#include <memory>
#include <vector>

/** Finds the note in 40 ms of voice.

    The method (known as MPM) asks, for every possible cycle length, how
    alike the signal is to itself one cycle later; the first cycle length
    that fits nearly as well as the best one is the note. How well it fits
    is the "clarity": close to 1 for a held note, low for a consonant, a
    breath or noise. */
class PitchDetector
{
public:
    struct Result
    {
        float frequencyHz = 0.0f; // 0 when nothing in the window repeats
        float clarity = 0.0f;     // 0 to 1
    };

    /** analysisRate: the sample rate of the windows that will be analysed. */
    void prepare (double analysisRate);

    /** Samples in one window: 40 ms. */
    int getWindowSize() const noexcept { return windowSize; }

    /** window: getWindowSize() samples, oldest first.
        previousHz: the note found just before if the voice was holding one,
        otherwise 0. It is preferred when it still fits, which keeps the
        result from jumping an octave on a rough patch. */
    Result analyse (const float* window, float previousHz) noexcept;

private:
    static constexpr float firstPeakRatio = 0.9f;
    static constexpr float continuityRatio = 0.8f;
    static constexpr float continuityRange = 0.06f;

    float interpolatedPeak (int lag, float& value) const noexcept;

    double rate = 0.0;
    int windowSize = 0;
    int minLag = 0, maxLag = 0;
    int fftSize = 0;
    std::unique_ptr<juce::dsp::FFT> fft;
    std::vector<float> fftData;   // 2 × fftSize, as JUCE's real transform requires
    std::vector<float> likeness;  // how alike the signal is to itself, per cycle length
    std::vector<int> peaks;       // candidate cycle lengths
    int numPeaks = 0;
};
