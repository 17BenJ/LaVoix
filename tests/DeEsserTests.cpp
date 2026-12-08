#include "dsp/DeEsser.h"
#include "dsp/Timing.h"
#include "dsp/VoiceAnalyzer.h"
#include "support/Measure.h"
#include "support/VoiceSynth.h"
#include "TestHelpers.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <functional>
#include <vector>

using Catch::Approx;
using namespace testing;

namespace
{
constexpr double sampleRate = 48000.0;

int at (double seconds, double rate = sampleRate)
{
    return (int) std::lround (seconds * rate);
}

juce::AudioBuffer<float> vowel (double rate, double seconds, float breath = 0.0f)
{
    VoiceSpec spec;
    spec.sampleRate = rate;
    spec.midiNote = [] (double) { return 57.0; };
    spec.breath = breath;
    return synthVoice (spec, at (seconds, rate));
}

/** 1.2 s of a held "a" on La; from 0.5 to 0.7 s an "s" about as loud as the
    vowel sounds over it. */
juce::AudioBuffer<float> phrase (double rate = sampleRate)
{
    auto voice = vowel (rate, 1.2);
    const auto sibilant = synthSibilant (rate, at (0.2, rate), 6500.0, 0.4f, 7u);
    voice.addFrom (0, at (0.5, rate), sibilant, 0, 0, sibilant.getNumSamples());
    return voice;
}

juce::AudioBuffer<float> sine (double hz, float amplitude, int length)
{
    juce::AudioBuffer<float> buffer (1, length);

    for (int i = 0; i < length; ++i)
        buffer.setSample (0, i, amplitude * (float) std::sin (juce::MathConstants<double>::twoPi * hz * i / sampleRate));

    return buffer;
}

struct Pass
{
    juce::AudioBuffer<float> out;
    std::vector<float> reduction; // what the de-esser reported after each sample
    int delay = 0;
};

/** The signal through the plugin's own ears and the de-esser, one sample at
    a time. `beforeSample` may change the settings on the way. */
Pass deEss (const juce::AudioBuffer<float>& in, const DeEsser::Settings& settings, double rate = sampleRate,
            const std::function<void (int, DeEsser&)>& beforeSample = nullptr)
{
    const int channels = in.getNumChannels();

    VoiceAnalyzer analyzer;
    analyzer.prepare (rate);

    DeEsser deEsser;
    deEsser.prepare (rate, channels);
    deEsser.setSettings (settings);

    Pass pass;
    pass.delay = deEsser.getDelaySamples();
    pass.out.setSize (channels, in.getNumSamples());

    for (int i = 0; i < in.getNumSamples(); ++i)
    {
        if (beforeSample != nullptr)
            beforeSample (i, deEsser);

        float frame[DeEsser::maxChannels] = {}, result[DeEsser::maxChannels] = {};
        float mono = 0.0f;

        for (int ch = 0; ch < channels; ++ch)
        {
            frame[ch] = in.getSample (ch, i);
            mono += frame[ch] / (float) channels;
        }

        analyzer.push (mono);
        deEsser.process (frame, result, channels, analyzer.getSibilance(), analyzer.getSibilantFrequencyHz());

        for (int ch = 0; ch < channels; ++ch)
            pass.out.setSample (ch, i, result[ch]);

        pass.reduction.push_back (deEsser.getReductionDb());
    }

    return pass;
}

DeEsser::Settings settingsWith (float amount, float softness, bool listen = false, bool on = true)
{
    DeEsser::Settings settings;
    settings.on = on;
    settings.amount = amount;
    settings.softness = softness;
    settings.listen = listen;
    return settings;
}

double bandDb (const juce::AudioBuffer<float>& buffer, int from, int length, double lowHz, double highHz,
               double rate = sampleRate)
{
    return bandLevelDb (buffer.getReadPointer (0) + from, length, rate, lowHz, highHz);
}

/** By how many dB a band of the output is quieter than the same stretch of
    the input. */
double reductionDb (const juce::AudioBuffer<float>& in, const Pass& pass, int from, int length, double lowHz,
                    double highHz, double rate = sampleRate)
{
    return bandDb (in, from, length, lowHz, highHz, rate) - bandDb (pass.out, from + pass.delay, length, lowHz, highHz, rate);
}

/** The same, for the hiss of the "s" once the de-esser has settled on it. */
double hissReductionDb (const juce::AudioBuffer<float>& in, const Pass& pass, double rate = sampleRate)
{
    return reductionDb (in, pass, at (0.55, rate), at (0.13, rate), 5000.0, 8000.0, rate);
}

bool allFinite (const juce::AudioBuffer<float>& buffer)
{
    for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
        for (int i = 0; i < buffer.getNumSamples(); ++i)
            if (! std::isfinite (buffer.getSample (ch, i)))
                return false;

    return true;
}

float highest (const std::vector<float>& values, size_t from, size_t to)
{
    float result = 0.0f;

    for (size_t i = from; i < to; ++i)
        result = juce::jmax (result, values[i]);

    return result;
}

/** The de-esser alone, told how sibilant the sound is instead of hearing it. */
Pass driven (const juce::AudioBuffer<float>& in, const DeEsser::Settings& settings, float sibilance, float sibilantHz)
{
    DeEsser deEsser;
    deEsser.prepare (sampleRate, 1);
    deEsser.setSettings (settings);

    Pass pass;
    pass.delay = deEsser.getDelaySamples();
    pass.out.setSize (1, in.getNumSamples());

    for (int i = 0; i < in.getNumSamples(); ++i)
    {
        const float x = in.getSample (0, i);
        float y = 0.0f;
        deEsser.process (&x, &y, 1, sibilance, sibilantHz);
        pass.out.setSample (0, i, y);
        pass.reduction.push_back (deEsser.getReductionDb());
    }

    return pass;
}
} // namespace

