#include "Controls.h"

#include "params/ParameterLayout.h"

namespace
{
constexpr int textRowHeight = 16;
constexpr int textGap = 4;
constexpr int pillWidth = 34;
constexpr int pillHeight = 18;

juce::RangedAudioParameter& findParameter (juce::AudioProcessorValueTreeState& state, const char* paramID)
{
    auto* parameter = state.getParameter (paramID);
    jassert (parameter != nullptr); // every ID comes from ParamIDs
    return *parameter;
}

//==============================================================================
// What a knob and a pill look like, whatever they set.

void styleKnob (juce::Slider& slider, juce::Colour accent)
{
    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f,
                                juce::MathConstants<float>::pi * 2.75f, true);
    slider.setColour (juce::Slider::rotarySliderFillColourId, accent);
}

juce::Rectangle<int> knobTextArea (juce::Rectangle<int> bounds, bool textBelow)
{
    return textBelow ? bounds.removeFromBottom (textRowHeight)
                     : bounds.withTrimmedRight (bounds.getHeight() + textGap);
}

void layoutKnob (juce::Slider& slider, juce::Rectangle<int> bounds, bool textBelow)
{
    if (textBelow)
    {
        bounds.removeFromBottom (textRowHeight + textGap);
        const int size = juce::jmin (bounds.getWidth(), bounds.getHeight());
        slider.setBounds (bounds.withSizeKeepingCentre (size, size));
    }
    else
    {
        slider.setBounds (bounds.removeFromRight (bounds.getHeight()));
    }
}

/** The knob's name, or its value while it is pointed at or moved. */
void paintKnobText (juce::Graphics& g, juce::Rectangle<int> area, const juce::String& text, bool isValue, bool textBelow)
{
    g.setColour (isValue ? theme::text : theme::textDim);
    g.setFont (isValue ? theme::valueFont() : theme::labelFont());
    g.drawText (text, area, textBelow ? juce::Justification::centred : juce::Justification::centredRight, false);
}

enum class PillLabel { none, below, right };

void layoutPill (juce::Button& button, juce::Rectangle<int> bounds, PillLabel placement)
{
    switch (placement)
    {
        case PillLabel::none:
            button.setBounds (bounds);
            break;

        case PillLabel::below:
            bounds.removeFromBottom (textRowHeight + textGap);
            button.setBounds (bounds.withSizeKeepingCentre (pillWidth + 8, pillHeight + 8));
            break;

        case PillLabel::right:
            button.setBounds (bounds.removeFromLeft (pillWidth + 4));
            break;
    }
}

void paintPillLabel (juce::Graphics& g, juce::Rectangle<int> bounds, const juce::String& label, PillLabel placement)
{
    if (placement == PillLabel::none)
        return;

    g.setColour (theme::textDim);
    g.setFont (theme::labelFont());

    if (placement == PillLabel::below)
        g.drawText (label, bounds.removeFromBottom (textRowHeight), juce::Justification::centred, false);
    else
        g.drawText (label, bounds.withTrimmedLeft (pillWidth + 12), juce::Justification::centredLeft, false);
}
} // namespace

//==============================================================================
ParamControl::ParamControl (juce::AudioProcessorValueTreeState& state, const char* id)
    : parameter (findParameter (state, id)),
      label (parameterLabel (id)),
      paramID (id)
{
    setComponentID (paramID);
}

juce::String ParamControl::getValueText() const
{
    const auto unit = parameter.getLabel();
    const auto value = parameter.getCurrentValueAsText();
    return unit.isEmpty() ? value : value + " " + unit;
}

void ParamControl::setValueFromUser (float plainValue)
{
    parameter.beginChangeGesture();
    parameter.setValueNotifyingHost (parameter.convertTo0to1 (plainValue));
    parameter.endChangeGesture();
    notifyUserChange();
}

void ParamControl::notifyUserChange()
{
    if (onUserChange != nullptr)
        onUserChange();
}

