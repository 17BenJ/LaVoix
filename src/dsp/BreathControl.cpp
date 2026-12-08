#include "BreathControl.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <cmath>
#include <limits>

namespace
{
// Listening
constexpr double stepSeconds = 0.002;
constexpr double listenAboveHz = 300.0;      // mains hum and rumble are not breath, and wander by themselves
constexpr double listenDamping[] = { 1.8478, 0.7654 }; // two sections, flat down to the corner
constexpr int levelEitherSide = 7;           // a step's level: the 30 ms around it
constexpr double voiceKnownSeconds = 0.030;  // the analysis says whether a step was sung this long after it
constexpr double longestLookSeconds = 0.100; // how far past a step its fate is looked for
constexpr double gapSeconds = 0.010;         // a hole this short does not end a breath
constexpr double nearNoteSeconds = 0.010;    // nothing is turned down this close to a note
constexpr double wordEndFadeSeconds = 0.040; // past the end of a word, the reduction comes in over this long

constexpr float lowestDb = -300.0f;
constexpr float nothingEnergy = 1.0e-14f; // under this (-140 dB), nothing was recorded: no microphone, no converter is that quiet
constexpr float aboveRoomDb = 3.0f;  // closer to the room than this, it is the room
constexpr float underVoiceDb = 6.0f; // closer to the singing than this, it is not a breath
constexpr float almostVoiceDb = 6.0f; // ...and over this much below that, less and less of one
constexpr float bumpDb = 4.0f;       // a step this far above the breath so far: a consonant begins
constexpr double touchFirstSeconds = 0.040; // a noise still there from this long...
constexpr double touchLastSeconds = 0.016;  // ...to this long before a note touches it: a consonant, a breath has died away
constexpr float touchDb = 6.0f;             // "still there": no further than this under what it has been
constexpr float countedWithinDb = 20.0f; // a step counts in the length of a breath if it is this close to its loudest
constexpr double roomBlockSeconds = 0.25; // the room: the quietest of the last 3 s without singing, by blocks
constexpr double voiceFallsDbPerSecond = 1.0;
constexpr double voiceRiseSeconds = 0.050;
constexpr double wordSeconds = 0.020; // singing shorter than this is not a word: the analysis took a noise for a note

/** What Sensibilité sets, at 0, 50 and 100 %. */
struct Range
{
    float low, middle, high;

    float at (float s) const noexcept
    {
        return s < 0.5f ? low + (middle - low) * 2.0f * s : middle + (high - middle) * (2.0f * s - 1.0f);
    }
};

constexpr Range shortestBreathSeconds { 0.100f, 0.090f, 0.050f };
constexpr Range beforeNoteSeconds { 0.100f, 0.090f, 0.040f }; // where a noise that swells is the consonant of the note
constexpr Range afterWordSeconds { 0.300f, 0.200f, 0.060f };  // where a noise is the end of the word
constexpr Range marginDb { 12.0f, 8.0f, 4.0f };               // how far above the room a breath must come
constexpr Range sibilanceLimit { 0.60f, 0.80f, 0.95f };       // more hiss than this: an "s", the de-esser's business

// Applying
constexpr float fullDropDb = 100.0f; // Quantité all the way: the ceiling is this far under the singing
constexpr double depthSeconds = 0.010;
constexpr double onSeconds = 0.010;
constexpr double listenSeconds = 0.005;

constexpr std::int64_t never = std::numeric_limits<std::int64_t>::min() / 2;
constexpr float unknownDb = 1000.0f;

float toDb (float energy) noexcept
{
    return energy > 1.0e-30f ? 10.0f * std::log10 (energy) : lowestDb;
}

float towards (float value, float target, float step) noexcept
{
    return value < target ? juce::jmin (target, value + step) : juce::jmax (target, value - step);
}

float between0and1 (float value) noexcept
{
    return std::isfinite (value) ? juce::jlimit (0.0f, 1.0f, value) : 0.0f;
}

std::int64_t floorDivide (std::int64_t value, std::int64_t by) noexcept
{
    return value >= 0 ? value / by : -((-value + by - 1) / by);
}
} // namespace