TEST_CASE ("le de-esser retarde le son de 5 ms et agit à toutes les fréquences", "[deesser]")
{
    for (double rate : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        const auto in = phrase (rate);
        const auto pass = deEss (in, settingsWith (1.0f, 0.0f), rate);

        INFO ("fréquence " << rate);
        CHECK (pass.delay == timing::deEsserLookaheadSamples (rate));
        CHECK (allFinite (pass.out));
        CHECK (hissReductionDb (in, pass, rate) >= 9.0);
    }
}

TEST_CASE ("Quantité règle la réduction", "[deesser]")
{
    const auto in = phrase();

    const auto full = deEss (in, settingsWith (1.0f, 0.0f));
    CHECK (hissReductionDb (in, full) >= 10.0);
    CHECK (highest (full.reduction, 0, full.reduction.size()) == Approx (DeEsser::maxReductionDb).margin (0.2));

    const auto half = deEss (in, settingsWith (0.5f, 0.0f));
    CHECK (hissReductionDb (in, half) >= 5.0);
    CHECK (hissReductionDb (in, half) <= 10.0);
    CHECK (highest (half.reduction, 0, half.reduction.size()) == Approx (0.5f * DeEsser::maxReductionDb).margin (0.2));

    const auto none = deEss (in, settingsWith (0.0f, 0.0f));
    CHECK (identical (none.out, 0, delayed (in, none.delay), 0));
    CHECK (juce::exactlyEqual (highest (none.reduction, 0, none.reduction.size()), 0.0f));
}

TEST_CASE ("la voyelle ne bouge pas", "[deesser]")
{
    const auto in = phrase();
    const auto pass = deEss (in, settingsWith (1.0f, 0.0f));
    const auto late = delayed (in, pass.delay);

    // Before the "s" nothing changes at all; after it, once the reduction
    // has let go, next to nothing.
    CHECK (maxDifferenceDb (pass.out, late, 0, at (0.45)) <= -199.0);
    CHECK (maxDifferenceDb (pass.out, late, at (0.85), at (1.2)) <= -60.0);
    CHECK (std::abs (reductionDb (in, pass, at (0.72), at (0.08), 100.0, 2000.0)) <= 0.2);

    // Under the "s", the body of the vowel stays.
    CHECK (std::abs (reductionDb (in, pass, at (0.55), at (0.13), 100.0, 2000.0)) <= 0.5);
}

TEST_CASE ("l'attaque du s n'est pas ratée", "[deesser]")
{
    const auto in = phrase();
    const auto pass = deEss (in, settingsWith (1.0f, 0.0f));

    const double settled = hissReductionDb (in, pass);
    const double onset = reductionDb (in, pass, at (0.5), at (0.002), 5000.0, 8000.0);

    CHECK (onset >= 0.6 * settled);
}

