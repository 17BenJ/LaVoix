#include "dsp/VoiceAnalyzer.h"
#include "support/CleanBench.h"
#include "support/Measure.h"
#include "support/Noises.h"
#include "support/VoiceSynth.h"
#include "TestHelpers.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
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

//==============================================================================
namespace
{
/** The share of a sound's energy that lies between two frequencies. */
double shareBetween (const juce::AudioBuffer<float>& sound, double lowHz, double highHz)
{
    const float* x = sound.getReadPointer (0);
    const int length = sound.getNumSamples();
    const double band = bandLevelDb (x, length, sampleRate, lowHz, highHz);
    const double all = bandLevelDb (x, length, sampleRate, 0.0, sampleRate);
    return std::pow (10.0, (band - all) / 10.0);
}
} // namespace

TEST_CASE ("le pop de synthèse est grave et bref", "[support][noises]")
{
    const auto pop = synthPop (sampleRate, 0.05, 40.0, 120.0, 0.6f);
    REQUIRE (pop.getNumChannels() == 1);
    REQUIRE (pop.getNumSamples() == 2400);
    CHECK (pop.getMagnitude (0, 2400) == Approx (0.6f).margin (0.001));
    CHECK (shareBetween (pop, 0.0, 200.0) >= 0.9);

    // It swells and dies away: nothing at either end, the most in the middle.
    CHECK (pop.getMagnitude (0, 48) <= 0.02f);
    CHECK (pop.getMagnitude (2352, 48) <= 0.02f);
    const double middle = levelDb (pop.getReadPointer (0, 600), 1200) + 10.0 * std::log10 (1200.0);
    const double all = levelDb (pop.getReadPointer (0), 2400) + 10.0 * std::log10 (2400.0);
    CHECK (middle - all >= 10.0 * std::log10 (0.6)); // most of its energy in its middle half

    // Another seed, another pop.
    CHECK_FALSE (identical (pop, 0, synthPop (sampleRate, 0.05, 40.0, 120.0, 0.6f, 2u), 0));
}

TEST_CASE ("le souffle de synthèse n'est ni une note ni un s", "[support][noises]")
{
    const auto breath = synthBreath (sampleRate, 0.4, 0.1f);
    const int length = breath.getNumSamples();
    REQUIRE (length == 19200);
    CHECK (breath.getMagnitude (0, length) == Approx (0.1f).margin (0.001));
    CHECK (shareBetween (breath, 4500.0, sampleRate) < 0.1);
    CHECK (shareBetween (breath, 300.0, 3500.0) > 0.7);

    // Loudest between 30 and 50 % of its length: the loudest 50 ms.
    double loudest = -1000.0;
    int loudestCentre = 0;

    for (int start = 0; start + 2400 <= length; start += 240)
    {
        const double level = levelDb (breath.getReadPointer (0, start), 2400);

        if (level > loudest)
        {
            loudest = level;
            loudestCentre = start + 1200;
        }
    }

    CHECK (loudestCentre >= (int) (0.30 * length));
    CHECK (loudestCentre <= (int) (0.50 * length));

    // The analysis hears no note in it, and hardly any "s".
    VoiceAnalyzer analyzer;
    analyzer.prepare (sampleRate);
    std::int64_t seen = 0;
    int voicedFrames = 0;
    double sibilance = 0.0;

    for (int i = 0; i < length; ++i)
    {
        analyzer.push (breath.getSample (0, i));
        sibilance += analyzer.getSibilance();

        if (analyzer.getFrameCount() != seen)
        {
            seen = analyzer.getFrameCount();
            voicedFrames += analyzer.getFrameAt (analyzer.getNewestFrameTime()).voiced ? 1 : 0;
        }
    }

    CHECK (voicedFrames == 0);
    CHECK (sibilance / length < 0.3);
}

TEST_CASE ("le clic de synthèse est bref et médium-aigu", "[support][noises]")
{
    const auto click = synthClick (sampleRate, 0.002, 3000.0, 0.3f);
    REQUIRE (click.getNumSamples() == 96);
    CHECK (click.getMagnitude (0, 96) == Approx (0.3f).margin (0.001));
    CHECK (std::abs (click.getSample (0, 0)) <= 0.01f);
    CHECK (std::abs (click.getSample (0, 95)) <= 0.01f);

    // Among silence, so that the measure has room.
    juce::AudioBuffer<float> around (1, 4096);
    around.clear();
    mixIn (around, click, 0.04, sampleRate);
    CHECK (shareBetween (around, 1500.0, 6000.0) >= 0.9);
    CHECK (juce::exactlyEqual (around.getMagnitude (0, 0, 1920), 0.0f));
    CHECK (juce::exactlyEqual (around.getMagnitude (0, 1920 + 96, 4096 - 1920 - 96), 0.0f));
}

