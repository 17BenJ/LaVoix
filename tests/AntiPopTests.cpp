#include "dsp/AntiPop.h"
#include "support/CleanBench.h"
#include "support/Measure.h"
#include "support/Noises.h"
#include "support/Phrases.h"
#include "support/VoiceSynth.h"
#include "TestHelpers.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <functional>
#include <limits>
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

AntiPop::Settings settingsWith (float amount, bool listen = false, bool on = true)
{
    AntiPop::Settings settings;
    settings.on = on;
    settings.amount = amount;
    settings.listen = listen;
    return settings;
}

/** 0.3 s of silence, a pop at 0.30 s (50 ms, 40 to 120 Hz, peak 0.5), and
    an "a" on La (220 Hz) from 0.33 to 1 s. */
juce::AudioBuffer<float> scene (double rate = sampleRate, float gain = 1.0f)
{
    juce::AudioBuffer<float> sound (1, at (1.0, rate));
    sound.clear();
    mixIn (sound, synthPop (rate, 0.05, 40.0, 120.0, 0.5f), 0.30, rate);
    mixIn (sound, heldNote (57.0, 0.67, rate), 0.33, rate);
    sound.applyGain (gain);
    return sound;
}

/** A pop at the very attack of a low note: pop at 0.30 s, a 90 Hz "a" from 0.31 s. */
juce::AudioBuffer<float> lowVoiceScene()
{
    juce::AudioBuffer<float> sound (1, at (1.0));
    sound.clear();
    mixIn (sound, synthPop (sampleRate, 0.05, 40.0, 120.0, 0.5f), 0.30, sampleRate);
    mixIn (sound, heldNote (hzToMidi (90.0), 0.69), 0.31, sampleRate);
    return sound;
}

struct Cleaned
{
    juce::AudioBuffer<float> out;
    std::vector<float> reduction; // by the input time of the sample played
};

/** The sound through the anti-pop alone, as in the plugin. */
Cleaned clean (const juce::AudioBuffer<float>& in, const AntiPop::Settings& settings, double rate = sampleRate,
               const std::function<void (std::int64_t, AntiPop&)>& onTheWay = nullptr)
{
    const int foresight = foresightFor (rate);
    AntiPop antiPop;
    antiPop.prepare (rate, in.getNumChannels(), foresight);
    antiPop.setSettings (settings);

    Cleaned result;
    result.reduction.assign ((size_t) in.getNumSamples(), 0.0f);

    result.out = runCleaner (antiPop, in, rate, [&] (std::int64_t time)
    {
        // What the module says now is about the sample it has just played.
        const std::int64_t played = time - 1 - foresight;

        if (played >= 0 && played < in.getNumSamples())
            result.reduction[(size_t) played] = antiPop.getReductionDb();

        if (onTheWay != nullptr)
            onTheWay (time, antiPop);
    });

    return result;
}

/** How much quieter `out` is than `in` between two frequencies, from `from` to `to` seconds. */
double reductionDb (const juce::AudioBuffer<float>& in, const juce::AudioBuffer<float>& out, double from, double to,
                    double lowHz, double highHz, double rate = sampleRate)
{
    const int start = at (from, rate), length = at (to - from, rate);
    return bandLevelDb (in.getReadPointer (0, start), length, rate, lowHz, highHz)
         - bandLevelDb (out.getReadPointer (0, start), length, rate, lowHz, highHz);
}

/** The largest step from one sample to the next. */
float largestStep (const juce::AudioBuffer<float>& sound, int from, int to)
{
    float largest = 0.0f;

    for (int i = juce::jmax (1, from); i < to; ++i)
        largest = juce::jmax (largest, std::abs (sound.getSample (0, i) - sound.getSample (0, i - 1)));

    return largest;
}
} // namespace

