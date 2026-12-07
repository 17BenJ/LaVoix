#include "support/Measure.h"
#include "support/VoiceSynth.h"
#include "TestHelpers.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using Catch::Approx;
using namespace testing;

namespace
{
constexpr double sampleRate = 48000.0;

VoiceSpec steadyVoice (double midiNote)
{
    VoiceSpec spec;
    spec.midiNote = [midiNote] (double) { return midiNote; };
    return spec;
}
} // namespace

TEST_CASE ("conversions entre notes et fréquences", "[support]")
{
    CHECK (midiToHz (69.0) == Approx (440.0));
    CHECK (midiToHz (57.0) == Approx (220.0));
    CHECK (hzToMidi (880.0) == Approx (81.0));
    CHECK (centsBetween (440.0 * std::pow (2.0, 1.0 / 12.0), 440.0) == Approx (100.0));
    CHECK (centsBetween (220.0, 440.0) == Approx (-1200.0));
}

TEST_CASE ("la voix de synthèse chante la note demandée, à la crête demandée", "[support]")
{
    const auto voice = synthVoice (steadyVoice (57.0), 24000);
    REQUIRE (voice.getNumChannels() == 1);
    REQUIRE (voice.getNumSamples() == 24000);

    const double measured = measureFrequency (voice.getReadPointer (0) + 4800, 14400, sampleRate, 220.0);
    CHECK (std::abs (centsBetween (measured, 220.0)) <= 0.5);
    CHECK (voice.getMagnitude (0, 24000) == Approx (0.25f).margin (0.001));
}

TEST_CASE ("une mesure de fréquence ne vaut que là où il y a un partiel", "[support]")
{
    const auto voice = synthVoice (steadyVoice (57.0), 48000);
    const float* x = voice.getReadPointer (0) + 4800;
    constexpr int length = 28800;

    CHECK (hasPartialNear (x, length, sampleRate, 220.0));
    CHECK (hasPartialNear (x, length, sampleRate, 220.0 * std::pow (2.0, 0.4 / 12.0))); // 40 cents away
    CHECK (hasPartialNear (x, length, sampleRate, 440.0));                              // its second harmonic

    // Nothing sings at these frequencies, where measureFrequency would
    // still answer with a figure close to the one it was given.
    CHECK_FALSE (hasPartialNear (x, length, sampleRate, 110.0));
    CHECK_FALSE (hasPartialNear (x, length, sampleRate, 220.0 * std::pow (2.0, 1.0 / 12.0)));
    CHECK_FALSE (hasPartialNear (x, length, sampleRate, 330.0));
    CHECK (std::abs (centsBetween (measureFrequency (x, length, sampleRate, 110.0), 110.0)) < 100.0);

    juce::AudioBuffer<float> nothing (1, length);
    nothing.clear();
    CHECK_FALSE (hasPartialNear (nothing.getReadPointer (0), length, sampleRate, 220.0));
}

TEST_CASE ("la mesure de fréquence suit un vibrato", "[support]")
{
    auto spec = steadyVoice (57.0);
    spec.midiNote = [] (double t) { return 57.0 + 0.5 * std::sin (2.0 * juce::MathConstants<double>::pi * 5.5 * t); };
    const auto voice = synthVoice (spec, 48000);

    constexpr int window = 1440, hop = 240;
    const auto track = trackFrequency (voice.getReadPointer (0), 48000, sampleRate, 220.0, window, hop);

    double sumSquares = 0.0;
    int count = 0;

    for (size_t i = 0; i < track.size(); ++i)
    {
        const double centreSeconds = ((double) i * hop + window * 0.5) / sampleRate;

        if (centreSeconds < 0.2 || centreSeconds > 0.8)
            continue;

        const double error = centsBetween (track[i], midiToHz (spec.midiNote (centreSeconds)));
        sumSquares += error * error;
        ++count;
    }

    REQUIRE (count > 50);
    CHECK (std::sqrt (sumSquares / count) <= 3.0);
}

