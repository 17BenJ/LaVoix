#include "dsp/PitchShifter.h"
#include "dsp/Timing.h"
#include "dsp/VoiceStack.h"
#include "music/Scales.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <juce_audio_basics/juce_audio_basics.h>

#include <cmath>
#include <limits>

using Catch::Approx;

namespace
{
constexpr double sampleRate = 48000.0;
const float root2 = std::sqrt (2.0f);

int samplesOf (double seconds)
{
    return (int) std::lround (seconds * sampleRate);
}

float semitones (double count)
{
    return (float) std::pow (2.0, count / 12.0);
}

float cents (double count)
{
    return (float) std::pow (2.0, count / 1200.0);
}

/** The stack and the engine it hands its voices to. */
struct Rig
{
    explicit Rig (bool stereo = true)
    {
        shifter.prepare (sampleRate, stereo ? 2 : 1, 0, timing::engineLatencySamples (sampleRate));
        stack.prepare (sampleRate, stereo);
    }

    /** Takes the settings and lets them settle: no fade after a reset. */
    void start (const VoiceStack::Settings& settings)
    {
        stack.reset();
        stack.setSettings (settings);
        stack.advance (shifter);
    }

    bool run (double seconds)
    {
        bool sounding = false;

        for (int i = 0; i < samplesOf (seconds); ++i)
            sounding = stack.advance (shifter);

        return sounding;
    }

    PitchShifter::ExtraVoice voice (int index) const { return shifter.getExtraVoice (index); }

    bool silent (int index) const
    {
        return juce::exactlyEqual (voice (index).left, 0.0f) && juce::exactlyEqual (voice (index).right, 0.0f);
    }

    PitchShifter shifter;
    VoiceStack stack;
};

const scales::Mask aMinor = scales::maskFor (9, scales::Type::minor, 0);
} // namespace

TEST_CASE ("tout éteint : aucune voix ne sonne", "[stack]")
{
    Rig rig;
    rig.start ({});

    CHECK_FALSE (rig.run (0.1));

    for (int i = 0; i < PitchShifter::maxExtraVoices; ++i)
        CHECK (rig.silent (i));
}

TEST_CASE ("les harmonies prennent leur note dans la gamme", "[stack]")
{
    Rig rig;
    VoiceStack::Settings settings;
    settings.harmonyOn = true;
    rig.start (settings);

    float ratios[PitchShifter::maxExtraVoices] = {};

    // La: a third up is Do in La minor, a fifth up Mi, an octave down La.
    rig.stack.ratiosFor (57.0f, aMinor, 1.0f, ratios);
    CHECK (ratios[0] == Approx (semitones (3.0)).margin (1.0e-4));
    CHECK (ratios[1] == Approx (semitones (7.0)).margin (1.0e-4));
    CHECK (ratios[2] == Approx (0.5).margin (1.0e-4));

    // With every note allowed, the third is the major one.
    rig.stack.ratiosFor (57.0f, scales::allNotes, 1.0f, ratios);
    CHECK (ratios[0] == Approx (semitones (4.0)).margin (1.0e-4));

    // Sung between two notes: counted from the nearest.
    rig.stack.ratiosFor (57.4f, aMinor, 1.0f, ratios);
    CHECK (ratios[0] == Approx (semitones (3.0)).margin (1.0e-4));
    rig.stack.ratiosFor (59.3f, aMinor, 1.0f, ratios); // Si: a third up is Ré
    CHECK (ratios[0] == Approx (semitones (3.0)).margin (1.0e-4));
    rig.stack.ratiosFor (60.0f, aMinor, 1.0f, ratios); // Do: a third up is Mi
    CHECK (ratios[0] == Approx (semitones (4.0)).margin (1.0e-4));
}

TEST_CASE ("les harmonies suivent la correction de la voix", "[stack]")
{
    Rig rig;
    VoiceStack::Settings settings;
    settings.harmonyOn = true;
    rig.start (settings);

    float ratios[PitchShifter::maxExtraVoices] = {};
    rig.stack.ratiosFor (57.0f, aMinor, 1.02f, ratios);

    CHECK (ratios[0] == Approx (1.02 * semitones (3.0)).margin (1.0e-4));
    CHECK (ratios[1] == Approx (1.02 * semitones (7.0)).margin (1.0e-4));
    CHECK (ratios[2] == Approx (1.02 * 0.5).margin (1.0e-4));
}

