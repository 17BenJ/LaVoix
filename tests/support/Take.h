#pragma once

#include "Measure.h"
#include "Noises.h"
#include "Phrases.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <cmath>

/** A sung take with everything the cleaners are for, and what it is made
    of. Mono, at 48 kHz. */
namespace testing
{
namespace detail
{
inline constexpr double takeRate = 48000.0;

inline int takeSamples (double seconds)
{
    return (int) std::lround (seconds * takeRate);
}
} // namespace detail

inline void softenEdges (juce::AudioBuffer<float>& sound, double seconds = 0.01)
{
    const int length = detail::takeSamples (seconds);
    sound.applyGainRamp (0, length, 0.0f, 1.0f);
    sound.applyGainRamp (sound.getNumSamples() - length, length, 1.0f, 0.0f);
}

/** The noise of a room, at this level (RMS). */
inline void addRoom (juce::AudioBuffer<float>& sound, float levelDbfs, juce::int64 seed = 91)
{
    juce::Random random (seed);
    const float gain = juce::Decibels::decibelsToGain (levelDbfs) * std::sqrt (3.0f); // uniform noise: RMS = peak / sqrt (3)

    for (int i = 0; i < sound.getNumSamples(); ++i)
        sound.addSample (0, i, gain * (2.0f * random.nextFloat() - 1.0f));
}

inline juce::AudioBuffer<float> quiet (double seconds)
{
    juce::AudioBuffer<float> sound (1, detail::takeSamples (seconds));
    sound.clear();
    return sound;
}

/** A breath `belowDb` under a sung "a", as loud as the tests sing it. */
inline juce::AudioBuffer<float> breathUnderTheVoice (double seconds, double belowDb = 20.0, juce::uint32 seed = 1)
{
    const auto voice = heldNote (57.0, 0.5);
    auto breath = synthBreath (detail::takeRate, seconds, 0.25f, seed);
    breath.applyGain (juce::Decibels::decibelsToGain ((float) (levelDb (voice.getReadPointer (0), voice.getNumSamples()) - belowDb
                                                                 - levelDb (breath.getReadPointer (0), breath.getNumSamples()))));
    return breath;
}

/** The demonstration phrase with a pop right before its first note, then a
    breath in a silence, a held note with a click on it, and a click alone.
    All in a quiet room. */
struct Take
{
    static constexpr double phraseAt = 0.30;
    static constexpr double popAt = 0.34, popLength = 0.05; // the first note starts at 0.40
    static constexpr double breathAt = 6.70, breathLength = 0.40;
    static constexpr double noteAt = 7.50, noteLength = 0.80;
    static constexpr double clickOnNoteAt = 7.90, clickAloneAt = 8.70, clickLength = 0.004;
    static constexpr double length = 9.20;

    /** Another take: a breath, the first word 0.6 s after it begins, and
        the room heard from the very first sample. */
    static constexpr double leadingBreathAt = 0.30, firstWordAt = 0.90, wordsEndAt = 6.70;
    static Take withLeadingBreath (float roomDbfs = -60.0f);

    juce::AudioBuffer<float> sound; // one channel; `length`, then the time for all of it to come out
};

inline Take makeTake()
{
    constexpr double rate = detail::takeRate;

    Take take;
    take.sound = quiet (Take::length + 0.3);
    mixIn (take.sound, demoPhrase(), Take::phraseAt, rate);

    auto note = heldNote (57.0, Take::noteLength);
    softenEdges (note);
    mixIn (take.sound, note, Take::noteAt, rate);
    addRoom (take.sound, -80.0f);

    mixIn (take.sound, synthPop (rate, Take::popLength, 40.0, 120.0, 0.5f), Take::popAt, rate);
    mixIn (take.sound, breathUnderTheVoice (Take::breathLength), Take::breathAt, rate);
    mixIn (take.sound, synthClick (rate, Take::clickLength, 4500.0, 0.2f), Take::clickOnNoteAt, rate);
    mixIn (take.sound, synthClick (rate, Take::clickLength, 3000.0, 0.2f, 2), Take::clickAloneAt, rate);
    return take;
}

inline Take Take::withLeadingBreath (float roomDbfs)
{
    constexpr double rate = detail::takeRate;

    // The phrase's first note starts a tenth of a second into it.
    Take take;
    take.sound = quiet (wordsEndAt + 0.5);
    mixIn (take.sound, demoPhrase(), firstWordAt - 0.10, rate);
    addRoom (take.sound, roomDbfs);
    mixIn (take.sound, breathUnderTheVoice (breathLength), leadingBreathAt, rate);
    return take;
}
} // namespace testing
