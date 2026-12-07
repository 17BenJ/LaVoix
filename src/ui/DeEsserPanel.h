#pragma once

#include "Controls.h"

class LaVoixProcessor;

/** The de-esser: how much to reduce, how gently, a display of the reduction
    in progress and a switch to hear only what is being removed. */
class DeEsserPanel final : public ModulePanel
{
public:
    /** The bar is full at this much reduction, and falls back this fast. */
    static constexpr float fullScaleDb = 18.0f;
    static constexpr float fallDbPerSecond = 36.0f;

    explicit DeEsserPanel (LaVoixProcessor& owner);

    /** Shows the strongest reduction applied since the last call. */
    void tick (float secondsElapsed);

    /** Shows a reduction, in dB: the bar jumps up to it at once, and falls
        back by itself afterwards. */
    void showReduction (float reductionDb, float secondsElapsed);
    float getShownReductionDb() const noexcept { return reduction.shownDb; }

protected:
    void layoutContent (juce::Rectangle<int> area) override;

private:
    class ReductionDisplay final : public juce::Component
    {
    public:
        void paint (juce::Graphics& g) override;
        float shownDb = 0.0f;
    };

    LaVoixProcessor& owner;
    Knob amount, softness;
    ReductionDisplay reduction;
    SwitchControl listen;
};
