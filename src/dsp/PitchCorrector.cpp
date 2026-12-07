#include "PitchCorrector.h"

#include <cmath>

namespace
{
constexpr float followSeconds = 0.025f;   // smoothing of the note the target is chosen from
constexpr float centreSeconds = 0.12f;    // what "on average" means for Humaniser
constexpr float forgetSeconds = 0.06f;    // a silence this long ends the phrase
constexpr float slowestSeconds = 0.4f;    // Vitesse at 0
constexpr float speedCurve = 2.5f;
constexpr float leaveBeyond = 0.65f;      // of the way to the next note: the midpoint and 15 % more
constexpr float maxCorrection = 12.0f;
constexpr float lowestNote = 0.0f, highestNote = 135.0f;
constexpr float longestCycle = 0.1f;

/** How much of the way a one-pole follower covers in `seconds`. */
float step (float seconds, float timeConstant) noexcept
{
    return timeConstant > 0.0f ? 1.0f - std::exp (-seconds / timeConstant) : 1.0f;
}
} // namespace

void PitchCorrector::reset() noexcept
{
    forget();
    voicedNow = false;
    silentSeconds = 0.0f;
    sungNote = 0.0f;
    correction = 0.0f;
}

void PitchCorrector::forget() noexcept
{
    target = -1;
    offset = 0.0f;
    applied = 0.0f;
}

void PitchCorrector::setSettings (const Settings& newSettings) noexcept
{
    settings.speed = juce::jlimit (0.0f, 1.0f, newSettings.speed);
    settings.humanize = juce::jlimit (0.0f, 1.0f, newSettings.humanize);
    settings.amount = juce::jlimit (0.0f, 1.0f, newSettings.amount);
    settings.mask = (newSettings.mask & scales::allNotes) != 0 ? (scales::Mask) (newSettings.mask & scales::allNotes)
                                                               : scales::allNotes;

    speedSeconds = slowestSeconds * std::pow (1.0f - settings.speed, speedCurve);
}

int PitchCorrector::nearestInScale (float note) const noexcept
{
    const int rounded = (int) std::lround (note);

    // Looking further and further out on both sides: the first distance at
    // which a note of the scale turns up holds the nearest one.
    for (int distance = 0; distance <= 6; ++distance)
    {
        const bool below = scales::contains (settings.mask, rounded - distance);
        const bool above = scales::contains (settings.mask, rounded + distance);

        if (below && above)
            return note >= (float) rounded ? rounded + distance : rounded - distance;

        if (below)
            return rounded - distance;

        if (above)
            return rounded + distance;
    }

    return rounded; // not reached: a scale has at least one note per octave
}

bool PitchCorrector::wouldLeave (float note, int from) const noexcept
{
    // Once on a note, the voice has to go past the midpoint to the next
    // one, and then some, before the target follows.
    const int nearest = nearestInScale (note);
    return nearest != from && std::abs (note - (float) from) > leaveBeyond * (float) std::abs (nearest - from);
}

float PitchCorrector::process (bool voiced, float midiNote, float seconds) noexcept
{
    correction = 0.0f;

    if (! (seconds > 0.0f))
        return 0.0f;

    seconds = juce::jmin (seconds, longestCycle);

    if (! voiced || ! (midiNote >= lowestNote && midiNote <= highestNote))
    {
        voicedNow = false;
        silentSeconds += seconds;

        if (silentSeconds > forgetSeconds)
            forget();

        return 0.0f;
    }

    const bool resuming = target < 0;
    voicedNow = true;
    silentSeconds = 0.0f;
    sungNote = resuming ? midiNote : sungNote + (midiNote - sungNote) * step (seconds, followSeconds);

    if (target < 0 || ! scales::contains (settings.mask, target) || wouldLeave (sungNote, target))
        target = nearestInScale (sungNote);

    // The singer's average distance from the target. Not learnt while the
    // voice is on its way to another note: a jump is not being out of tune.
    if (! wouldLeave (midiNote, target))
        offset += (midiNote - (float) target - offset) * step (seconds, centreSeconds);

    const float toTheNote = (float) target - midiNote; // flattens everything
    const float toTheCentre = -offset;                 // moves the note as a whole
    const float wanted = toTheNote + settings.humanize * (toTheCentre - toTheNote);

    applied += (wanted - applied) * step (seconds, speedSeconds);
    correction = juce::jlimit (-maxCorrection, maxCorrection, settings.amount * applied);
    return correction;
}