TEST_CASE ("le doubleur désaccorde ses deux copies de part et d'autre", "[stack]")
{
    Rig rig;
    VoiceStack::Settings settings;
    settings.doublerOn = true;
    settings.doublerDetuneCents = 10.0f;
    rig.start (settings);

    float ratios[PitchShifter::maxExtraVoices] = {};
    rig.stack.ratiosFor (57.0f, aMinor, 1.02f, ratios);

    CHECK (ratios[3] == Approx (1.02 * cents (-10.0)).margin (1.0e-5));
    CHECK (ratios[4] == Approx (1.02 * cents (10.0)).margin (1.0e-5));
}

TEST_CASE ("niveaux et places", "[stack]")
{
    VoiceStack::Settings settings;
    settings.harmonyOn = true;
    settings.harmonyLevel = { 1.0f, 0.4f, 0.0f };
    settings.harmonyWidth = 1.0f;
    settings.doublerOn = true;
    settings.doublerAmount = 0.5f;
    settings.doublerWidth = 1.0f;

    const float second = std::pow (0.4f, 1.5f), copy = std::pow (0.5f, 1.5f);

    SECTION ("en stéréo, au plus large")
    {
        Rig rig;
        rig.start ({});
        rig.stack.setSettings (settings);
        CHECK (rig.run (0.03));

        // First harmony hard left, second hard right, third silent.
        CHECK (rig.voice (0).left == Approx (root2).margin (1.0e-4));
        CHECK (juce::exactlyEqual (rig.voice (0).right, 0.0f));
        CHECK (juce::exactlyEqual (rig.voice (1).left, 0.0f));
        CHECK (rig.voice (1).right == Approx (root2 * second).margin (1.0e-4));
        CHECK (rig.silent (2));

        // The doubler: one copy on each side.
        CHECK (rig.voice (3).left == Approx (root2 * copy).margin (1.0e-4));
        CHECK (juce::exactlyEqual (rig.voice (3).right, 0.0f));
        CHECK (juce::exactlyEqual (rig.voice (4).left, 0.0f));
        CHECK (rig.voice (4).right == Approx (root2 * copy).margin (1.0e-4));

        const float delays[] = { 0.009f, 0.014f, 0.006f, 0.012f, 0.019f };

        for (int i = 0; i < PitchShifter::maxExtraVoices; ++i)
        {
            INFO ("voix " << i);
            CHECK (rig.voice (i).delaySeconds == Approx (delays[i]).margin (1.0e-6));
            CHECK (rig.voice (i).notesOnly == (i < VoiceStack::numHarmonies));
        }
    }

    SECTION ("en stéréo, au centre")
    {
        settings.harmonyWidth = 0.0f;
        settings.doublerWidth = 0.0f;
        settings.harmonyLevel = { 1.0f, 0.4f, 0.5f };

        Rig rig;
        rig.start (settings);

        CHECK (rig.voice (0).left == Approx (1.0f).margin (1.0e-4));
        CHECK (rig.voice (0).right == Approx (1.0f).margin (1.0e-4));
        CHECK (rig.voice (1).left == Approx (second).margin (1.0e-4));
        CHECK (rig.voice (1).right == Approx (second).margin (1.0e-4));
        CHECK (rig.voice (2).left == Approx (copy).margin (1.0e-4));
        CHECK (rig.voice (2).right == Approx (copy).margin (1.0e-4));
        CHECK (rig.voice (3).left == Approx (copy).margin (1.0e-4));
        CHECK (rig.voice (3).right == Approx (copy).margin (1.0e-4));
    }

    SECTION ("la troisième harmonie reste au centre, quelle que soit la largeur")
    {
        settings.harmonyLevel = { 1.0f, 0.4f, 0.5f };

        Rig rig;
        rig.start (settings);

        CHECK (rig.voice (2).left == Approx (copy).margin (1.0e-4));
        CHECK (rig.voice (2).right == Approx (copy).margin (1.0e-4));
    }

    SECTION ("en mono : un seul gain, pas de place")
    {
        Rig rig (false);
        rig.start (settings);

        CHECK (rig.voice (0).left == Approx (1.0f).margin (1.0e-4));
        CHECK (rig.voice (1).left == Approx (second).margin (1.0e-4));
        CHECK (rig.voice (3).left == Approx (copy).margin (1.0e-4));
        CHECK (rig.voice (4).left == Approx (copy).margin (1.0e-4));

        for (int i = 0; i < PitchShifter::maxExtraVoices; ++i)
            CHECK (juce::exactlyEqual (rig.voice (i).right, 0.0f));
    }
}

