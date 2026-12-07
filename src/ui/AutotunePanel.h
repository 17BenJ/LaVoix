#pragma once

#include "Controls.h"
#include "PitchTrace.h"
#include "ScaleKeyboard.h"
#include "music/KeyDetector.h"

class LaVoixProcessor;

/** The autotune: the scale (listened for, or locked), how the correction
    behaves, the notes of the scale and the pitch display. */
class AutotunePanel final : public ModulePanel
{
public:
    explicit AutotunePanel (LaVoixProcessor& owner);

    /** Brings everything in line with the plugin: settings, scale heard,
        notes sung since the last call. */
    void refresh() override;

    /** What the line next to the title says: the scale in use when locked,
        otherwise what the listening has found so far. */
    static juce::String scaleText (bool locked, int key, scales::Type type, const KeyDetector::Estimate& heard);

protected:
    void layoutContent (juce::Rectangle<int> area) override;

private:
    bool isLocked() const;

    /** A manual choice of scale ends the listening phase. */
    void lockScale();
    void lockSwitchClicked (bool verrou);
    void noteClicked (int note);

    LaVoixProcessor& owner;
    juce::Label scaleLabel;
    std::unique_ptr<ParamControl> lock;
    ChoiceControl tonic, scale;
    Knob speed, human, amount;
    ScaleKeyboard keyboard;
    PitchTrace trace;
};
