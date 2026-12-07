#pragma once

#include "Theme.h"

/** Where the sung pitch and the corrected pitch will scroll by.
    Only the empty lane is drawn until the autotune arrives in stage 2. */
class PitchTrace final : public juce::Component
{
public:
    PitchTrace();
    void paint (juce::Graphics& g) override;
};
