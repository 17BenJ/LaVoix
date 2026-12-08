#pragma once

#include "PluginProcessor.h"
#include "ui/AutotunePanel.h"
#include "ui/CleaningPanel.h"
#include "ui/EffectsRack.h"
#include "ui/HeaderBar.h"
#include "ui/Theme.h"

/** The LaVoix window.

    Everything is laid out once on a fixed 960 × 600 surface; resizing the
    window scales that surface as a whole, so proportions never change. */
class LaVoixEditor final : public juce::AudioProcessorEditor,
                           private juce::Timer
{
public:
    explicit LaVoixEditor (LaVoixProcessor& owner);
    ~LaVoixEditor() override;

    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    void refresh();

    LaVoixProcessor& owner;
    theme::LookAndFeel lookAndFeel;

    juce::Component surface;
    HeaderBar header;
    CleaningPanel cleaning;
    AutotunePanel autotune;
    EffectsRack effects;

    double lastTickMs = 0.0;

    bool rememberSize = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LaVoixEditor)
};
