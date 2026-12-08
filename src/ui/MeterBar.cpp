#include "MeterBar.h"

#include <juce_audio_basics/juce_audio_basics.h>

void MeterBar::push (float peak, float secondsElapsed)
{
    const float incoming = juce::Decibels::gainToDecibels (peak, silenceDb);
    const float fallen = juce::jmax (silenceDb, levelDb - fallDbPerSecond * juce::jmax (0.0f, secondsElapsed));
    const float next = juce::jmax (incoming, fallen);

    if (! juce::approximatelyEqual (next, levelDb))
    {
        levelDb = next;
        repaint();
    }
}

void MeterBar::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    g.setColour (theme::inset);
    g.fillRoundedRectangle (bounds, 2.0f);
    g.setColour (theme::border);
    g.drawRoundedRectangle (bounds.reduced (0.5f), 2.0f, 1.0f);

    const float proportion = juce::jlimit (0.0f, 1.0f, (levelDb - floorDb) / -floorDb);

    if (proportion <= 0.0f)
        return;

    // Green while comfortable, amber when close to the top, red at full scale.
    const auto colour = levelDb >= 0.0f ? theme::danger
                      : levelDb >= -6.0f ? theme::warning
                                         : theme::cleaning;

    const auto inner = bounds.reduced (1.5f);
    g.setColour (colour);
    g.fillRoundedRectangle (inner.withTop (inner.getBottom() - inner.getHeight() * proportion), 1.5f);
}
