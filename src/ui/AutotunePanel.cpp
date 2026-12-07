#include "AutotunePanel.h"

#include "PluginProcessor.h"
#include "params/ParamIDs.h"

namespace
{
const char* const listeningText = "Écoute… verrouille avant d'exporter";

/** Two-position switch: "Écoute" (the plugin works the scale out by
    listening) on the left, "Verrou" (the scale is fixed) on the right. */
class LockSwitch final : public ParamControl
{
public:
    explicit LockSwitch (juce::AudioProcessorValueTreeState& state)
        : ParamControl (state, ParamIDs::tuneLock),
          attachment (parameter, [this] (float) { repaint(); })
    {
        setTitle (theme::utf8 ("Écoute ou Verrou"));
        attachment.sendInitialUpdate();
    }

    void paint (juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat();
        const float radius = bounds.getHeight() * 0.5f;
        const bool locked = parameter.getValue() > 0.5f;

        g.setColour (theme::inset);
        g.fillRoundedRectangle (bounds, radius);
        g.setColour (theme::border);
        g.drawRoundedRectangle (bounds.reduced (0.5f), radius, 1.0f);

        auto left = bounds;
        const auto right = left.removeFromRight (bounds.getWidth() * 0.5f);

        g.setColour (theme::autotune);
        g.fillRoundedRectangle ((locked ? right : left).reduced (2.0f), radius - 2.0f);

        g.setFont (theme::font (12.0f, true));
        g.setColour (locked ? theme::textDim : theme::text);
        g.drawText (theme::utf8 ("Écoute"), left, juce::Justification::centred, false);
        g.setColour (locked ? theme::text : theme::textDim);
        g.drawText ("Verrou", right, juce::Justification::centred, false);
    }

    void mouseUp (const juce::MouseEvent& event) override
    {
        if (getLocalBounds().toFloat().contains (event.position))
            setValueFromUser (event.position.x >= (float) getWidth() * 0.5f ? 1.0f : 0.0f);
    }

private:
    juce::ParameterAttachment attachment;
};
} // namespace

AutotunePanel::AutotunePanel (LaVoixProcessor& ownerToUse)
    : ModulePanel (ownerToUse.getState(), autotuneModule(), theme::autotune),
      owner (ownerToUse),
      lock (std::make_unique<LockSwitch> (ownerToUse.getState())),
      tonic (ownerToUse.getState(), ParamIDs::tuneKey, ChoiceControl::LabelPlacement::above),
      scale (ownerToUse.getState(), ParamIDs::tuneScale, ChoiceControl::LabelPlacement::above),
      speed (ownerToUse.getState(), ParamIDs::tuneSpeed, theme::autotune),
      human (ownerToUse.getState(), ParamIDs::tuneHuman, theme::autotune),
      amount (ownerToUse.getState(), ParamIDs::tuneAmount, theme::autotune)
{
    scaleLabel.setComponentID ("scaleLabel");
    scaleLabel.setFont (theme::font (13.0f));
    scaleLabel.setColour (juce::Label::textColourId, theme::textDim);
    scaleLabel.setJustificationType (juce::Justification::centredLeft);
    scaleLabel.setInterceptsMouseClicks (false, false);

    tonic.onUserChange = [this] { lockScale(); };
    scale.onUserChange = [this] { lockScale(); };
    keyboard.onNoteClicked = [this] (int note) { noteClicked (note); };

    for (auto* component : std::initializer_list<juce::Component*> { &scaleLabel, lock.get(), &tonic, &scale,
                                                                      &speed, &human, &amount, &keyboard, &trace })
        addContent (*component);

    refresh();
}

bool AutotunePanel::isLocked() const
{
    return state.getRawParameterValue (ParamIDs::tuneLock)->load() > 0.5f;
}

void AutotunePanel::lockScale()
{
    if (! isLocked())
        lock->setValueFromUser (1.0f);
}

void AutotunePanel::noteClicked (int note)
{
    // Edit the scale as it is shown, then make that the custom scale in use.
    owner.setCustomNotes (scales::toggled (keyboard.getMask(), note));
    scale.setValueFromUser ((float) (int) scales::Type::custom);
    lockScale();
    refresh();
}

void AutotunePanel::refresh()
{
    ModulePanel::refresh();

    const int key = juce::roundToInt (state.getRawParameterValue (ParamIDs::tuneKey)->load());
    const auto type = (scales::Type) juce::roundToInt (state.getRawParameterValue (ParamIDs::tuneScale)->load());

    // While listening, nothing is imposed yet: all twelve notes are allowed.
    const bool locked = isLocked();
    const auto mask = locked ? scales::maskFor (key, type, (scales::Mask) owner.getCustomNotes())
                             : scales::allNotes;
    const auto text = locked ? "Gamme : " + scales::displayName (key, type)
                             : theme::utf8 (listeningText);

    keyboard.setMask (mask);

    if (scaleLabel.getText() != text)
    {
        scaleLabel.setText (text, juce::dontSendNotification);
        scaleLabel.setColour (juce::Label::textColourId, locked ? theme::text : theme::warning);
    }
}

void AutotunePanel::layoutContent (juce::Rectangle<int> area)
{
    auto titleArea = getTitleFreeArea();
    lock->setBounds (titleArea.removeFromRight (150).withSizeKeepingCentre (150, 26));
    titleArea.removeFromRight (12);
    scaleLabel.setBounds (titleArea);

    auto left = area.removeFromLeft (296);
    area.removeFromLeft (20);

    auto lists = left.removeFromTop (46);
    tonic.setBounds (lists.removeFromLeft (96));
    lists.removeFromLeft (12);
    scale.setBounds (lists);

    left.removeFromTop (18);
    auto knobs = left.removeFromTop (104);
    const int knobWidth = knobs.getWidth() / 3;
    speed.setBounds (knobs.removeFromLeft (knobWidth).reduced (6, 0));
    human.setBounds (knobs.removeFromLeft (knobWidth).reduced (6, 0));
    amount.setBounds (knobs.reduced (6, 0));

    keyboard.setBounds (area.removeFromTop (78));
    area.removeFromTop (12);
    trace.setBounds (area);
}
