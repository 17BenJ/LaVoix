#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

/** Colours, fonts and drawing shared by every part of the LaVoix window.
    Everything is drawn as vectors: there are no image files. */
namespace theme
{
inline const juce::Colour background { 0xff14161a };
inline const juce::Colour panel { 0xff1d2026 };
inline const juce::Colour inset { 0xff15171c };
inline const juce::Colour border { 0xff2a2e36 };
inline const juce::Colour text { 0xffe8eaed };
inline const juce::Colour textDim { 0xff8b93a1 };

inline const juce::Colour cleaning { 0xff2dd4bf };
inline const juce::Colour autotune { 0xff7c5cff };
inline const juce::Colour effects { 0xffff8a3d };
inline const juce::Colour warning { 0xfff5b942 };
inline const juce::Colour danger { 0xffef4444 };

/** The window is designed at this size; resizing scales the whole surface. */
inline constexpr int designWidth = 960;
inline constexpr int designHeight = 600;

/** In Scan mode the surface is taller by the strip of the take, which sits
    under the top strip. */
inline constexpr int scanHeight = 720;
inline constexpr int stripHeight = scanHeight - designHeight;

/** How faint the controls of a switched-off module are drawn. */
inline constexpr float offAlpha = 0.45f;

inline constexpr float cornerRadius = 8.0f;

juce::Font font (float height, bool bold = false);
juce::Font titleFont(); // panel titles: spaced capitals, 13 px
juce::Font labelFont(); // control labels, 12 px
juce::Font valueFont(); // values, 11 px

/** Text literals in the sources are UTF-8 (accents, ♯, ↑ …). */
juce::String utf8 (const char* utf8Text);

/** Rounded panel background with its border. */
void drawPanel (juce::Graphics& g, juce::Rectangle<float> bounds);

/** A darker recessed area inside a panel (displays, meters). */
void drawWell (juce::Graphics& g, juce::Rectangle<float> bounds);

void drawTitle (juce::Graphics& g, juce::Rectangle<int> area, const juce::String& title, juce::Colour accent);

class LookAndFeel final : public juce::LookAndFeel_V4
{
public:
    LookAndFeel();

    void drawRotarySlider (juce::Graphics&, int x, int y, int width, int height,
                           float sliderPosProportional, float rotaryStartAngle,
                           float rotaryEndAngle, juce::Slider&) override;

    void drawComboBox (juce::Graphics&, int width, int height, bool isButtonDown,
                       int buttonX, int buttonY, int buttonW, int buttonH, juce::ComboBox&) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override;
    void positionComboBoxText (juce::ComboBox&, juce::Label&) override;

    juce::Font getPopupMenuFont() override;
    void drawPopupMenuBackground (juce::Graphics&, int width, int height) override;

    juce::Font getLabelFont (juce::Label&) override;
    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;
};
} // namespace theme
