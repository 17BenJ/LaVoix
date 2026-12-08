#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <cmath>
#include <complex>
#include <vector>

/** Measuring instruments for the sound tests. They are deliberately separate
    from the plugin's own analysis: a test that measured the plugin with the
    plugin's own ears would prove nothing. Everything is computed in double
    precision. */
namespace testing
{
namespace detail
{
/** In-place radix-2 FFT; the size must be a power of two. */
inline void fft (std::vector<std::complex<double>>& data)
{
    const size_t size = data.size();

    for (size_t i = 1, j = 0; i < size; ++i)
    {
        size_t bit = size >> 1;

        for (; (j & bit) != 0; bit >>= 1)
            j ^= bit;

        j ^= bit;

        if (i < j)
            std::swap (data[i], data[j]);
    }

    for (size_t length = 2; length <= size; length <<= 1)
    {
        const double angle = -2.0 * juce::MathConstants<double>::pi / (double) length;
        const std::complex<double> step (std::cos (angle), std::sin (angle));

        for (size_t start = 0; start < size; start += length)
        {
            std::complex<double> w (1.0, 0.0);

            for (size_t k = 0; k < length / 2; ++k)
            {
                const auto even = data[start + k];
                const auto odd = data[start + k + length / 2] * w;
                data[start + k] = even + odd;
                data[start + k + length / 2] = even - odd;
                w *= step;
            }
        }
    }
}

inline double hann (int index, int length)
{
    return 0.5 - 0.5 * std::cos (2.0 * juce::MathConstants<double>::pi * (index + 0.5) / length);
}

/** Power of each frequency bin of a Hann-windowed stretch of signal, scaled
    so that the bins of a band add up to the mean square of that band. */
struct Spectrum
{
    std::vector<double> power; // bins 0 .. size / 2
    double binHz = 0.0;
};

inline Spectrum spectrumOf (const float* x, int length, double sampleRate)
{
    size_t size = 1;

    while (size < (size_t) length)
        size <<= 1;

    std::vector<std::complex<double>> data (size);
    double windowEnergy = 0.0;

    for (int i = 0; i < length; ++i)
    {
        const double w = hann (i, length);
        data[(size_t) i] = x[i] * w;
        windowEnergy += w * w;
    }

    fft (data);

    Spectrum spectrum;
    spectrum.binHz = sampleRate / (double) size;
    spectrum.power.resize (size / 2 + 1);

    for (size_t k = 0; k <= size / 2; ++k)
        spectrum.power[k] = 2.0 * std::norm (data[k]) / ((double) size * windowEnergy);

    return spectrum;
}

inline double toDb (double power)
{
    return power > 1.0e-20 ? 10.0 * std::log10 (power) : -200.0;
}
} // namespace detail

/** RMS level in dB (0 dB = a square wave at full scale); -200 for silence. */
inline double levelDb (const float* x, int length)
{
    double sum = 0.0;

    for (int i = 0; i < length; ++i)
        sum += (double) x[i] * x[i];

    return detail::toDb (length > 0 ? sum / length : 0.0);
}

/** RMS level, in dB, of what lies between two frequencies. */
inline double bandLevelDb (const float* x, int length, double sampleRate, double lowHz, double highHz)
{
    const auto spectrum = detail::spectrumOf (x, length, sampleRate);
    double sum = 0.0;

    for (size_t k = 0; k < spectrum.power.size(); ++k)
    {
        const double hz = (double) k * spectrum.binHz;

        if (hz >= lowHz && hz < highHz)
            sum += spectrum.power[k];
    }

    return detail::toDb (sum);
}

/** The level of the partial at exactly `hz`, in dB: what the Hann window
    spreads around it, and nothing further than three bins of the stretch. */
inline double partialLevelDb (const float* x, int length, double sampleRate, double hz)
{
    const auto spectrum = detail::spectrumOf (x, length, sampleRate);
    const double reach = 3.0 * sampleRate / (double) length;
    const auto first = (size_t) juce::jmax (0.0, std::ceil ((hz - reach) / spectrum.binHz));
    const auto last = juce::jmin (spectrum.power.size() - 1, (size_t) std::floor ((hz + reach) / spectrum.binHz));
    double power = 0.0;

    for (size_t k = first; k <= last; ++k)
        power += spectrum.power[k];

    return detail::toDb (power);
}

/** Where the energy of the partials of `fundamentalHz` sits between two
    frequencies: their mean frequency, weighted by their power. 0 when there
    is nothing there. */
inline double harmonicCentroidHz (const float* x, int length, double sampleRate, double fundamentalHz, double lowHz,
                                  double highHz)
{
    const auto spectrum = detail::spectrumOf (x, length, sampleRate);
    double weighted = 0.0, total = 0.0;

    for (int partial = 1; partial * fundamentalHz <= highHz; ++partial)
    {
        const double hz = partial * fundamentalHz;

        if (hz < lowHz)
            continue;

        // A quarter of the way to the next partial on each side: the whole
        // of this one, nothing of its neighbours.
        const auto first = (size_t) juce::jmax (0.0, std::ceil ((hz - 0.25 * fundamentalHz) / spectrum.binHz));
        const auto last = juce::jmin (spectrum.power.size() - 1,
                                      (size_t) std::floor ((hz + 0.25 * fundamentalHz) / spectrum.binHz));
        double power = 0.0;

        for (size_t k = first; k <= last; ++k)
            power += spectrum.power[k];

        weighted += hz * power;
        total += power;
    }

    return total > 0.0 ? weighted / total : 0.0;
}

/** How much of the sound between half the fundamental and `maxHz` is NOT on
    a harmonic of `fundamentalHz`, in dB relative to all of it. A clean sung
    note gives a very negative figure; noise gives about 0. */
inline double offHarmonicDb (const float* x, int length, double sampleRate, double fundamentalHz, double maxHz)
{
    const auto spectrum = detail::spectrumOf (x, length, sampleRate);
    const double tolerance = 4.0 * sampleRate / length; // a Hann window smears a partial over ±2 bins
    double all = 0.0, off = 0.0;

    for (size_t k = 0; k < spectrum.power.size(); ++k)
    {
        const double hz = (double) k * spectrum.binHz;

        if (hz <= 0.5 * fundamentalHz || hz >= maxHz)
            continue;

        all += spectrum.power[k];

        if (std::abs (hz - std::round (hz / fundamentalHz) * fundamentalHz) > tolerance)
            off += spectrum.power[k];
    }

    return all > 0.0 ? detail::toDb (off / all) : -200.0;
}

/** The exact frequency of the partial closest to `nearHz`, from how fast its
    phase turns between two overlapping windows. `nearHz` must be within about
    4 × sampleRate / length of the truth, and no other partial that close. */
inline double measureFrequency (const float* x, int length, double sampleRate, double nearHz)
{
    const int offset = juce::jmax (1, length / 8);
    const int window = length - offset;
    const double turn = -2.0 * juce::MathConstants<double>::pi * nearHz / sampleRate;

    const auto demodulate = [&] (int start)
    {
        std::complex<double> sum (0.0, 0.0);

        for (int i = 0; i < window; ++i)
        {
            const int n = start + i;
            sum += (double) x[n] * detail::hann (i, window) * std::polar (1.0, turn * n);
        }

        return sum;
    };

    const auto early = demodulate (0);
    const auto late = demodulate (offset);
    const double phaseAdvance = std::arg (late * std::conj (early));

    return nearHz + phaseAdvance * sampleRate / (2.0 * juce::MathConstants<double>::pi * offset);
}

/** Whether a partial really stands near `nearHz`: within 60 cents of it,
    holding most of what lies within two semitones and a real share of the
    whole sound. measureFrequency answers `nearHz` itself when nothing is
    there, so its figure means something only where this is true. */
inline bool hasPartialNear (const float* x, int length, double sampleRate, double nearHz)
{
    const double width = juce::jmax (4.0 * sampleRate / length, 0.035 * nearHz);
    const double near = bandLevelDb (x, length, sampleRate, nearHz - width, nearHz + width);
    const double around = bandLevelDb (x, length, sampleRate, nearHz / 1.12, nearHz * 1.12);
    const double all = bandLevelDb (x, length, sampleRate, 0.0, 0.5 * sampleRate);

    return near >= around - 1.0 && near >= all - 30.0 && near > -80.0;
}

/** measureFrequency on a sliding window: entry i describes the stretch
    centred on sample i × hop + window / 2. */
inline std::vector<double> trackFrequency (const float* x, int length, double sampleRate, double nearHz,
                                           int window, int hop)
{
    std::vector<double> track;

    for (int start = 0; start + window <= length; start += hop)
        track.push_back (measureFrequency (x + start, window, sampleRate, nearHz));

    return track;
}

/** By how many samples `delayed` lags behind `reference` (0 .. maxDelay).
    The reference must not be silent in its first few thousand samples. */
inline int measureDelay (const float* reference, const float* delayedSignal, int length, int maxDelay)
{
    const int span = juce::jmin (length - maxDelay, 16384);
    double best = -1.0;
    int bestDelay = 0;

    for (int delay = 0; delay <= maxDelay; ++delay)
    {
        double product = 0.0, energy = 0.0;

        for (int i = 0; i < span; ++i)
        {
            const double value = delayedSignal[i + delay];
            product += reference[i] * value;
            energy += value * value;
        }

        const double score = energy > 0.0 ? product / std::sqrt (energy) : 0.0;

        if (score > best)
        {
            best = score;
            bestDelay = delay;
        }
    }

    return bestDelay;
}

/** The same sound starting `samples` later; same length, silence first. */
inline juce::AudioBuffer<float> delayed (const juce::AudioBuffer<float>& source, int samples)
{
    juce::AudioBuffer<float> result (source.getNumChannels(), source.getNumSamples());
    result.clear();

    if (samples < source.getNumSamples())
        for (int ch = 0; ch < source.getNumChannels(); ++ch)
            result.copyFrom (ch, samples, source, ch, 0, source.getNumSamples() - samples);

    return result;
}

/** The largest gap between two signals over [from, to), in dB relative to
    full scale; -200 when they are identical there. */
inline double maxDifferenceDb (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b, int from, int to)
{
    double largest = 0.0;

    for (int ch = 0; ch < juce::jmin (a.getNumChannels(), b.getNumChannels()); ++ch)
        for (int i = from; i < to; ++i)
            largest = juce::jmax (largest, std::abs ((double) a.getSample (ch, i) - (double) b.getSample (ch, i)));

    return largest > 0.0 ? juce::jmax (-200.0, 20.0 * std::log10 (largest)) : -200.0;
}
} // namespace testing