TEST_CASE ("la fin du s est tenue", "[deesser]")
{
    const auto in = phrase();
    const auto pass = deEss (in, settingsWith (1.0f, 0.0f));

    const double settled = hissReductionDb (in, pass);
    const double tail = reductionDb (in, pass, at (0.696), at (0.004), 5000.0, 8000.0);

    CHECK (tail >= 0.8 * settled);
}

TEST_CASE ("le de-esser réagit pareil fort ou faible", "[deesser]")
{
    const auto loud = phrase();
    auto quiet = loud;
    quiet.applyGain (juce::Decibels::decibelsToGain (-30.0f));

    const double onLoud = hissReductionDb (loud, deEss (loud, settingsWith (1.0f, 0.5f)));
    const double onQuiet = hissReductionDb (quiet, deEss (quiet, settingsWith (1.0f, 0.5f)));

    CHECK (onLoud >= 8.0);
    CHECK (onQuiet == Approx (onLoud).margin (0.5));
}

TEST_CASE ("une voix soufflée n'est pas dé-essée", "[deesser]")
{
    const auto breathy = vowel (sampleRate, 0.6, 0.05f);

    for (float softness : { 0.0f, 0.5f, 1.0f })
    {
        const auto pass = deEss (breathy, settingsWith (1.0f, softness));
        INFO ("douceur " << softness);
        CHECK (highest (pass.reduction, 0, pass.reduction.size()) <= 1.0f);
    }
}

TEST_CASE ("bruit de fond seul : aucune réduction une fois qu'il a duré", "[deesser]")
{
    // White noise at -60 dB, RMS (makeNoise is uniform in [-0.5, 0.5]).
    auto noise = makeNoise (1, at (8.0), 51u);
    noise.applyGain (juce::Decibels::decibelsToGain (-60.0f) * std::sqrt (3.0f) * 2.0f);

    const auto pass = deEss (noise, settingsWith (1.0f, 0.5f));
    float strongest = 0.0f;

    for (size_t i = (size_t) at (5.0); i < pass.reduction.size(); ++i)
        strongest = juce::jmax (strongest, pass.reduction[i]);

    CHECK (juce::exactlyEqual (strongest, 0.0f));
    CHECK (identical (delayed (noise, pass.delay), 0, pass.out, 0) == false); // it did act at first, as on any new hiss
    CHECK (maxDifferenceDb (pass.out, delayed (noise, pass.delay), at (5.0), at (8.0)) <= -150.0);
}

TEST_CASE ("Écoute : on entend exactement ce qui est retiré", "[deesser]")
{
    const auto in = phrase();
    const auto normal = deEss (in, settingsWith (1.0f, 0.0f, false));
    const auto removed = deEss (in, settingsWith (1.0f, 0.0f, true));

    auto sum = normal.out;
    sum.addFrom (0, 0, removed.out, 0, 0, sum.getNumSamples());
    CHECK (maxDifferenceDb (sum, delayed (in, normal.delay), 0, sum.getNumSamples()) <= -80.0);

    // Nothing but the "s": silence under the vowel, hiss under the "s".
    CHECK (levelDb (removed.out.getReadPointer (0) + at (0.1), at (0.35)) <= -60.0);
    CHECK (bandDb (removed.out, at (0.55), at (0.13), 5000.0, 8000.0) >= -40.0);
}

TEST_CASE ("Douceur : relâchement court ou long", "[deesser]")
{
    const auto in = phrase();
    const size_t end = (size_t) at (0.7);

    const auto tight = deEss (in, settingsWith (0.5f, 0.0f));
    CHECK (tight.reduction[end - 480] >= 8.0f);
    CHECK (tight.reduction[end + (size_t) at (0.08)] < 1.0f);

    const auto gentle = deEss (in, settingsWith (0.5f, 1.0f));
    CHECK (gentle.reduction[end - 480] >= 8.0f);
    CHECK (gentle.reduction[end + (size_t) at (0.12)] > 1.0f);
    CHECK (gentle.reduction.back() < 1.0f);
}

