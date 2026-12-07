#pragma once

#include "PluginProcessor.h"

/** The LaVoix window. */
class LaVoixEditor final : public juce::AudioProcessorEditor
{
public:
    explicit LaVoixEditor (LaVoixProcessor& owner);
    ~LaVoixEditor() override = default;

    void paint (juce::Graphics& g) override;

private:
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LaVoixEditor)
};
