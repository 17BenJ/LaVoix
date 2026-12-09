#include "dsp/BreathControl.h"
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

BreathControl::Settings settingsWith (float amount, bool listen = false, bool on = true)
{
    BreathControl::Settings settings;
    settings.on = on;
    settings.amount = amount;
    settings.listen = listen;
    return settings;
}

double levelBetween (const juce::AudioBuffer<float>& sound, double from, double to, double rate = sampleRate, int channel = 0)
{
    return levelDb (sound.getReadPointer (channel, at (from, rate)), at (to - from, rate));
}

/** How much quieter `out` is than `in`, from `from` to `to` seconds. */
double lossDb (const juce::AudioBuffer<float>& in, const juce::AudioBuffer<float>& out, double from, double to,
               double rate = sampleRate)
{
    return levelBetween (in, from, to, rate) - levelBetween (out, from, to, rate);
}

bool sameBetween (const juce::AudioBuffer<float>& in, const juce::AudioBuffer<float>& out, double from, double to,
                  double rate = sampleRate)
{
    for (int ch = 0; ch < in.getNumChannels(); ++ch)
        for (int i = at (from, rate); i < at (to, rate); ++i)
            if (! juce::exactlyEqual (in.getSample (ch, i), out.getSample (ch, i)))
                return false;

    return true;
}

/** An "a" on La (220 Hz), peak 0.25. */
juce::AudioBuffer<float> vowel (double seconds, double rate = sampleRate)
{
    return heldNote (57.0, seconds, rate);
}

double vowelLevelDb (double rate = sampleRate)
{
    const auto sound = vowel (0.5, rate);
    return levelDb (sound.getReadPointer (0), sound.getNumSamples());
}

/** `sound` brought to `belowDb` under the vowel, both as a whole. */
juce::AudioBuffer<float> under (juce::AudioBuffer<float> sound, double belowDb, double rate = sampleRate)
{
    const double level = levelDb (sound.getReadPointer (0), sound.getNumSamples());
    sound.applyGain (juce::Decibels::decibelsToGain ((float) (vowelLevelDb (rate) - belowDb - level)));
    return sound;
}

/** A breath that swells and dies away, `belowDb` under the vowel. */
juce::AudioBuffer<float> breath (double seconds, double belowDb = 20.0, double rate = sampleRate, juce::uint32 seed = 1)
{
    return under (synthBreath (rate, seconds, 0.1f, seed), belowDb, rate);
}

/** The same kind of noise at a steady level, `belowDb` under the vowel. */
juce::AudioBuffer<float> steadyBreath (double seconds, double belowDb, double rate = sampleRate, juce::uint32 seed = 3)
{
    return under (testing::detail::bandNoise (rate, at (seconds, rate), 300.0, 3500.0, 2, 3, seed), belowDb, rate);
}

/** Room noise: white, at `levelDbfs`. */
juce::AudioBuffer<float> room (double seconds, double levelDbfs, double rate = sampleRate, juce::uint32 seed = 11)
{
    auto noise = makeNoise (1, at (seconds, rate), seed);
    const double level = levelDb (noise.getReadPointer (0), noise.getNumSamples());
    noise.applyGain (juce::Decibels::decibelsToGain ((float) (levelDbfs - level)));
    return noise;
}

/** Room noise of the kind a breath is made of (a fan), at `levelDbfs`. */
juce::AudioBuffer<float> fan (double seconds, double levelDbfs, double rate = sampleRate, juce::uint32 seed = 12)
{
    auto noise = testing::detail::bandNoise (rate, at (seconds, rate), 300.0, 3500.0, 2, 3, seed);
    const double level = levelDb (noise.getReadPointer (0), noise.getNumSamples());
    noise.applyGain (juce::Decibels::decibelsToGain ((float) (levelDbfs - level)));
    return noise;
}

juce::AudioBuffer<float> silence (double seconds, double rate = sampleRate)
{
    juce::AudioBuffer<float> sound (1, at (seconds, rate));
    sound.clear();
    return sound;
}

constexpr double breathFrom = 1.3, breathTo = 1.75;

/** The scene of most tests, 3 s: an "a" from 0.2 to 1 s, a breath from 1.3
    to 1.75 s, an "a" from 2 to 2.8 s. */
juce::AudioBuffer<float> scene (double rate = sampleRate, double breathBelowDb = 20.0, float gain = 1.0f)
{
    auto sound = silence (3.0, rate);
    mixIn (sound, vowel (0.8, rate), 0.2, rate);
    mixIn (sound, breath (breathTo - breathFrom, breathBelowDb, rate), breathFrom, rate);
    mixIn (sound, vowel (0.8, rate), 2.0, rate);
    sound.applyGain (gain);
    return sound;
}

struct Cleaned
{
    juce::AudioBuffer<float> out;
    std::vector<float> reduction; // by the input time of the sample played
};

/** The sound through the breath control alone, as in the plugin. A module
    already prepared can be given, to go on with what it has learnt. */
Cleaned clean (const juce::AudioBuffer<float>& in, const BreathControl::Settings& settings, float sensitivity = 0.5f,
               double rate = sampleRate, const std::function<void (std::int64_t, BreathControl&)>& onTheWay = nullptr,
               BreathControl* prepared = nullptr)
{
    const int foresight = foresightFor (rate);
    BreathControl fresh;
    BreathControl& control = prepared != nullptr ? *prepared : fresh;

    if (prepared == nullptr)
        control.prepare (rate, in.getNumChannels(), foresight);

    control.setSettings (settings);
    control.setSensitivity (sensitivity);
    control.reset(); // the settings are those of the start, not a change on the way

    Cleaned result;
    result.reduction.assign ((size_t) in.getNumSamples(), 0.0f);

    result.out = runCleaner (control, in, rate, [&] (std::int64_t time)
    {
        // What the module says now is about the sample it has just played.
        const std::int64_t played = time - 1 - foresight;

        if (played >= 0 && played < in.getNumSamples())
            result.reduction[(size_t) played] = control.getReductionDb();

        if (onTheWay != nullptr)
            onTheWay (time, control);
    });

    return result;
}

float highestReduction (const Cleaned& cleaned, double from, double to, double rate = sampleRate)
{
    float highest = 0.0f;

    for (int i = at (from, rate); i < at (to, rate); ++i)
        highest = juce::jmax (highest, cleaned.reduction[(size_t) i]);

    return highest;
}