TEST_CASE ("le pop est baissé, dès son début, selon Quantité", "[antipop]")
{
    const auto in = scene();

    SECTION ("100 % : au moins 12 dB")
    {
        const auto out = clean (in, settingsWith (1.0f)).out;
        CHECK (reductionDb (in, out, 0.30, 0.35, 30.0, 150.0) >= 12.0);

        // The cut is in place from the first milliseconds: there is only the pop there.
        const double before = levelDb (in.getReadPointer (0, at (0.30)), at (0.01));
        const double after = levelDb (out.getReadPointer (0, at (0.30)), at (0.01));
        CHECK (before - after >= 12.0);
    }

    SECTION ("50 % : entre 5 et 12 dB")
    {
        const auto out = clean (in, settingsWith (0.5f)).out;
        const double reduction = reductionDb (in, out, 0.30, 0.35, 30.0, 150.0);
        CHECK (reduction >= 5.0);
        CHECK (reduction <= 12.0);
    }

    SECTION ("0 : rien ne change")
    {
        const auto out = clean (in, settingsWith (0.0f)).out;
        CHECK (identical (in, 0, out, 0));
    }
}

TEST_CASE ("tous les pops ne se ressemblent pas : plus graves, plus hauts, plus longs, plus courts", "[antipop]")
{
    struct Pop
    {
        const char* name;
        double lowHz, highHz, seconds;
    };

    for (const auto& pop : { Pop { "20 à 80 Hz, 80 ms", 20.0, 80.0, 0.08 },
                             Pop { "25 à 70 Hz, 60 ms", 25.0, 70.0, 0.06 },
                             Pop { "30 à 100 Hz, 120 ms", 30.0, 100.0, 0.12 },
                             Pop { "40 à 120 Hz, 20 ms", 40.0, 120.0, 0.02 } })
    {
        // No two bursts of air are alike, and some pass for a low note.
        for (const juce::uint32 draw : { 1u, 2u, 3u })
        {
            for (const bool beforeVowel : { false, true })
            {
                INFO ("pop de " << pop.name << ", tirage " << draw << (beforeVowel ? ", suivi d'une voyelle" : ", seul"));
                juce::AudioBuffer<float> in (1, at (1.0));
                in.clear();
                mixIn (in, synthPop (sampleRate, pop.seconds, pop.lowHz, pop.highHz, 0.5f, draw), 0.30, sampleRate);

                if (beforeVowel)
                    mixIn (in, heldNote (57.0, 0.5), 0.30 + pop.seconds - 0.02, sampleRate);

                const auto out = clean (in, settingsWith (1.0f)).out;
                CHECK (reductionDb (in, out, 0.30, 0.30 + pop.seconds, 20.0, 160.0) >= 10.0);
                CHECK (maxDifferenceDb (out, in, at (0.30 + pop.seconds + 0.1), at (0.30 + pop.seconds + 0.45)) <= -60.0);
            }
        }
    }
}

TEST_CASE ("un pop au milieu d'une voyelle tenue", "[antipop]")
{
    auto in = heldNote (57.0, 1.0);
    mixIn (in, synthPop (sampleRate, 0.05, 40.0, 120.0, 0.5f), 0.50, sampleRate);

    const auto out = clean (in, settingsWith (1.0f)).out;
    CHECK (reductionDb (in, out, 0.50, 0.55, 30.0, 150.0) >= 10.0);

    // The vowel on either side is left alone, and under the pop its body stays
    // (a gentle cut of the bottom reaches a little way up).
    CHECK (maxDifferenceDb (out, in, 0, at (0.45)) <= -60.0);
    CHECK (maxDifferenceDb (out, in, at (0.65), in.getNumSamples()) <= -60.0);
    CHECK (reductionDb (in, out, 0.50, 0.55, 400.0, 4000.0) <= 2.0);

    // Just before and just after the pop, where the note can be read, the
    // cut stays below it.
    CHECK (reductionDb (in, out, 0.47, 0.50, 190.0, 250.0) <= 1.0);
    CHECK (reductionDb (in, out, 0.55, 0.60, 190.0, 250.0) <= 1.5);
}

