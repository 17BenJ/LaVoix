#include "ModeSwitch.h"

ModeSwitch::ModeSwitch (LaVoixProcessor& ownerToUse)
    : owner (ownerToUse), shown (ownerToUse.getMode())
{
    setComponentID ("modeSwitch");
    setTitle ("Live ou Scan");
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void ModeSwitch::refresh()
{
    const auto now = owner.getMode();

    if (now != shown)
    {
        shown = now;
        repaint();
    }
}

void ModeSwitch::choose (LaVoixProcessor::Mode mode)
{
    owner.setMode (mode);
    refresh();
}

void ModeSwitch::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    const float radius = bounds.getHeight() * 0.5f;
    const bool scan = shown == LaVoixProcessor::Mode::scan;

    g.setColour (theme::inset);
    g.fillRoundedRectangle (bounds, radius);
    g.setColour (theme::border);
    g.drawRoundedRectangle (bounds.reduced (0.5f), radius, 1.0f);

    auto left = bounds;
    const auto right = left.removeFromRight (bounds.getWidth() * 0.5f);

    g.setColour (theme::text.withAlpha (0.16f));
    g.fillRoundedRectangle ((scan ? right : left).reduced (2.0f), radius - 2.0f);

    g.setFont (theme::font (12.0f, true));
    g.setColour (scan ? theme::textDim : theme::text);
    g.drawText ("Live", left, juce::Justification::centred, false);
    g.setColour (scan ? theme::text : theme::textDim);
    g.drawText ("Scan", right, juce::Justification::centred, false);
}

void ModeSwitch::mouseUp (const juce::MouseEvent& event)
{
    if (getLocalBounds().toFloat().contains (event.position))
        choose (event.position.x >= (float) getWidth() * 0.5f ? LaVoixProcessor::Mode::scan
                                                               : LaVoixProcessor::Mode::live);
}