//==============================================================================
Knob::Knob (juce::AudioProcessorValueTreeState& state, const char* id, juce::Colour accent,
            LabelPlacement labelPlacement)
    : ParamControl (state, id),
      placement (labelPlacement),
      attachment (parameter, slider)
{
    styleKnob (slider, accent);
    slider.onValueChange = [this] { repaint(); };
    slider.onDragStart = [this] { repaint(); };
    slider.onDragEnd = [this] { repaint(); notifyUserChange(); };

    // The value replaces the label while the pointer is over the knob.
    slider.addMouseListener (this, false);
    addAndMakeVisible (slider);
}

Knob::~Knob()
{
    slider.removeMouseListener (this);
}

juce::Rectangle<int> Knob::getTextArea() const
{
    return knobTextArea (getLocalBounds(), placement == LabelPlacement::below);
}

void Knob::resized()
{
    layoutKnob (slider, getLocalBounds(), placement == LabelPlacement::below);
}

void Knob::paint (juce::Graphics& g)
{
    const bool showValue = pointedAt || slider.isMouseButtonDown();
    paintKnobText (g, getTextArea(), showValue ? getValueText() : label, showValue, placement == LabelPlacement::below);
}

void Knob::mouseEnter (const juce::MouseEvent&)
{
    pointedAt = true;
    repaint();
}

void Knob::mouseExit (const juce::MouseEvent&)
{
    pointedAt = false;
    repaint();
}

//==============================================================================
PillButton::PillButton (juce::Colour accentColour)
    : juce::Button ({}),
      accent (accentColour)
{
    setClickingTogglesState (true);
}

void PillButton::paintButton (juce::Graphics& g, bool highlighted, bool)
{
    const auto track = getLocalBounds().toFloat().withSizeKeepingCentre ((float) pillWidth, (float) pillHeight);
    const bool on = getToggleState();
    const float radius = track.getHeight() * 0.5f;

    g.setColour (on ? accent : theme::inset);
    g.fillRoundedRectangle (track, radius);
    g.setColour (on ? accent : (highlighted ? theme::textDim : theme::border.brighter (0.2f)));
    g.drawRoundedRectangle (track.reduced (0.5f), radius, 1.0f);

    const float thumbSize = track.getHeight() - 6.0f;
    const float thumbX = on ? track.getRight() - thumbSize - 3.0f : track.getX() + 3.0f;
    g.setColour (on ? theme::background : theme::textDim);
    g.fillEllipse (thumbX, track.getY() + 3.0f, thumbSize, thumbSize);
}

SwitchControl::SwitchControl (juce::AudioProcessorValueTreeState& state, const char* id, juce::Colour accent,
                              LabelPlacement labelPlacement)
    : ParamControl (state, id),
      placement (labelPlacement),
      button (accent),
      attachment (parameter, [this] (float value)
                  {
                      // The host moved the parameter: follow without reporting a user action.
                      button.setToggleState (value > 0.5f, juce::dontSendNotification);
                  })
{
    button.setTitle (label);

    button.onClick = [this]
    {
        attachment.setValueAsCompleteGesture (button.getToggleState() ? 1.0f : 0.0f);
        notifyUserChange();
    };

    addAndMakeVisible (button);
    attachment.sendInitialUpdate();
}

namespace
{
PillLabel pillLabel (SwitchControl::LabelPlacement placement)
{
    return placement == SwitchControl::LabelPlacement::none ? PillLabel::none
         : placement == SwitchControl::LabelPlacement::below ? PillLabel::below
                                                             : PillLabel::right;
}

PillLabel pillLabel (LocalSwitch::LabelPlacement placement)
{
    return placement == LocalSwitch::LabelPlacement::none ? PillLabel::none : PillLabel::right;
}
} // namespace

void SwitchControl::resized()
{
    layoutPill (button, getLocalBounds(), pillLabel (placement));
}

