#include "KeyDetector.h"

#include <cmath>

namespace
{
// What counts as singing
constexpr float minClarity = 0.7f;
constexpr float lowestNote = 24.0f, highestNote = 108.0f;
constexpr float longestFrame = 0.1f;

// What counts as a held note
constexpr float quickSeconds = 0.03f;
constexpr float slowSeconds = 0.12f;
constexpr float sameNoteRange = 0.7f;  // further than this from the centre: another note
constexpr float settleSeconds = 0.05f; // a note counts once it has held this long
constexpr float maxSlope = 4.0f;       // semitones per second; faster is a slide

// What it takes to be sure
constexpr double minSeconds = 1.5;
constexpr double sureSeconds = 6.0;
constexpr double sureShare = 0.92;     // of the singing inside the scale
constexpr double sureLead = 0.07;      // ahead of every other scale
constexpr double noteShare = 0.03;     // a note counts as used from here…
constexpr int sureNotes = 5;           // …and this many must be

// What it takes to stay sure of the same scale
constexpr double staySureShare = 0.85;
constexpr double staySureLead = 0.03;

// How much each degree of a key is used (Krumhansl & Kessler, 1982).
constexpr std::array<double, 12> majorProfile { 6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88 };
constexpr std::array<double, 12> minorProfile { 6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17 };

/** How well the time spent on each note fits a key's profile, -1 to 1. */
double correlation (const std::array<double, 12>& timeOn, const std::array<double, 12>& profile, int tonic) noexcept
{
    double meanTime = 0.0, meanProfile = 0.0;

    for (int i = 0; i < 12; ++i)
    {
        meanTime += timeOn[(size_t) i] / 12.0;
        meanProfile += profile[(size_t) i] / 12.0;
    }

    double product = 0.0, energyTime = 0.0, energyProfile = 0.0;

    for (int i = 0; i < 12; ++i)
    {
        const double t = timeOn[(size_t) ((tonic + i) % 12)] - meanTime;
        const double p = profile[(size_t) i] - meanProfile;
        product += t * p;
        energyTime += t * t;
        energyProfile += p * p;
    }

    return energyTime > 0.0 ? product / std::sqrt (energyTime * energyProfile) : 0.0;
}
} // namespace

void KeyDetector::reset() noexcept
{
    timeOn.fill (0.0);
    total = 0.0;
    estimate = {};
    holding = false;
    quick = slow = 0.0f;
    heldSeconds = 0.0f;
}

void KeyDetector::push (bool voiced, float midiNote, float clarity, float seconds) noexcept
{
    if (! (seconds > 0.0f))
        return;

    seconds = juce::jmin (seconds, longestFrame);

    if (! voiced || ! (clarity >= minClarity) || ! (midiNote >= lowestNote && midiNote <= highestNote))
        return;

    if (! holding || std::abs (midiNote - slow) > sameNoteRange)
    {
        // A new note: start over from where it is.
        holding = true;
        quick = slow = midiNote;
        heldSeconds = 0.0f;
        return;
    }

    quick += (midiNote - quick) * (1.0f - std::exp (-seconds / quickSeconds));
    slow += (midiNote - slow) * (1.0f - std::exp (-seconds / slowSeconds));
    heldSeconds += seconds;

    // On a steady slide the two followers trail the note by their own
    // delays, so their distance gives the speed of the slide. A vibrato
    // mostly cancels out.
    const float slope = (quick - slow) / (slowSeconds - quickSeconds);

    if (heldSeconds < settleSeconds || std::abs (slope) >= maxSlope)
        return;

    // A note sung right on a semitone counts in full; halfway between two
    // it could be either, and counts for nothing.
    const float nearest = std::round (slow);
    const float weight = 1.0f - 2.0f * std::abs (slow - nearest);

    if (weight <= 0.0f)
        return;

    const int note = ((int) nearest % 12 + 12) % 12;
    timeOn[(size_t) note] += (double) weight * seconds;
    total += (double) weight * seconds;
    estimate = judge();
}

KeyDetector::Estimate KeyDetector::judge() const noexcept
{
    if (total < minSeconds)
        return {};

    // The share of the singing each major scale (and so each relative
    // minor) holds.
    std::array<double, 12> share {};
    double bestShare = 0.0;

    for (int tonic = 0; tonic < 12; ++tonic)
    {
        const auto mask = scales::maskFor (tonic, scales::Type::major, 0);
        double inside = 0.0;

        for (int note = 0; note < 12; ++note)
            if (scales::contains (mask, note))
                inside += timeOn[(size_t) note];

        share[(size_t) tonic] = inside / total;
        bestShare = juce::jmax (bestShare, share[(size_t) tonic]);
    }

    // Several scales can hold everything that was sung (five notes fit
    // three of them): among equals, the one whose usual weighting of notes
    // matches best.
    int best = 0;
    bool bestIsMinor = false;
    double bestFit = -2.0;

    for (int tonic = 0; tonic < 12; ++tonic)
    {
        if (share[(size_t) tonic] < bestShare - 1.0e-9)
            continue;

        const double asMajor = correlation (timeOn, majorProfile, tonic);
        const double asMinor = correlation (timeOn, minorProfile, (tonic + 9) % 12);

        if (juce::jmax (asMajor, asMinor) > bestFit)
        {
            bestFit = juce::jmax (asMajor, asMinor);
            best = tonic;
            bestIsMinor = asMinor > asMajor;
        }
    }

    double runnerUp = 0.0;
    int notesUsed = 0;

    for (int i = 0; i < 12; ++i)
    {
        if (i != best)
            runnerUp = juce::jmax (runnerUp, share[(size_t) i]);

        if (timeOn[(size_t) i] >= noteShare * total)
            ++notesUsed;
    }

    Estimate judged;
    judged.mask = scales::maskFor (best, scales::Type::major, 0);
    judged.minor = bestIsMinor;
    judged.tonic = bestIsMinor ? (best + 9) % 12 : best;

    const double lead = bestShare - runnerUp;
    const bool becomesSure = total >= sureSeconds && notesUsed >= sureNotes && bestShare >= sureShare && lead >= sureLead;

    // Once sure, less is asked to stay so. With the lead still required, no
    // other scale can take over without the doubt coming back first.
    const bool staysSure = estimate.confidence == Confidence::sure
                           && bestShare >= staySureShare && lead >= staySureLead;

    judged.confidence = becomesSure || staysSure ? Confidence::sure : Confidence::probable;
    return judged;
}
