#include "HeaderBar.h"

#include "BuildInfo.h"
#include "params/ParamIDs.h"

namespace
{
const char* const stageNotice = "v0.1 · étape 1 : interface seule, le son n'est pas encore traité";
constexpr int sidePadding = 20;
constexpr int nameWidth = 96;
constexpr int noticeHeight = 22;
constexpr int noticePadding = 20;
constexpr int buildLabelGap = 10;
} // namespace

HeaderBar::HeaderBar (juce::AudioProcessorValueTreeState& state)
    : notice (theme::utf8 (stageNotice)),
      noticeWidth (juce::GlyphArrangement::getStringWidthInt (theme::valueFont(), notice) + noticePadding),
      inputGain (state, ParamIDs::inGain, theme::text, Knob::LabelPlacement::left),
      outputGain (state, ParamIDs::outGain, theme::text, Knob::LabelPlacement::left)
{
    inputMeter.setComponentID ("meterIn");
    outputMeter.setComponentID ("meterOut");

    // Tells one build from the next: the same code is on the download page.
    buildLabel.setComponentID ("buildId");
    buildLabel.setText (juce::String ("fabrication ") + buildInfo::id(), juce::dontSendNotification);
    buildLabel.setFont (theme::valueFont());
    buildLabel.setColour (juce::Label::textColourId, theme::textDim);
    buildLabel.setBorderSize ({});
    buildLabel.setInterceptsMouseClicks (false, false);

    for (auto* component : std::initializer_list<juce::Component*> { &buildLabel, &inputGain, &outputGain,
                                                                    &inputMeter, &outputMeter })
        addAndMakeVisible (component);
}

juce::Rectangle<int> HeaderBar::getNoticeBounds() const
{
    return getLocalBounds().reduced (sidePadding, 0).withTrimmedLeft (nameWidth)
                           .removeFromLeft (noticeWidth).withSizeKeepingCentre (noticeWidth, noticeHeight);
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

    const auto pill = getNoticeBounds();
    const int labelWidth = juce::GlyphArrangement::getStringWidthInt (buildLabel.getFont(), buildLabel.getText()) + 2;
    buildLabel.setBounds (pill.getRight() + buildLabelGap, pill.getY(), labelWidth, pill.getHeight());
}

void HeaderBar::paint (juce::Graphics& g)
{
    auto bounds = getLocalBounds().reduced (sidePadding, 0);

    g.setColour (theme::text);
    g.setFont (theme::font (20.0f, true).withExtraKerningFactor (0.22f));
    g.drawText ("LAVOIX", bounds.removeFromLeft (nameWidth), juce::Justification::centredLeft, false);

    // The notice says plainly that this build does not process sound yet.
    const auto pill = getNoticeBounds().toFloat();
    const float radius = pill.getHeight() * 0.5f;

    g.setColour (theme::warning.withAlpha (0.10f));
    g.fillRoundedRectangle (pill, radius);
    g.setColour (theme::warning.withAlpha (0.45f));
    g.drawRoundedRectangle (pill.reduced (0.5f), radius, 1.0f);
    g.setColour (theme::warning);
    g.setFont (theme::valueFont());
    g.drawText (notice, pill, juce::Justification::centred, false);
}
