#include "PitchDetector.h"

#include "Timing.h"

#include <cmath>

void PitchDetector::prepare (double analysisRate)
{
    rate = analysisRate;
    windowSize = (int) std::lround (timing::analysisWindowSeconds * analysisRate);
    minLag = juce::jmax (2, (int) std::floor (analysisRate / timing::maxPitchHz));
    maxLag = juce::jmin (windowSize / 2, (int) std::ceil (analysisRate / timing::minPitchHz));

    // Room for the window and its longest shift, so the transform's
    // wrap-around never mixes the two ends of the window.
    int order = 1;

    while ((1 << order) < windowSize + maxLag + 2)
        ++order;

    fftSize = 1 << order;
    fft = std::make_unique<juce::dsp::FFT> (order);
    fftData.assign ((size_t) fftSize * 2, 0.0f);
    likeness.assign ((size_t) maxLag + 2, 0.0f);
    peaks.assign ((size_t) maxLag / 2 + 2, 0);
    numPeaks = 0;
}

float PitchDetector::interpolatedPeak (int lag, float& value) const noexcept
{
    const float before = likeness[(size_t) lag - 1];
    const float at = likeness[(size_t) lag];
    const float after = likeness[(size_t) lag + 1];
    const float curvature = before - 2.0f * at + after;

    if (curvature >= 0.0f)
    {
        value = at;
        return (float) lag;
    }

    // The top of the parabola through the three points around the peak.
    const float offset = 0.5f * (before - after) / curvature;
    value = at - 0.25f * (before - after) * offset;
    return (float) lag + offset;
}

PitchDetector::Result PitchDetector::analyse (const float* window, float previousHz) noexcept
{
    double energy = 0.0;

    for (int i = 0; i < windowSize; ++i)
        energy += (double) window[i] * window[i];

    if (energy / windowSize < 1.0e-12) // quieter than -120 dB: nothing to analyse
        return {};

    // Autocorrelation: transform, keep the power of each bin, transform back.
    std::fill (fftData.begin(), fftData.end(), 0.0f);
    std::copy (window, window + windowSize, fftData.begin());
    fft->performRealOnlyForwardTransform (fftData.data(), true);

    for (int bin = 0; bin <= fftSize / 2; ++bin)
    {
        const float real = fftData[(size_t) bin * 2];
        const float imaginary = fftData[(size_t) bin * 2 + 1];
        fftData[(size_t) bin * 2] = real * real + imaginary * imaginary;
        fftData[(size_t) bin * 2 + 1] = 0.0f;
    }

    fft->performRealOnlyInverseTransform (fftData.data());

    // Likeness at each shift: twice the product of the signal with its
    // shifted self, divided by the energy of the two stretches compared.
    // 1 means identical, 0 unrelated.
    double pairEnergy = 2.0 * energy;
    likeness[0] = 1.0f;

    for (int lag = 1; lag <= maxLag + 1; ++lag)
    {
        const double leaving = window[lag - 1];
        const double dropped = window[windowSize - lag];
        pairEnergy -= leaving * leaving + dropped * dropped;
        likeness[(size_t) lag] = pairEnergy > 1.0e-20 ? (float) (2.0 * fftData[(size_t) lag] / pairEnergy) : 0.0f;
    }

    // Candidates: the highest point of each stretch where the likeness is
    // positive, leaving aside the one that starts at a shift of zero.
    numPeaks = 0;
    int lag = 1;

    while (lag <= maxLag && likeness[(size_t) lag] > 0.0f)
        ++lag;

    float highest = 0.0f;

    while (lag <= maxLag)
    {
        while (lag <= maxLag && likeness[(size_t) lag] <= 0.0f)
            ++lag;

        int best = -1;

        while (lag <= maxLag && likeness[(size_t) lag] > 0.0f)
        {
            if (best < 0 || likeness[(size_t) lag] > likeness[(size_t) best])
                best = lag;

            ++lag;
        }

        const bool isSummit = best >= minLag
                           && likeness[(size_t) best] > likeness[(size_t) best - 1]
                           && likeness[(size_t) best] >= likeness[(size_t) best + 1];

        if (isSummit && numPeaks < (int) peaks.size())
        {
            peaks[(size_t) numPeaks++] = best;
            highest = juce::jmax (highest, likeness[(size_t) best]);
        }
    }

    if (numPeaks == 0)
        return {};

    // The first candidate nearly as good as the best is the cycle; a later
    // one of the same height would be two or three cycles.
    int chosen = peaks[0];

    for (int i = 0; i < numPeaks; ++i)
    {
        if (likeness[(size_t) peaks[(size_t) i]] >= firstPeakRatio * highest)
        {
            chosen = peaks[(size_t) i];
            break;
        }
    }

    // Stay on the previous note when it is still a good fit.
    if (previousHz > 0.0f)
    {
        const float previousLag = (float) rate / previousHz;
        float nearest = continuityRange * previousLag;

        for (int i = 0; i < numPeaks; ++i)
        {
            const int candidate = peaks[(size_t) i];
            const float distance = std::abs ((float) candidate - previousLag);

            if (distance <= nearest && likeness[(size_t) candidate] >= continuityRatio * highest)
            {
                nearest = distance;
                chosen = candidate;
            }
        }
    }

    float value = 0.0f;
    const float cycle = interpolatedPeak (chosen, value);

    Result result;
    result.frequencyHz = (float) rate / cycle;
    result.clarity = juce::jlimit (0.0f, 1.0f, value);
    return result;
}
