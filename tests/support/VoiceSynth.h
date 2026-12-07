#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <cmath>
#include <complex>
#include <functional>
#include <vector>

/** Synthetic voices for the sound tests: nobody can listen while the plugin
    is being built, so the tests sing notes whose pitch is known exactly. */
namespace testing
{
inline double midiToHz (double midi)
{
    return 440.0 * std::pow (2.0, (midi - 69.0) / 12.0);
}

inline double hzToMidi (double hz)
{
    return 69.0 + 12.0 * std::log2 (hz / 440.0);
}

/** How far `hz` is above `referenceHz`, in hundredths of a semitone. */
inline double centsBetween (double hz, double referenceHz)
{
    return 1200.0 * std::log2 (hz / referenceHz);
}

/** The vowel "a": centre frequency and bandwidth of its three resonances. */
inline constexpr double vowelFormants[3][2] = { { 700.0, 90.0 }, { 1200.0, 110.0 }, { 2600.0, 160.0 } };

/** What the mouth does to a partial at `hz`: gain and phase shift. */
inline std::complex<double> vowelResponse (double hz)
{
    const std::complex<double> s (0.0, 2.0 * juce::MathConstants<double>::pi * hz);
    std::complex<double> response (1.0, 0.0);

    for (const auto& formant : vowelFormants)
    {
        const double w0 = 2.0 * juce::MathConstants<double>::pi * formant[0];
        const double damping = juce::MathConstants<double>::pi * formant[1];
        response *= (w0 * w0) / (s * s + 2.0 * damping * s + w0 * w0);
    }

    return response;
}

struct VoiceSpec
{
    double sampleRate = 48000.0;

    /** The note sung at each instant, as a MIDI note number (69 = La 440). */
    std::function<double (double seconds)> midiNote;

    /** Optional loudness envelope, 0 to 1. */
    std::function<double (double seconds)> gain;