TEST_CASE ("la voyelle qui suit le pop ne bouge pas", "[antipop]")
{
    const auto in = scene();
    const auto cleaned = clean (in, settingsWith (1.0f));

    CHECK (maxDifferenceDb (cleaned.out, in, at (0.45), at (0.95)) <= -60.0);

    float strongest = 0.0f;

    for (int i = at (0.45); i < at (0.95); ++i)
        strongest = juce::jmax (strongest, cleaned.reduction[(size_t) i]);

    CHECK (juce::exactlyEqual (strongest, 0.0f));

    // During the pop the module says how deep it cuts.
    float deepest = 0.0f;

    for (int i = at (0.30); i < at (0.35); ++i)
        deepest = juce::jmax (deepest, cleaned.reduction[(size_t) i]);

    CHECK (deepest >= 20.0f);
    CHECK (deepest <= AntiPop::maxReductionDb + 0.01f);
}

TEST_CASE ("rien à retirer : le son ressort tel quel", "[antipop]")
{
    SECTION ("notes graves tenues, attaque comprise")
    {
        for (const double hz : { 70.0, 85.0, 100.0 })
        {
            INFO ("note à " << hz << " Hz");
            const auto in = heldNote (hzToMidi (hz), 1.0);
            const auto out = clean (in, settingsWith (1.0f)).out;
            CHECK (maxDifferenceDb (out, in, 0, in.getNumSamples()) <= -60.0);
        }
    }

    SECTION ("une voyelle seule")
    {
        const auto in = heldNote (57.0, 1.0);
        const auto out = clean (in, settingsWith (1.0f)).out;
        CHECK (maxDifferenceDb (out, in, 0, in.getNumSamples()) <= -60.0);
    }

    SECTION ("une phrase avec un s")
    {
        const auto in = phraseWithSibilant();
        const auto out = clean (in, settingsWith (1.0f)).out;
        CHECK (maxDifferenceDb (out, in, 0, in.getNumSamples()) <= -60.0);
    }

    SECTION ("une voyelle qui commence et s'arrête net, au milieu du silence")
    {
        juce::AudioBuffer<float> in (1, at (1.0));
        in.clear();
        mixIn (in, heldNote (57.0, 0.5), 0.25, sampleRate);
        const auto out = clean (in, settingsWith (1.0f)).out;
        CHECK (maxDifferenceDb (out, in, 0, in.getNumSamples()) <= -60.0);
    }

    SECTION ("une note grave qui commence et s'arrête net, au milieu du silence")
    {
        juce::AudioBuffer<float> in (1, at (1.0));
        in.clear();
        mixIn (in, heldNote (hzToMidi (70.0), 0.5), 0.25, sampleRate);
        const auto out = clean (in, settingsWith (1.0f)).out;
        CHECK (maxDifferenceDb (out, in, 0, in.getNumSamples()) <= -60.0);
    }

    SECTION ("une mélodie entière")
    {
        const auto in = demoPhrase();
        const auto out = clean (in, settingsWith (1.0f)).out;
        CHECK (maxDifferenceDb (out, in, 0, in.getNumSamples()) <= -60.0);
    }
}

TEST_CASE ("un ronflement continu n'est pas un pop", "[antipop]")
{
    // 50 Hz at -30 dB for three seconds, an "a" over it from 1 to 2 s.
    juce::AudioBuffer<float> in (1, at (3.0));
    const float amplitude = juce::Decibels::decibelsToGain (-30.0f) * std::sqrt (2.0f);

    for (int i = 0; i < in.getNumSamples(); ++i)
        in.setSample (0, i, amplitude * (float) std::sin (juce::MathConstants<double>::twoPi * 50.0 * i / sampleRate));

    mixIn (in, heldNote (57.0, 1.0), 1.0, sampleRate);

    const auto out = clean (in, settingsWith (1.0f)).out;
    CHECK (maxDifferenceDb (out, in, at (0.5), in.getNumSamples()) <= -60.0);
}