TEST_CASE ("la voix de synthèse a le timbre d'une voyelle", "[support]")
{
    const auto voice = synthVoice (steadyVoice (45.0), 48000);
    const float* x = voice.getReadPointer (0);

    // The first formant (700 Hz) stands well above the dip that follows the second.
    CHECK (bandLevelDb (x + 8000, 32768, sampleRate, 600.0, 800.0)
           >= bandLevelDb (x + 8000, 32768, sampleRate, 1500.0, 2200.0) + 6.0);
}

TEST_CASE ("le niveau par bande d'une sinusoïde connue", "[support]")
{
    std::vector<float> sine (32768);

    for (size_t i = 0; i < sine.size(); ++i)
        sine[i] = 0.5f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 1000.0 * (double) i / sampleRate);

    CHECK (levelDb (sine.data(), (int) sine.size()) == Approx (-9.03).margin (0.05));
    CHECK (bandLevelDb (sine.data(), (int) sine.size(), sampleRate, 900.0, 1100.0) == Approx (-9.03).margin (0.1));
    CHECK (bandLevelDb (sine.data(), (int) sine.size(), sampleRate, 3000.0, 6000.0) < -80.0);

    const std::vector<float> silence (1024, 0.0f);
    CHECK (levelDb (silence.data(), 1024) == Approx (-200.0));
}

TEST_CASE ("la sifflante de synthèse est aiguë", "[support]")
{
    const auto sibilant = synthSibilant (sampleRate, 4800, 6500.0, 0.2f, 3u);
    const float* x = sibilant.getReadPointer (0);

    CHECK (sibilant.getMagnitude (0, 4800) == Approx (0.2f).margin (0.001));

    const double inBand = bandLevelDb (x, 4800, sampleRate, 4000.0, 10000.0);
    const double total = bandLevelDb (x, 4800, sampleRate, 0.0, 24000.0);
    CHECK (inBand - total >= 10.0 * std::log10 (0.9));
}

TEST_CASE ("le train d'impulsions, régulier ou non", "[support]")
{
    const auto regular = synthPulses (sampleRate, 48000, 110.0, 0.0, 5u);
    const double measured = measureFrequency (regular.getReadPointer (0) + 4800, 38400, sampleRate, 110.0);
    CHECK (std::abs (centsBetween (measured, 110.0)) <= 2.0);

    const auto irregular = synthPulses (sampleRate, 48000, 110.0, 0.15, 5u);
    const double level = levelDb (irregular.getReadPointer (0), 48000);
    CHECK (std::isfinite (level));
    CHECK (level > -60.0);
    CHECK (level < 0.0);
}

TEST_CASE ("la mesure de retard retrouve un décalage connu", "[support]")
{
    const auto noise = makeNoise (1, 20000, 9u);
    const auto late = delayed (noise, 1234);

    REQUIRE (late.getNumSamples() == 20000);
    CHECK (juce::exactlyEqual (late.getSample (0, 1233), 0.0f));
    CHECK (juce::exactlyEqual (late.getSample (0, 1234), noise.getSample (0, 0)));
    CHECK (measureDelay (noise.getReadPointer (0), late.getReadPointer (0), 20000, 4000) == 1234);
}

TEST_CASE ("l'écart entre deux signaux", "[support]")
{
    const auto noise = makeNoise (1, 1000, 2u);
    auto other = noise;

    CHECK (maxDifferenceDb (noise, other, 0, 1000) == Approx (-200.0));

    other.setSample (0, 500, noise.getSample (0, 500) + 0.001f);
    CHECK (maxDifferenceDb (noise, other, 0, 1000) == Approx (-60.0).margin (0.1));
    CHECK (maxDifferenceDb (noise, other, 0, 400) == Approx (-200.0));
}

TEST_CASE ("ce qui n'est pas harmonique : presque rien dans une voyelle, tout dans un bruit", "[support]")
{
    const auto voice = synthVoice (steadyVoice (57.0), 48000);
    CHECK (offHarmonicDb (voice.getReadPointer (0) + 8000, 32768, sampleRate, 220.0, 6000.0) < -40.0);

    const auto noise = makeNoise (1, 40000, 4u);
    CHECK (offHarmonicDb (noise.getReadPointer (0), 32768, sampleRate, 220.0, 6000.0) > -3.0);
}