TEST_CASE ("un interrupteur fond ses voix en 20 ms", "[stack]")
{
    Rig rig;
    VoiceStack::Settings settings;
    settings.harmonyLevel = { 1.0f, 0.4f, 0.0f };
    settings.harmonyWidth = 0.0f;
    rig.start (settings);
    REQUIRE (rig.silent (0));

    settings.harmonyOn = true;
    rig.stack.setSettings (settings);

    int fullAfter = -1;
    float before = 0.0f;

    for (int i = 0; i < samplesOf (0.05); ++i)
    {
        CHECK (rig.stack.advance (rig.shifter));
        const float gain = rig.voice (0).left;

        if (fullAfter < 0)
        {
            REQUIRE (gain > before);

            if (gain >= 0.9999f)
                fullAfter = i + 1;
        }
        else
        {
            REQUIRE (gain == Approx (1.0f).margin (1.0e-4));
        }

        before = gain;
    }

    INFO ("plein après " << fullAfter << " échantillons");
    CHECK (std::abs (fullAfter - samplesOf (0.02)) <= samplesOf (0.001));

    settings.harmonyOn = false;
    rig.stack.setSettings (settings);
    rig.run (0.021);
    CHECK (rig.silent (0));
    CHECK (rig.silent (1));
    CHECK_FALSE (rig.stack.advance (rig.shifter));
}

TEST_CASE ("un niveau tourné glisse au lieu de sauter", "[stack]")
{
    Rig rig;
    VoiceStack::Settings settings;
    settings.harmonyOn = true;
    settings.harmonyLevel = { 0.2f, 0.0f, 0.0f };
    settings.harmonyWidth = 0.0f;
    rig.start (settings);

    settings.harmonyLevel[0] = 1.0f;
    settings.harmonyWidth = 1.0f;
    rig.stack.setSettings (settings);

    float before = rig.voice (0).left;
    float largest = 0.0f;

    for (int i = 0; i < samplesOf (0.03); ++i)
    {
        rig.stack.advance (rig.shifter);
        largest = juce::jmax (largest, std::abs (rig.voice (0).left - before));
        before = rig.voice (0).left;
    }

    // All the way in 20 ms: never more than a few thousandths at a time.
    CHECK (largest <= 0.005f);
    CHECK (rig.voice (0).left == Approx (root2).margin (1.0e-4));
    CHECK (juce::exactlyEqual (rig.voice (0).right, 0.0f));
}

TEST_CASE ("après reset, les réglages sont pris tels quels", "[stack]")
{
    Rig rig;
    rig.start ({});
    rig.run (0.01);

    VoiceStack::Settings settings;
    settings.harmonyOn = true;
    settings.harmonyLevel = { 1.0f, 0.4f, 0.0f };
    settings.harmonyWidth = 0.0f;
    settings.doublerOn = true;
    settings.doublerDetuneCents = 25.0f;

    rig.stack.reset();
    rig.stack.setSettings (settings);
    CHECK (rig.stack.advance (rig.shifter));

    CHECK (rig.voice (0).left == Approx (1.0f).margin (1.0e-4));
    CHECK (rig.voice (3).left == Approx (root2 * std::pow (0.5f, 1.5f)).margin (1.0e-4));

    float ratios[PitchShifter::maxExtraVoices] = {};
    rig.stack.ratiosFor (57.0f, aMinor, 1.0f, ratios);
    CHECK (ratios[4] == Approx (cents (25.0)).margin (1.0e-5));
}

TEST_CASE ("des intervalles hors liste ne cassent rien", "[stack]")
{
    Rig rig;
    VoiceStack::Settings settings;
    settings.harmonyOn = true;
    settings.harmonyInterval = { -3, 99, 4 };
    rig.start (settings);

    float ratios[PitchShifter::maxExtraVoices] = {};
    rig.stack.ratiosFor (57.0f, aMinor, 1.0f, ratios);

    CHECK (ratios[0] == Approx (0.5).margin (1.0e-4));              // the first of the list: an octave down
    CHECK (ratios[1] == Approx (2.0).margin (1.0e-4));              // the last: an octave up
    CHECK (ratios[2] == Approx (semitones (-4.0)).margin (1.0e-4)); // a third down from La in La minor: Fa

    // No note to count from, or none that is a number: the voices stay with the voice.
    for (const float note : { -1.0f, std::numeric_limits<float>::quiet_NaN(), 1.0e9f })
    {
        rig.stack.ratiosFor (note, aMinor, 1.03f, ratios);

        for (int i = 0; i < VoiceStack::numHarmonies; ++i)
            CHECK (std::isfinite (ratios[i]));
    }

    // An empty scale: the plain intervals.
    rig.stack.ratiosFor (57.0f, 0, 1.0f, ratios);
    CHECK (ratios[2] == Approx (semitones (-4.0)).margin (1.0e-4));
}