TEST_CASE ("Douceur : transition serrée ou progressive", "[deesser]")
{
    const auto noise = makeNoise (1, 9600, 17u);
    const auto settledOn = [&noise] (float softness, float sibilance)
    {
        return driven (noise, settingsWith (1.0f, softness), sibilance, 6500.0f).reduction.back();
    };

    // Tight: nothing until the sound is clearly an "s", then everything.
    CHECK (juce::exactlyEqual (settledOn (0.0f, 0.3f), 0.0f));
    CHECK (settledOn (0.0f, 0.5f) == Approx (9.0f).margin (0.2));
    CHECK (settledOn (0.0f, 0.7f) == Approx (18.0f).margin (0.1));

    // Gentle: the reduction grows with the certainty, all the way.
    CHECK (settledOn (1.0f, 0.3f) == Approx (18.0f * 0.216f).margin (0.2));
    CHECK (settledOn (1.0f, 0.7f) == Approx (18.0f * 0.784f).margin (0.2));
    CHECK (settledOn (1.0f, 1.0f) == Approx (18.0f).margin (0.1));
}

TEST_CASE ("la réduction est une cloche centrée sur la fréquence des sifflantes", "[deesser]")
{
    const auto noise = makeNoise (1, 48000, 23u);

    for (float centre : { 5000.0f, 9000.0f })
    {
        const auto pass = driven (noise, settingsWith (1.0f, 0.5f), 1.0f, centre);
        const auto cut = [&] (double lowHz, double highHz)
        {
            return reductionDb (noise, pass, 9600, 32768, lowHz, highHz);
        };

        INFO ("centre " << centre << " Hz");
        CHECK (pass.reduction.back() == Approx (18.0f).margin (0.1));
        CHECK (cut (centre * 0.95, centre * 1.05) >= 15.0);
        CHECK (cut (centre * 0.95, centre * 1.05) <= 18.5);
        CHECK (cut (centre * 0.45, centre * 0.55) <= 4.0);
        CHECK (cut (centre * 1.9, centre * 2.1) <= 4.0);
        CHECK (std::abs (cut (100.0, 1000.0)) <= 0.3);
    }
}

TEST_CASE ("de-esser éteint : le son ressort tel quel", "[deesser]")
{
    const auto in = phrase();
    const auto off = deEss (in, settingsWith (1.0f, 0.5f, false, false));

    CHECK (identical (off.out, 0, delayed (in, off.delay), 0));
    CHECK (juce::exactlyEqual (highest (off.reduction, 0, off.reduction.size()), 0.0f));

    // Éteint, Écoute ne coupe pas le son.
    const auto offListening = deEss (in, settingsWith (1.0f, 0.5f, true, false));
    CHECK (identical (offListening.out, 0, delayed (in, off.delay), 0));
}

TEST_CASE ("allumer, éteindre ou écouter en plein s ne fait pas de clic", "[deesser]")
{
    // A whistle at 6 kHz is all "s" for the de-esser, and has nothing below
    // 2 kHz: whatever shows up there is the splatter of a click.
    const auto whistle = sine (6000.0, 0.2f, 48000);
    const auto splatterDb = [] (const Pass& pass) { return bandDb (pass.out, 4800, 32768, 0.0, 2000.0); };

    const auto steady = deEss (whistle, settingsWith (1.0f, 0.0f));
    REQUIRE (steady.reduction.back() >= 17.0f);
    CHECK (splatterDb (steady) <= -90.0);

    const auto switched = deEss (whistle, settingsWith (1.0f, 0.0f), sampleRate, [] (int i, DeEsser& deEsser)
    {
        if (i % 997 == 0)
            deEsser.setSettings (settingsWith (1.0f, 0.0f, false, (i / 997) % 2 == 0));
    });
    CHECK (splatterDb (switched) <= -65.0);

    const auto listened = deEss (whistle, settingsWith (1.0f, 0.0f), sampleRate, [] (int i, DeEsser& deEsser)
    {
        if (i % 997 == 0)
            deEsser.setSettings (settingsWith (1.0f, 0.0f, (i / 997) % 2 == 1, true));
    });
    CHECK (splatterDb (listened) <= -65.0);

    // Switched off for good: a tenth of a second later the sound is untouched.
    const auto stopped = deEss (whistle, settingsWith (1.0f, 1.0f), sampleRate, [] (int i, DeEsser& deEsser)
    {
        if (i == 24000)
            deEsser.setSettings (settingsWith (1.0f, 1.0f, false, false));
    });
    CHECK (stopped.reduction[23999] >= 17.0f);
    CHECK (maxDifferenceDb (stopped.out, delayed (whistle, stopped.delay), 28800, 48000) <= -199.0);
}