void BreathControl::HighPass::tune (double rate, double frequencyHz, double k) noexcept
{
    const double g = std::tan (juce::MathConstants<double>::pi * juce::jmin (frequencyHz, 0.45 * rate) / rate);
    a1 = (float) (1.0 / (1.0 + g * (g + k)));
    a2 = (float) (g * a1);
    a3 = (float) (g * a2);
    damping = (float) k;
}

//==============================================================================
void BreathControl::prepare (double newSampleRate, int, int foresightSamples)
{
    sampleRate = newSampleRate;
    foresight = juce::jmax (0, foresightSamples);
    stepLength = juce::jmax (1, (int) std::lround (stepSeconds * sampleRate));

    const double stepsPerSecond = sampleRate / stepLength;
    const auto stepsIn = [stepsPerSecond] (double seconds) { return juce::jmax (1, (int) std::lround (seconds * stepsPerSecond)); };

    for (size_t i = 0; i < highPass.size(); ++i)
        highPass[i].tune (sampleRate, listenAboveHz, listenDamping[i]);

    voiceKnownSteps = juce::jmax (levelEitherSide, stepsIn (voiceKnownSeconds));
    gapSteps = stepsIn (gapSeconds);
    nearNoteSteps = stepsIn (nearNoteSeconds);
    fadeSteps = stepsIn (wordEndFadeSeconds);
    wordSteps = stepsIn (wordSeconds);
    touchFirstSteps = stepsIn (touchFirstSeconds);
    touchLastSteps = juce::jmin (touchFirstSteps, stepsIn (touchLastSeconds));
    roomBlockLength = stepsIn (roomBlockSeconds);
    roomTrustSteps = (roomBlocks - 2) * roomBlockLength; // while the two last blocks from before still stand
    sinceNothing = roomTrustSteps;

    // A step is decided `hindsightSteps` after it was heard, once what
    // follows it has been sorted for `lookSteps`; process() must find it
    // decided, and the next one too.
    const int room = juce::jmin (foresight / stepLength - 4, stepMemory / 2);
    hindsightSteps = juce::jmin (voiceKnownSteps + stepsIn (longestLookSeconds), room);
    lookSteps = juce::jmax (0, hindsightSteps - voiceKnownSteps); // 0: nothing can be decided, nothing is turned down

    voiceFallsDb = (float) (voiceFallsDbPerSecond / stepsPerSecond);
    voiceRise = (float) (1.0 - std::exp (-1.0 / (voiceRiseSeconds * stepsPerSecond)));

    depthStep = 1.0f / (float) juce::jmax (1, (int) std::lround (depthSeconds * sampleRate));
    onStep = 1.0f / (float) juce::jmax (1, (int) std::lround (onSeconds * sampleRate));
    listenStep = 1.0f / (float) juce::jmax (1, (int) std::lround (listenSeconds * sampleRate));

    voiceKnown = false;
    voiceDb = 0.0f;
    roomBlockMin.fill (unknownDb);
    roomBlock = roomInBlock = 0;
    roomDb = lowestDb;

    reset();
}

void BreathControl::reset() noexcept
{
    for (auto& section : highPass)
        section.reset();

    inStep = 0;
    energySum = sibilanceSum = 0.0;
    heard = 0;
    stepCount = 0;

    for (auto& step : steps)
        step = {};

    runStart = runLastCandidate = runLastBump = -1;
    runEnergy = 0.0;
    runLength = runLoud = 0;
    runPeakDb = lowestDb;
    lastVoiced = never;
    lastNothing = -1;
    sungSteps = 0;
    decidedUpTo = -1;

    depth = settings.amount;
    drop = fullDropDb * depth * std::sqrt (depth);
    onMix = settings.on ? 1.0f : 0.0f;
    listenMix = settings.on && settings.listen ? 1.0f : 0.0f;
    knotStep = never;
    knotHere = knotNext = 0.0f;
    shownReductionDb = 0.0f;
}