    float peak = 0.25f;          // highest sample value, before the envelope
    float breath = 0.0f;         // white noise added, as a share of the peak
    double maxPartialHz = 9000.0;
    juce::uint32 seed = 1;
};

/** A sung vowel, mono: glottal pulses (every partial in phase at the start
    of each cycle, 6 dB less per octave) shaped by the resonances of "a". */
inline juce::AudioBuffer<float> synthVoice (const VoiceSpec& spec, int numSamples)
{
    jassert (spec.midiNote != nullptr);

    constexpr int controlInterval = 32; // the mouth's response is re-read this often
    const double topHz = juce::jmin (spec.maxPartialHz, 0.45 * spec.sampleRate);

    std::vector<double> samples ((size_t) numSamples, 0.0);
    std::vector<std::complex<double>> responseNow, responseNext;
    double phase = 0.0;

    const auto readResponse = [&] (double hz, std::vector<std::complex<double>>& response)
    {
        const int partials = juce::jmax (1, (int) (topHz / hz));
        response.resize ((size_t) partials);

        for (int h = 1; h <= partials; ++h)
            response[(size_t) h - 1] = vowelResponse (hz * h) / (double) h;
    };

    const auto hzAt = [&spec] (int sample)
    {
        return midiToHz (spec.midiNote ((double) sample / spec.sampleRate));
    };

    readResponse (hzAt (0), responseNext);

    for (int start = 0; start < numSamples; start += controlInterval)
    {
        responseNow = responseNext;
        readResponse (hzAt (start + controlInterval), responseNext);
        const size_t partials = juce::jmin (responseNow.size(), responseNext.size());

        for (int i = start; i < juce::jmin (numSamples, start + controlInterval); ++i)
        {
            const double blend = (double) (i - start) / controlInterval;

            // cos (h·phase) and sin (h·phase) for every partial, by recurrence.
            const double c1 = std::cos (phase), s1 = std::sin (phase);
            double cPrev = 1.0, sPrev = 0.0, c = c1, s = s1;
            double sum = 0.0;

            for (size_t h = 0; h < partials; ++h)
            {
                const auto response = responseNow[h] + blend * (responseNext[h] - responseNow[h]);
                sum += response.real() * c - response.imag() * s;

                const double cNext = 2.0 * c1 * c - cPrev;
                const double sNext = 2.0 * c1 * s - sPrev;
                cPrev = c;
                sPrev = s;
                c = cNext;
                s = sNext;
            }

            samples[(size_t) i] = sum;
            phase += 2.0 * juce::MathConstants<double>::pi * hzAt (i) / spec.sampleRate;

            if (phase > juce::MathConstants<double>::pi)
                phase -= 2.0 * juce::MathConstants<double>::pi;
        }
    }

    double highest = 0.0;

    for (const double sample : samples)
        highest = juce::jmax (highest, std::abs (sample));

    const double scale = highest > 0.0 ? spec.peak / highest : 0.0;
    juce::Random random ((juce::int64) spec.seed);
    juce::AudioBuffer<float> buffer (1, numSamples);

    for (int i = 0; i < numSamples; ++i)
    {
        const double envelope = spec.gain != nullptr ? spec.gain ((double) i / spec.sampleRate) : 1.0;
        const double noise = spec.breath > 0.0f ? (random.nextDouble() * 2.0 - 1.0) * spec.breath * spec.peak : 0.0;
        buffer.setSample (0, i, (float) (envelope * (samples[(size_t) i] * scale + noise)));
    }

    return buffer;
}

/** Scales a mono buffer so that its highest sample value is `peak`. */
inline void normalise (juce::AudioBuffer<float>& buffer, float peak)
{
    const float highest = buffer.getMagnitude (0, buffer.getNumSamples());

    if (highest > 0.0f)
        buffer.applyGain (peak / highest);
}

/** An "s": hiss kept between about 0.75 and 1.3 times `centreHz`, mono. */
inline juce::AudioBuffer<float> synthSibilant (double sampleRate, int numSamples, double centreHz, float peak,
                                               juce::uint32 seed)
{
    juce::Random random ((juce::int64) seed);
    juce::AudioBuffer<float> buffer (1, numSamples);

    for (int i = 0; i < numSamples; ++i)
        buffer.setSample (0, i, random.nextFloat() * 2.0f - 1.0f);

    const double lowEdge = centreHz * 0.75;
    const double highEdge = juce::jmin (centreHz * 1.3, sampleRate * 0.45);

    for (int pass = 0; pass < 3; ++pass)
    {
        juce::IIRFilter highPass, lowPass;
        highPass.setCoefficients (juce::IIRCoefficients::makeHighPass (sampleRate, lowEdge));
        lowPass.setCoefficients (juce::IIRCoefficients::makeLowPass (sampleRate, highEdge));
        highPass.processSamples (buffer.getWritePointer (0), numSamples);
        lowPass.processSamples (buffer.getWritePointer (0), numSamples);
    }

    normalise (buffer, peak);
    return buffer;
}

/** Glottal pulses through the resonances of "a", each cycle stretched or
    shortened at random by up to ±`jitter` (0.15 = 15 %): a rough, creaky
    voice when jitter is high, a steady one at 0. Mono, peak 0.25. */
inline juce::AudioBuffer<float> synthPulses (double sampleRate, int numSamples, double meanHz, double jitter,
                                             juce::uint32 seed)
{
    juce::Random random ((juce::int64) seed);
    juce::AudioBuffer<float> buffer (1, numSamples);
    buffer.clear();

    for (double position = 0.0; position < numSamples - 1;)
    {
        // A pulse between two samples is shared between them.
        const int index = (int) position;
        const float fraction = (float) (position - index);
        buffer.addSample (0, index, 1.0f - fraction);
        buffer.addSample (0, index + 1, fraction);

        position += (sampleRate / meanHz) * (1.0 + jitter * (random.nextDouble() * 2.0 - 1.0));
    }

    juce::IIRFilter tilt;
    tilt.setCoefficients (juce::IIRCoefficients::makeLowPass (sampleRate, 300.0));
    tilt.processSamples (buffer.getWritePointer (0), numSamples);

    for (const auto& formant : vowelFormants)
    {
        juce::IIRFilter resonance;
        resonance.setCoefficients (juce::IIRCoefficients::makeLowPass (sampleRate, formant[0], formant[0] / formant[1]));
        resonance.processSamples (buffer.getWritePointer (0), numSamples);
    }

    normalise (buffer, 0.25f);
    return buffer;
}
} // namespace testing