TEST_CASE ("une harmonie que la correction pousse hors de portée se rapproche d'une octave", "[stack]")
{
    Rig rig;
    VoiceStack::Settings settings;
    settings.harmonyOn = true;
    settings.harmonyInterval = { (int) scales::Interval::octaveDown, (int) scales::Interval::octaveUp,
                                 (int) scales::Interval::sixthUp };
    rig.start (settings);

    float ratios[PitchShifter::maxExtraVoices] = {};

    // The voice pulled three semitones down: an octave under it is lower than
    // the engine can sing. The same note an octave nearer, not a note beside.
    rig.stack.ratiosFor (57.0f, scales::allNotes, semitones (-3.0), ratios);
    CHECK (ratios[0] == Approx (semitones (-3.0)).margin (1.0e-4));
    CHECK (ratios[1] == Approx (2.0 * semitones (-3.0)).margin (1.0e-4));

    // Pushed four semitones up: the same for the octave above.
    rig.stack.reset();
    rig.stack.ratiosFor (57.0f, scales::allNotes, semitones (4.0), ratios);
    CHECK (ratios[1] == Approx (semitones (4.0)).margin (1.0e-4));
    CHECK (ratios[0] == Approx (0.5 * semitones (4.0)).margin (1.0e-4));

    // Whatever the correction and the interval: within the engine's reach,
    // and on the note asked for, whole octaves apart.
    for (int interval = 0; interval < scales::numIntervals; ++interval)
        for (double correction = -6.5; correction <= 6.5; correction += 0.25)
        {
            settings.harmonyInterval = { interval, interval, interval };
            rig.start (settings);
            rig.stack.ratiosFor (57.0f, scales::allNotes, semitones (correction), ratios);

            const int harmony = scales::harmonyNote (57, (scales::Interval) interval, scales::allNotes);
            const double asked = semitones (correction) * semitones ((double) (harmony - 57));
            const double octaves = std::log2 ((double) ratios[0] / asked);

            INFO ("intervalle " << interval << ", correction de " << correction << " demi-tons : " << ratios[0]);
            CHECK (ratios[0] >= PitchShifter::minExtraRatio);
            CHECK (ratios[0] <= PitchShifter::maxExtraRatio);
            CHECK (std::abs (octaves - std::round (octaves)) <= 1.0e-3);
            CHECK (std::abs (octaves) <= 1.001);
        }
}

TEST_CASE ("une harmonie rapprochée ne saute pas d'octave pour un rien", "[stack]")
{
    Rig rig;
    VoiceStack::Settings settings;
    settings.harmonyOn = true;
    settings.harmonyInterval = { (int) scales::Interval::octaveDown, (int) scales::Interval::octaveUp,
                                 (int) scales::Interval::thirdUp };
    rig.start (settings);

    float ratios[PitchShifter::maxExtraVoices] = {};

    // Just inside the reach, coming from inside: the true octave.
    rig.stack.ratiosFor (57.0f, scales::allNotes, semitones (-1.7), ratios);
    CHECK (ratios[0] == Approx (0.5 * semitones (-1.7)).margin (1.0e-4));

    // Out of reach: an octave nearer...
    rig.stack.ratiosFor (57.0f, scales::allNotes, semitones (-3.0), ratios);
    CHECK (ratios[0] == Approx (semitones (-3.0)).margin (1.0e-4));

    // ...and it stays there while the correction hovers at the edge (a vibrato)...
    rig.stack.ratiosFor (57.0f, scales::allNotes, semitones (-1.7), ratios);
    CHECK (ratios[0] == Approx (semitones (-1.7)).margin (1.0e-4));

    // ...until the true octave is well within reach again.
    rig.stack.ratiosFor (57.0f, scales::allNotes, semitones (-0.5), ratios);
    CHECK (ratios[0] == Approx (0.5 * semitones (-0.5)).margin (1.0e-4));

    // The same from the top.
    rig.stack.ratiosFor (57.0f, scales::allNotes, semitones (3.0), ratios);
    CHECK (ratios[1] == Approx (semitones (3.0)).margin (1.0e-4));
    rig.stack.ratiosFor (57.0f, scales::allNotes, semitones (1.9), ratios);
    CHECK (ratios[1] == Approx (semitones (1.9)).margin (1.0e-4));
    rig.stack.ratiosFor (57.0f, scales::allNotes, semitones (0.5), ratios);
    CHECK (ratios[1] == Approx (2.0 * semitones (0.5)).margin (1.0e-4));

    // A reset forgets it.
    rig.stack.ratiosFor (57.0f, scales::allNotes, semitones (-3.0), ratios);
    rig.stack.reset();
    rig.stack.ratiosFor (57.0f, scales::allNotes, semitones (-1.7), ratios);
    CHECK (ratios[0] == Approx (0.5 * semitones (-1.7)).margin (1.0e-4));
}
