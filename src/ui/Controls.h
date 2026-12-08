#pragma once

#include "ModuleCatalog.h"
#include "Theme.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <functional>
#include <memory>

//==============================================================================
/** Base of every control tied to one plugin parameter.

    The control shows the parameter, follows it when the host automates it,
    and writes to it when the user acts. Its component ID is the parameter ID. */
class ParamControl : public juce::Component
{
public:
    ParamControl (juce::AudioProcessorValueTreeState& state, const char* paramID);

    const juce::String& getParamID() const noexcept { return paramID; }

    /** The current value as shown to the user, with its unit: "80 %". */
    juce::String getValueText() const;

    /** Sets the parameter as one complete user gesture (the host records it
        as a single undoable change), then calls onUserChange. */
    void setValueFromUser (float plainValue);

    /** Called after the user, not the host, changed the value here. */
    std::function<void()> onUserChange;

protected:
    void notifyUserChange();

    juce::RangedAudioParameter& parameter;
    const juce::String label;

private:
    const juce::String paramID;
};

//==============================================================================
/** A rotary knob. Shows its label, or its value while pointed at or moved.
    Double-click returns to the default value. */
class Knob final : public ParamControl
{
public:
    enum class LabelPlacement { below, left };

    Knob (juce::AudioProcessorValueTreeState& state, const char* paramID, juce::Colour accent,
          LabelPlacement placement = LabelPlacement::below);
    ~Knob() override;

    void paint (juce::Graphics& g) override;
    void resized() override;
    void mouseEnter (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;

private:
    juce::Rectangle<int> getTextArea() const;

    const LabelPlacement placement;
    juce::Slider slider;
    juce::SliderParameterAttachment attachment;
    bool pointedAt = false;
};

//==============================================================================
/** The on/off pill drawn by SwitchControl. */
class PillButton final : public juce::Button
{
public:
    explicit PillButton (juce::Colour accentColour);
    void paintButton (juce::Graphics& g, bool highlighted, bool down) override;

private:
    const juce::Colour accent;
};

/** An on/off switch, with or without its label. */
class SwitchControl final : public ParamControl
{
public:
    enum class LabelPlacement { none, below, right };

    SwitchControl (juce::AudioProcessorValueTreeState& state, const char* paramID, juce::Colour accent,
                   LabelPlacement placement);

    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    const LabelPlacement placement;
    PillButton button;
    juce::ParameterAttachment attachment;
};

//==============================================================================
/** A knob for a setting kept with the project but hidden from the host, from
    0 to 100 %. Looks and behaves as Knob. */
class LocalKnob final : public juce::Component
{
public:
    LocalKnob (const juce::String& componentID, const juce::String& label, float defaultPercent, juce::Colour accent,
               std::function<float()> get, std::function<void (float)> set);
    ~LocalKnob() override;

    /** Follows the value when it changed elsewhere. */
    void refresh();

    /** The current value as shown to the user: "50 %". */
    juce::String getValueText() const;

    void setValueFromUser (float percent);

    void paint (juce::Graphics& g) override;
    void resized() override;
    void mouseEnter (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;

private:
    const juce::String label;
    const std::function<float()> get;
    const std::function<void (float)> set;
    juce::Slider slider;
    bool pointedAt = false;
};

/** An on/off pill for such a setting. Looks and behaves as SwitchControl. */
class LocalSwitch final : public juce::Component
{
public:
    enum class LabelPlacement { none, right };

    LocalSwitch (const juce::String& componentID, const juce::String& label, juce::Colour accent, LabelPlacement placement,
                 std::function<bool()> get, std::function<void (bool)> set);

    /** Follows the value when it changed elsewhere. */
    void refresh();

    bool isOn() const;

    /** Switches over, as the user would with a click. */
    void click();

    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    const juce::String label;
    const LabelPlacement placement;
    const std::function<bool()> get;
    const std::function<void (bool)> set;
    PillButton button;
};

//==============================================================================
/** A drop-down list for a parameter with named choices. */
class ChoiceControl final : public ParamControl
{
public:
    enum class LabelPlacement { below, above };

    ChoiceControl (juce::AudioProcessorValueTreeState& state, const char* paramID, LabelPlacement placement);

    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    const LabelPlacement placement;
    juce::ComboBox combo;
    juce::ParameterAttachment attachment;
};

//==============================================================================
/** Builds the right kind of control for a parameter: a switch for an on/off
    setting, a list for a choice, a knob for a number. Labels sit below. */
std::unique_ptr<ParamControl> makeControl (juce::AudioProcessorValueTreeState& state, const char* paramID,
                                           juce::Colour accent);

//==============================================================================
/** A titled panel for one module, with the module's on/off switch in its
    title row. While the module is off its content stays visible but faint. */
class ModulePanel : public juce::Component
{
public:
    ModulePanel (juce::AudioProcessorValueTreeState& state, const ModuleDef& module, juce::Colour accent);

    void paint (juce::Graphics& g) override;
    void resized() override;

    /** Brings the panel in line with the plugin's current state. */
    virtual void refresh();

protected:
    static constexpr int titleHeight = 40;
    static constexpr int padding = 14;

    /** Places the module's own controls inside the area below the title. */
    virtual void layoutContent (juce::Rectangle<int> area) = 0;

    /** Shows a component and makes it follow the module's on/off state. */
    void addContent (juce::Component& component);

    /** The part of the title row left free between the title and the switch. */
    juce::Rectangle<int> getTitleFreeArea() const;

    bool isModuleOn() const;

    juce::AudioProcessorValueTreeState& state;
    const juce::Colour accent;

private:
    const juce::String title;
    std::atomic<float>& onValue;
    SwitchControl power;
    juce::Array<juce::Component*> content;
    int shownState = -1; // -1: not shown yet, 0: off, 1: on
};
