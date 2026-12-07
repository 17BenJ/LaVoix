#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <vector>

namespace testing
{
/** Deterministic noise in [-0.5, 0.5]. */
inline juce::AudioBuffer<float> makeNoise (int channels, int samples, juce::uint32 seed)
{
    juce::AudioBuffer<float> buffer (channels, samples);
    juce::Random random ((juce::int64) seed);

    for (int ch = 0; ch < channels; ++ch)
        for (int i = 0; i < samples; ++i)
            buffer.setSample (ch, i, random.nextFloat() - 0.5f);

    return buffer;
}

inline juce::AudioProcessor::BusesLayout makeLayout (int inputChannels, int outputChannels)
{
    juce::AudioProcessor::BusesLayout layout;
    layout.inputBuses.add (juce::AudioChannelSet::canonicalChannelSet (inputChannels));
    layout.outputBuses.add (juce::AudioChannelSet::canonicalChannelSet (outputChannels));
    return layout;
}

/** Puts the processor in the given channel layout and prepares it to play. */
inline bool prepare (juce::AudioProcessor& processor, int inputChannels, int outputChannels,
                     double sampleRate, int maxBlockSize)
{
    if (! processor.setBusesLayout (makeLayout (inputChannels, outputChannels)))
        return false;

    processor.setRateAndBufferSizeDetails (sampleRate, maxBlockSize);
    processor.prepareToPlay (sampleRate, maxBlockSize);
    return true;
}

/** Feeds `input` through the processor in blocks whose sizes follow
    `blockPattern` (repeated as needed; zero-sized blocks are sent too).
    Output channels that have no matching input channel are pre-filled with
    garbage, as a host is allowed to do. */
inline juce::AudioBuffer<float> render (juce::AudioProcessor& processor,
                                        const juce::AudioBuffer<float>& input,
                                        int outputChannels,
                                        const std::vector<int>& blockPattern,
                                        const std::function<void (int blockIndex)>& beforeBlock = nullptr)
{
    const int inputChannels = input.getNumChannels();
    const int totalSamples = input.getNumSamples();
    const int bufferChannels = juce::jmax (inputChannels, outputChannels);

    juce::AudioBuffer<float> output (outputChannels, totalSamples);
    juce::MidiBuffer midi;
    int position = 0;
    size_t patternIndex = 0;

    while (position < totalSamples)
    {
        const int wanted = blockPattern[patternIndex++ % blockPattern.size()];
        const int count = juce::jmin (wanted, totalSamples - position);

        juce::AudioBuffer<float> block (bufferChannels, count);

        for (int ch = 0; ch < bufferChannels; ++ch)
        {
            if (ch < inputChannels)
                block.copyFrom (ch, 0, input, ch, position, count);
            else
                juce::FloatVectorOperations::fill (block.getWritePointer (ch), 123.0f, count);
        }

        if (beforeBlock != nullptr)
            beforeBlock ((int) patternIndex - 1);

        processor.processBlock (block, midi);

        for (int ch = 0; ch < outputChannels; ++ch)
            output.copyFrom (ch, position, block, ch, 0, count);

        position += count;
    }

    return output;
}

/** The parameter with this identifier; the test stops if there is none. */
inline juce::RangedAudioParameter& findParam (juce::AudioProcessor& processor, const char* id)
{
    for (auto* parameter : processor.getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (parameter))
            if (ranged->getParameterID() == id)
                return *ranged;

    jassertfalse;
    std::abort();
}

/** Sets a parameter as the host would, to a value in its own unit (%, dB, rank in a list). */
inline void setParam (juce::AudioProcessor& processor, const char* id, float plainValue)
{
    auto& parameter = findParam (processor, id);
    parameter.setValueNotifyingHost (parameter.convertTo0to1 (plainValue));
}

inline float getParam (juce::AudioProcessor& processor, const char* id)
{
    auto& parameter = findParam (processor, id);
    return parameter.convertFrom0to1 (parameter.getValue());
}

inline bool identical (const juce::AudioBuffer<float>& a, int channelA,
                       const juce::AudioBuffer<float>& b, int channelB)
{
    if (a.getNumSamples() != b.getNumSamples())
        return false;

    // Bit-for-bit: the signal must come out exactly as it went in.
    return std::memcmp (a.getReadPointer (channelA), b.getReadPointer (channelB),
                        sizeof (float) * (size_t) a.getNumSamples()) == 0;
}
} // namespace testing