TEST_CASE ("voix grave : le pop baisse, la note reste", "[antipop]")
{
    const auto in = lowVoiceScene();
    const auto out = clean (in, settingsWith (1.0f)).out;

    CHECK (reductionDb (in, out, 0.30, 0.35, 30.0, 60.0) >= 8.0);
    CHECK (reductionDb (in, out, 0.40, 0.60, 80.0, 100.0) <= 0.5);
    CHECK (maxDifferenceDb (out, in, at (0.60), at (0.95)) <= -60.0);
}

TEST_CASE ("l'anti-pop réagit pareil fort ou faible", "[antipop]")
{
    const auto loud = scene(), quiet = scene (sampleRate, juce::Decibels::decibelsToGain (-30.0f));
    const auto loudOut = clean (loud, settingsWith (1.0f)).out;
    const auto quietOut = clean (quiet, settingsWith (1.0f)).out;

    const double loudReduction = reductionDb (loud, loudOut, 0.30, 0.35, 30.0, 150.0);
    const double quietReduction = reductionDb (quiet, quietOut, 0.30, 0.35, 30.0, 150.0);
    CHECK (quietReduction == Approx (loudReduction).margin (1.0));
    CHECK (maxDifferenceDb (quietOut, quiet, at (0.45), at (0.95)) <= -90.0);
}

TEST_CASE ("l'anti-pop agit à toutes les fréquences d'échantillonnage", "[antipop]")
{
    const auto reference = scene();
    const double expected = reductionDb (reference, clean (reference, settingsWith (1.0f)).out, 0.30, 0.35, 30.0, 150.0);

    for (const double rate : { 44100.0, 96000.0, 192000.0 })
    {
        INFO ("fréquence " << rate);
        const auto in = scene (rate);
        const auto out = clean (in, settingsWith (1.0f), rate).out;
        CHECK (reductionDb (in, out, 0.30, 0.35, 30.0, 150.0, rate) == Approx (expected).margin (3.0));
        CHECK (maxDifferenceDb (out, in, at (0.45, rate), at (0.95, rate)) <= -60.0);
    }
}

TEST_CASE ("Écoute de l'anti-pop : on entend exactement ce qui est retiré", "[antipop]")
{
    const auto in = scene();
    const auto normal = clean (in, settingsWith (1.0f)).out;
    const auto removed = clean (in, settingsWith (1.0f, true)).out;

    juce::AudioBuffer<float> sum;
    sum.makeCopyOf (normal);
    sum.addFrom (0, 0, removed, 0, 0, removed.getNumSamples());
    CHECK (maxDifferenceDb (sum, in, 0, in.getNumSamples()) <= -80.0);

    // The pop is there, the vowel is not.
    CHECK (levelDb (removed.getReadPointer (0, at (0.30)), at (0.05)) >= levelDb (in.getReadPointer (0, at (0.30)), at (0.05)) - 3.0);
    CHECK (levelDb (removed.getReadPointer (0, at (0.45)), at (0.5)) <= -60.0);
}

TEST_CASE ("anti-pop éteint : le son ressort tel quel", "[antipop]")
{
    const auto in = scene();
    CHECK (identical (in, 0, clean (in, settingsWith (1.0f, false, false)).out, 0));
    CHECK (identical (in, 0, clean (in, settingsWith (1.0f, true, false)).out, 0)); // nothing removed, nothing to listen to… but the sound stays
}

