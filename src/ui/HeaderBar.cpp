#include "HeaderBar.h"

#include "BuildInfo.h"
#include "PluginProcessor.h"
#include "params/ParamIDs.h"

namespace
{
const char* const stageNotice = " · étape 5 sur 7";
constexpr int sidePadding = 20;
constexpr int nameGap = 4; // between the name and the notice
constexpr int noticeHeight = 22;
constexpr int noticePadding = 20;
constexpr int buildLabelGap = 10;
constexpr int modeSwitchGap = 16; // between the mode switch and the preset menu

/** "0.5" out of "0.5.1": the notice names the stage, the build code names the build. */
juce::String shortVersion()
{
    const auto parts = juce::StringArray::fromTokens (buildInfo::version(), ".", "");
    return parts.size() >= 2 ? parts[0] + "." + parts[1] : juce::String (buildInfo::version());
}
} // namespace

HeaderBar::HeaderBar (LaVoixProcessor& owner)
    : modeSwitch (owner),
      presetMenu (owner),
      inputGain (owner.getState(), ParamIDs::inGain, theme::text, Knob::LabelPlacement::left),
      outputGain (owner.getState(), ParamIDs::outGain, theme::text, Knob::LabelPlacement::left)
{
    setComponentID ("header");
    inputMeter.setComponentID ("meterIn");
    outputMeter.setComponentID ("meterOut");

    name.setComponentID ("pluginName");
    name.setText ("LAVOIX", juce::dontSendNotification);
    name.setFont (theme::font (20.0f, true).withExtraKerningFactor (0.22f));
    name.setColour (juce::Label::textColourId, theme::text);
    name.setJustificationType (juce::Justification::centredLeft);
    name.setMinimumHorizontalScale (1.0f);
    name.setBorderSize ({});
    name.setInterceptsMouseClicks (false, false);

    // Says where the plugin stands; the tiles say which effects are still to come.
    notice.setComponentID ("stageNotice");
    notice.setText ("v" + shortVersion() + theme::utf8 (stageNotice), juce::dontSendNotification);
    notice.setFont (theme::valueFont());
    notice.setColour (juce::Label::textColourId, theme::warning);
    notice.setJustificationType (juce::Justification::centred);
    notice.setBorderSize ({});
    notice.setInterceptsMouseClicks (false, false);

    // Tells one build from the next: the same code is on the download page.
    // The code alone, the mode switch needing the room a word would take.
    buildLabel.setComponentID ("buildId");
    buildLabel.setText (buildInfo::id(), juce::dontSendNotification);
    buildLabel.setFont (theme::valueFont());
    buildLabel.setColour (juce::Label::textColourId, theme::textDim);
    buildLabel.setBorderSize ({});
    buildLabel.setInterceptsMouseClicks (false, false);

    for (auto* component : std::initializer_list<juce::Component*> { &name, &notice, &buildLabel, &modeSwitch,
                                                                    &presetMenu, &inputGain, &outputGain, &inputMeter,
                                                                    &outputMeter })
        addAndMakeVisible (component);
}

void HeaderBar::refresh()
{
    modeSwitch.refresh();
    presetMenu.refresh();
}

int HeaderBar::getNameWidth() const
{
    // Measured, not fixed: each system writes the same letters a little wider or narrower.
    return juce::GlyphArrangement::getStringWidthInt (name.getFont(), name.getText()) + nameGap;
}

juce::Rectangle<int> HeaderBar::getNoticeBounds() const
{
    const int noticeWidth = juce::GlyphArrangement::getStringWidthInt (notice.getFont(), notice.getText()) + noticePadding;

    return getLocalBounds().reduced (sidePadding, 0).withTrimmedLeft (getNameWidth())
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

    presetMenu.setBounds (bounds.removeFromRight (PresetMenu::preferredWidth)
                                .withSizeKeepingCentre (PresetMenu::preferredWidth, PresetMenu::preferredHeight));
    bounds.removeFromRight (modeSwitchGap);
    modeSwitch.setBounds (bounds.removeFromRight (ModeSwitch::preferredWidth)
                                .withSizeKeepingCentre (ModeSwitch::preferredWidth, ModeSwitch::preferredHeight));
    name.setBounds (sidePadding, 0, getNameWidth(), getHeight());

    const auto pill = getNoticeBounds();
    notice.setBounds (pill);
    const int labelWidth = juce::GlyphArrangement::getStringWidthInt (buildLabel.getFont(), buildLabel.getText()) + 2;
    buildLabel.setBounds (pill.getRight() + buildLabelGap, pill.getY(), labelWidth, pill.getHeight());
}

void HeaderBar::paint (juce::Graphics& g)
{
    // The outline of the notice; its text is the label's.
    const auto pill = notice.getBounds().toFloat();
    const float radius = pill.getHeight() * 0.5f;

    g.setColour (theme::warning.withAlpha (0.10f));
    g.fillRoundedRectangle (pill, radius);
    g.setColour (theme::warning.withAlpha (0.45f));
    g.drawRoundedRectangle (pill.reduced (0.5f), radius, 1.0f);
}
