#pragma once

#include "Controls.h"
#include "PitchTrace.h"
#include "ScaleKeyboard.h"

class LaVoixProcessor;

/** The autotune: the scale (listened for, or locked), how the correction
    behaves, the notes of the scale and the pitch display. */
class AutotunePanel final : public ModulePanel
{
public:
    explicit AutotunePanel (LaVoixProcessor& owner);

    void refresh() override;

protected:
    void layoutContent (juce::Rectangle<int> area) override;

private:
    bool isLocked() const;

    /** A manual choice of scale ends the listening phase. */
    void lockScale();
    void noteClicked (int note);

    LaVoixProcessor& owner;
    juce::Label scaleLabel;
    std::unique_ptr<ParamControl> lock;
    ChoiceControl tonic, scale;
    Knob speed, human, amount;
    ScaleKeyboard keyboard;
    PitchTrace trace;
};
