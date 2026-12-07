#pragma once

#include "Theme.h"

/** A vertical level bar from -60 dB to 0 dB that jumps up with the sound
    and falls back at a steady rate, so short peaks stay readable. */
class MeterBar final : public juce::Component
{
public:
    static constexpr float floorDb = -60.0f;
    static constexpr float fallDbPerSecond = 24.0f;

    /** Feeds the newest peak (linear, 1.0 = full scale) and the time elapsed
        since the previous call. */
    void push (float peak, float secondsElapsed);

    /** The level currently displayed; below floorDb when the bar is empty. */
    float getLevelDb() const noexcept { return levelDb; }

    void paint (juce::Graphics& g) override;

private:
    static constexpr float silenceDb = -100.0f;
    float levelDb = silenceDb;
};
