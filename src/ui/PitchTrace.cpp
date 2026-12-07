#include "PitchTrace.h"

PitchTrace::PitchTrace()
{
    setComponentID ("pitchTrace");
}

void PitchTrace::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    theme::drawWell (g, bounds);

    // Faint guide lines, one per note the trace will be drawn against.
    constexpr int lines = 6;
    g.setColour (theme::border.withAlpha (0.7f));

    for (int i = 1; i < lines; ++i)
    {
        const float y = bounds.getY() + bounds.getHeight() * (float) i / (float) lines;
        const float dashes[] = { 3.0f, 5.0f };
        g.drawDashedLine ({ bounds.getX() + 8.0f, y, bounds.getRight() - 8.0f, y }, dashes, 2, 1.0f);
    }

    g.setColour (theme::textDim.withAlpha (0.8f));
    g.setFont (theme::valueFont());
    g.drawText (theme::utf8 ("Note chantée et note corrigée s'afficheront ici"), getLocalBounds(),
                juce::Justification::centred, false);
}