void BreathControl::setSettings (const Settings& newSettings) noexcept
{
    settings = newSettings;
    settings.amount = between0and1 (settings.amount);
}

void BreathControl::setSensitivity (float newSensitivity) noexcept
{
    sensitivity = between0and1 (newSensitivity);
}

//==============================================================================
float BreathControl::energyAt (std::int64_t index) const noexcept
{
    return index >= 0 && index < stepCount && index > stepCount - stepMemory ? stepAt (index).energy : 0.0f;
}

void BreathControl::hear (float monoSample, const VoiceAnalyzer& analyzer) noexcept
{
    float sample = monoSample;

    for (auto& section : highPass)
        sample = section.process (sample);

    if (! (std::abs (sample) < 1.0e6f)) // an invalid sample, or one out of all proportion: forget it
    {
        for (auto& section : highPass)
            section.reset();

        sample = 0.0f;
    }

    energySum += (double) sample * sample;
    sibilanceSum += between0and1 (analyzer.getSibilance());
    ++heard;

    if (++inStep < stepLength)
        return;

    auto& step = stepAt (stepCount);
    step = {};
    step.energy = (float) (energySum / stepLength);
    step.sibilance = (float) (sibilanceSum / stepLength);
    inStep = 0;
    energySum = sibilanceSum = 0.0;
    const std::int64_t newest = stepCount++;

    if (step.energy < nothingEnergy)
    {
        lastNothing = newest;
        sinceNothing = 0;
    }

    if (newest >= voiceKnownSteps)
        sort (newest - voiceKnownSteps, analyzer);

    if (lookSteps > 0 && newest >= hindsightSteps)
        decide (newest - hindsightSteps);
}