void SwitchControl::paint (juce::Graphics& g)
{
    paintPillLabel (g, getLocalBounds(), label, pillLabel (placement));
}

//==============================================================================
LocalKnob::LocalKnob (const juce::String& id, const juce::String& labelToShow, float defaultPercent,
                      juce::Colour accent, std::function<float()> getter, std::function<void (float)> setter)
    : label (labelToShow),
      get (std::move (getter)),
      set (std::move (setter))
{
    setComponentID (id);
    setTitle (label);

    styleKnob (slider, accent);
    slider.setRange (0.0, 100.0);
    slider.setDoubleClickReturnValue (true, (double) defaultPercent);
    slider.setValue ((double) get(), juce::dontSendNotification);
    slider.setTitle (label);

    slider.onValueChange = [this]
    {
        set ((float) slider.getValue());
        repaint();
    };
    slider.onDragStart = [this] { repaint(); };
    slider.onDragEnd = [this] { repaint(); };

    // The value replaces the label while the pointer is over the knob.
    slider.addMouseListener (this, false);
    addAndMakeVisible (slider);
}

LocalKnob::~LocalKnob()
{
    slider.removeMouseListener (this);
}

void LocalKnob::refresh()
{
    const auto now = (double) get();

    if (! juce::exactlyEqual (slider.getValue(), now))
    {
        slider.setValue (now, juce::dontSendNotification);
        repaint();
    }
}

juce::String LocalKnob::getValueText() const
{
    return juce::String (juce::roundToInt (get())) + " %";
}

void LocalKnob::setValueFromUser (float percent)
{
    set (percent);
    refresh();
}

void LocalKnob::resized()
{
    layoutKnob (slider, getLocalBounds(), true);
}

void LocalKnob::paint (juce::Graphics& g)
{
    const bool showValue = pointedAt || slider.isMouseButtonDown();
    paintKnobText (g, knobTextArea (getLocalBounds(), true), showValue ? getValueText() : label, showValue, true);
}

void LocalKnob::mouseEnter (const juce::MouseEvent&)
{
    pointedAt = true;
    repaint();
}

void LocalKnob::mouseExit (const juce::MouseEvent&)
{
    pointedAt = false;
    repaint();
}

//==============================================================================
LocalSwitch::LocalSwitch (const juce::String& id, const juce::String& labelToShow, juce::Colour accent,
                          LabelPlacement labelPlacement, std::function<bool()> getter, std::function<void (bool)> setter)
    : label (labelToShow),
      placement (labelPlacement),
      get (std::move (getter)),
      set (std::move (setter)),
      button (accent)
{
    setComponentID (id);
    button.setTitle (label);
    button.setToggleState (get(), juce::dontSendNotification);

    // What was asked may not be what was granted: whoever owns the switch
    // calls refresh() as the window goes along.
    button.onClick = [this] { set (button.getToggleState()); };

    addAndMakeVisible (button);
}

void LocalSwitch::refresh()
{
    button.setToggleState (get(), juce::dontSendNotification);
}

bool LocalSwitch::isOn() const
{
    return button.getToggleState();
}

void LocalSwitch::click()
{
    button.setToggleState (! button.getToggleState(), juce::sendNotificationSync);
}

void LocalSwitch::resized()
{
    layoutPill (button, getLocalBounds(), pillLabel (placement));
}

void LocalSwitch::paint (juce::Graphics& g)
{
    paintPillLabel (g, getLocalBounds(), label, pillLabel (placement));
}

//==============================================================================
ChoiceControl::ChoiceControl (juce::AudioProcessorValueTreeState& state, const char* id,
                              LabelPlacement labelPlacement)
    : ParamControl (state, id),
      placement (labelPlacement),
      attachment (parameter, [this] (float index)
                  {
                      // The host moved the parameter: follow without reporting a user action.
                      combo.setSelectedItemIndex (juce::roundToInt (index), juce::dontSendNotification);
                  })
{
    combo.addItemList (parameter.getAllValueStrings(), 1);
    combo.setTitle (label);

    combo.onChange = [this]
    {
        attachment.setValueAsCompleteGesture ((float) combo.getSelectedItemIndex());
        notifyUserChange();
    };

    addAndMakeVisible (combo);
    attachment.sendInitialUpdate();
}

