#include "VoiceStack.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <cmath>

namespace
{
// How much later than the voice itself each extra voice comes out: a few
// milliseconds, all different, so that no two voices move as one.
constexpr double harmonyDelays[VoiceStack::numHarmonies] = { 0.009, 0.014, 0.006 };
constexpr double doublerDelays[2] = { 0.012, 0.019 };

// Where the harmonies stand at full width: left, right, centre.
constexpr float harmonyPans[VoiceStack::numHarmonies] = { -1.0f, 1.0f, 0.0f };

// A voice quieter than this is not sung at all.
constexpr float silence = 1.0e-6f;

// A harmony brought an octave nearer goes back once the note asked for is
// this far inside the engine's reach: a semitone.
constexpr float reachMargin = 1.0594631f;

float clean (float value, float low, float high, float fallback) noexcept
{
    return std::isfinite (value) ? juce::jlimit (low, high, value) : fallback;
}

/** What a level knob does to a voice: half-way up is about 9 dB down. */
float gainOf (float level) noexcept
{
    return level * std::sqrt (level);
}
} // namespace

bool VoiceStack::Settings::operator== (const Settings& other) const noexcept
{
    for (size_t i = 0; i < (size_t) numHarmonies; ++i)
        if (harmonyInterval[i] != other.harmonyInterval[i] || ! juce::exactlyEqual (harmonyLevel[i], other.harmonyLevel[i]))
            return false;

    return harmonyOn == other.harmonyOn && doublerOn == other.doublerOn
        && juce::exactlyEqual (harmonyWidth, other.harmonyWidth)
        && juce::exactlyEqual (doublerAmount, other.doublerAmount)
        && juce::exactlyEqual (doublerDetuneCents, other.doublerDetuneCents)
        && juce::exactlyEqual (doublerWidth, other.doublerWidth);
}

bool VoiceStack::Glide::move (float byAtMost) noexcept
{
    if (juce::exactlyEqual (now, target))
        return false;

    now = now < target ? juce::jmin (target, now + byAtMost) : juce::jmax (target, now - byAtMost);
    return true;
}

template <typename Function>
void VoiceStack::forEachGlide (Function&& function) noexcept
{
    // Each with the range it covers in one fade.
    function (harmonyMix, 1.0f);
    function (doublerMix, 1.0f);

    for (auto& level : harmonyLevel)
        function (level, 1.0f);

    function (harmonyWidth, 1.0f);
    function (doublerAmount, 1.0f);
    function (doublerWidth, 1.0f);
    function (doublerDetune, 30.0f);
}

void VoiceStack::prepare (double sampleRate, bool stereo)
{
    stereoOut = stereo;
    step = (float) (1.0 / juce::jmax (1.0, fadeSeconds * sampleRate));
    reset();
}

void VoiceStack::reset() noexcept
{
    snap = true;
    handed = false;
    octaveNearer.fill (0);
}

void VoiceStack::setSettings (const Settings& newSettings) noexcept
{
    settings = newSettings;

    for (auto& interval : settings.harmonyInterval)
        interval = juce::jlimit (0, scales::numIntervals - 1, interval);

    harmonyMix.target = settings.harmonyOn ? 1.0f : 0.0f;
    doublerMix.target = settings.doublerOn ? 1.0f : 0.0f;

    for (size_t i = 0; i < (size_t) numHarmonies; ++i)
        harmonyLevel[i].target = clean (settings.harmonyLevel[i], 0.0f, 1.0f, 0.0f);

    harmonyWidth.target = clean (settings.harmonyWidth, 0.0f, 1.0f, 0.0f);
    doublerAmount.target = clean (settings.doublerAmount, 0.0f, 1.0f, 0.0f);
    doublerWidth.target = clean (settings.doublerWidth, 0.0f, 1.0f, 0.0f);
    doublerDetune.target = clean (settings.doublerDetuneCents, 0.0f, maxDetuneCents, 0.0f);
}

