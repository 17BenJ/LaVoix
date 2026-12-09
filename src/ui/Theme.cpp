#include "Theme.h"

namespace theme
{
juce::Font font (float height, bool bold)
{
    return juce::Font (juce::FontOptions (height, bold ? juce::Font::bold : juce::Font::plain));
}

juce::Font titleFont()
{
    return font (13.0f, true).withExtraKerningFactor (0.14f);
}

juce::Font labelFont()
{
    return font (12.0f);
}

juce::Font valueFont()
{
    return font (11.0f);
}

juce::String utf8 (const char* utf8Text)
{
    return juce::String::fromUTF8 (utf8Text);
}

void drawPanel (juce::Graphics& g, juce::Rectangle<float> bounds)
{
    g.setColour (panel);
    g.fillRoundedRectangle (bounds, cornerRadius);
    g.setColour (border);
    g.drawRoundedRectangle (bounds.reduced (0.5f), cornerRadius, 1.0f);
}

void drawWell (juce::Graphics& g, juce::Rectangle<float> bounds)
{
    g.setColour (inset);
    g.fillRoundedRectangle (bounds, 5.0f);
    g.setColour (border);
    g.drawRoundedRectangle (bounds.reduced (0.5f), 5.0f, 1.0f);
}

void drawTitle (juce::Graphics& g, juce::Rectangle<int> area, const juce::String& title, juce::Colour accent)
{
    // A small coloured mark tells the three areas of the window apart.
    const auto mark = area.removeFromLeft (4).toFloat().withSizeKeepingCentre (4.0f, 14.0f);
    g.setColour (accent);
    g.fillRoundedRectangle (mark, 2.0f);

    area.removeFromLeft (8);
    g.setColour (text);
    g.setFont (titleFont());
    g.drawText (title, area, juce::Justification::centredLeft, false);
}

//==============================================================================
LookAndFeel::LookAndFeel()
{
    setColour (juce::ResizableWindow::backgroundColourId, background);

    setColour (juce::Label::textColourId, text);

    setColour (juce::ComboBox::backgroundColourId, inset);
    setColour (juce::ComboBox::outlineColourId, border);
    setColour (juce::ComboBox::textColourId, text);
    setColour (juce::ComboBox::arrowColourId, textDim);

    setColour (juce::TextButton::buttonColourId, inset);
    setColour (juce::TextButton::buttonOnColourId, inset);
    setColour (juce::TextButton::textColourOffId, text);
    setColour (juce::TextButton::textColourOnId, text);

    setColour (juce::TooltipWindow::backgroundColourId, panel);
    setColour (juce::TooltipWindow::textColourId, text);
    setColour (juce::TooltipWindow::outlineColourId, border);

    setColour (juce::PopupMenu::backgroundColourId, panel);
    setColour (juce::PopupMenu::textColourId, text);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, border.brighter (0.25f));
    setColour (juce::PopupMenu::highlightedTextColourId, text);
}

void LookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height,
                                    float sliderPosProportional, float rotaryStartAngle,
                                    float rotaryEndAngle, juce::Slider& slider)
{
    const auto bounds = juce::Rectangle<int> (x, y, width, height).toFloat().reduced (3.0f);
    const float radius = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f;
    const auto centre = bounds.getCentre();
    const float stroke = juce::jmax (3.0f, radius * 0.17f);
    const float arcRadius = radius - stroke * 0.5f;
    const auto accent = slider.findColour (juce::Slider::rotarySliderFillColourId);
    const juce::PathStrokeType strokeType (stroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);

    const auto angleAt = [=] (float proportion)
    {
        return rotaryStartAngle + proportion * (rotaryEndAngle - rotaryStartAngle);
    };

    juce::Path track;
    track.addCentredArc (centre.x, centre.y, arcRadius, arcRadius, 0.0f, rotaryStartAngle, rotaryEndAngle, true);
    g.setColour (border);
    g.strokePath (track, strokeType);

    // Settings that go both ways (gains, tone, formant) fill from their zero.
    const bool bipolar = slider.getMinimum() < 0.0 && slider.getMaximum() > 0.0;
    const float origin = bipolar ? (float) slider.valueToProportionOfLength (0.0) : 0.0f;
    const float from = angleAt (juce::jmin (origin, sliderPosProportional));
    const float to = angleAt (juce::jmax (origin, sliderPosProportional));

    if (to - from > 0.001f)
    {
        juce::Path value;
        value.addCentredArc (centre.x, centre.y, arcRadius, arcRadius, 0.0f, from, to, true);
        g.setColour (accent);
        g.strokePath (value, strokeType);
    }

    const float bodyRadius = arcRadius - stroke * 1.25f;
    g.setColour (border.brighter (0.08f));
    g.fillEllipse (juce::Rectangle<float> (bodyRadius * 2.0f, bodyRadius * 2.0f).withCentre (centre));

    const float angle = angleAt (sliderPosProportional);
    const auto tip = centre.getPointOnCircumference (bodyRadius * 0.86f, angle);
    const auto base = centre.getPointOnCircumference (bodyRadius * 0.38f, angle);
    g.setColour (text);
    g.drawLine (juce::Line<float> (base, tip), 2.0f);
}

void LookAndFeel::drawComboBox (juce::Graphics& g, int width, int height, bool, int, int, int, int,
                                juce::ComboBox& box)
{
    const auto bounds = juce::Rectangle<int> (0, 0, width, height).toFloat();
    g.setColour (box.findColour (juce::ComboBox::backgroundColourId));
    g.fillRoundedRectangle (bounds, 5.0f);
    g.setColour (box.findColour (juce::ComboBox::outlineColourId));
    g.drawRoundedRectangle (bounds.reduced (0.5f), 5.0f, 1.0f);

    const auto arrowArea = juce::Rectangle<float> ((float) width - 20.0f, 0.0f, 12.0f, (float) height);
    juce::Path arrow;
    arrow.startNewSubPath (arrowArea.getX(), arrowArea.getCentreY() - 2.5f);
    arrow.lineTo (arrowArea.getCentreX(), arrowArea.getCentreY() + 2.5f);
    arrow.lineTo (arrowArea.getRight(), arrowArea.getCentreY() - 2.5f);
    g.setColour (box.findColour (juce::ComboBox::arrowColourId));
    g.strokePath (arrow, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

juce::Font LookAndFeel::getComboBoxFont (juce::ComboBox&)
{
    return labelFont();
}

void LookAndFeel::positionComboBoxText (juce::ComboBox& box, juce::Label& label)
{
    label.setBounds (8, 0, box.getWidth() - 30, box.getHeight());
    label.setFont (getComboBoxFont (box));
}

juce::Font LookAndFeel::getPopupMenuFont()
{
    return font (13.0f);
}

void LookAndFeel::drawPopupMenuBackground (juce::Graphics& g, int width, int height)
{
    g.fillAll (findColour (juce::PopupMenu::backgroundColourId));
    g.setColour (border);
    g.drawRect (0, 0, width, height, 1);
}

juce::Font LookAndFeel::getLabelFont (juce::Label& label)
{
    return label.getFont();
}

juce::Font LookAndFeel::getTextButtonFont (juce::TextButton&, int)
{
    return font (12.0f, true);
}
} // namespace theme
