#include "PluginEditor.h"

LaVoixEditor::LaVoixEditor (LaVoixProcessor& owner)
    : juce::AudioProcessorEditor (owner)
{
    setSize (960, 600);
}

void LaVoixEditor::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff14161a));
}