PitchShifter::ExtraVoice VoiceStack::placed (float gain, float pan, double delaySeconds, bool notesOnly) const noexcept
{
    PitchShifter::ExtraVoice voice;
    voice.delaySeconds = (float) delaySeconds;
    voice.notesOnly = notesOnly;

    if (gain < silence)
        return voice;

    if (! stereoOut)
    {
        voice.left = gain;
        return voice;
    }

    // As loud wherever it stands; in the centre, the gain itself on each side.
    const float angle = juce::MathConstants<float>::pi * 0.25f * (1.0f + juce::jlimit (-1.0f, 1.0f, pan));
    const float left = gain * juce::MathConstants<float>::sqrt2 * std::cos (angle);
    const float right = gain * juce::MathConstants<float>::sqrt2 * std::sin (angle);
    voice.left = left < silence ? 0.0f : left;
    voice.right = right < silence ? 0.0f : right;
    return voice;
}

bool VoiceStack::advance (PitchShifter& shifter) noexcept
{
    bool moved = false;

    if (snap)
    {
        forEachGlide ([] (Glide& glide, float) { glide.now = glide.target; });
        snap = false;
        moved = true;
    }
    else
    {
        forEachGlide ([&moved, this] (Glide& glide, float range) { moved = glide.move (range * step) || moved; });
    }

    if (! moved && handed)
        return sounding;

    sounding = false;

    const auto hand = [&shifter, this] (int index, const PitchShifter::ExtraVoice& voice)
    {
        shifter.setExtraVoice (index, voice);
        sounding = sounding || voice.left > 0.0f || voice.right > 0.0f;
    };

    for (int i = 0; i < numHarmonies; ++i)
        hand (i, placed (gainOf (harmonyLevel[(size_t) i].now) * harmonyMix.now, harmonyPans[i] * harmonyWidth.now,
                         harmonyDelays[i], true));

    const float copy = gainOf (doublerAmount.now) * doublerMix.now;
    hand (numHarmonies, placed (copy, -doublerWidth.now, doublerDelays[0], false));
    hand (numHarmonies + 1, placed (copy, doublerWidth.now, doublerDelays[1], false));

    handed = true;
    return sounding;
}

void VoiceStack::ratiosFor (float aimedNote, scales::Mask scale, float leadRatio, float* ratios) noexcept
{
    // The harmonies: the note aimed at, moved by their interval inside the scale.
    const bool known = std::isfinite (aimedNote) && aimedNote >= 0.0f && aimedNote <= 127.0f;
    const int note = known ? (int) std::lround (aimedNote) : 0;

    for (int i = 0; i < numHarmonies; ++i)
    {
        int& nearer = octaveNearer[(size_t) i];

        if (! known)
        {
            nearer = 0;
            ratios[i] = leadRatio;
            continue;
        }

        const auto interval = (scales::Interval) settings.harmonyInterval[(size_t) i];
        const int harmony = scales::harmonyNote (note, interval, scale);
        const float asked = leadRatio * std::exp2 ((float) (harmony - note) / 12.0f);

        // An octave on top of a large correction is further than the engine
        // sings, and the engine would stop short, on a note of no scale. The
        // voice comes an octave nearer instead, and goes back only once the
        // note asked for is well within reach: a vibrato at the edge must not
        // make it jump.
        if (asked < PitchShifter::minExtraRatio)
            nearer = 1;
        else if (asked > PitchShifter::maxExtraRatio)
            nearer = -1;
        else if ((nearer > 0 && asked >= PitchShifter::minExtraRatio * reachMargin)
                 || (nearer < 0 && asked <= PitchShifter::maxExtraRatio / reachMargin))
            nearer = 0;

        ratios[i] = nearer > 0 ? asked * 2.0f : (nearer < 0 ? asked * 0.5f : asked);
    }

    // The doubler: one copy flat, one sharp, by as much.
    const float apart = std::exp2 (doublerDetune.now / 1200.0f);
    ratios[numHarmonies] = leadRatio / apart;
    ratios[numHarmonies + 1] = leadRatio * apart;
}