/** What kind of sound a step is, as far as one can tell without knowing what follows. */
void BreathControl::sort (std::int64_t index, const VoiceAnalyzer& analyzer) noexcept
{
    auto& step = stepAt (index);
    float energy = 0.0f, sibilance = 0.0f;

    for (int i = -levelEitherSide; i <= levelEitherSide; ++i)
    {
        energy += energyAt (index + i);
        sibilance += index + i >= 0 ? stepAt (index + i).sibilance : 0.0f;
    }

    energy /= (float) (2 * levelEitherSide + 1);
    sibilance /= (float) (2 * levelEitherSide + 1);
    step.levelDb = toDb (energy);

    // Sung: what has a pitch, however low the take was recorded - a soft
    // note in a quiet take is no breath. A hum or a rumble under the take
    // has a pitch too: it only counts when something stands out of the room
    // where breaths are.
    step.voiced = analyzer.getFrameAt (index * stepLength + stepLength / 2).pitched
               && step.levelDb > roomDb + aboveRoomDb;

    if (step.voiced)
    {
        // A word, once it has lasted. Its level: up with it quickly, down
        // slowly, and only while it lasts.
        if (++sungSteps >= wordSteps)
        {
            if (! voiceKnown)
                voiceDb = step.levelDb;
            else if (step.levelDb > voiceDb)
                voiceDb += (step.levelDb - voiceDb) * voiceRise;
            else
                voiceDb = juce::jmax (step.levelDb, voiceDb - voiceFallsDb);

            voiceKnown = true;
            lastVoiced = index;
        }
    }
    else
    {
        sungSteps = 0;

        // The room: the quietest moment of the last seconds without singing.
        // Where nothing at all was recorded - before a clip, between two,
        // where the take was cut - there is no room to hear, and no time
        // goes by: those moments say nothing, nor the ones just before,
        // whose level they pull down (the nothing after them has been heard
        // by now). And what comes out of nothing may be a breath in a take
        // that has no room at all, as much as a room coming back: it only
        // counts once pauses have been heard for a while. Until then what
        // was known of the room before stands; if nothing was, there is none.
        if (index > lastNothing)
        {
            if (sinceNothing >= roomTrustSteps)
                roomBlockMin[(size_t) roomBlock] = juce::jmin (roomBlockMin[(size_t) roomBlock], step.levelDb);
            else
                ++sinceNothing;

            if (++roomInBlock >= roomBlockLength)
            {
                roomBlock = (roomBlock + 1) % roomBlocks;
                roomBlockMin[(size_t) roomBlock] = unknownDb;
                roomInBlock = 0;
            }

            roomDb = unknownDb;

            for (const float quietest : roomBlockMin)
                roomDb = juce::jmin (roomDb, quietest);

            if (roomDb > 0.5f * unknownDb)
                roomDb = lowestDb;
        }
    }

    step.voiceDb = voiceDb;
    step.roomDb = roomDb;
    step.sinceVoice = lastVoiced == never ? std::numeric_limits<std::int32_t>::max() : index - lastVoiced;

    step.candidate = ! step.voiced && voiceKnown
                  && step.levelDb > roomDb + aboveRoomDb
                  && step.levelDb < voiceDb - underVoiceDb
                  && sibilance < sibilanceLimit.at (sensitivity);

    if (step.candidate)
    {
        if (runStart < 0 || index - runLastCandidate - 1 > gapSteps)
        {
            runStart = index;
            runEnergy = 0.0;
            runLength = runLoud = 0;
            runPeakDb = lowestDb;
            runLastBump = -1;
        }

        // Louder than the stretch has been so far: a consonant may be beginning.
        if (runLength > 0 && step.levelDb >= toDb ((float) (runEnergy / runLength)) + bumpDb)
            runLastBump = index;

        runEnergy += energy;
        ++runLength;
        runPeakDb = juce::jmax (runPeakDb, step.levelDb);
        runLastCandidate = index;

        // How long it lasts is counted on the steps themselves: the level
        // around a step makes a short noise look longer than it is.
        const float itself = toDb (step.energy);
        runLoud += itself > roomDb + aboveRoomDb && itself >= runPeakDb - countedWithinDb ? 1 : 0;
    }

    if (runStart >= 0 && index - runLastCandidate <= gapSteps)
    {
        step.run = runStart;
        step.lastBump = runLastBump;
        step.runPeakDb = runPeakDb;
        step.runMeanDb = toDb ((float) (runEnergy / juce::jmax (1, runLength)));
        step.runLoud = runLoud;
    }
}

/** Whether a step is part of a breath, now that what follows it is known. */
void BreathControl::decide (std::int64_t index) noexcept
{
    auto& step = stepAt (index);
    decidedUpTo = index;
    step.weight = 0.0f;

    if (step.run < 0 || step.voiced)
        return;

    // The stretch it belongs to, as far as can be seen: long enough, loud enough?
    bool goesOn = step.candidate;
    int loud = step.runLoud;
    float peakDb = step.runPeakDb;

    for (int i = 1; i <= lookSteps; ++i)
    {
        const auto& later = stepAt (index + i);

        if (later.run != step.run)
            break;

        if (later.candidate)
        {
            goesOn = true;
            loud = later.runLoud;
            peakDb = later.runPeakDb;
        }
    }

    const double stepsPerSecond = sampleRate / stepLength;

    if (! goesOn
        || loud < (int) std::lround (shortestBreathSeconds.at (sensitivity) * stepsPerSecond)
        || peakDb < step.roomDb + marginDb.at (sensitivity))
        return;

    // Right after the voice: the end of a word. Past that, the reduction comes in gently.
    const float afterWord = (float) (afterWordSeconds.at (sensitivity) * stepsPerSecond);
    float weight = juce::jlimit (0.0f, 1.0f, ((float) step.sinceVoice - afterWord) / (float) fadeSteps);

    // Right before a note: nothing in its last moments, and nothing that
    // is its consonant - a noise that swelled on the way to the note, or
    // one that is still there when the note starts.
    const int before = juce::jmin (lookSteps, (int) std::lround (beforeNoteSeconds.at (sensitivity) * stepsPerSecond));

    for (int i = 1; i <= before; ++i)
        if (stepAt (index + i).voiced)
        {
            const std::int64_t note = index + i;
            float justBefore = 0.0f;

            for (std::int64_t j = note - touchFirstSteps; j <= note - touchLastSteps; ++j)
                justBefore += energyAt (j);

            justBefore /= (float) (touchFirstSteps - touchLastSteps + 1);

            if (i <= nearNoteSteps
                || (step.lastBump >= 0 && step.lastBump >= note - before)
                || toDb (justBefore) >= step.runMeanDb - touchDb)
                weight = 0.0f;

            break;
        }

    // Nearly as loud as the singing: less and less of a breath, so that
    // nothing switches where it stops being one.
    weight *= juce::jlimit (0.0f, 1.0f, (step.voiceDb - underVoiceDb - step.levelDb) / almostVoiceDb);

    step.weight = weight;
    step.underVoice = step.levelDb - step.voiceDb;
    step.aboveRoom = juce::jmax (0.0f, step.levelDb - step.roomDb);
}

