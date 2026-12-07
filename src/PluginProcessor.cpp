#include "PluginProcessor.h"
#include "PluginEditor.h"

LaVoixProcessor::LaVoixProcessor()
    : juce::AudioProcessor (BusesProperties()
                                .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                .withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
}

void LaVoixProcessor::prepareToPlay (double, int)
{
}

void LaVoixProcessor::releaseResources()
{
}

bool LaVoixProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto input = layouts.getMainInputChannelSet();
    const auto output = layouts.getMainOutputChannelSet();

    const auto isMonoOrStereo = [] (const juce::AudioChannelSet& set)
    {
        return set == juce::AudioChannelSet::mono() || set == juce::AudioChannelSet::stereo();
    };

    return isMonoOrStereo (input)
        && isMonoOrStereo (output)
        && output.size() >= input.size();
}

void LaVoixProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int inputChannels = getTotalNumInputChannels();
    const int outputChannels = getTotalNumOutputChannels();
    const int numSamples = buffer.getNumSamples();

    // A mono voice on a stereo track: the host only fills the first channel.
    if (inputChannels > 0)
        for (int ch = inputChannels; ch < outputChannels; ++ch)
            buffer.copyFrom (ch, 0, buffer, 0, 0, numSamples);
}

juce::AudioProcessorEditor* LaVoixProcessor::createEditor()
{
    return new LaVoixEditor (*this);
}

void LaVoixProcessor::getStateInformation (juce::MemoryBlock&)
{
}

void LaVoixProcessor::setStateInformation (const void*, int)
{
}

// The entry point every plugin format wrapper calls to create the plugin.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new LaVoixProcessor();
}