TEST_CASE ("allumer, éteindre, écouter ou tourner Quantité en plein pop ne fait pas de clic", "[antipop]")
{
    const auto in = scene();
    const int foresight = foresightFor (sampleRate);
    const float inputStep = largestStep (in, 0, in.getNumSamples());

    // The settings reach the module when the sound they are for is played.
    const auto played = [foresight] (std::int64_t time) { return (int) (time - foresight); };

    SECTION ("éteint au milieu du pop, rallumé avant la fin")
    {
        const auto out = clean (in, settingsWith (1.0f), sampleRate, [&] (std::int64_t time, AntiPop& antiPop)
        {
            if (played (time) == at (0.315))
                antiPop.setSettings (settingsWith (1.0f, false, false));

            if (played (time) == at (0.335))
                antiPop.setSettings (settingsWith (1.0f));
        }).out;

        CHECK (largestStep (out, 0, out.getNumSamples()) <= 1.5f * inputStep);
    }

    SECTION ("Écoute au milieu du pop")
    {
        const auto out = clean (in, settingsWith (1.0f), sampleRate, [&] (std::int64_t time, AntiPop& antiPop)
        {
            if (played (time) == at (0.32))
                antiPop.setSettings (settingsWith (1.0f, true));
        }).out;

        CHECK (largestStep (out, 0, out.getNumSamples()) <= 1.5f * inputStep);
    }

    SECTION ("Quantité qui saute sans arrêt")
    {
        const auto out = clean (in, settingsWith (1.0f), sampleRate, [&] (std::int64_t time, AntiPop& antiPop)
        {
            if (time % 64 == 0)
                antiPop.setSettings (settingsWith ((time / 64) % 2 == 0 ? 1.0f : 0.0f));
        }).out;

        CHECK (largestStep (out, 0, out.getNumSamples()) <= 1.5f * inputStep);

        bool finite = true;

        for (int i = 0; i < out.getNumSamples(); ++i)
            finite = finite && std::isfinite (out.getSample (0, i));

        CHECK (finite);
    }
}

TEST_CASE ("anti-pop en stéréo : la même baisse des deux côtés", "[antipop]")
{
    const auto mono = scene();
    juce::AudioBuffer<float> in (2, mono.getNumSamples());
    in.copyFrom (0, 0, mono, 0, 0, mono.getNumSamples());
    in.copyFrom (1, 0, mono, 0, 0, mono.getNumSamples());
    in.applyGain (1, 0, in.getNumSamples(), 0.5f);

    const auto out = clean (in, settingsWith (1.0f)).out;
    REQUIRE (out.getNumChannels() == 2);

    juce::AudioBuffer<float> left (1, out.getNumSamples()), right (1, out.getNumSamples());
    left.copyFrom (0, 0, out, 0, 0, out.getNumSamples());
    left.applyGain (0.5f);
    right.copyFrom (0, 0, out, 1, 0, out.getNumSamples());

    CHECK (maxDifferenceDb (left, right, 0, out.getNumSamples()) <= -80.0);
    CHECK (reductionDb (in, out, 0.30, 0.35, 30.0, 150.0) >= 12.0);
}

TEST_CASE ("reset de l'anti-pop en plein pop : plus aucune trace du son précédent", "[antipop]")
{
    const int foresight = foresightFor (sampleRate);
    const auto dirty = scene();
    const auto next = lowVoiceScene();

    AntiPop used, fresh;
    used.prepare (sampleRate, 1, foresight);
    fresh.prepare (sampleRate, 1, foresight);
    used.setSettings (settingsWith (1.0f));
    fresh.setSettings (settingsWith (1.0f));

    // Stop while the pop is being played, then start again on something else.
    juce::AudioBuffer<float> cut (1, at (0.32));
    cut.copyFrom (0, 0, dirty, 0, 0, cut.getNumSamples());
    runCleaner (used, cut, sampleRate);
    used.reset();

    const auto afterReset = runCleaner (used, next, sampleRate);
    const auto fromFresh = runCleaner (fresh, next, sampleRate);
    CHECK (identical (afterReset, 0, fromFresh, 0));
    CHECK (juce::exactlyEqual (fresh.getReductionDb(), used.getReductionDb()));
}

TEST_CASE ("l'anti-pop tient aux fréquences inhabituelles et aux réglages hors bornes", "[antipop]")
{
    for (const double rate : { 8000.0, 22050.0, 32000.0, 88200.0 })
    {
        INFO ("fréquence " << rate);
        const auto in = scene (rate);

        for (const float amount : { -1.0f, 0.5f, 7.0f, std::numeric_limits<float>::quiet_NaN() })
        {
            const auto cleaned = clean (in, settingsWith (amount), rate);
            bool finite = true;

            for (int i = 0; i < cleaned.out.getNumSamples(); ++i)
                finite = finite && std::isfinite (cleaned.out.getSample (0, i));

            CHECK (finite);
            CHECK (cleaned.out.getMagnitude (0, cleaned.out.getNumSamples()) <= 1.5f * in.getMagnitude (0, in.getNumSamples()));

            for (const float reduction : cleaned.reduction)
                if (! (reduction >= 0.0f && reduction <= AntiPop::maxReductionDb + 0.01f))
                    finite = false;

            CHECK (finite);
        }
    }
}

