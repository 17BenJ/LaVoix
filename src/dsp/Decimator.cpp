#include "Decimator.h"

#include <juce_core/juce_core.h>

#include <cmath>

void Decimator::prepare (double sampleRate)
{
    factor = 1;

    while (sampleRate / (factor * 2) >= 20000.0)
        factor *= 2;

    outputRate = sampleRate / factor;

    // A windowed-sinc low-pass. Its length grows with the factor, so its
    // shape in hertz, and its delay in output samples, stay the same.
    const int numTaps = 12 * factor + 1;
    const int centre = numTaps / 2;
    const double cutoff = juce::jmin (cutoffHz, 0.45 * sampleRate) / sampleRate; // cycles per sample
    const double pi = juce::MathConstants<double>::pi;

    std::vector<double> design ((size_t) numTaps);
    double sum = 0.0;

    for (int i = 0; i < numTaps; ++i)
    {
        const double x = (double) (i - centre);
        const double sinc = i == centre ? 2.0 * cutoff : std::sin (2.0 * pi * cutoff * x) / (pi * x);
        const double position = (double) i / (double) (numTaps - 1);
        const double blackman = 0.42 - 0.5 * std::cos (2.0 * pi * position) + 0.08 * std::cos (4.0 * pi * position);

        design[(size_t) i] = sinc * blackman;
        sum += design[(size_t) i];
    }

    taps.resize ((size_t) numTaps);

    for (int i = 0; i < numTaps; ++i)
        taps[(size_t) i] = (float) (design[(size_t) i] / sum); // unity gain at 0 Hz

    history.assign ((size_t) numTaps * 2, 0.0f);
    reset();
}

void Decimator::reset() noexcept
{
    std::fill (history.begin(), history.end(), 0.0f);
    writeIndex = 0;
    phase = 0;
}

bool Decimator::push (float input, float& output) noexcept
{
    const int numTaps = (int) taps.size();

    history[(size_t) writeIndex] = input;
    history[(size_t) (writeIndex + numTaps)] = input;
    writeIndex = (writeIndex + 1) % numTaps;

    const bool produces = phase == 0;
    phase = (phase + 1) % factor;

    if (! produces)
        return false;

    // The last numTaps samples, oldest first, now start at writeIndex. The
    // filter is symmetric, so the order does not matter.
    const float* recent = history.data() + writeIndex;
    float sum = 0.0f;

    for (int i = 0; i < numTaps; ++i)
        sum += taps[(size_t) i] * recent[i];

    output = sum;
    return true;
}
