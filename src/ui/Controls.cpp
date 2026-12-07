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
    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f,
                                juce::MathConstants<float>::pi * 2.75f, true);
    slider.setColour (juce::Slider::rotarySliderFillColourId, accent);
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
    auto bounds = getLocalBounds();
    return placement == LabelPlacement::below ? bounds.removeFromBottom (textRowHeight)
                                              : bounds.withTrimmedRight (bounds.getHeight() + textGap);
}

void Knob::resized()
{
    auto bounds = getLocalBounds();

    if (placement == LabelPlacement::below)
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

void Knob::paint (juce::Graphics& g)
{
    const bool showValue = pointedAt || slider.isMouseButtonDown();
    const auto justification = placement == LabelPlacement::below ? juce::Justification::centred
                                                                  : juce::Justification::centredRight;

    g.setColour (showValue ? theme::text : theme::textDim);
    g.setFont (showValue ? theme::valueFont() : theme::labelFont());
    g.drawText (showValue ? getValueText() : label, getTextArea(), justification, false);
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
      attachment (parameter, button)
{
    button.setTitle (label);
    addAndMakeVisible (button);
}

void SwitchControl::resized()
{
    auto bounds = getLocalBounds();

    switch (placement)
    {
        case LabelPlacement::none:
            button.setBounds (bounds);
            break;

        case LabelPlacement::below:
            bounds.removeFromBottom (textRowHeight + textGap);
            button.setBounds (bounds.withSizeKeepingCentre (pillWidth + 8, pillHeight + 8));
            break;

        case LabelPlacement::right:
            button.setBounds (bounds.removeFromLeft (pillWidth + 4));
            break;
    }
}

void SwitchControl::paint (juce::Graphics& g)
{
    if (placement == LabelPlacement::none)
        return;

    g.setColour (theme::textDim);
    g.setFont (theme::labelFont());

    if (placement == LabelPlacement::below)
        g.drawText (label, getLocalBounds().removeFromBottom (textRowHeight), juce::Justification::centred, false);
    else
        g.drawText (label, getLocalBounds().withTrimmedLeft (pillWidth + 12), juce::Justification::centredLeft, false);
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