TEST_CASE ("un échantillon invalide ne dérègle pas l'anti-pop pour la suite", "[antipop]")
{
    // Long before the pop: by the time it comes, nothing must be left of it.
    auto in = scene();
    in.setSample (0, at (0.05), std::numeric_limits<float>::quiet_NaN());
    const auto out = clean (in, settingsWith (1.0f)).out;

    bool finite = true;

    for (int i = at (0.06); i < out.getNumSamples(); ++i)
        finite = finite && std::isfinite (out.getSample (0, i));

    CHECK (finite);
    CHECK (reductionDb (in, out, 0.30, 0.35, 30.0, 150.0) >= 12.0);
}

//==============================================================================
// Orders: what a scan knows of the sound, told while it is still waiting.
namespace
{
// An order comes about a tenth of a second after its sound came in.
constexpr double ordersLag = 0.110;

/** Through the anti-pop, with `orders (sample, module)` called for each
    sample a tenth of a second after it came in. */
Cleaned cleanTold (const juce::AudioBuffer<float>& in, const AntiPop::Settings& settings,
                   const std::function<void (std::int64_t, AntiPop&)>& orders)
{
    return clean (in, settings, sampleRate, [&] (std::int64_t time, AntiPop& antiPop)
    {
        const std::int64_t sample = time - 1 - at (ordersLag);

        if (sample >= 0)
            orders (sample, antiPop);
    });
}

/** A held "a" from 0.1 to 1.1 s: nothing in it for the anti-pop. */
juce::AudioBuffer<float> noteAlone()
{
    juce::AudioBuffer<float> sound (1, at (1.2));
    sound.clear();
    mixIn (sound, heldNote (57.0, 1.0), 0.1, sampleRate);
    return sound;
}

constexpr double toldPopAt = 0.50, toldPopLength = 0.06;

/** The pop told of: 60 ms, up to 1 in 10 ms, down in its last 10. */
float toldStrength (std::int64_t sample)
{
    const double into = (double) (sample - at (toldPopAt)) / sampleRate;

    if (into < 0.0 || into >= toldPopLength)
        return 0.0f;

    return (float) juce::jmin (1.0, (into + 1.0 / sampleRate) / 0.010, (toldPopLength - into) / 0.010);
}

/** Claims 0.3 to 0.9 s and tells the pop. */
std::function<void (std::int64_t, AntiPop&)> tellPop (bool inFull)
{
    return [inFull] (std::int64_t sample, AntiPop& antiPop)
    {
        if (sample < at (0.3) || sample > at (0.9))
            return;

        antiPop.claim (sample, sample);

        if (const float strength = toldStrength (sample); strength > 0.0f)
            antiPop.orderPop (sample, strength, inFull);
    };
}

float deepest (const Cleaned& cleaned, double from, double to)
{
    float highest = 0.0f;

    for (int i = at (from); i < at (to); ++i)
        highest = juce::jmax (highest, cleaned.reduction[(size_t) i]);

    return highest;
}
} // namespace