float lowestReduction (const Cleaned& cleaned, double from, double to, double rate = sampleRate)
{
    float lowest = std::numeric_limits<float>::max();

    for (int i = at (from, rate); i < at (to, rate); ++i)
        lowest = juce::jmin (lowest, cleaned.reduction[(size_t) i]);

    return lowest;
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

TEST_CASE ("le souffle est baissé sur toute sa durée, dès son début", "[breath]")
{
    const auto in = scene();
    const auto out = clean (in, settingsWith (1.0f)).out;

    CHECK (lossDb (in, out, breathFrom, breathTo) >= 40.0);

    // Its very beginning, measured alone
    CHECK (lossDb (in, out, breathFrom, breathFrom + 0.02) >= 40.0);
    // ...and its end
    CHECK (lossDb (in, out, breathTo - 0.05, breathTo) >= 40.0);
}

TEST_CASE ("Quantité 0 : les respirations ne font rien", "[breath]")
{
    const auto in = scene();
    const auto cleaned = clean (in, settingsWith (0.0f));

    CHECK (identical (in, 0, cleaned.out, 0));
    CHECK (juce::exactlyEqual (highestReduction (cleaned, 0.0, 3.0), 0.0f));
}

TEST_CASE ("Quantité est un plafond : les fortes respirations d'abord", "[breath]")
{
    const auto loud = scene();
    const auto faint = scene (sampleRate, 40.0);

    // Half way: the loud breath is brought down, the faint one stays.
    CHECK (lossDb (loud, clean (loud, settingsWith (0.5f)).out, breathFrom, breathTo) >= 10.0);
    CHECK (lossDb (loud, clean (loud, settingsWith (0.5f)).out, breathFrom, breathTo) <= 20.0);
    CHECK (std::abs (lossDb (faint, clean (faint, settingsWith (0.5f)).out, breathFrom, breathTo)) <= 1.0);

    // The loud breath comes out no louder than the faint one would: a ceiling, not a cut.
    const auto loudOut = clean (loud, settingsWith (0.5f)).out;
    const auto faintAllTheWay = clean (faint, settingsWith (1.0f)).out;
    CHECK (levelBetween (faintAllTheWay, breathFrom, breathTo) < levelBetween (loudOut, breathFrom, breathTo));

    // The further Quantité goes, the lower the breath.
    double last = -1.0;

    for (const float amount : { 0.25f, 0.5f, 0.75f, 1.0f })
    {
        INFO ("Quantité " << amount);
        const double loss = lossDb (loud, clean (loud, settingsWith (amount)).out, breathFrom, breathTo);
        CHECK (loss > last);
        last = loss;
    }
}

TEST_CASE ("les voyelles ne bougent pas, quelle que soit Quantité", "[breath]")
{
    const auto in = scene();

    for (const float amount : { 0.25f, 0.5f, 1.0f })
        for (const float sensitivity : { 0.0f, 0.5f, 1.0f })
        {
            INFO ("Quantité " << amount << ", Sensibilité " << sensitivity);
            const auto cleaned = clean (in, settingsWith (amount), sensitivity);
            CHECK (sameBetween (in, cleaned.out, 0.2, 1.0));
            CHECK (sameBetween (in, cleaned.out, 2.0, 2.8));
            CHECK (juce::exactlyEqual (highestReduction (cleaned, 0.2, 1.0), 0.0f));
            CHECK (juce::exactlyEqual (highestReduction (cleaned, 2.0, 2.8), 0.0f));
        }
}

TEST_CASE ("avec un bruit de fond, le souffle descend à son niveau, pas plus bas", "[breath]")
{
    constexpr double roomDb = -60.0;
    auto in = scene();
    mixIn (in, room (3.0, roomDb), 0.0, sampleRate);

    const auto out = clean (in, settingsWith (1.0f)).out;

    CHECK (levelBetween (out, breathFrom, breathTo) == Approx (roomDb).margin (3.0));

    // Never a hole: no stretch of 20 ms falls far under the room.
    for (double from = breathFrom - 0.05; from < breathTo + 0.05; from += 0.02)
    {
        INFO ("à " << from << " s");
        CHECK (levelBetween (out, from, from + 0.02) >= roomDb - 4.0);
    }

    // Where there is no breath, the room is left as it is.
    CHECK (lossDb (in, out, 1.05, 1.25) == Approx (0.0).margin (1.0));
    CHECK (lossDb (in, out, 1.8, 1.95) == Approx (0.0).margin (1.0));
}

TEST_CASE ("le bruit de fond seul ne pompe pas", "[breath]")
{
    for (const double roomDb : { -60.0, -45.0 })
        for (const float sensitivity : { 0.5f, 1.0f })
        {
            INFO ("bruit à " << roomDb << " dBFS, Sensibilité " << sensitivity);
            auto in = silence (5.0);
            mixIn (in, vowel (0.8), 0.2, sampleRate);
            mixIn (in, room (5.0, roomDb), 0.0, sampleRate);

            const auto cleaned = clean (in, settingsWith (1.0f), sensitivity);
            CHECK (identical (in, 0, cleaned.out, 0));
            CHECK (juce::exactlyEqual (highestReduction (cleaned, 0.0, 5.0), 0.0f));
        }
}

TEST_CASE ("une consonne soufflée collée à un mot n'est pas une respiration", "[breath]")
{
    SECTION ("juste avant la note : le « f » de « fa »")
    {
        auto in = silence (3.0);
        mixIn (in, vowel (0.8), 0.2, sampleRate);
        mixIn (in, breath (0.1, 15.0), 1.9, sampleRate);
        mixIn (in, vowel (0.8), 2.0, sampleRate);

        const auto out = clean (in, settingsWith (1.0f)).out;
        CHECK (lossDb (in, out, 1.9, 2.0) <= 1.0);
        CHECK (sameBetween (in, out, 2.0, 2.8));
    }

    SECTION ("tenue à niveau égal jusqu'à la note : « fffa », « haaa »")
    {
        // Nothing swells here: what says "consonant" is that the noise is
        // still there when the note starts. A breath dies away first.
        for (const double length : { 0.09, 0.15, 0.25 })
        {
            INFO ("consonne de " << length << " s");
            auto in = silence (3.0);
            mixIn (in, vowel (0.8), 0.2, sampleRate);
            mixIn (in, steadyBreath (length, 15.0), 2.0 - length, sampleRate);
            mixIn (in, vowel (0.8), 2.0, sampleRate);

            const auto out = clean (in, settingsWith (1.0f)).out;
            CHECK (lossDb (in, out, 2.0 - juce::jmin (length, 0.085), 2.0) <= 1.0);
            CHECK (sameBetween (in, out, 2.0, 2.8));
        }
    }

    SECTION ("juste après la note : la fin d'un mot")
    {
        auto in = silence (3.0);
        mixIn (in, vowel (0.8), 0.2, sampleRate);
        mixIn (in, breath (0.1, 15.0), 1.0, sampleRate);
        mixIn (in, vowel (0.8), 2.0, sampleRate);

        const auto out = clean (in, settingsWith (1.0f)).out;
        CHECK (lossDb (in, out, 1.0, 1.1) <= 1.0);
    }

    SECTION ("une sifflante seule entre deux mots")
    {
        auto in = silence (3.0);
        mixIn (in, vowel (0.8), 0.2, sampleRate);
        mixIn (in, under (synthSibilant (sampleRate, at (0.15), 6500.0, 0.1f, 7u), 15.0), 1.4, sampleRate);
        mixIn (in, vowel (0.8), 2.0, sampleRate);

        const auto out = clean (in, settingsWith (1.0f)).out;
        CHECK (lossDb (in, out, 1.4, 1.55) <= 1.0);
    }

    SECTION ("un bruit aussi fort que la voix")
    {
        auto in = silence (3.0);
        mixIn (in, vowel (0.8), 0.2, sampleRate);
        mixIn (in, steadyBreath (0.3, 3.0), 1.4, sampleRate);
        mixIn (in, vowel (0.8), 2.0, sampleRate);

        const auto cleaned = clean (in, settingsWith (1.0f));
        CHECK (identical (in, 0, cleaned.out, 0));
    }
}

TEST_CASE ("un souffle, puis une consonne, puis la note : le souffle s'en va, la consonne reste", "[breath]")
{
    auto in = silence (3.0);
    mixIn (in, vowel (0.8), 0.2, sampleRate);
    mixIn (in, breath (0.4), 1.52, sampleRate);
    mixIn (in, steadyBreath (0.08, 12.0), 1.92, sampleRate); // 8 dB above the breath
    mixIn (in, vowel (0.8), 2.0, sampleRate);

    const auto out = clean (in, settingsWith (1.0f)).out;
    CHECK (lossDb (in, out, 1.52, 1.90) >= 30.0);
    CHECK (lossDb (in, out, 1.92, 2.0) <= 1.5);
    CHECK (sameBetween (in, out, 2.0, 2.8));
}

TEST_CASE ("un souffle qui va droit dans la note est baissé jusqu'à la note", "[breath]")
{
    auto in = silence (3.0);
    mixIn (in, vowel (0.8), 0.2, sampleRate);
    mixIn (in, breath (0.4), 1.6, sampleRate);
    mixIn (in, vowel (0.8), 2.0, sampleRate);

    const auto out = clean (in, settingsWith (1.0f)).out;
    CHECK (lossDb (in, out, 1.6, 1.97) >= 20.0);
    CHECK (lossDb (in, out, 2.0, 2.03) <= 1.0);
    CHECK (sameBetween (in, out, 2.03, 2.8));
}

TEST_CASE ("un souffle qui commence juste après un mot : son début reste, la suite s'en va sans à-coup", "[breath]")
{
    // The breath starts 100 ms after the voice: until 200 ms after it, it
    // could be the end of the word.
    auto in = silence (3.0);
    mixIn (in, vowel (0.8), 0.2, sampleRate);
    mixIn (in, steadyBreath (0.5, 20.0), 1.1, sampleRate);
    mixIn (in, vowel (0.8), 2.0, sampleRate);

    const auto cleaned = clean (in, settingsWith (1.0f));
    CHECK (lossDb (in, cleaned.out, 1.1, 1.18) <= 1.0);
    CHECK (lossDb (in, cleaned.out, 1.3, 1.55) >= 30.0);

    // The reduction comes in over a few hundredths of a second, not at once.
    for (int i = at (1.1) + 1; i < at (1.3); ++i)
        if (std::abs (cleaned.reduction[(size_t) i] - cleaned.reduction[(size_t) i - 1]) > 0.5f)
        {
            FAIL ("la réduction saute à " << i / sampleRate << " s");
            break;
        }
}

TEST_CASE ("avant toute note chantée, un souffle ne bouge pas", "[breath]")
{
    auto in = silence (2.0);
    mixIn (in, breath (0.45), 0.3, sampleRate);
    mixIn (in, vowel (0.8), 1.0, sampleRate);

    for (const float sensitivity : { 0.5f, 1.0f })
    {
        const auto cleaned = clean (in, settingsWith (1.0f), sensitivity);
        CHECK (identical (in, 0, cleaned.out, 0));
    }
}

TEST_CASE ("reset garde ce que les respirations ont appris de la voix", "[breath]")
{
    const auto whole = scene();
    auto alone = silence (1.2);
    mixIn (alone, breath (0.45), 0.4, sampleRate);

    BreathControl control;
    control.prepare (sampleRate, 1, foresightFor (sampleRate));

    const auto first = clean (whole, settingsWith (0.5f), 0.5f, sampleRate, nullptr, &control).out;
    const double inTheScene = lossDb (whole, first, breathFrom, breathTo);
    REQUIRE (inTheScene >= 10.0);

    // clean() resets the module before it starts.
    const auto second = clean (alone, settingsWith (0.5f), 0.5f, sampleRate, nullptr, &control).out;
    CHECK (lossDb (alone, second, 0.4, 0.85) == Approx (inTheScene).margin (1.0));

    // prepare() forgets it all.
    control.prepare (sampleRate, 1, foresightFor (sampleRate));
    const auto third = clean (alone, settingsWith (0.5f), 0.5f, sampleRate, nullptr, &control).out;
    CHECK (identical (alone, 0, third, 0));
}

TEST_CASE ("Sensibilité : un souffle bref ne compte qu'en haut de la course", "[breath]")
{
    auto in = silence (3.0);
    mixIn (in, vowel (0.8), 0.2, sampleRate);
    mixIn (in, breath (0.07), 1.3, sampleRate);
    mixIn (in, vowel (0.8), 1.67, sampleRate);

    for (const float sensitivity : { 0.0f, 0.5f })
    {
        INFO ("Sensibilité " << sensitivity);
        CHECK (identical (in, 0, clean (in, settingsWith (1.0f), sensitivity).out, 0));
    }

    CHECK (lossDb (in, clean (in, settingsWith (1.0f), 1.0f).out, 1.3, 1.37) >= 10.0);
}

TEST_CASE ("Sensibilité : un souffle faible dans le bruit ne compte qu'en haut de la course", "[breath]")
{
    // A breath as loud as the room plus 3 dB: with the room under it, 5 dB above the room alone.
    constexpr double roomDb = -50.0;
    auto in = silence (3.0);
    mixIn (in, vowel (0.8), 0.2, sampleRate);
    auto faint = steadyBreath (0.4, 0.0);
    faint.applyGain (juce::Decibels::decibelsToGain ((float) (roomDb + 3.0 - levelDb (faint.getReadPointer (0), faint.getNumSamples()))));
    mixIn (in, faint, 1.4, sampleRate);
    mixIn (in, vowel (0.8), 2.2, sampleRate);
    mixIn (in, room (3.0, roomDb), 0.0, sampleRate);

    CHECK (identical (in, 0, clean (in, settingsWith (1.0f), 0.5f).out, 0));
    CHECK (lossDb (in, clean (in, settingsWith (1.0f), 1.0f).out, 1.45, 1.75) >= 3.0);
}

TEST_CASE ("les respirations se règlent sur la prise : fort ou faible, même résultat", "[breath]")
{
    const auto loud = scene();
    const auto quiet = scene (sampleRate, 20.0, juce::Decibels::decibelsToGain (-30.0f));

    for (const float amount : { 0.5f, 1.0f })
    {
        INFO ("Quantité " << amount);
        const auto loudOut = clean (loud, settingsWith (amount)).out;
        const auto quietOut = clean (quiet, settingsWith (amount)).out;
        CHECK (lossDb (quiet, quietOut, breathFrom, breathTo) == Approx (lossDb (loud, loudOut, breathFrom, breathTo)).margin (1.0));
        CHECK (sameBetween (quiet, quietOut, 0.2, 1.0));
        CHECK (sameBetween (quiet, quietOut, 2.0, 2.8));
    }
}

TEST_CASE ("les respirations marchent pareil à toutes les fréquences d'échantillonnage", "[breath]")
{
    const auto reference = scene();
    const double usual = lossDb (reference, clean (reference, settingsWith (0.5f)).out, breathFrom, breathTo);

    for (const double rate : { 44100.0, 96000.0, 192000.0 })
    {
        INFO ("fréquence " << rate);
        const auto in = scene (rate);
        const auto half = clean (in, settingsWith (0.5f), 0.5f, rate).out;
        CHECK (lossDb (in, half, breathFrom, breathTo, rate) == Approx (usual).margin (3.0));

        const auto whole = clean (in, settingsWith (1.0f), 0.5f, rate).out;
        CHECK (lossDb (in, whole, breathFrom, breathTo, rate) >= 40.0);
        CHECK (lossDb (in, whole, breathFrom, breathFrom + 0.02, rate) >= 40.0);
        CHECK (sameBetween (in, whole, 0.2, 1.0, rate));
        CHECK (sameBetween (in, whole, 2.0, 2.8, rate));
    }
}

TEST_CASE ("Écoute des respirations : on entend exactement ce qui est retiré", "[breath]")
{
    const auto in = scene();

    for (const float amount : { 0.5f, 1.0f })
    {
        const auto kept = clean (in, settingsWith (amount)).out;
        const auto taken = clean (in, settingsWith (amount, true)).out;

        juce::AudioBuffer<float> sum;
        sum.makeCopyOf (kept);
        sum.addFrom (0, 0, taken, 0, 0, taken.getNumSamples());
        CHECK (maxDifferenceDb (sum, in, 0, in.getNumSamples()) <= -80.0);

        // Nothing of the vowels in it.
        CHECK (levelBetween (taken, 0.2, 1.0) <= -110.0);
        CHECK (levelBetween (taken, breathFrom, breathTo) >= levelBetween (in, breathFrom, breathTo) - 6.0);
    }
}

TEST_CASE ("respirations éteintes : le son ressort tel quel", "[breath]")
{
    const auto in = scene();

    for (const bool listen : { false, true })
    {
        const auto cleaned = clean (in, settingsWith (1.0f, listen, false));
        CHECK (identical (in, 0, cleaned.out, 0));
        CHECK (juce::exactlyEqual (highestReduction (cleaned, 0.0, 3.0), 0.0f));
    }
}

TEST_CASE ("respirations en stéréo : le même geste des deux côtés", "[breath]")
{
    const auto mono = scene();
    juce::AudioBuffer<float> in (2, mono.getNumSamples());
    in.copyFrom (0, 0, mono, 0, 0, mono.getNumSamples());
    in.copyFrom (1, 0, mono, 0, 0, mono.getNumSamples());
    in.applyGain (1, 0, in.getNumSamples(), 0.5f);

    const auto out = clean (in, settingsWith (0.5f)).out;
    REQUIRE (out.getNumChannels() == 2);

    juce::AudioBuffer<float> left (1, out.getNumSamples()), right (1, out.getNumSamples());
    left.copyFrom (0, 0, out, 0, 0, out.getNumSamples());
    right.copyFrom (0, 0, out, 1, 0, out.getNumSamples());

    juce::AudioBuffer<float> leftIn (1, in.getNumSamples());
    leftIn.copyFrom (0, 0, in, 0, 0, in.getNumSamples());
    CHECK (lossDb (leftIn, left, breathFrom, breathTo) >= 8.0);

    left.applyGain (0.5f);
    CHECK (maxDifferenceDb (left, right, 0, out.getNumSamples()) <= -80.0);
}

TEST_CASE ("la réduction annoncée suit le souffle", "[breath]")
{
    const auto in = scene();
    const auto cleaned = clean (in, settingsWith (1.0f));

    CHECK (lowestReduction (cleaned, breathFrom + 0.02, breathTo - 0.02) > 20.0f);
    CHECK (highestReduction (cleaned, breathFrom, breathTo) <= BreathControl::maxReductionDb);
    CHECK (juce::exactlyEqual (highestReduction (cleaned, 0.2, 1.0), 0.0f));
    CHECK (juce::exactlyEqual (highestReduction (cleaned, 2.0, 2.8), 0.0f));

    // Listening to what is removed changes nothing to what is announced; off, nothing is.
    CHECK (lowestReduction (clean (in, settingsWith (1.0f, true)), breathFrom + 0.02, breathTo - 0.02) > 20.0f);
}

TEST_CASE ("un souffle avec un petit trou reste un seul souffle", "[breath]")
{
    // 8 ms of silence in the middle of a breath of 0.4 s: both halves still go.
    auto in = silence (3.0);
    mixIn (in, vowel (0.8), 0.2, sampleRate);
    auto holed = steadyBreath (0.4, 20.0);
    holed.applyGain (0, at (0.07), at (0.008), 0.0f);
    mixIn (in, holed, 1.4, sampleRate);
    mixIn (in, vowel (0.8), 2.2, sampleRate);

    // Its first part alone (70 ms) would be too short at 50 %.
    const auto out = clean (in, settingsWith (1.0f)).out;
    CHECK (lossDb (in, out, 1.4, 1.465) >= 30.0);
    CHECK (lossDb (in, out, 1.48, 1.8) >= 30.0);
}

TEST_CASE ("reset des respirations en plein souffle : rien ne traîne", "[breath]")
{
    auto in = silence (4.0);
    mixIn (in, vowel (0.8), 0.2, sampleRate);
    mixIn (in, breath (0.45), 1.3, sampleRate);
    mixIn (in, breath (0.45), 2.6, sampleRate);

    const int foresight = foresightFor (sampleRate);
    bool afterReset = false;
    float reductionRightAfter = -1.0f;

    const auto cleaned = clean (in, settingsWith (1.0f), 0.5f, sampleRate, [&] (std::int64_t time, BreathControl& control)
    {
        // The middle of the first breath is being played.
        if (time == at (1.5) + foresight)
        {
            control.reset();
            afterReset = true;
        }
        else if (afterReset && reductionRightAfter < 0.0f)
        {
            reductionRightAfter = control.getReductionDb();
        }
    });

    CHECK (juce::exactlyEqual (reductionRightAfter, 0.0f));

    bool finite = true;

    for (int i = 0; i < cleaned.out.getNumSamples(); ++i)
        finite = finite && std::isfinite (cleaned.out.getSample (0, i));

    CHECK (finite);

    // What it knew of the voice is still there: the second breath goes.
    CHECK (lossDb (in, cleaned.out, 2.6, 3.05) >= 40.0);
}

TEST_CASE ("changer les réglages des respirations en plein souffle ne fait pas de bruit", "[breath]")
{
    const auto in = scene();
    const int foresight = foresightFor (sampleRate);
    const float usual = largestStep (in, at (breathFrom), at (breathTo));

    struct Change
    {
        const char* name;
        BreathControl::Settings before, after;
    };

    for (const auto& change : { Change { "éteint", settingsWith (1.0f), settingsWith (1.0f, false, false) },
                                Change { "allumé", settingsWith (1.0f, false, false), settingsWith (1.0f) },
                                Change { "Écoute", settingsWith (1.0f), settingsWith (1.0f, true) },
                                Change { "fin d'Écoute", settingsWith (1.0f, true), settingsWith (1.0f) },
                                Change { "Quantité de 100 à 0", settingsWith (1.0f), settingsWith (0.0f) },
                                Change { "Quantité de 0 à 100", settingsWith (0.0f), settingsWith (1.0f) } })
    {
        INFO (change.name);

        const auto cleaned = clean (in, change.before, 0.5f, sampleRate, [&] (std::int64_t time, BreathControl& control)
        {
            // The loudest part of the breath is being played.
            if (time == at (breathFrom + 0.18) + foresight)
                control.setSettings (change.after);
        });

        // No step larger than the breath itself makes.
        CHECK (largestStep (cleaned.out, at (breathFrom), at (breathTo)) <= usual * 1.05f);
    }
}

TEST_CASE ("les respirations tiennent à toutes les fréquences et avec des réglages hors limites", "[breath]")
{
    for (const double rate : { 8000.0, 11025.0, 22050.0, 44100.0, 88200.0, 192000.0 })
        for (const float amount : { -1.0f, 2.0f, std::numeric_limits<float>::quiet_NaN() })
            for (const float sensitivity : { -1.0f, 2.0f, std::numeric_limits<float>::quiet_NaN() })
            {
                INFO ("fréquence " << rate << ", Quantité " << amount << ", Sensibilité " << sensitivity);
                const auto in = scene (rate);
                const auto cleaned = clean (in, settingsWith (amount), sensitivity, rate);

                bool finite = true;

                for (int i = 0; i < cleaned.out.getNumSamples(); ++i)
                    finite = finite && std::isfinite (cleaned.out.getSample (0, i)) && std::isfinite (cleaned.reduction[(size_t) i]);

                CHECK (finite);
                CHECK (cleaned.out.getMagnitude (0, cleaned.out.getNumSamples()) <= in.getMagnitude (0, in.getNumSamples()));
                CHECK (highestReduction (cleaned, 0.0, 3.0, rate) <= BreathControl::maxReductionDb);
            }
}

TEST_CASE ("un échantillon invalide ne dérègle pas les respirations pour la suite", "[breath]")
{
    for (const float bad : { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity() })
    {
        auto in = silence (4.0);
        mixIn (in, vowel (0.8), 0.2, sampleRate);
        mixIn (in, vowel (0.8), 1.6, sampleRate);
        mixIn (in, breath (0.45), 2.9, sampleRate);
        in.setSample (0, at (1.2), bad);

        const auto cleaned = clean (in, settingsWith (1.0f));
        bool finite = true;

        for (int i = at (1.3); i < cleaned.out.getNumSamples(); ++i)
            finite = finite && std::isfinite (cleaned.out.getSample (0, i)) && std::isfinite (cleaned.reduction[(size_t) i]);

        CHECK (finite);
        CHECK (lossDb (in, cleaned.out, 2.9, 3.35) >= 40.0);
    }
}

TEST_CASE ("une note douce après un souffle n'est pas touchée", "[breath]")
{
    // The singing is known from a loud note; the next one is 15 dB softer,
    // no louder than a breath could be.
    auto in = silence (3.2);
    mixIn (in, vowel (0.8), 0.2, sampleRate);
    mixIn (in, breath (0.4), 1.5, sampleRate);
    auto soft = vowel (0.8);
    soft.applyGain (juce::Decibels::decibelsToGain (-15.0f));

    for (const double gap : { 0.0, 0.05, 0.15 })
        for (const float sensitivity : { 0.5f, 1.0f })
        {
            INFO ("note " << gap << " s après le souffle, Sensibilité " << sensitivity);
            juce::AudioBuffer<float> withNote;
            withNote.makeCopyOf (in);
            mixIn (withNote, soft, 1.9 + gap, sampleRate);

            const auto cleaned = clean (withNote, settingsWith (1.0f), sensitivity);
            CHECK (sameBetween (withNote, cleaned.out, 1.9 + gap, 2.7 + gap));
            CHECK (lossDb (withNote, cleaned.out, 1.5, 1.85) >= 30.0);
        }
}

TEST_CASE ("dans une prise enregistrée très bas, une note douce reste une note", "[breath]")
{
    // The scene of the soft note, recorded lower and lower: the loud note
    // ends up where a breath usually is, the soft one 15 dB under it.
    auto scene = silence (3.2);
    mixIn (scene, vowel (0.8), 0.2, sampleRate);
    mixIn (scene, breath (0.4), 1.5, sampleRate);
    auto soft = vowel (0.8);
    soft.applyGain (juce::Decibels::decibelsToGain (-15.0f));
    mixIn (scene, soft, 2.05, sampleRate);

    for (const float lower : { 30.0f, 40.0f, 50.0f })
        for (const float sensitivity : { 0.5f, 1.0f })
        {
            INFO ("prise " << lower << " dB plus bas, Sensibilité " << sensitivity);
            juce::AudioBuffer<float> in;
            in.makeCopyOf (scene);
            in.applyGain (juce::Decibels::decibelsToGain (-lower));

            const auto cleaned = clean (in, settingsWith (1.0f), sensitivity);
            CHECK (sameBetween (in, cleaned.out, 2.05, 2.85));
            CHECK (lossDb (in, cleaned.out, 1.5, 1.85) >= 30.0);
        }
}

TEST_CASE ("après un silence numérique, le bruit de la salle est appris en quelques secondes", "[breath]")
{
    // Nothing at all at first, as before a clip starts; then the room, from 1.5 s on.
    auto in = silence (10.0);
    mixIn (in, vowel (0.8), 0.2, sampleRate);
    mixIn (in, room (8.5, -60.0), 1.5, sampleRate);
    mixIn (in, breath (0.45), 7.0, sampleRate);

    const auto cleaned = clean (in, settingsWith (1.0f));

    // The room alone is left alone again, well before the breath...
    CHECK (juce::exactlyEqual (highestReduction (cleaned, 5.5, 6.9), 0.0f));
    CHECK (juce::exactlyEqual (highestReduction (cleaned, 7.6, 10.0), 0.0f));

    // ...and the breath goes down to it, no lower.
    CHECK (levelBetween (cleaned.out, 7.0, 7.45) == Approx (-60.0).margin (3.0));
}

TEST_CASE ("un silence numérique coupé dans la prise ne fait pas oublier la salle", "[breath]")
{
    // A take in a room with a fan, which the first two words let the module
    // learn. Then nothing at all - half a second where the take was cut,
    // four seconds between two clips - and the take goes on: words, pauses,
    // a breath.
    for (const double nothing : { 0.5, 4.0 })
        for (const float sensitivity : { 0.5f, 1.0f })
        {
            INFO (nothing << " s de silence, Sensibilité " << sensitivity);
            const double again = 3.5 + nothing;
            auto in = fan (again + 6.0, -60.0);
            in.clear (at (3.5), at (nothing));

            for (const double word : { 0.2, 2.0, again + 0.5, again + 2.0 })
                mixIn (in, vowel (0.8), word, sampleRate);

            mixIn (in, breath (0.45), again + 3.2, sampleRate);

            const auto cleaned = clean (in, settingsWith (1.0f), sensitivity);

            // Before the cut the room is left alone, but for the few dB its
            // own swells are held to at the top of Sensibilité; after it too.
            const float roomsOwn = sensitivity > 0.75f ? 6.0f : 1.0f;
            CHECK (highestReduction (cleaned, 1.0, 3.5) <= roomsOwn);
            CHECK (highestReduction (cleaned, again, again + 0.5) <= roomsOwn);
            CHECK (highestReduction (cleaned, again + 1.3, again + 2.0) <= roomsOwn);
            CHECK (highestReduction (cleaned, again + 2.8, again + 3.15) <= roomsOwn);
            CHECK (highestReduction (cleaned, again + 3.75, again + 6.0) <= roomsOwn);

            // The breath goes down to the room, no lower.
            CHECK (levelBetween (cleaned.out, again + 3.2, again + 3.65) == Approx (-60.0).margin (3.0));
        }
}

TEST_CASE ("le niveau du chant redescend lentement, et seulement pendant le chant", "[breath]")
{
    // A breath 35 dB under the loud note: around the ceiling of Quantité 50 %.
    const auto quietBreath = breath (0.45, 35.0);

    auto soon = silence (2.5);
    mixIn (soon, vowel (0.8), 0.2, sampleRate);
    mixIn (soon, quietBreath, 1.4, sampleRate);
    const double usual = lossDb (soon, clean (soon, settingsWith (0.5f)).out, 1.4, 1.85);
    REQUIRE (usual <= 4.0);

    SECTION ("après un long silence, le plafond n'a pas bougé")
    {
        auto late = silence (9.0);
        mixIn (late, vowel (0.8), 0.2, sampleRate);
        mixIn (late, quietBreath, 7.9, sampleRate);

        CHECK (lossDb (late, clean (late, settingsWith (0.5f)).out, 7.9, 8.35) == Approx (usual).margin (0.5));
    }

    SECTION ("après six secondes de chant plus doux, le plafond a suivi")
    {
        auto in = silence (9.0);
        mixIn (in, vowel (0.8), 0.2, sampleRate);
        auto soft = vowel (6.0);
        soft.applyGain (juce::Decibels::decibelsToGain (-20.0f));
        mixIn (in, soft, 1.2, sampleRate);
        mixIn (in, quietBreath, 7.9, sampleRate);

        // About 6 dB lower: the breath now stands further above the ceiling.
        const double loss = lossDb (in, clean (in, settingsWith (0.5f)).out, 7.9, 8.35);
        CHECK (loss >= usual + 3.0);
        CHECK (loss <= usual + 7.0);
    }
}

TEST_CASE ("un grondement grave sous la prise ne fait pas pomper les respirations", "[breath]")
{
    // Rumble below 80 Hz, as loud as the breaths: it wanders up and down by
    // itself, and the analysis takes it for a low note now and then.
    auto in = scene();
    in.setSize (1, at (7.0), true, true, false);
    const std::array<double, 4> breaths { breathFrom, 3.4, 4.6, 5.8 };

    for (size_t i = 1; i < breaths.size(); ++i)
        mixIn (in, breath (breathTo - breathFrom, 20.0, sampleRate, 40u + (juce::uint32) i), breaths[i], sampleRate);

    auto rumble = testing::detail::bandNoise (sampleRate, at (7.0), 20.0, 80.0, 2, 4, 21);
    rumble.applyGain (juce::Decibels::decibelsToGain ((float) (-40.0 - levelDb (rumble.getReadPointer (0), rumble.getNumSamples()))));
    mixIn (in, rumble, 0.0, sampleRate);
    mixIn (in, room (7.0, -65.0), 0.0, sampleRate);

    for (const float sensitivity : { 0.5f, 1.0f })
    {
        INFO ("Sensibilité " << sensitivity);
        const auto cleaned = clean (in, settingsWith (1.0f), sensitivity);

        // Nothing moves where there is only rumble...
        CHECK (juce::exactlyEqual (highestReduction (cleaned, 0.0, breaths[0] - 0.05), 0.0f));

        for (size_t i = 0; i < breaths.size(); ++i)
        {
            INFO ("souffle à " << breaths[i] << " s");
            const double after = breaths[i] + (breathTo - breathFrom) + 0.1;
            CHECK (juce::exactlyEqual (highestReduction (cleaned, after, i + 1 < breaths.size() ? breaths[i + 1] - 0.05 : 7.0), 0.0f));

            // ...and every breath still goes.
            const int start = at (breaths[i] + 0.05), length = at (breathTo - breathFrom - 0.1);
            CHECK (bandLevelDb (in.getReadPointer (0, start), length, sampleRate, 300.0, 4000.0)
                       - bandLevelDb (cleaned.out.getReadPointer (0, start), length, sampleRate, 300.0, 4000.0) >= 15.0);
        }
    }
}

TEST_CASE ("un souffle presque aussi fort que la voix : la réduction ne s'ouvre pas et ne se referme pas d'un coup", "[breath]")
{
    // Its loudest moments come as close to the singing as a noise may come
    // and still be a breath: what is done to it must not switch on and off.
    for (const double below : { 4.0, 6.0, 8.0, 10.0 })
        for (const float amount : { 0.4f, 1.0f })
        {
            INFO ("souffle " << below << " dB sous la voix, Quantité " << amount);
            auto in = silence (3.0);
            mixIn (in, vowel (0.8), 0.2, sampleRate);
            mixIn (in, breath (0.45, below), 1.3, sampleRate);
            mixIn (in, vowel (0.8), 2.0, sampleRate);
            mixIn (in, room (3.0, -70.0), 0.0, sampleRate);

            const auto cleaned = clean (in, settingsWith (amount));
            const float top = highestReduction (cleaned, 1.25, 1.85);
            float swing = 0.0f;

            for (int i = at (1.25); i < at (1.85); ++i)
                swing = std::max (swing, std::abs (cleaned.reduction[(size_t) i] - cleaned.reduction[(size_t) (i - at (0.004))]));

            // Never more than a third of the way in 4 ms.
            CHECK (swing <= juce::jmax (1.0f, top / 3.0f));
        }
}

//==============================================================================
// Rules that no test above would miss if they were gone.

TEST_CASE ("dans une salle qui souffle, un bruit doit dépasser la salle : de peu à 100 %, nettement à 50 %, de beaucoup à 0 %", "[breath]")
{
    // The room sounds like a breath itself (a fan), at -60 dBFS. After a
    // word, 0.4 s of the same kind of noise lifts the level by `aboveDb`.
    const auto sceneWith = [] (double aboveDb)
    {
        auto in = testing::detail::bandNoise (sampleRate, at (4.0), 300.0, 3500.0, 2, 3, 12);
        in.applyGain (juce::Decibels::decibelsToGain ((float) (-60.0 - levelDb (in.getReadPointer (0), in.getNumSamples()))));
        mixIn (in, vowel (0.8), 0.2, sampleRate);

        auto noise = testing::detail::bandNoise (sampleRate, at (0.4), 300.0, 3500.0, 2, 3, 5);
        const double alone = -60.0 + 10.0 * std::log10 (std::pow (10.0, 0.1 * aboveDb) - 1.0);
        noise.applyGain (juce::Decibels::decibelsToGain ((float) (alone - levelDb (noise.getReadPointer (0), noise.getNumSamples()))));
        noise.applyGainRamp (0, at (0.01), 0.0f, 1.0f);
        noise.applyGainRamp (noise.getNumSamples() - at (0.01), at (0.01), 1.0f, 0.0f);
        mixIn (in, noise, 1.8, sampleRate);
        return in;
    };

    const auto reduced = [] (const juce::AudioBuffer<float>& in, float sensitivity)
    {
        return highestReduction (clean (in, settingsWith (1.0f), sensitivity), 1.2, 2.25);
    };

    // 2.5 dB more than the room: a breath at 100 % only.
    const auto barely = sceneWith (2.5);
    CHECK (reduced (barely, 1.0f) >= 3.0f);
    CHECK (juce::exactlyEqual (reduced (barely, 0.5f), 0.0f));

    // 6.5 dB more: at 50 % too, not at 0 %.
    const auto clearly = sceneWith (6.5);
    CHECK (reduced (clearly, 0.5f) >= 3.0f);
    CHECK (juce::exactlyEqual (reduced (clearly, 0.0f), 0.0f));

    // 12 dB more: wherever Sensibilité is.
    CHECK (reduced (sceneWith (12.0), 0.0f) >= 3.0f);
}

TEST_CASE ("un souffle, une consonne brève, un blanc, puis la note : la consonne reste", "[breath]")
{
    // The consonant swells out of the breath and is over 60 ms before the
    // note: nothing of it is left when the note starts.
    auto in = silence (3.0);
    mixIn (in, vowel (0.8), 0.2, sampleRate);
    mixIn (in, steadyBreath (0.415, 30.0), 1.5, sampleRate);
    mixIn (in, steadyBreath (0.025, 18.0, sampleRate, 9), 1.915, sampleRate);
    mixIn (in, vowel (0.8), 2.0, sampleRate);

    // At 50 %, what swells within 90 ms of a note is its consonant.
    const auto usual = clean (in, settingsWith (1.0f), 0.5f).out;
    CHECK (lossDb (in, usual, 1.55, 1.86) >= 30.0);
    CHECK (lossDb (in, usual, 1.915, 1.94) <= 1.0);
    CHECK (sameBetween (in, usual, 2.0, 2.8));

    // At 100 %, only within 40 ms: this one goes with the breath.
    const auto eager = clean (in, settingsWith (1.0f), 1.0f).out;
    CHECK (lossDb (in, eager, 1.915, 1.94) >= 30.0);
    CHECK (sameBetween (in, eager, 2.0, 2.8));
}

TEST_CASE ("un souffle qui va droit dans la note : ses 20 dernières millisecondes restent", "[breath]")
{
    auto in = silence (3.0);
    mixIn (in, vowel (0.8), 0.2, sampleRate);
    mixIn (in, breath (0.4), 1.6, sampleRate);
    mixIn (in, vowel (0.8), 2.0, sampleRate);

    // The analysis hears the note a little before it starts, and nothing is
    // turned down within 10 ms of that: the reduction is over well before
    // the first instant of the note.
    const auto cleaned = clean (in, settingsWith (1.0f));
    CHECK (lowestReduction (cleaned, 1.95, 1.97) >= 3.0f);
    CHECK (juce::exactlyEqual (highestReduction (cleaned, 1.98, 2.1), 0.0f));
}

TEST_CASE ("un souffle coupé d'un blanc très court reste un seul souffle", "[breath]")
{
    // Two halves of 60 ms in a quiet room: each alone is too short at 50 %
    // (90 ms). The level around a moment is taken over 30 ms, so a hole of
    // 34 ms is heard as one of a few milliseconds.
    const auto twoHalves = [] (double holeSeconds)
    {
        auto in = room (3.0, -75.0);
        mixIn (in, vowel (0.8), 0.2, sampleRate);
        mixIn (in, steadyBreath (0.06, 20.0), 1.5, sampleRate);
        mixIn (in, steadyBreath (0.06, 20.0, sampleRate, 8), 1.56 + holeSeconds, sampleRate);
        mixIn (in, vowel (0.8), 2.2, sampleRate);
        return in;
    };

    const auto together = twoHalves (0.034);
    const auto out = clean (together, settingsWith (1.0f)).out;
    CHECK (lossDb (together, out, 1.52, 1.56) >= 20.0);
    CHECK (lossDb (together, out, 1.594, 1.634) >= 20.0);

    // Further apart, they are two short noises: both stay.
    CHECK (juce::exactlyEqual (highestReduction (clean (twoHalves (0.060), settingsWith (1.0f)), 1.2, 2.0), 0.0f));
}

TEST_CASE ("le chant devient plus fort : le souffle est jugé d'après le chant d'alors", "[breath]")
{
    // Sung softly, then 20 dB louder; the breath that follows is 16 dB
    // under the loud singing, that is above the soft one.
    auto in = silence (4.0);
    auto soft = vowel (0.8);
    soft.applyGain (0.1f);
    mixIn (in, soft, 0.2, sampleRate);
    mixIn (in, vowel (0.8), 1.3, sampleRate);
    mixIn (in, breath (0.45, 16.0), 2.5, sampleRate);

    const auto out = clean (in, settingsWith (1.0f)).out;
    CHECK (lossDb (in, out, 2.5, 2.95) >= 20.0);
    CHECK (sameBetween (in, out, 0.0, 2.2));
}

TEST_CASE ("allumer, éteindre, Écoute, Quantité en plein souffle : chaque changement glisse", "[breath]")
{
    // A steady breath, so that what comes out can be compared with what went in.
    auto in = silence (3.0);
    mixIn (in, vowel (0.8), 0.2, sampleRate);
    mixIn (in, steadyBreath (0.6, 20.0), 1.4, sampleRate);
    const int foresight = foresightFor (sampleRate);
    static constexpr double changeAt = 1.7; // static: read inside the lambdas below without a capture

    const auto changed = [&] (const BreathControl::Settings& before, const BreathControl::Settings& after)
    {
        return clean (in, before, 0.5f, sampleRate, [&] (std::int64_t time, BreathControl& control)
        {
            if (time == at (changeAt) + foresight)
                control.setSettings (after);
        });
    };

    // How much quieter than the breath the output is, in a window of 1 ms that many ms after the change.
    const auto lossAfter = [&in] (const Cleaned& cleaned, double milliseconds)
    {
        const double from = changeAt + 0.001 * milliseconds - 0.0005;
        return lossDb (in, cleaned.out, from, from + 0.001);
    };

    const auto steepest = [] (const Cleaned& cleaned)
    {
        float steepestStep = 0.0f;

        for (int i = at (1.45); i < at (1.95); ++i)
            steepestStep = juce::jmax (steepestStep, std::abs (cleaned.reduction[(size_t) i] - cleaned.reduction[(size_t) i - 1]));

        return steepestStep;
    };

    const auto on = settingsWith (1.0f), off = settingsWith (1.0f, false, false), listening = settingsWith (1.0f, true);

    SECTION ("éteint : le souffle revient en 10 ms")
    {
        const auto cleaned = changed (on, off);
        CHECK (lossAfter (cleaned, -2.0) >= 30.0);
        CHECK (lossAfter (cleaned, 5.0) == Approx (6.0).margin (2.0)); // half-way
        CHECK (lossAfter (cleaned, 12.0) == Approx (0.0).margin (0.01));
        CHECK (steepest (cleaned) <= 0.5f);
    }

    SECTION ("allumé : le souffle s'en va en 10 ms")
    {
        const auto cleaned = changed (off, on);
        CHECK (lossAfter (cleaned, -2.0) == Approx (0.0).margin (0.01));
        CHECK (lossAfter (cleaned, 5.0) == Approx (6.0).margin (2.0));
        CHECK (lossAfter (cleaned, 12.0) >= 30.0);
        CHECK (steepest (cleaned) <= 0.5f);
    }

    SECTION ("Écoute : ce qui est retiré arrive en 5 ms")
    {
        const auto cleaned = changed (on, listening);
        CHECK (lossAfter (cleaned, -2.0) >= 30.0);
        CHECK (lossAfter (cleaned, 2.5) == Approx (6.0).margin (2.0));
        CHECK (lossAfter (cleaned, 7.0) <= 0.5);
    }

    SECTION ("fin d'Écoute : ce qui est retiré s'en va en 5 ms")
    {
        const auto cleaned = changed (listening, on);
        CHECK (lossAfter (cleaned, -2.0) <= 0.5);
        CHECK (lossAfter (cleaned, 2.5) == Approx (6.0).margin (2.0));
        CHECK (lossAfter (cleaned, 7.0) >= 30.0);
    }

    SECTION ("Quantité de 100 à 0, et de 0 à 100 : la réduction glisse")
    {
        const auto down = changed (on, settingsWith (0.0f));
        CHECK (lossAfter (down, -2.0) >= 30.0);
        CHECK (lossAfter (down, 12.0) == Approx (0.0).margin (0.01));
        CHECK (steepest (down) <= 0.5f);

        const auto up = changed (settingsWith (0.0f), on);
        CHECK (lossAfter (up, -2.0) == Approx (0.0).margin (0.01));
        CHECK (lossAfter (up, 12.0) >= 30.0);
        CHECK (steepest (up) <= 0.5f);
    }
}

//==============================================================================
// Orders: what a scan knows of the sound, told while it is still waiting.
namespace
{
// An order comes about a tenth of a second after its sound came in.
constexpr double ordersLag = 0.110;

/** Through the breath control, with `orders (sample, module)` called for
    each sample a tenth of a second after it came in. */
Cleaned cleanTold (const juce::AudioBuffer<float>& in, const BreathControl::Settings& settings,
                   const std::function<void (std::int64_t, BreathControl&)>& orders)
{
    return clean (in, settings, 0.5f, sampleRate, [&] (std::int64_t time, BreathControl& control)
    {
        const std::int64_t sample = time - 1 - at (ordersLag);

        if (sample >= 0)
            orders (sample, control);
    });
}

/** What the judge decided for each step of `in`, as the module went through it. */
std::vector<BreathJudge::Decision> decisionsFor (const juce::AudioBuffer<float>& in, const BreathControl::Settings& settings,
                                                 int& stepSamples)
{
    std::vector<BreathJudge::Decision> decisions;

    clean (in, settings, 0.5f, sampleRate, [&] (std::int64_t, BreathControl& control)
    {
        stepSamples = control.getStepSamples();

        while ((std::int64_t) decisions.size() <= control.getJudge().getDecidedUpTo())
            decisions.push_back (control.getJudge().getDecision ((std::int64_t) decisions.size()));
    });

    return decisions;
}

/** A breath told of from 1.3 to 1.75 s, in and out in 20 ms. */
float toldWeight (std::int64_t sample)
{
    const double seconds = (double) sample / sampleRate;

    if (seconds < breathFrom || seconds > breathTo)
        return 0.0f;

    return (float) juce::jmin (1.0, (seconds - breathFrom) / 0.02, (breathTo - seconds) / 0.02);
}

/** Claims 1.1 to 2 s and tells a breath 20 dB under the singing, 40 above the room. */
std::function<void (std::int64_t, BreathControl&)> tellBreath (bool inFull)
{
    return [inFull] (std::int64_t sample, BreathControl& control)
    {
        if (sample < at (1.1) || sample > at (2.0))
            return;

        control.claim (sample, sample);

        if (const float weight = toldWeight (sample); weight > 0.0f)
            control.orderBreath (sample, weight, -20.0f, 40.0f, inFull);
    };
}
} // namespace

TEST_CASE ("une respiration ordonnée descend comme si elle avait été trouvée", "[breath]")
{
    const auto in = scene();
    const auto settings = settingsWith (0.6f);
    const auto alone = clean (in, settings);
    REQUIRE (lossDb (in, alone.out, breathFrom + 0.05, breathTo - 0.05) >= 10.0);

    // What the judge decided, to be said again sample by sample: in a
    // straight line between the middles of two steps.
    int step = 0;
    const auto decisions = decisionsFor (in, settings, step);
    REQUIRE (step > 0);

    // The same breath with nothing sung around it: the module, which has
    // no voice to measure it by, leaves it alone. Whatever goes was ordered.
    auto breathOnly = silence (3.0);
    mixIn (breathOnly, breath (breathTo - breathFrom), breathFrom, sampleRate);
    REQUIRE (identical (breathOnly, 0, clean (breathOnly, settings).out, 0));

    const auto told = cleanTold (breathOnly, settings, [&] (std::int64_t sample, BreathControl& control)
    {
        if (sample < at (1.1) || sample > at (2.0))
            return;

        control.claim (sample, sample);

        const std::int64_t past = sample - step / 2;
        const auto index = (size_t) (past / step);
        const float along = (float) (past - (std::int64_t) index * step) / (float) step;

        if (index + 1 >= decisions.size())
            return;

        const auto& here = decisions[index];
        const auto& next = decisions[index + 1];
        const float weight = here.weight + along * (next.weight - here.weight);

        // A step that is no breath has no levels to speak of: those of its neighbour.
        const auto& a = here.weight > 0.0f ? here : next;
        const auto& b = next.weight > 0.0f ? next : here;

        if (weight > 0.0f)
            control.orderBreath (sample, weight, a.underVoice + along * (b.underVoice - a.underVoice),
                                 a.aboveRoom + along * (b.aboveRoom - a.aboveRoom), false);
    });

    CHECK (lossDb (breathOnly, told.out, breathFrom, breathTo)
               == Approx (lossDb (in, alone.out, breathFrom, breathTo)).margin (0.5));
    CHECK (lossDb (breathOnly, told.out, breathFrom + 0.05, breathTo - 0.05)
               == Approx (lossDb (in, alone.out, breathFrom + 0.05, breathTo - 0.05)).margin (0.5));
    CHECK (sameBetween (breathOnly, told.out, 0.0, breathFrom - 0.05));
    CHECK (sameBetween (breathOnly, told.out, breathTo + 0.05, 3.0));
}

TEST_CASE ("dans une étendue prise sans ordre, la respiration trouvée par le module reste", "[breath]")
{
    const auto in = scene();
    REQUIRE (lossDb (in, clean (in, settingsWith (1.0f)).out, breathFrom, breathTo) >= 40.0);

    const auto told = cleanTold (in, settingsWith (1.0f), [] (std::int64_t sample, BreathControl& control)
    {
        if (sample >= at (1.1) && sample <= at (2.0))
            control.claim (sample, sample);
    });

    CHECK (sameBetween (in, told.out, 0.0, 3.0));
    CHECK (juce::exactlyEqual (highestReduction (told, 1.15, 1.95), 0.0f));
}

TEST_CASE ("respiration retirée en entier : jusqu'au bruit de la pièce quelle que soit Quantité, sauf à 0", "[breath]")
{
    const auto in = scene();

    SECTION ("Quantité 20 % : le plafond est au-dessus d'elle, elle ne bouge pas ; en entier, 40 dB")
    {
        const auto usual = cleanTold (in, settingsWith (0.2f), tellBreath (false));
        CHECK (juce::exactlyEqual (highestReduction (usual, 1.0, 2.0), 0.0f));
        CHECK (sameBetween (in, usual.out, 1.0, 2.0));

        const auto whole = cleanTold (in, settingsWith (0.2f), tellBreath (true));
        CHECK (highestReduction (whole, breathFrom, breathTo) == Approx (40.0f).margin (0.01f));
        CHECK (lowestReduction (whole, breathFrom + 0.03, breathTo - 0.03) == Approx (40.0f).margin (0.01f));
        CHECK (lossDb (in, whole.out, breathFrom + 0.03, breathTo - 0.03) == Approx (40.0).margin (0.1));
    }

    SECTION ("Quantité 100 % : la même chose, en entier ou non")
    {
        const auto usual = cleanTold (in, settingsWith (1.0f), tellBreath (false));
        const auto whole = cleanTold (in, settingsWith (1.0f), tellBreath (true));
        CHECK (highestReduction (usual, breathFrom, breathTo) == Approx (40.0f).margin (0.01f));
        CHECK (identical (usual.out, 0, whole.out, 0));
    }

    SECTION ("Quantité 0 : rien")
    {
        const auto whole = cleanTold (in, settingsWith (0.0f), tellBreath (true));
        CHECK (juce::exactlyEqual (highestReduction (whole, 0.0, 3.0), 0.0f));
        CHECK (identical (in, 0, whole.out, 0));
    }

    SECTION ("module éteint : rien")
    {
        const auto whole = cleanTold (in, settingsWith (1.0f, false, false), tellBreath (true));
        CHECK (identical (in, 0, whole.out, 0));
    }
}

TEST_CASE ("d'une étendue prise à une étendue libre, la réduction glisse sans saut", "[breath]")
{
    // Room noise; 60 dB ordered from the first sample claimed to the last.
    const auto in = room (1.5, -60.0);

    const auto told = cleanTold (in, settingsWith (1.0f), [] (std::int64_t sample, BreathControl& control)
    {
        if (sample < at (0.5) || sample >= at (1.0))
            return;

        control.claim (sample, sample);
        control.orderBreath (sample, 1.0f, -10.0f, 60.0f, false);
    });

    CHECK (highestReduction (told, 0.6, 0.9) == Approx (60.0f).margin (0.01f));
    CHECK (lowestReduction (told, 0.52, 0.99) == Approx (60.0f).margin (0.01f));
    CHECK (juce::exactlyEqual (highestReduction (told, 0.0, 0.499), 0.0f));
    CHECK (juce::exactlyEqual (highestReduction (told, 1.02, 1.5), 0.0f));

    // In and out in 10 ms: never faster.
    float largest = 0.0f;

    for (size_t i = 1; i < told.reduction.size(); ++i)
        largest = juce::jmax (largest, std::abs (told.reduction[i] - told.reduction[i - 1]));

    CHECK (largest <= 1.01f * 60.0f / (float) at (0.010));
    CHECK (largest >= 0.5f * 60.0f / (float) at (0.010));
}

TEST_CASE ("respirations : Quantité qui tombe à 0 au milieu d'une respiration retirée en entier ne fait pas de saut", "[breath]")
{
    const auto in = scene();
    const int foresight = foresightFor (sampleRate);

    const auto told = clean (in, settingsWith (0.4f), 0.5f, sampleRate, [&] (std::int64_t time, BreathControl& control)
    {
        // The knob is at 0 for the sound from 1.5 s on; the module is told
        // as the path tells it: with the settings of the sound being played.
        if (time - foresight == at (1.5))
            control.setSettings (settingsWith (0.0f));

        const std::int64_t sample = time - 1 - at (ordersLag);

        if (sample >= 0)
            tellBreath (true) (sample, control);
    });

    CHECK (highestReduction (told, breathFrom + 0.03, 1.49) == Approx (40.0f).margin (0.01f));
    CHECK (juce::exactlyEqual (highestReduction (told, 1.52, 3.0), 0.0f));

    float largest = 0.0f;

    for (size_t i = (size_t) at (1.4); i < (size_t) at (1.6); ++i)
        largest = juce::jmax (largest, std::abs (told.reduction[i] - told.reduction[i - 1]));

    // 40 dB go: never in less than a couple of milliseconds.
    CHECK (largest <= 0.5f);
}

TEST_CASE ("respirations : des ordres hors de portée ne font rien", "[breath]")
{
    const auto in = scene();
    const auto alone = clean (in, settingsWith (1.0f));

    const auto told = clean (in, settingsWith (1.0f), 0.5f, sampleRate, [] (std::int64_t time, BreathControl& control)
    {
        // Not heard yet; long gone; the wrong way round; no number at all.
        control.claim (time + 1, time + 100000);
        control.orderBreath (time + 1, 1.0f, -20.0f, 40.0f, true);
        control.claim (time - 200000, time - 100000);
        control.orderBreath (time - 100000, 1.0f, -20.0f, 40.0f, true);
        control.claim (time - 10, time - 20);
        control.claim (std::numeric_limits<std::int64_t>::min(), -1);
        control.orderBreath (time - 10, std::numeric_limits<float>::quiet_NaN(), -20.0f, 40.0f, false);
        control.orderBreath (time - 11, 1.0f, std::numeric_limits<float>::quiet_NaN(), 40.0f, false);
        control.orderBreath (time - 12, 1.0f, -20.0f, std::numeric_limits<float>::infinity(), false);
    });

    CHECK (identical (alone.out, 0, told.out, 0));
}
