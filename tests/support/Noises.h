#pragma once

#include "VoiceSynth.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <cmath>
#include <cstdint>
#include <vector>

/** The noises a voice makes besides singing, synthesised: the thump of a
    "p" on the microphone, a breath, the click of a tongue. All mono. */
namespace testing
{
namespace detail
{
/** White noise kept between two frequencies. The filters are run in
    beforehand, so the noise is steady from its first sample. */
inline juce::AudioBuffer<float> bandNoise (double sampleRate, int numSamples, double lowHz, double highHz,
                                           int highPasses, int lowPasses, juce::uint32 seed)
{
    const int runIn = (int) (0.25 * sampleRate);
    juce::Random random ((juce::int64) seed);
    juce::AudioBuffer<float> whole (1, runIn + numSamples);

    for (int i = 0; i < whole.getNumSamples(); ++i)
        whole.setSample (0, i, random.nextFloat() * 2.0f - 1.0f);

    for (int pass = 0; pass < highPasses; ++pass)
    {
        juce::IIRFilter filter;
        filter.setCoefficients (juce::IIRCoefficients::makeHighPass (sampleRate, lowHz));
        filter.processSamples (whole.getWritePointer (0), whole.getNumSamples());
    }

    for (int pass = 0; pass < lowPasses; ++pass)
    {
        juce::IIRFilter filter;
        filter.setCoefficients (juce::IIRCoefficients::makeLowPass (sampleRate, juce::jmin (highHz, sampleRate * 0.45)));
        filter.processSamples (whole.getWritePointer (0), whole.getNumSamples());
    }

    juce::AudioBuffer<float> kept (1, numSamples);
    kept.copyFrom (0, 0, whole, 0, runIn, numSamples);
    return kept;
}
} // namespace detail

/** A plosive hitting the microphone: a thump between `lowHz` and `highHz`
    that swells and dies away (a raised cosine). */
inline juce::AudioBuffer<float> synthPop (double sampleRate, double seconds, double lowHz, double highHz, float peak,
                                          juce::uint32 seed = 1)
{
    const int length = (int) std::lround (seconds * sampleRate);
    auto pop = detail::bandNoise (sampleRate, length, lowHz, highHz, 3, 3, seed);

    for (int i = 0; i < length; ++i)
        pop.setSample (0, i, pop.getSample (0, i)
                                 * (float) (0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * (i + 0.5) / length)));

    normalise (pop, peak);
    return pop;
}

/** A breath: noise that sits mostly between 300 Hz and 3.5 kHz, rising over
    the first 40 % of its length and falling over the rest. */
inline juce::AudioBuffer<float> synthBreath (double sampleRate, double seconds, float peak, juce::uint32 seed = 1)
{
    const int length = (int) std::lround (seconds * sampleRate);
    auto breath = detail::bandNoise (sampleRate, length, 300.0, 3500.0, 2, 3, seed);
    const double top = 0.4 * length;

    for (int i = 0; i < length; ++i)
    {
        const double envelope = i < top ? i / top : (length - i) / (length - top);
        breath.setSample (0, i, breath.getSample (0, i) * (float) envelope);
    }

    normalise (breath, peak);
    return breath;
}

/** A mouth click: one octave of noise around `centreHz` under a Hann window. */
inline juce::AudioBuffer<float> synthClick (double sampleRate, double seconds, double centreHz, float peak,
                                            juce::uint32 seed = 1)
{
    const int length = (int) std::lround (seconds * sampleRate);
    const double root2 = std::sqrt (2.0);
    auto click = detail::bandNoise (sampleRate, length, centreHz / root2, centreHz * root2, 3, 3, seed);

    for (int i = 0; i < length; ++i)
        click.setSample (0, i, click.getSample (0, i)
                                   * (float) (0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * i / (length - 1))));

    normalise (click, peak);
    return click;
}

/** Adds `part` (its first channel) to every channel of `whole`, starting
    at `atSeconds`. What would fall outside `whole` is left out. */
inline void mixIn (juce::AudioBuffer<float>& whole, const juce::AudioBuffer<float>& part, double atSeconds,
                   double sampleRate)
{
    const auto start = (std::int64_t) std::llround (atSeconds * sampleRate);
    const std::int64_t skipped = start < 0 ? -start : 0;
    const std::int64_t count = juce::jmin ((std::int64_t) part.getNumSamples() - skipped,
                                           (std::int64_t) whole.getNumSamples() - (start + skipped));

    if (count <= 0)
        return;

    for (int ch = 0; ch < whole.getNumChannels(); ++ch)
        whole.addFrom (ch, (int) (start + skipped), part, 0, (int) skipped, (int) count);
}
} // namespace testing
