#pragma once

#include "dsp/SignalPath.h"
#include "dsp/VoiceAnalyzer.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <cstdint>
#include <functional>
#include <vector>

/** A bench for the cleaners: each one alone, behind a real analysis and the
    same wait as in the plugin. */
namespace testing
{
/** How long the sound waits before it is worked on, as SignalPath has it. */
inline int foresightFor (double sampleRate)
{
    SignalPath path;
    path.prepare (sampleRate, 1);
    return path.getForesightSamples();
}

namespace detail
{
// A cleaner works on the sound with or without the analysis at hand.
template <typename Module>
auto workOn (Module& module, const float* in, float* out, int channels, const VoiceAnalyzer& analyzer, int)
    -> decltype (module.process (in, out, channels, analyzer), void())
{
    module.process (in, out, channels, analyzer);
}

template <typename Module>
void workOn (Module& module, const float* in, float* out, int channels, const VoiceAnalyzer&, long)
{
    module.process (in, out, channels);
}

// A cleaner may keep the sound a few samples, to see a little further.
template <typename Module>
auto delayOf (const Module& module, int) -> decltype (module.getDelaySamples())
{
    return module.getDelaySamples();
}

template <typename Module>
int delayOf (const Module&, long)
{
    return 0;
}
} // namespace detail

/** Runs `module` (already prepared for `foresightFor (sampleRate)`) as the
    plugin does: it hears each sample as it comes in, right after the
    analysis, and gives it back `foresight` later. A module that keeps the
    sound for getDelaySamples() is handed it that much sooner.
    Returns what it made of `input`, lined up with it.

    `eachSample (inputTime)` is called before each sample comes in: the
    place to change a setting on the way. */
template <typename Module>
juce::AudioBuffer<float> runCleaner (Module& module, const juce::AudioBuffer<float>& input, double sampleRate,
                                     const std::function<void (std::int64_t)>& eachSample = nullptr)
{
    const int channels = input.getNumChannels();
    const int length = input.getNumSamples();
    const int foresight = foresightFor (sampleRate);
    const int waitLength = foresight - detail::delayOf (module, 0);
    jassert (channels >= 1 && channels <= 2);
    jassert (waitLength > 0);

    VoiceAnalyzer analyzer;
    analyzer.prepare (sampleRate);

    std::vector<std::vector<float>> wait ((size_t) channels, std::vector<float> ((size_t) waitLength, 0.0f));
    juce::AudioBuffer<float> output (channels, length);

    for (int time = 0; time < length + foresight; ++time)
    {
        if (eachSample != nullptr)
            eachSample (time);

        float newest[2] = {}, leaving[2] = {}, cleaned[2] = {};
        float mono = 0.0f;

        for (int ch = 0; ch < channels; ++ch)
        {
            newest[ch] = time < length ? input.getSample (ch, time) : 0.0f;
            mono += newest[ch] / (float) channels;
        }

        analyzer.push (mono);
        module.hear (mono, analyzer);

        for (int ch = 0; ch < channels; ++ch)
        {
            auto& line = wait[(size_t) ch];
            const size_t place = (size_t) (time % waitLength);
            leaving[ch] = line[place];
            line[place] = newest[ch];
        }

        // Nothing has left the wait yet: the module has nothing to work on.
        if (time < waitLength)
            continue;

        detail::workOn (module, leaving, cleaned, channels, analyzer, 0);

        if (time >= foresight)
            for (int ch = 0; ch < channels; ++ch)
                output.setSample (ch, time - foresight, cleaned[ch]);
    }

    return output;
}
} // namespace testing
