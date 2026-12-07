#include "DeEsserPanel.h"

#include "params/ParamIDs.h"

DeEsserPanel::DeEsserPanel (juce::AudioProcessorValueTreeState& stateToUse)
    : ModulePanel (stateToUse, deEsserModule(), theme::deEsser),
      amount (stateToUse, ParamIDs::deessAmount, theme::deEsser),
      softness (stateToUse, ParamIDs::deessSoft, theme::deEsser),
      listen (stateToUse, ParamIDs::deessListen, theme::deEsser, SwitchControl::LabelPlacement::right)
{
    addContent (amount);
    addContent (softness);
    addContent (reduction);
    addContent (listen);
}

void DeEsserPanel::paint (juce::Graphics& g)
{
    ModulePanel::paint (g);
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
