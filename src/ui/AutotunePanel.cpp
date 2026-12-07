#include "AutotunePanel.h"

#include "PluginProcessor.h"
#include "params/ParamIDs.h"

namespace
{
/** Two-position switch: "Écoute" (the plugin works the scale out by
    listening) on the left, "Verrou" (the scale is fixed) on the right.
    It shows the parameter; what a click does is up to the panel. */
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
        if (getLocalBounds().toFloat().contains (event.position) && onClick != nullptr)
            onClick (event.position.x >= (float) getWidth() * 0.5f);
    }

    /** Called with the half that was clicked: true for "Verrou". */
    std::function<void (bool verrou)> onClick;

private:
    juce::ParameterAttachment attachment;
};
} // namespace

AutotunePanel::AutotunePanel (LaVoixProcessor& ownerToUse)
    : ModulePanel (ownerToUse.getState(), autotuneModule(), theme::autotune),
      owner (ownerToUse),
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

    auto lockSwitch = std::make_unique<LockSwitch> (state);
    lockSwitch->onClick = [this] (bool verrou) { lockSwitchClicked (verrou); };
    lock = std::move (lockSwitch);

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
    // The scale was just chosen by hand: it is kept as it is.
    owner.lockScale (false);
}

void AutotunePanel::lockSwitchClicked (bool verrou)
{
    if (verrou)
        owner.lockScale (true); // keeps the scale that has just been heard
    else if (isLocked())
        lock->setValueFromUser (0.0f);
    else
        owner.restartListening(); // already listening: start again from nothing

    refresh();
}

void AutotunePanel::noteClicked (int note)
{
    // Edit the scale as it is shown, then make that the custom scale in use.
    owner.setCustomNotes (scales::toggled (keyboard.getMask(), note));
    scale.setValueFromUser ((float) (int) scales::Type::custom);
    lockScale();
    refresh();
}

juce::String AutotunePanel::scaleText (bool locked, int key, scales::Type type, const KeyDetector::Estimate& heard)
{
    if (locked)
        return "Gamme : " + scales::displayName (key, type);

    auto text = theme::utf8 ("Écoute… ");

    if (heard.confidence != KeyDetector::Confidence::none)
    {
        // A guess is shown as a question until the listening is sure of it.
        text << scales::displayName (heard.tonic, heard.minor ? scales::Type::minor : scales::Type::major)
             << theme::utf8 (heard.confidence == KeyDetector::Confidence::sure ? " · " : " ? · ");
    }

    return text + theme::utf8 ("verrouille avant d'exporter");
}

void AutotunePanel::refresh()
{
    ModulePanel::refresh();

    auto& voice = owner.getSignalPath();
    const int key = juce::roundToInt (state.getRawParameterValue (ParamIDs::tuneKey)->load());
    const auto type = (scales::Type) juce::roundToInt (state.getRawParameterValue (ParamIDs::tuneScale)->load());
    const bool locked = isLocked();
    const auto heard = voice.getKeyEstimate();

    // While listening, a scale is imposed only once the plugin is sure of it.
    const auto mask = locked ? scales::maskFor (key, type, (scales::Mask) owner.getCustomNotes())
                    : heard.confidence == KeyDetector::Confidence::sure ? heard.mask
                                                                         : scales::allNotes;
    keyboard.setMask (mask);
    trace.setMask (mask);
    keyboard.setLiveNotes (voice.getSungNote(), voice.getTargetNote());

    PitchPoint fresh[64];

    for (int count = 0; (count = voice.getPitchHistory().pull (fresh, 64)) > 0;)
        trace.addPoints (fresh, count);

    const auto text = scaleText (locked, key, type, heard);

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
