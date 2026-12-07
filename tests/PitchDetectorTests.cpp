#include "dsp/Decimator.h"
#include "dsp/PitchDetector.h"
#include "dsp/Timing.h"
#include "support/Measure.h"
#include "support/VoiceSynth.h"
#include "TestHelpers.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

using Catch::Approx;
using namespace testing;

namespace
{
constexpr double twoPi = juce::MathConstants<double>::twoPi;

/** The plugin's own route from sound to note: decimate, then analyse the
    window that sits in the middle of the signal. */
struct Bench
{
    explicit Bench (double sampleRate)
    {
        decimator.prepare (sampleRate);
        detector.prepare (decimator.getOutputRate());
    }

    std::vector<float> decimate (const float* x, int length)
    {
        decimator.reset();
        std::vector<float> out;
        float value = 0.0f;

        for (int i = 0; i < length; ++i)
            if (decimator.push (x[i], value))
                out.push_back (value);

        return out;
    }

    PitchDetector::Result analyse (const juce::AudioBuffer<float>& signal, float previousHz = 0.0f)
    {
        const auto slow = decimate (signal.getReadPointer (0), signal.getNumSamples());
        const int window = detector.getWindowSize();
        REQUIRE ((int) slow.size() >= window);
        return detector.analyse (slow.data() + (slow.size() - (size_t) window) / 2, previousHz);
    }

    Decimator decimator;
    PitchDetector detector;
};

juce::AudioBuffer<float> voiceAt (double sampleRate, double hz, double seconds = 0.25)
{
    VoiceSpec spec;
    spec.sampleRate = sampleRate;
    spec.midiNote = [hz] (double) { return hzToMidi (hz); };
    return synthVoice (spec, (int) (sampleRate * seconds));
}

juce::AudioBuffer<float> sineAt (double sampleRate, double hz, float amplitude, int length)
{
    juce::AudioBuffer<float> buffer (1, length);

    for (int i = 0; i < length; ++i)
        buffer.setSample (0, i, amplitude * (float) std::sin (twoPi * hz * i / sampleRate));

    return buffer;
}

double levelOf (const std::vector<float>& x, size_t from)
{
    return levelDb (x.data() + from, (int) (x.size() - from));
}
} // namespace

TEST_CASE ("retards annoncés", "[pitch]")
{
    // The de-esser and the pitch engine: 45 ms, as at stage 2.
    CHECK (timing::engineLatencySamples (44100.0) == 1985);
    CHECK (timing::engineLatencySamples (48000.0) == 2160);
    CHECK (timing::engineLatencySamples (96000.0) == 4320);
    CHECK (timing::engineLatencySamples (192000.0) == 8640);
    // The whole plugin: 200 ms.
    CHECK (timing::pluginLatencySamples (44100.0) == 8820);
    CHECK (timing::pluginLatencySamples (48000.0) == 9600);
    CHECK (timing::pluginLatencySamples (96000.0) == 19200);
    CHECK (timing::pluginLatencySamples (192000.0) == 38400);
    CHECK (timing::deEsserLookaheadSamples (48000.0) == 240);
    CHECK (timing::deEsserLookaheadSamples (44100.0) == 221);
}

TEST_CASE ("facteur de décimation selon la fréquence", "[decimator]")
{
    const std::pair<double, int> expected[] = { { 44100.0, 2 }, { 48000.0, 2 }, { 88200.0, 4 }, { 96000.0, 4 },
                                                { 176400.0, 8 }, { 192000.0, 8 }, { 32000.0, 1 }, { 22050.0, 1 },
                                                { 384000.0, 16 } };

    for (const auto& [sampleRate, factor] : expected)
    {
        Decimator decimator;
        decimator.prepare (sampleRate);

        INFO ("fréquence " << sampleRate);
        CHECK (decimator.getFactor() == factor);
        CHECK (decimator.getOutputRate() == Approx (sampleRate / factor));
        CHECK (decimator.getDelaySamples() == 6 * factor);
    }
}

TEST_CASE ("le décimateur laisse passer le grave et rejette ce qui se replierait", "[decimator]")
{
    for (double sampleRate : { 48000.0, 192000.0 })
    {
        Bench bench (sampleRate);
        const double slowRate = bench.decimator.getOutputRate();
        const int length = (int) (sampleRate * 0.2);
        INFO ("fréquence " << sampleRate);

        const auto passed = bench.decimate (sineAt (sampleRate, 500.0, 0.5f, length).getReadPointer (0), length);
        const double passedDb = levelOf (passed, 200);
        CHECK (passedDb == Approx (-9.03).margin (1.0));

        for (double landsOn : { 500.0, 2000.0, 5000.0 })
        {
            const auto folded = bench.decimate (sineAt (sampleRate, slowRate - landsOn, 0.5f, length).getReadPointer (0),
                                                length);
            INFO ("repli sur " << landsOn << " Hz");
            CHECK (levelOf (folded, 200) <= passedDb - 50.0);
        }
    }
}

TEST_CASE ("une impulsion ressort au retard annoncé", "[decimator]")
{
    for (double sampleRate : { 44100.0, 96000.0, 192000.0 })
    {
        Bench bench (sampleRate);
        const int factor = bench.decimator.getFactor();
        std::vector<float> impulse ((size_t) (400 * factor), 0.0f);
        impulse[(size_t) (100 * factor)] = 1.0f;

        const auto out = bench.decimate (impulse.data(), (int) impulse.size());
        size_t peak = 0;

        for (size_t i = 0; i < out.size(); ++i)
            if (std::abs (out[i]) > std::abs (out[peak]))
                peak = i;

        INFO ("fréquence " << sampleRate);
        CHECK ((int) peak == (100 * factor + bench.decimator.getDelaySamples()) / factor);
    }
}

