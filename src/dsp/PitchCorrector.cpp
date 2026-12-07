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
constexpr float agreeWithin = 0.5f;       // three cycles this close to each other can be believed
constexpr float settleSeconds = 0.03f;    // how long a note that starts is watched before it is held
constexpr float farSemitones = 1.0f;      // further than any vibrato strays from the note followed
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
    endNote();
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

void PitchCorrector::endNote() noexcept
{
    recentCount = 0;
    settled = false;
    settlingSeconds = 0.0f;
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

int PitchCorrector::targetFrom (float note, int from) const noexcept
{
    return from < 0 || ! scales::contains (settings.mask, from) || wouldLeave (note, from) ? nearestInScale (note) : from;
}

float PitchCorrector::process (bool voiced, float midiNote, float seconds) noexcept
{
    correction = 0.0f;

    if (! (seconds > 0.0f))
        return 0.0f;

    seconds = juce::jmin (seconds, longestCycle);

    if (! voiced || ! (midiNote >= lowestNote && midiNote <= highestNote))
    {
        // Whatever is sung next is a new note, however short the gap.
        voicedNow = false;
        silentSeconds += seconds;
        endNote();

        if (silentSeconds > forgetSeconds)
            forget();

        return 0.0f;
    }

    voicedNow = true;
    silentSeconds = 0.0f;

    recent[2] = recent[1];
    recent[1] = recent[0];
    recent[0] = midiNote;
    recentCount = juce::jmin (recentCount + 1, 3);

    const float lowest = juce::jmin (recent[0], recent[1], recent[2]);
    const float highest = juce::jmax (recent[0], recent[1], recent[2]);
    const bool agreed = recentCount == 3 && highest - lowest <= agreeWithin;
    const float heard = recentCount == 3 ? recent[0] + recent[1] + recent[2] - lowest - highest : midiNote;

    // A cycle more than a semitone from the note followed: a jump to
    // another note, or one cycle read wrong. Either way it is not dragged
    // back: the note is watched afresh, as if it had just started.
    if (settled && std::abs (midiNote - sungNote) > farSemitones)
    {
        settled = false;
        settlingSeconds = 0.0f;
    }

    float note = midiNote; // what this cycle is taken to be

    if (! settled)
    {
        // A note that starts. The mouth takes some 10 ms to ring, and until
        // then each cycle on its own is the worst measured there is. The
        // newest is believed when the last three agree, the middle one of
        // them otherwise; the nearest note is aimed at, with nothing held
        // over from the cycle before.
        note = sungNote = agreed ? midiNote : heard;
        target = nearestInScale (note);

        settlingSeconds += seconds;
        settled = settlingSeconds >= settleSeconds;
    }
    else
    {
        sungNote += (midiNote - sungNote) * step (seconds, followSeconds);
        target = targetFrom (sungNote, target);
    }

    // The singer's average distance from the target. Not learnt while the
    // voice is on its way to another note: a jump is not being out of tune.
    if (! wouldLeave (note, target))
        offset += (note - (float) target - offset) * step (seconds, centreSeconds);

    const float toTheNote = (float) target - note; // flattens everything
    const float toTheCentre = -offset;             // moves the note as a whole
    const float wanted = toTheNote + settings.humanize * (toTheCentre - toTheNote);

    applied += (wanted - applied) * step (seconds, speedSeconds);
    correction = juce::jlimit (-maxCorrection, maxCorrection, settings.amount * applied);
    return correction;
}
