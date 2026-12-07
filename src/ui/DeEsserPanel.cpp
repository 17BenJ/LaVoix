#include "DeEsserPanel.h"

#include "PluginProcessor.h"
#include "params/ParamIDs.h"

#include <cmath>

DeEsserPanel::DeEsserPanel (LaVoixProcessor& ownerToUse)
    : ModulePanel (ownerToUse.getState(), deEsserModule(), theme::deEsser),
      owner (ownerToUse),
      amount (ownerToUse.getState(), ParamIDs::deessAmount, theme::deEsser),
      softness (ownerToUse.getState(), ParamIDs::deessSoft, theme::deEsser),
      listen (ownerToUse.getState(), ParamIDs::deessListen, theme::deEsser, SwitchControl::LabelPlacement::right)
{
    setComponentID ("deEsserPanel");

    addContent (amount);
    addContent (softness);
    addContent (reduction);
    addContent (listen);
}

void DeEsserPanel::tick (float secondsElapsed)
{
    showReduction (owner.getSignalPath().readDeEsserReductionDb(), secondsElapsed);
}

void DeEsserPanel::showReduction (float reductionDb, float secondsElapsed)
{
    const float fallen = reduction.shownDb - fallDbPerSecond * juce::jmax (0.0f, secondsElapsed);
    const float asked = std::isfinite (reductionDb) ? reductionDb : 0.0f;
    const float shown = juce::jlimit (0.0f, fullScaleDb, juce::jmax (asked, fallen));

    if (! juce::exactlyEqual (shown, reduction.shownDb))
    {
        reduction.shownDb = shown;
        reduction.repaint();
    }
}

void DeEsserPanel::layoutContent (juce::Rectangle<int> area)
{
    auto knobs = area.removeFromTop (104);
    amount.setBounds (knobs.removeFromLeft (knobs.getWidth() / 2).reduced (6, 0));
    softness.setBounds (knobs.reduced (6, 0));

    listen.setBounds (area.removeFromBottom (26));
    area.removeFromBottom (12);
    reduction.setBounds (area.withSizeKeepingCentre (area.getWidth(), 46));
}

void DeEsserPanel::ReductionDisplay::paint (juce::Graphics& g)
{
    auto bounds = getLocalBounds();

    g.setColour (theme::textDim);
    g.setFont (theme::labelFont());
    g.drawText (theme::utf8 ("Réduction"), bounds.removeFromTop (16), juce::Justification::centredLeft, false);

    bounds.removeFromTop (4);
    const auto well = bounds.removeFromTop (12).toFloat();
    theme::drawWell (g, well);

    // The bar grows from the right: the more it reaches left, the more is removed.
    if (shownDb > 0.0f)
    {
        const auto inside = well.reduced (2.0f);
        const float width = juce::jmax (2.0f, inside.getWidth() * shownDb / DeEsserPanel::fullScaleDb);

        g.setColour (theme::deEsser);
        g.fillRoundedRectangle (inside.withLeft (inside.getRight() - width), 2.0f);
    }

    // Scale marks: 0, -6, -12, -18 dB of reduction, from right to left.
    g.setFont (theme::font (9.5f));

    for (int step = 0; step <= 3; ++step)
    {
        const float x = well.getRight() - well.getWidth() * (float) step / 3.0f;
        const auto tick = juce::Rectangle<float> (x - 16.0f, well.getBottom() + 2.0f, 32.0f, 11.0f);
        const auto justification = step == 0 ? juce::Justification::centredRight
                                 : step == 3 ? juce::Justification::centredLeft
                                             : juce::Justification::centred;
        const auto area = step == 0 ? tick.translated (-16.0f, 0.0f) : step == 3 ? tick.translated (16.0f, 0.0f) : tick;

        g.setColour (theme::textDim.withAlpha (0.7f));
        g.drawText (step == 0 ? juce::String ("0") : juce::String (-6 * step), area, justification, false);
    }
}