TEST_CASE ("la fenêtre d'analyse dure 40 ms", "[pitch]")
{
    PitchDetector detector;
    detector.prepare (24000.0);
    CHECK (detector.getWindowSize() == 960);
    detector.prepare (22050.0);
    CHECK (detector.getWindowSize() == 882);
}

TEST_CASE ("voyelle tenue : note juste à 3 cents près sur toute la plage", "[pitch]")
{
    for (double sampleRate : { 44100.0, 48000.0 })
    {
        Bench bench (sampleRate);
        std::vector<double> notes;

        for (int midi = 35; midi <= 84; midi += 3)
            notes.push_back (midiToHz (midi));

        notes.push_back (1100.0);

        for (double hz : notes)
        {
            const auto result = bench.analyse (voiceAt (sampleRate, hz));
            INFO ("fréquence " << sampleRate << ", note " << hz << " Hz, trouvée " << result.frequencyHz);
            REQUIRE (result.frequencyHz > 0.0f);
            CHECK (std::abs (centsBetween (result.frequencyHz, hz)) <= 3.0);
            CHECK (result.clarity >= 0.9f);
        }
    }
}

TEST_CASE ("sinusoïde pure", "[pitch]")
{
    Bench bench (48000.0);

    for (double hz : { 60.0, 110.0, 440.0, 1100.0 })
    {
        const auto result = bench.analyse (sineAt (48000.0, hz, 0.3f, 12000));
        INFO ("note " << hz << " Hz, trouvée " << result.frequencyHz);
        REQUIRE (result.frequencyHz > 0.0f);
        CHECK (std::abs (centsBetween (result.frequencyHz, hz)) <= 3.0);
    }
}

TEST_CASE ("fondamentale absente : la note reste la bonne", "[pitch]")
{
    constexpr double sampleRate = 48000.0;
    juce::AudioBuffer<float> buffer (1, 12000);
    buffer.clear();

    for (int harmonic = 2; harmonic <= 8; ++harmonic)
        for (int i = 0; i < buffer.getNumSamples(); ++i)
            buffer.addSample (0, i, 0.05f * (float) std::cos (twoPi * 150.0 * harmonic * i / sampleRate));

    Bench bench (sampleRate);
    const auto result = bench.analyse (buffer);
    REQUIRE (result.frequencyHz > 0.0f);
    CHECK (std::abs (centsBetween (result.frequencyHz, 150.0)) <= 3.0);
}

TEST_CASE ("bruit et silence ne sont pas des notes", "[pitch]")
{
    Bench bench (48000.0);

    const auto noise = bench.analyse (makeNoise (1, 12000, 21u));
    CHECK (noise.clarity < 0.5f);

    juce::AudioBuffer<float> silence (1, 12000);
    silence.clear();
    const auto nothing = bench.analyse (silence);
    CHECK (juce::exactlyEqual (nothing.frequencyHz, 0.0f));
    CHECK (juce::exactlyEqual (nothing.clarity, 0.0f));
}

TEST_CASE ("la note trouvée ne dépend pas du niveau", "[pitch]")
{
    Bench bench (48000.0);
    auto voice = voiceAt (48000.0, 196.0);
    const auto loud = bench.analyse (voice);

    voice.applyGain (juce::Decibels::decibelsToGain (-50.0f));
    const auto quiet = bench.analyse (voice);

    REQUIRE (loud.frequencyHz > 0.0f);
    REQUIRE (quiet.frequencyHz > 0.0f);
    CHECK (std::abs (centsBetween (quiet.frequencyHz, loud.frequencyHz)) <= 1.0);
    CHECK (quiet.clarity == Approx (loud.clarity).margin (0.01));
}

TEST_CASE ("pas de saut d'octave quand un cycle sur deux faiblit", "[pitch]")
{
    // Every other cycle 40 % weaker: taken alone, the window repeats best
    // every two cycles, an octave below what is being sung.
    constexpr double sampleRate = 48000.0;
    VoiceSpec spec;
    spec.midiNote = [] (double) { return 57.0; };
    spec.gain = [] (double seconds) { return ((int) std::floor (seconds * 220.0 + 0.5)) % 2 == 0 ? 1.0 : 0.6; };
    const auto rough = synthVoice (spec, 12000);

    Bench bench (sampleRate);

    const auto alone = bench.analyse (rough);
    REQUIRE (alone.frequencyHz > 0.0f);
    CHECK (std::abs (centsBetween (alone.frequencyHz, 110.0)) <= 10.0);

    const auto following = bench.analyse (rough, 220.0f);
    REQUIRE (following.frequencyHz > 0.0f);
    CHECK (std::abs (centsBetween (following.frequencyHz, 220.0)) <= 10.0);
}

TEST_CASE ("la note précédente ne retient pas une vraie octave plus basse", "[pitch]")
{
    Bench bench (48000.0);
    const auto result = bench.analyse (voiceAt (48000.0, 110.0), 220.0f);
    REQUIRE (result.frequencyHz > 0.0f);
    CHECK (std::abs (centsBetween (result.frequencyHz, 110.0)) <= 3.0);
}