TEST_CASE ("mixIn ajoute un son à sa place, sans déborder", "[support][noises]")
{
    juce::AudioBuffer<float> whole (2, 1000);

    for (int ch = 0; ch < 2; ++ch)
        juce::FloatVectorOperations::fill (whole.getWritePointer (ch), 0.1f, 1000);

    juce::AudioBuffer<float> part (1, 100);
    juce::FloatVectorOperations::fill (part.getWritePointer (0), 0.5f, 100);

    mixIn (whole, part, 480.0 / sampleRate, sampleRate);

    for (int ch = 0; ch < 2; ++ch)
    {
        CHECK (whole.getSample (ch, 479) == Approx (0.1f));
        CHECK (whole.getSample (ch, 480) == Approx (0.6f));
        CHECK (whole.getSample (ch, 579) == Approx (0.6f));
        CHECK (whole.getSample (ch, 580) == Approx (0.1f));
    }

    // Past the end, or before the start: only what fits is added.
    mixIn (whole, part, 950.0 / sampleRate, sampleRate);
    CHECK (whole.getSample (0, 999) == Approx (0.6f));
    mixIn (whole, part, -50.0 / sampleRate, sampleRate);
    CHECK (whole.getSample (0, 0) == Approx (0.6f));
    CHECK (whole.getSample (0, 49) == Approx (0.6f));
    CHECK (whole.getSample (0, 50) == Approx (0.1f));
    mixIn (whole, part, 10.0, sampleRate);
    mixIn (whole, part, -10.0, sampleRate);
}

namespace
{
/** A module that marks what it is given: hears the newest sample, and gives
    the sound back with the time it was played at added to it. */
struct Marker
{
    void hear (float mono, const VoiceAnalyzer& analyzer) noexcept
    {
        heard += mono;
        lastHeardAt = analyzer.getSampleCount() - 1;
    }

    void process (const float* in, float* out, int channels) noexcept
    {
        for (int ch = 0; ch < channels; ++ch)
            out[ch] = in[ch] + 1000.0f;

        ++processed;
        heardWhenFirstProcessed = processed == 1 ? lastHeardAt : heardWhenFirstProcessed;
    }

    float heard = 0.0f;
    std::int64_t lastHeardAt = -1, heardWhenFirstProcessed = -1;
    int processed = 0;
};

/** A module that gives the sound back a little late, as one that needs to
    see a few samples further does. */
struct LateMarker
{
    static constexpr int delay = 5;

    int getDelaySamples() const noexcept { return delay; }

    void hear (float, const VoiceAnalyzer& analyzer) noexcept { lastHeardAt = analyzer.getSampleCount() - 1; }

    void process (const float* in, float* out, int channels) noexcept
    {
        for (int ch = 0; ch < channels; ++ch)
        {
            out[ch] = kept[(size_t) ch][(size_t) position] + 1000.0f;
            kept[(size_t) ch][(size_t) position] = in[ch];
        }

        position = (position + 1) % delay;
        ++processed;
        heardWhenFirstProcessed = processed == 1 ? lastHeardAt : heardWhenFirstProcessed;
    }

    std::array<std::array<float, delay>, 2> kept {};
    int position = 0, processed = 0;
    std::int64_t lastHeardAt = -1, heardWhenFirstProcessed = -1;
};

/** The same, asking for the analysis when it works on the sound. */
struct MarkerWithAnalysis
{
    void hear (float, const VoiceAnalyzer&) noexcept {}

    void process (const float* in, float* out, int channels, const VoiceAnalyzer& analyzer) noexcept
    {
        for (int ch = 0; ch < channels; ++ch)
            out[ch] = in[ch] + (float) analyzer.getSampleCount();
    }
};
} // namespace

TEST_CASE ("le banc d'essai fait attendre le son comme le plugin", "[support][noises]")
{
    const int foresight = foresightFor (sampleRate);
    CHECK (foresight == 7424);
    CHECK (foresightFor (44100.0) == 6726);

    juce::AudioBuffer<float> input (2, 1000);

    for (int i = 0; i < 1000; ++i)
    {
        input.setSample (0, i, 0.001f * (float) i);
        input.setSample (1, i, -0.001f * (float) i);
    }

    // The output is lined up with the input, and each sample is worked on
    // `foresight` after it was heard.
    Marker marker;
    std::vector<std::int64_t> times;
    const auto out = runCleaner (marker, input, sampleRate, [&times] (std::int64_t time) { times.push_back (time); });

    REQUIRE (out.getNumChannels() == 2);
    REQUIRE (out.getNumSamples() == 1000);
    CHECK (out.getSample (0, 0) == Approx (1000.0f));
    CHECK (out.getSample (0, 999) == Approx (1000.999f));
    CHECK (out.getSample (1, 999) == Approx (999.001f));
    CHECK (marker.processed == 1000);
    CHECK (marker.heardWhenFirstProcessed == foresight);
    CHECK (marker.heard == Approx (0.0f).margin (1.0e-3)); // the mono sum of two opposed channels
    REQUIRE (times.size() == (size_t) (1000 + foresight));
    CHECK (times.front() == 0);
    CHECK (times.back() == 999 + foresight);

    // A module that keeps the sound for a few samples is handed it that much
    // sooner: what it gives back is lined up all the same.
    LateMarker late;
    const auto lateOut = runCleaner (late, input, sampleRate);
    CHECK (lateOut.getSample (0, 0) == Approx (1000.0f));
    CHECK (lateOut.getSample (0, 999) == Approx (1000.999f));
    CHECK (lateOut.getSample (1, 999) == Approx (999.001f));
    CHECK (late.heardWhenFirstProcessed == foresight - LateMarker::delay);

    // A module that asks for the analysis gets it, as it is when the sound is played.
    MarkerWithAnalysis withAnalysis;
    juce::AudioBuffer<float> silence (1, 10);
    silence.clear();
    const auto counted = runCleaner (withAnalysis, silence, sampleRate);
    CHECK (counted.getSample (0, 0) == Approx ((float) (foresight + 1)));
    CHECK (counted.getSample (0, 9) == Approx ((float) (foresight + 10)));
}