void ChoiceControl::resized()
{
    constexpr int comboHeight = 26;
    auto bounds = getLocalBounds();

    if (placement == LabelPlacement::below)
    {
        bounds.removeFromBottom (textRowHeight + textGap);
        combo.setBounds (bounds.withSizeKeepingCentre (bounds.getWidth() - 8, comboHeight));
    }
    else
    {
        bounds.removeFromTop (textRowHeight + 2);
        combo.setBounds (bounds.removeFromTop (comboHeight));
    }
}

void ChoiceControl::paint (juce::Graphics& g)
{
    g.setColour (theme::textDim);
    g.setFont (theme::labelFont());

    if (placement == LabelPlacement::below)
        g.drawText (label, getLocalBounds().removeFromBottom (textRowHeight), juce::Justification::centred, false);
    else
        g.drawText (label, getLocalBounds().removeFromTop (textRowHeight), juce::Justification::centredLeft, false);
}

//==============================================================================
std::unique_ptr<ParamControl> makeControl (juce::AudioProcessorValueTreeState& state, const char* paramID,
                                           juce::Colour accent)
{
    auto* parameter = state.getParameter (paramID);

    if (dynamic_cast<juce::AudioParameterBool*> (parameter) != nullptr)
        return std::make_unique<SwitchControl> (state, paramID, accent, SwitchControl::LabelPlacement::below);

    if (dynamic_cast<juce::AudioParameterChoice*> (parameter) != nullptr)
        return std::make_unique<ChoiceControl> (state, paramID, ChoiceControl::LabelPlacement::below);

    return std::make_unique<Knob> (state, paramID, accent);
}

//==============================================================================
ModulePanel::ModulePanel (juce::AudioProcessorValueTreeState& stateToUse, const ModuleDef& module,
                          juce::Colour accentColour)
    : state (stateToUse),
      accent (accentColour),
      title (theme::utf8 (module.name).toUpperCase()),
      onValue (*stateToUse.getRawParameterValue (module.onParam)),
      power (stateToUse, module.onParam, accentColour, SwitchControl::LabelPlacement::none)
{
    addAndMakeVisible (power);
}

bool ModulePanel::isModuleOn() const
{
    return onValue.load() > 0.5f;
}

void ModulePanel::addContent (juce::Component& component)
{
    content.add (&component);
    addAndMakeVisible (component);
}

juce::Rectangle<int> ModulePanel::getTitleFreeArea() const
{
    const int titleWidth = juce::GlyphArrangement::getStringWidthInt (theme::titleFont(), title) + 12 + 16;
    return getLocalBounds()
        .removeFromTop (titleHeight)
        .withTrimmedLeft (padding + titleWidth)
        .withTrimmedRight (padding + pillWidth + 12);
}

void ModulePanel::paint (juce::Graphics& g)
{
    theme::drawPanel (g, getLocalBounds().toFloat());
    theme::drawTitle (g, getLocalBounds().removeFromTop (titleHeight).reduced (padding, 0), title, accent);
}

void ModulePanel::resized()
{
    auto bounds = getLocalBounds();
    auto titleRow = bounds.removeFromTop (titleHeight).reduced (padding, 0);
    power.setBounds (titleRow.removeFromRight (pillWidth + 4));
    layoutContent (bounds.reduced (padding, 0).withTrimmedBottom (padding));
}

void ModulePanel::refresh()
{
    const int stateNow = isModuleOn() ? 1 : 0;

    if (stateNow == shownState)
        return;

    shownState = stateNow;

    for (auto* component : content)
        component->setAlpha (stateNow == 1 ? 1.0f : theme::offAlpha);
}
