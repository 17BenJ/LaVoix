#include "PitchTrace.h"

#include <cmath>

namespace
{
constexpr float lowestNote = 0.0f, highestNote = 127.0f;

/** How far from mid-height a note may be before the picture follows it. */
constexpr float slack = 3.5f;

bool isNote (float note)
{
    return note >= lowestNote && note <= highestNote;
}
} // namespace

PitchTrace::PitchTrace()
{
    setComponentID ("pitchTrace");
    setOpaque (false);
}

const PitchPoint& PitchTrace::pointAt (int age) const noexcept
{
    return points[(size_t) ((newest - age + maxPoints) % maxPoints)];
}

void PitchTrace::addPoints (const PitchPoint* newPoints, int count)
{
    if (count <= 0)
        return;

    for (int i = 0; i < count; ++i)
    {
        newest = (newest + 1) % maxPoints;
        points[(size_t) newest] = newPoints[i];
        numPoints = juce::jmin (numPoints + 1, maxPoints);

        // The picture follows the voice, but only when it has to: a line
        // that moved with every note could not be read.
        const float sung = newPoints[i].sung;

        if (! isNote (sung))
            continue;

        if (! centred)
        {
            centre = std::round (sung);
            centred = true;
        }
        else if (std::abs (sung - centre) > slack)
        {
            centre = sung > centre ? sung - slack : sung + slack;
        }
    }

    repaint();
}

void PitchTrace::clear()
{
    numPoints = 0;
    centred = false;
    repaint();
}

void PitchTrace::setMask (scales::Mask newMask)
{
    if (newMask != mask)
    {
        mask = newMask;
        repaint();
    }
}

void PitchTrace::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    theme::drawWell (g, bounds);

    // The names of the notes on the left, the curves in the rest.
    const auto lane = bounds.reduced (8.0f, 5.0f);
    const auto curves = lane.withLeft (bounds.getX() + (float) namesWidth);
    const float semitone = lane.getHeight() / semitonesShown;
    const auto yOf = [&] (float note) { return lane.getCentreY() - (note - centre) * semitone; };

    bool anyNote = false;

    for (int age = 0; age < numPoints && ! anyNote; ++age)
        anyNote = isNote (pointAt (age).sung);

    if (! anyNote)
    {
        g.setColour (theme::textDim.withAlpha (0.8f));
        g.setFont (theme::valueFont());
        g.drawText (theme::utf8 ("La note chantée et la note corrigée défilent ici pendant la lecture"),
                    getLocalBounds(), juce::Justification::centred, false);
        return;
    }

    const juce::Graphics::ScopedSaveState clip (g);
    g.reduceClipRegion (lane.getSmallestIntegerContainer());

    // One guide line per note of the scale, with its name.
    g.setFont (theme::font (9.0f));

    for (int note = (int) std::floor (centre - 0.5f * semitonesShown); note <= (int) std::ceil (centre + 0.5f * semitonesShown); ++note)
    {
        const int pitchClass = ((note % 12) + 12) % 12;

        if (! scales::contains (mask, pitchClass))
            continue;

        const float y = yOf ((float) note);
        g.setColour (theme::border.withAlpha (0.8f));
        g.fillRect (juce::Rectangle<float> (curves.getX(), y - 0.5f, curves.getWidth(), 1.0f));
        g.setColour (theme::textDim.withAlpha (0.75f));
        g.drawText (scales::noteName (pitchClass), juce::Rectangle<float> (lane.getX(), y - 6.0f, 28.0f, 12.0f),
                    juce::Justification::centredLeft, false);
    }

    // The two curves, newest on the right. A curve stops wherever there is no note.
    const auto curve = [&] (float PitchPoint::* note)
    {
        juce::Path path;
        bool drawing = false;

        for (int age = numPoints - 1; age >= 0; --age)
        {
            const float value = pointAt (age).*note;

            if (! isNote (value))
            {
                drawing = false;
                continue;
            }

            const float x = curves.getRight() - (float) age * curves.getWidth() / (float) (maxPoints - 1);
            const float y = yOf (value);

            if (drawing)
                path.lineTo (x, y);
            else
                path.startNewSubPath (x, y);

            drawing = true;
        }

        return path;
    };

    g.setColour (theme::textDim.withAlpha (0.85f));
    g.strokePath (curve (&PitchPoint::sung), juce::PathStrokeType (1.4f));
    g.setColour (theme::autotune);
    g.strokePath (curve (&PitchPoint::corrected), juce::PathStrokeType (2.2f, juce::PathStrokeType::curved));
}