//==============================================================================
/** The reduction decided for the middle of a step, in dB, with Quantité where it is now. */
float BreathControl::knot (std::int64_t index) const noexcept
{
    if (index < 0 || index > decidedUpTo || index <= stepCount - stepMemory)
        return 0.0f;

    const auto& step = stepAt (index);

    if (! (step.weight > 0.0f))
        return 0.0f;

    // Down to the ceiling, never under the room.
    return step.weight * juce::jlimit (0.0f, maxReductionDb, juce::jmin (step.underVoice + drop, step.aboveRoom));
}

void BreathControl::process (const float* input, float* output, int numChannels) noexcept
{
    const int channels = juce::jmin (numChannels, maxChannels);

    if (! juce::exactlyEqual (depth, settings.amount))
    {
        depth = towards (depth, settings.amount, depthStep);
        drop = fullDropDb * depth * std::sqrt (depth);
    }

    onMix = towards (onMix, settings.on ? 1.0f : 0.0f, onStep);
    listenMix = towards (listenMix, settings.on && settings.listen ? 1.0f : 0.0f, listenStep);

    // The sample played now was heard `foresight` ago. Between the middles
    // of two steps, the reduction goes in a straight line.
    const std::int64_t played = heard - 1 - foresight;
    float reduction = 0.0f;

    if (played >= 0)
    {
        const std::int64_t pastFirstMiddle = played - stepLength / 2;
        const std::int64_t index = floorDivide (pastFirstMiddle, stepLength);

        if (index != knotStep || ! juce::exactlyEqual (drop, knotDrop))
        {
            knotHere = knot (index);
            knotNext = knot (index + 1);
            knotStep = index;
            knotDrop = drop;
        }

        if (knotHere > 0.0f || knotNext > 0.0f)
            reduction = knotHere + (knotNext - knotHere) * (float) (pastFirstMiddle - index * stepLength) / (float) stepLength;
    }

    shownReductionDb = reduction * onMix;

    const bool untouched = (juce::exactlyEqual (reduction, 0.0f) || juce::exactlyEqual (onMix, 0.0f))
                        && juce::exactlyEqual (listenMix, 0.0f);
    const float gain = untouched ? 1.0f : std::exp (reduction * -0.115129255f); // 10 ^ (-dB / 20)

    for (int ch = 0; ch < channels; ++ch)
    {
        const float x = input[ch];

        if (untouched)
        {
            output[ch] = x;
            continue;
        }

        const float taken = onMix * (x - x * gain);
        const float left = x - taken;
        output[ch] = left + listenMix * (taken - left);
    }

    for (int ch = channels; ch < numChannels; ++ch)
        output[ch] = input[ch];
}
