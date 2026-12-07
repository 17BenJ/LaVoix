#include "HeaderBar.h"

#include "params/ParamIDs.h"

namespace
{
const char* const stageNotice = "v0.1 · étape 1 : interface seule, le son n'est pas encore traité";
constexpr int sidePadding = 20;
constexpr int nameWidth = 96;
} // namespace

HeaderBar::HeaderBar (juce::AudioProcessorValueTreeState& state)
    : inputGain (state, ParamIDs::inGain, theme::text, Knob::LabelPlacement::left),
      outputGain (state, ParamIDs::outGain, theme::text, Knob::LabelPlacement::left)
{
    inputMeter.setComponentID ("meterIn");
    outputMeter.setComponentID ("meterOut");

    for (auto* component : std::initializer_list<juce::Component*> { &inputGain, &outputGain, &inputMeter, &outputMeter })
        addAndMakeVisible (component);
}

void HeaderBar::setLevels (float inputPeak, float outputPeak, float secondsElapsed)
{
    inputMeter.push (inputPeak, secondsElapsed);
    outputMeter.push (outputPeak, secondsElapsed);
}

void HeaderBar::resized()
{
    auto bounds = getLocalBounds().reduced (sidePadding, 10);

    const auto place = [&bounds] (Knob& gain, MeterBar& meter)
    {
        meter.setBounds (bounds.removeFromRight (8).reduced (0, 1));
        bounds.removeFromRight (8);
        gain.setBounds (bounds.removeFromRight (104));
        bounds.removeFromRight (18);
    };

    place (outputGain, outputMeter);
    place (inputGain, inputMeter);
}

void HeaderBar::paint (juce::Graphics& g)
{
    auto bounds = getLocalBounds().reduced (sidePadding, 0);

    g.setColour (theme::text);
    g.setFont (theme::font (20.0f, true).withExtraKerningFactor (0.22f));
    g.drawText ("LAVOIX", bounds.removeFromLeft (nameWidth), juce::Justification::centredLeft, false);

    // The notice says plainly that this build does not process sound yet.
    const auto notice = theme::utf8 (stageNotice);
    const auto noticeFont = theme::valueFont();
    const int noticeWidth = juce::GlyphArrangement::getStringWidthInt (noticeFont, notice) + 20;
    const auto pill = bounds.removeFromLeft (noticeWidth).withSizeKeepingCentre (noticeWidth, 22).toFloat();

    g.setColour (theme::warning.withAlpha (0.10f));
    g.fillRoundedRectangle (pill, 11.0f);
    g.setColour (theme::warning.withAlpha (0.45f));
    g.drawRoundedRectangle (pill.reduced (0.5f), 11.0f, 1.0f);
    g.setColour (theme::warning);
    g.setFont (noticeFont);
    g.drawText (notice, pill, juce::Justification::centred, false);
}
