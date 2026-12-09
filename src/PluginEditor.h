#pragma once

#include "PluginProcessor.h"
#include "ui/AutotunePanel.h"
#include "ui/CleaningPanel.h"
#include "ui/EffectsRack.h"
#include "ui/HeaderBar.h"
#include "ui/TakeStrip.h"
#include "ui/Theme.h"

/** The LaVoix window.

    Everything is laid out on a fixed surface, 960 × 600 in Live; resizing
    the window scales that surface as a whole, so proportions never change.
    In Scan mode the surface is 120 taller: the strip of the take sits under
    the top strip, and the window grows by as much at the width it has. */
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
    void layOut();
    void applyLimits();
    void followMode();

    LaVoixProcessor& owner;
    theme::LookAndFeel lookAndFeel;

    juce::Component surface;
    HeaderBar header;
    TakeStrip strip;
    CleaningPanel cleaning;
    AutotunePanel autotune;
    EffectsRack effects;

    // What the marks of the strip say when the mouse rests on them.
    juce::TooltipWindow tooltips { this, 500 };

    LaVoixProcessor::Mode shownMode;
    double lastTickMs = 0.0;

    bool rememberSize = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LaVoixEditor)
};
