#pragma once

#include "Controls.h"
#include "MeterBar.h"

/** The top strip: plugin name, stage notice, build code, input and output
    gains with their level bars. */
class HeaderBar final : public juce::Component
{
public:
    explicit HeaderBar (juce::AudioProcessorValueTreeState& state);

    /** Feeds the newest input and output peaks to the level bars. */
    void setLevels (float inputPeak, float outputPeak, float secondsElapsed);

    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    juce::Rectangle<int> getNoticeBounds() const;

    const juce::String notice;
    const int noticeWidth;
    juce::Label buildLabel;
    Knob inputGain, outputGain;
    MeterBar inputMeter, outputMeter;
};
