#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "params/ParamIDs.h"
#include "params/ParameterLayout.h"

namespace
{
const juce::Identifier stateType { "LAVOIX" };
const juce::Identifier stateVersionProperty { "stateVersion" };
const juce::Identifier customNotesProperty { "customNotes" };
const juce::Identifier selectedEffectProperty { "selectedEffect" };
const juce::Identifier editorWidthProperty { "editorWidth" };
} // namespace

LaVoixProcessor::LaVoixProcessor()
    : juce::AudioProcessor (BusesProperties()
                                .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      state (*this, nullptr, stateType, createParameterLayout())
{
    inGainDb = state.getRawParameterValue (ParamIDs::inGain);
    outGainDb = state.getRawParameterValue (ParamIDs::outGain);
}

void LaVoixProcessor::prepareToPlay (double sampleRate, int)
{
    // Start exactly on the current setting: no fade when playback begins.
    for (auto* gain : { &inGain, &outGain })
        gain->reset (sampleRate, gainSmoothingSeconds);

    inGain.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (inGainDb->load()));
    outGain.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (outGainDb->load()));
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

    applyGain (buffer, outputChannels, inGain, *inGainDb);

    for (int ch = 0; ch < outputChannels; ++ch)
        inputMeter.push (buffer.getReadPointer (ch), numSamples);

    applyGain (buffer, outputChannels, outGain, *outGainDb);

    for (int ch = 0; ch < outputChannels; ++ch)
        outputMeter.push (buffer.getReadPointer (ch), numSamples);
}

void LaVoixProcessor::applyGain (juce::AudioBuffer<float>& buffer, int numChannels, SmoothedGain& gain,
                                 const std::atomic<float>& decibels) noexcept
{
    const int numSamples = buffer.getNumSamples();
    gain.setTargetValue (juce::Decibels::decibelsToGain (decibels.load()));

    if (gain.isSmoothing())
    {
        // Glide to the new setting sample by sample so automation never clicks.
        for (int i = 0; i < numSamples; ++i)
        {
            const float value = gain.getNextValue();

            for (int ch = 0; ch < numChannels; ++ch)
                buffer.getWritePointer (ch)[i] *= value;
        }
    }
    else if (const float value = gain.getTargetValue(); ! juce::approximatelyEqual (value, 1.0f))
    {
        for (int ch = 0; ch < numChannels; ++ch)
            buffer.applyGain (ch, 0, numSamples, value);
    }
}

void LaVoixProcessor::setCustomNotes (int mask) noexcept
{
    mask &= allNotes;

    // A scale with no note in it would leave the autotune nowhere to go.
    if (mask != 0)
        customNotes.store (mask);
}

void LaVoixProcessor::setSelectedEffect (int index) noexcept
{
    selectedEffect.store (juce::jlimit (0, lastEffectIndex, index));
}

void LaVoixProcessor::setEditorWidth (int width) noexcept
{
    editorWidth.store (juce::jlimit (minEditorWidth, maxEditorWidth, width));
}

juce::AudioProcessorEditor* LaVoixProcessor::createEditor()
{
    return new LaVoixEditor (*this);
}

void LaVoixProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto tree = state.copyState();
    tree.setProperty (stateVersionProperty, stateVersion, nullptr);
    tree.setProperty (customNotesProperty, getCustomNotes(), nullptr);
    tree.setProperty (selectedEffectProperty, getSelectedEffect(), nullptr);
    tree.setProperty (editorWidthProperty, getEditorWidth(), nullptr);

    if (const auto xml = tree.createXml())
        copyXmlToBinary (*xml, destData);
}

void LaVoixProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (data == nullptr || sizeInBytes <= 0)
        return;

    // Anything that is not a LaVoix state (another plugin's data, a damaged
    // project) is ignored: the plugin simply keeps its current settings.
    const auto xml = getXmlFromBinary (data, sizeInBytes);

    if (xml == nullptr || ! xml->hasTagName (stateType))
        return;

    const auto tree = juce::ValueTree::fromXml (*xml);

    if (! tree.isValid())
        return;

    const int savedNotes = (int) tree.getProperty (customNotesProperty, allNotes) & allNotes;
    customNotes.store (savedNotes != 0 ? savedNotes : allNotes);
    setSelectedEffect ((int) tree.getProperty (selectedEffectProperty, 0));
    setEditorWidth ((int) tree.getProperty (editorWidthProperty, defaultEditorWidth));

    state.replaceState (tree);
}

// The entry point every plugin format wrapper calls to create the plugin.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new LaVoixProcessor();
}
