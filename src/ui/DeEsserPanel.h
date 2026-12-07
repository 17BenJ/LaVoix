#pragma once

#include "Controls.h"

/** The de-esser: how much to reduce, how gently, a reduction display and a
    switch to hear only what is being removed. */
class DeEsserPanel final : public ModulePanel
{
public:
    explicit DeEsserPanel (juce::AudioProcessorValueTreeState& state);

    void paint (juce::Graphics& g) override;

protected:
    void layoutContent (juce::Rectangle<int> area) override;

private:
    /** Shows how much the sibilants are being reduced. Empty until the
        sound processing arrives in stage 2. */
    class ReductionDisplay final : public juce::Component
    {
    public:
        void paint (juce::Graphics& g) override;
    };

    Knob amount, softness;
    ReductionDisplay reduction;
    SwitchControl listen;
};