TEST_CASE ("la réduction tient jusqu'à ce que le son qui l'a demandée soit sorti", "[deesser]")
{
    DeEsser deEsser;
    deEsser.prepare (sampleRate, 1);
    deEsser.setSettings (settingsWith (1.0f, 0.0f));
    const int delay = deEsser.getDelaySamples();

    std::vector<float> reduction;

    for (int i = 0; i < 9600; ++i)
    {
        const float x = 0.1f;
        float y = 0.0f;
        deEsser.process (&x, &y, 1, i < 4800 ? 1.0f : 0.0f, 6500.0f);
        reduction.push_back (deEsser.getReductionDb());
    }

    // The last sibilant sample went in at 4799 and leaves `delay` later.
    CHECK (reduction[(size_t) (4799 + delay)] >= 17.9f);
    CHECK (reduction[(size_t) (4799 + delay + 2400)] < 9.0f);
}

TEST_CASE ("stéréo : la même réduction des deux côtés", "[deesser]")
{
    const auto mono = phrase();
    juce::AudioBuffer<float> stereo (2, mono.getNumSamples());
    stereo.copyFrom (0, 0, mono, 0, 0, mono.getNumSamples());
    stereo.copyFrom (1, 0, mono, 0, 0, mono.getNumSamples());
    stereo.applyGain (1, 0, stereo.getNumSamples(), 0.5f);

    const auto pass = deEss (stereo, settingsWith (1.0f, 0.5f));
    REQUIRE (highest (pass.reduction, 0, pass.reduction.size()) >= 10.0f);

    juce::AudioBuffer<float> left (1, stereo.getNumSamples()), right (1, stereo.getNumSamples());
    left.copyFrom (0, 0, pass.out, 0, 0, stereo.getNumSamples());
    left.applyGain (0.5f);
    right.copyFrom (0, 0, pass.out, 1, 0, stereo.getNumSamples());

    CHECK (maxDifferenceDb (left, right, 0, stereo.getNumSamples()) <= -80.0);
}

TEST_CASE ("reset du de-esser : plus aucune trace du son précédent", "[deesser]")
{
    const auto whistle = sine (6000.0, 0.2f, 9600);

    DeEsser deEsser;
    deEsser.prepare (sampleRate, 1);
    deEsser.setSettings (settingsWith (1.0f, 0.5f));

    const auto run = [&deEsser, &whistle]
    {
        std::vector<float> out;

        for (int i = 0; i < whistle.getNumSamples(); ++i)
        {
            const float x = whistle.getSample (0, i);
            float y = 0.0f;
            deEsser.process (&x, &y, 1, 1.0f, 6000.0f);
            out.push_back (y);
        }

        return out;
    };

    const auto first = run();
    REQUIRE (deEsser.getReductionDb() >= 17.0f);

    deEsser.reset();
    CHECK (juce::exactlyEqual (deEsser.getReductionDb(), 0.0f));

    const auto second = run();
    CHECK (first == second);

    for (int i = 0; i < deEsser.getDelaySamples(); ++i)
        REQUIRE (juce::exactlyEqual (second[(size_t) i], 0.0f));
}

TEST_CASE ("le de-esser tient aux fréquences inhabituelles et aux réglages hors bornes", "[deesser]")
{
    for (double rate : { 8000.0, 22050.0, 384000.0 })
    {
        const auto in = vowel (rate, 0.2);
        const auto pass = deEss (in, settingsWith (1.0f, 0.5f), rate);

        INFO ("fréquence " << rate);
        CHECK (pass.delay == timing::deEsserLookaheadSamples (rate));
        CHECK (allFinite (pass.out));
    }

    const auto noise = makeNoise (1, 4800, 5u);

    for (float wild : { -3.0f, 7.0f })
    {
        const auto pass = driven (noise, settingsWith (wild, wild), 5.0f, 100000.0f);
        CHECK (allFinite (pass.out));
        CHECK (highest (pass.reduction, 0, pass.reduction.size()) <= DeEsser::maxReductionDb + 0.01f);
    }
}