TEST_CASE ("un pop ordonné est atténué comme s'il avait été trouvé", "[antipop]")
{
    const auto in = noteAlone();
    REQUIRE (identical (in, 0, clean (in, settingsWith (1.0f)).out, 0));

    for (const float amount : { 1.0f, 0.5f })
    {
        INFO ("Quantité " << amount);
        const auto told = cleanTold (in, settingsWith (amount), tellPop (false));

        // As deep as a pop found at full strength: 24 dB at Quantité 100 %.
        CHECK (deepest (told, toldPopAt, toldPopAt + toldPopLength) == Approx (24.0f * amount).margin (1.0f));

        // The cut is in place when the pop starts: nine tenths open is 19.5 dB of the 24.
        if (amount > 0.9f)
            CHECK (told.reduction[(size_t) at (toldPopAt)] >= 19.4f);

        // Nothing away from it, and the sound there is untouched.
        CHECK (juce::exactlyEqual (deepest (told, 0.0, toldPopAt - 0.05), 0.0f));
        CHECK (juce::exactlyEqual (deepest (told, toldPopAt + toldPopLength + 0.1, 1.2), 0.0f));

        for (int i = 0; i < at (toldPopAt - 0.05); ++i)
            REQUIRE (juce::exactlyEqual (told.out.getSample (0, i), in.getSample (0, i)));

        // The bottom of the sound did go down while the pop went by.
        CHECK_FALSE (identical (in, 0, told.out, 0));
    }
}

TEST_CASE ("dans une étendue prise sans ordre, le pop trouvé par le module passe", "[antipop]")
{
    const auto in = scene();
    REQUIRE (reductionDb (in, clean (in, settingsWith (1.0f)).out, 0.30, 0.35, 30.0, 150.0) >= 12.0);

    const auto told = cleanTold (in, settingsWith (1.0f), [] (std::int64_t sample, AntiPop& antiPop)
    {
        if (sample >= at (0.2) && sample <= at (0.6))
            antiPop.claim (sample, sample);
    });

    CHECK (identical (in, 0, told.out, 0));
    CHECK (juce::exactlyEqual (deepest (told, 0.0, 1.0), 0.0f));
}

TEST_CASE ("pop retiré en entier : tout part quelle que soit Quantité, sauf à 0", "[antipop]")
{
    const auto in = noteAlone();

    SECTION ("Quantité 25 %")
    {
        const auto usual = cleanTold (in, settingsWith (0.25f), tellPop (false));
        const auto whole = cleanTold (in, settingsWith (0.25f), tellPop (true));

        CHECK (deepest (usual, toldPopAt, toldPopAt + toldPopLength) == Approx (6.0f).margin (1.0f));
        CHECK (deepest (whole, toldPopAt, toldPopAt + toldPopLength) >= 20.0f);
        CHECK (whole.reduction[(size_t) at (toldPopAt)] >= 19.4f);

        // Once it has gone by, nothing is left of the order.
        CHECK (juce::exactlyEqual (deepest (whole, toldPopAt + toldPopLength + 0.1, 1.2), 0.0f));
    }

    SECTION ("Quantité 0")
    {
        const auto whole = cleanTold (in, settingsWith (0.0f), tellPop (true));
        CHECK (juce::exactlyEqual (deepest (whole, 0.0, 1.2), 0.0f));
        CHECK (identical (in, 0, whole.out, 0));
    }

    SECTION ("module éteint")
    {
        const auto whole = cleanTold (in, settingsWith (1.0f, false, false), tellPop (true));
        CHECK (identical (in, 0, whole.out, 0));
    }
}

TEST_CASE ("anti-pop : des ordres hors de portée ne font rien", "[antipop]")
{
    const auto in = scene();
    const auto alone = clean (in, settingsWith (1.0f));

    const auto told = clean (in, settingsWith (1.0f), sampleRate, [] (std::int64_t time, AntiPop& antiPop)
    {
        // Not heard yet; long gone; the wrong way round; no number at all.
        antiPop.claim (time + 1, time + 100000);
        antiPop.orderPop (time + 1, 1.0f, true);
        antiPop.claim (time - 200000, time - 100000);
        antiPop.orderPop (time - 100000, 1.0f, true);
        antiPop.claim (time - 10, time - 20);
        antiPop.claim (std::numeric_limits<std::int64_t>::min(), -1);
        antiPop.orderPop (time - 10, std::numeric_limits<float>::quiet_NaN(), true);
    });

    CHECK (identical (alone.out, 0, told.out, 0));
}
