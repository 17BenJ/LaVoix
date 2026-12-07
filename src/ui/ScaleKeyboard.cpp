#include "ScaleKeyboard.h"

namespace
{
constexpr int numWhiteKeys = 7;
constexpr float keyGap = 3.0f;

bool isBlack (int note)
{
    return note == 1 || note == 3 || note == 6 || note == 8 || note == 10;
}

/** For a white key: its position among the seven. For a black key: the
    position of the white key just below it. */
int whiteIndexFor (int note)
{
    static constexpr int index[12] = { 0, 0, 1, 1, 2, 3, 3, 4, 4, 5, 5, 6 };
    return index[note];
}
} // namespace

ScaleKeyboard::ScaleKeyboard()
{
    setComponentID ("scaleKeyboard");
    setTitle ("Notes de la gamme");
}

void ScaleKeyboard::setMask (scales::Mask newMask)
{
    if (newMask != mask)
    {
        mask = newMask;
        repaint();
    }
}

juce::Rectangle<float> ScaleKeyboard::getKeyBounds (int note) const
{
    if (note < 0 || note > 11)
        return {};

    const auto bounds = getLocalBounds().toFloat();
    const float whiteWidth = (bounds.getWidth() - keyGap * (float) (numWhiteKeys - 1)) / (float) numWhiteKeys;
    const float whiteX = bounds.getX() + (float) whiteIndexFor (note) * (whiteWidth + keyGap);

    if (! isBlack (note))
        return { whiteX, bounds.getY(), whiteWidth, bounds.getHeight() };

    // A black key straddles the gap between two white keys.
    const float blackWidth = whiteWidth * 0.62f;
    const float centre = whiteX + whiteWidth + keyGap * 0.5f;
    return { centre - blackWidth * 0.5f, bounds.getY(), blackWidth, bounds.getHeight() * 0.58f };
}

int ScaleKeyboard::noteAt (juce::Point<float> position) const
{
    for (int pass = 0; pass < 2; ++pass)
        for (int note = 0; note < 12; ++note)
            if (isBlack (note) == (pass == 0) && getKeyBounds (note).contains (position))
                return note;

    return -1;
}

void ScaleKeyboard::paint (juce::Graphics& g)
{
    // White keys first, then the black keys over them.
    for (int pass = 0; pass < 2; ++pass)
    {
        for (int note = 0; note < 12; ++note)
        {
            if (isBlack (note) != (pass == 1))
                continue;

            const auto key = getKeyBounds (note);
            const bool lit = scales::contains (mask, note);
            const bool black = isBlack (note);

            g.setColour (lit ? (black ? theme::autotune.darker (0.35f) : theme::autotune)
                             : (black ? theme::background : theme::inset));
            g.fillRoundedRectangle (key, 4.0f);

            g.setColour (lit ? theme::autotune.brighter (0.3f) : theme::border);
            g.drawRoundedRectangle (key.reduced (0.5f), 4.0f, 1.0f);

            g.setColour (lit ? theme::text : theme::textDim.withAlpha (0.75f));
            g.setFont (theme::font (black ? 9.5f : 11.0f, lit));
            g.drawText (scales::noteName (note), key.withTrimmedBottom (4.0f).toNearestInt(),
                        juce::Justification::centredBottom, false);
        }
    }
}

void ScaleKeyboard::mouseUp (const juce::MouseEvent& event)
{
    const int note = noteAt (event.position);

    if (note >= 0 && onNoteClicked != nullptr)
        onNoteClicked (note);
}
