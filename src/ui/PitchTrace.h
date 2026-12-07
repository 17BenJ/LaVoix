#pragma once

#include "Theme.h"
#include "dsp/PitchHistory.h"
#include "music/Scales.h"

#include <array>

/** The last four seconds of singing: the note as it was sung (dull) and as
    the autotune sends it out (in colour), against the notes of the scale. */
class PitchTrace final : public juce::Component
{
public:
    static constexpr int maxPoints = 4 * PitchHistory::pointsPerSecond;
    static constexpr float semitonesShown = 12.0f;
    static constexpr int namesWidth = 38; // on the left: the names of the notes, kept clear of the curves

    PitchTrace();

    /** Appends the newest points, oldest first; the oldest scroll out. */
    void addPoints (const PitchPoint* newPoints, int count);
    int getNumPoints() const noexcept { return numPoints; }
    void clear();

    /** The notes that get a guide line. */
    void setMask (scales::Mask newMask);
    scales::Mask getMask() const noexcept { return mask; }

    /** The note at mid-height: the picture shows six semitones above it and
        six below, and follows the voice when it has to. */
    float getCentreNote() const noexcept { return centre; }

    void paint (juce::Graphics& g) override;

private:
    /** The point added `age` points ago (0: the newest). */
    const PitchPoint& pointAt (int age) const noexcept;

    std::array<PitchPoint, maxPoints> points;
    int newest = 0, numPoints = 0;

    float centre = 60.0f; // the note at mid-height
    bool centred = false; // a first note has been seen
    scales::Mask mask = scales::allNotes;
};
