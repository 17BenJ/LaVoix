#pragma once

#include "Controls.h"
#include "MeterBar.h"
#include "PresetMenu.h"

class LaVoixProcessor;

/** The top strip: plugin name, stage notice, build code, the preset menu,
    then the input and output gains with their level bars. Component ID
    "header". */
class HeaderBar final : public juce::Component
{
public:
    explicit HeaderBar (LaVoixProcessor& owner);

    /** Follows the plugin: the preset in place. */
    void refresh();

    /** Feeds the newest input and output peaks to the level bars. */
    void setLevels (float inputPeak, float outputPeak, float secondsElapsed);

    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    int getNameWidth() const;
    juce::Rectangle<int> getNoticeBounds() const;

    juce::Label name, notice, buildLabel;
    PresetMenu presetMenu;
    Knob inputGain, outputGain;
    MeterBar inputMeter, outputMeter;
};
