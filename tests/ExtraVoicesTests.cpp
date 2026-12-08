#include "dsp/PitchShifter.h"
#include "dsp/Timing.h"
#include "support/Measure.h"
#include "support/ShifterBench.h"
#include "support/VoiceSynth.h"
#include "TestHelpers.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <limits>

using namespace testing;
using namespace testing::shifter;

namespace
{
using Voice = PitchShifter::ExtraVoice;

/** One ratio for the voice itself and one for each extra voice. */
struct Choir final : PitchShifter::CycleListener
{
    Choir (float leadRatio, std::array<float, PitchShifter::maxExtraVoices> extraRatios)
        : lead (leadRatio), extras (extraRatios)
    {
    }

    float cycleFound (bool, float, float) noexcept override { return lead; }

    void extraRatiosFor (bool, float, float, float* ratios) noexcept override
    {
        for (size_t i = 0; i < extras.size(); ++i)
            ratios[i] = extras[i];
    }

    float lead;
    std::array<float, PitchShifter::maxExtraVoices> extras;
};

Choir firstVoiceAt (float ratio)
{
    return Choir (1.0f, { ratio, 1.0f, 1.0f, 1.0f, 1.0f });
}

/** The second in the middle of a 1.5 s sound, `delay` samples later. */
const float* middleOf (const juce::AudioBuffer<float>& sound, int channel = 0, int delay = 0)
{
    return sound.getReadPointer (channel) + at (0.25) + delay;
}

const int middleLength = at (1.0);

/** The engine with its first extra voice set, on a sound. */
Run sing (const juce::AudioBuffer<float>& in, const Voice& first, PitchShifter::CycleListener* listener,
          float formant = 1.0f)
{
    Bench bench (sampleRate, in.getNumChannels());
    bench.extraWanted = true;
    bench.shifter.setListener (listener);
    bench.shifter.setFormantRatio (formant);
    bench.shifter.setExtraVoice (0, first);
    return bench.run (in);
}

bool silent (const juce::AudioBuffer<float>& sound, int channel)
{
    for (int i = 0; i < sound.getNumSamples(); ++i)
        if (! juce::exactlyEqual (sound.getSample (channel, i), 0.0f))
            return false;

    return true;
}

float largestStep (const juce::AudioBuffer<float>& sound, int channel = 0)
{
    float largest = 0.0f;

    for (int i = 1; i < sound.getNumSamples(); ++i)
        largest = juce::jmax (largest, std::abs (sound.getSample (channel, i) - sound.getSample (channel, i - 1)));

    return largest;
}

double centroidOf (const float* sound, double fundamentalHz)
{
    return harmonicCentroidHz (sound, middleLength, sampleRate, fundamentalHz, 200.0, 4000.0);
}
} // namespace

TEST_CASE ("sans voix en plus, le bus est muet et la voix n'a pas changé d'un bit", "[voices]")
{
    const auto sound = vowelAt (220.0, 1.0);
    Fixed asked (1.06f), askedAgain (1.06f);
    const auto plain = shift (sound, sampleRate, &asked);

    Bench bench (sampleRate, 1);
    bench.extraWanted = true;
    bench.shifter.setListener (&askedAgain);
    const auto run = bench.run (sound);

    CHECK (silent (run.extra, 0));
    CHECK (silent (run.extra, 1));
    CHECK (identical (run.shifted, 0, plain.shifted, 0));
    CHECK (identical (run.dry, 0, plain.dry, 0));
}

TEST_CASE ("une voix en plus chante à son propre rapport", "[voices]")
{
    const auto sound = vowelAt (220.0, 1.5);
    auto choir = firstVoiceAt (semitones (4.0));
    const auto run = sing (sound, { 1.0f, 0.0f, 0.0f, true }, &choir);

    const double note = measureFrequency (middleOf (run.extra, 0, run.latency), middleLength, sampleRate, 277.18);
    INFO ("note : " << note << " Hz");
    CHECK (std::abs (centsBetween (note, 277.18)) <= 2.0);

    const double level = levelDb (middleOf (run.extra, 0, run.latency), middleLength);
    INFO ("niveau : " << level << " dB pour " << levelDb (middleOf (sound), middleLength) << " dB en entrée");
    CHECK (std::abs (level - levelDb (middleOf (sound), middleLength)) <= 1.5);

    CHECK (silent (run.extra, 1));

    // The voice itself is what it was without company.
    Choir alone (1.0f, { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f });
    CHECK (identical (run.shifted, 0, shift (sound, sampleRate, &alone).shifted, 0));
    CHECK (run.lateGrains == 0);
}

TEST_CASE ("sans consigne, une voix en plus suit la voix principale", "[voices]")
{
    const auto sound = vowelAt (220.0, 1.5);
    Fixed asked (semitones (2.0));
    const auto run = sing (sound, { 1.0f, 0.0f, 0.0f, true }, &asked);

    const double note = measureFrequency (middleOf (run.extra, 0, run.latency), middleLength, sampleRate, 246.94);
    INFO ("note : " << note << " Hz");
    CHECK (std::abs (centsBetween (note, 246.94)) <= 2.0);
}

TEST_CASE ("elle garde le timbre de la voix", "[voices]")
{
    const auto sound = vowelAt (220.0, 1.5);
    auto choir = firstVoiceAt (1.5f);
    const auto run = sing (sound, { 1.0f, 0.0f, 0.0f, true }, &choir);

    const double moved = centroidOf (middleOf (run.extra, 0, run.latency), 330.0) / centroidOf (middleOf (sound), 220.0);
    INFO ("le timbre a bougé de " << moved);
    CHECK (moved >= 0.88);
    CHECK (moved <= 1.12);
}

TEST_CASE ("le formant vaut pour toutes les voix", "[voices]")
{
    const auto sound = vowelAt (220.0, 1.5);
    auto choir = firstVoiceAt (1.5f);
    const auto run = sing (sound, { 1.0f, 0.0f, 0.0f, true }, &choir, 1.4f);

    const double moved = centroidOf (middleOf (run.extra, 0, run.latency), 330.0) / centroidOf (middleOf (sound), 220.0);
    INFO ("le timbre a bougé de " << moved << " pour 1,4 demandé");
    CHECK (moved >= 0.88 * 1.4);
    CHECK (moved <= 1.12 * 1.4);
}

TEST_CASE ("une voix de notes se tait sur un bruit", "[voices]")
{
    const auto sound = hiss (0.6, sampleRate, 5u);
    auto choir = firstVoiceAt (1.5f);
    const auto run = sing (sound, { 1.0f, 1.0f, 0.0f, true }, &choir);

    const double in = levelDb (sound.getReadPointer (0), sound.getNumSamples());
    CHECK (levelDb (run.extra.getReadPointer (0), sound.getNumSamples()) <= in - 80.0);
    CHECK (levelDb (run.extra.getReadPointer (1), sound.getNumSamples()) <= in - 80.0);
}

TEST_CASE ("une voix entière rend le bruit tel quel", "[voices]")
{
    const auto sound = hiss (0.6, sampleRate, 5u);
    auto choir = firstVoiceAt (1.5f);
    const auto run = sing (sound, { 1.0f, 1.0f, 0.0f, false }, &choir);
    const auto expected = delayed (sound, run.latency);

    for (int side = 0; side < 2; ++side)
    {
        juce::AudioBuffer<float> heard (1, sound.getNumSamples());
        heard.copyFrom (0, 0, run.extra, side, 0, sound.getNumSamples());
        CHECK (maxDifferenceDb (heard, expected, 0, sound.getNumSamples()) <= -60.0);
    }
}

TEST_CASE ("une voix sort plus tard de son retard", "[voices]")
{
    const auto sound = vowelAt (220.0, 1.0);
    auto choir = firstVoiceAt (1.0f);
    const auto run = sing (sound, { 1.0f, 0.0f, 0.012f, true }, &choir);

    // Sung notes only: compared once the note is there on both sides.
    const int from = at (0.2);
    const int delay = measureDelay (run.shifted.getReadPointer (0) + from, run.extra.getReadPointer (0) + from,
                                    at (0.6), at (0.03));
    INFO ("retard mesuré : " << delay << " échantillons");
    CHECK (std::abs (delay - 576) <= 2);
}

TEST_CASE ("les gains placent la voix", "[voices]")
{
    const auto sound = vowelAt (220.0, 1.5);
    auto choir = firstVoiceAt (semitones (4.0));
    const auto run = sing (sound, { 0.5f, 0.25f, 0.0f, true }, &choir);

    const double left = levelDb (middleOf (run.extra, 0, run.latency), middleLength);
    const double right = levelDb (middleOf (run.extra, 1, run.latency), middleLength);
    INFO ("gauche " << left << " dB, droite " << right << " dB");
    CHECK (std::abs ((left - right) - 6.0206) <= 0.5);
    CHECK (std::abs (left - (levelDb (middleOf (sound), middleLength) - 6.0206)) <= 1.5);
}

TEST_CASE ("les voix en plus chantent la somme des deux canaux", "[voices]")
{
    const auto voice = vowelAt (220.0, 1.5);
    const int length = voice.getNumSamples();
    auto choir = firstVoiceAt (1.0f);

    juce::AudioBuffer<float> same (2, length), opposed (2, length);

    for (int ch = 0; ch < 2; ++ch)
    {
        same.copyFrom (ch, 0, voice, 0, 0, length);
        opposed.copyFrom (ch, 0, voice, 0, 0, length);
    }

    opposed.applyGain (1, 0, length, -1.0f);

    const double in = levelDb (middleOf (voice), middleLength);

    const auto together = sing (same, { 1.0f, 1.0f, 0.0f, false }, &choir);
    CHECK (std::abs (levelDb (middleOf (together.extra, 0, together.latency), middleLength) - in) <= 1.5);

    // Nothing left to sing; the voice itself still comes out, each side as it went in.
    const auto apart = sing (opposed, { 1.0f, 1.0f, 0.0f, false }, &choir);
    CHECK (levelDb (apart.extra.getReadPointer (0), length) <= in - 80.0);
    CHECK (levelDb (apart.extra.getReadPointer (1), length) <= in - 80.0);
    CHECK (maxDifferenceDb (apart.shifted, delayed (opposed, apart.latency), 0, length) <= -100.0);
}

TEST_CASE ("une voix allumée en pleine note entre sans clic", "[voices]")
{
    const auto sound = vowelAt (220.0, 1.5);
    auto choir = firstVoiceAt (semitones (4.0));

    Bench bench (sampleRate, 1);
    bench.extraWanted = true;
    bench.shifter.setListener (&choir);
    bench.eachSample = [&bench] (int sample)
    {
        if (sample == at (0.5))
            bench.shifter.setExtraVoice (0, { 1.0f, 0.0f, 0.0f, true });
    };
    const auto run = bench.run (sound);

    int firstSound = -1;

    for (int i = 0; i < run.extra.getNumSamples() && firstSound < 0; ++i)
        if (! juce::exactlyEqual (run.extra.getSample (0, i), 0.0f))
            firstSound = i;

    // Not before it was asked, and no later than the sound of that moment.
    INFO ("premier son à " << firstSound << " échantillons");
    REQUIRE (firstSound >= at (0.5));
    CHECK (firstSound <= at (0.5) + run.latency);

    // The steepest step of the same voice once it is there.
    const auto steady = sing (sound, { 1.0f, 0.0f, 0.0f, true }, &choir);
    INFO ("plus grand saut : " << largestStep (run.extra) << ", de la voix installée : " << largestStep (steady.extra));
    CHECK (largestStep (run.extra) <= 1.5f * largestStep (steady.extra));

    // At full level within 30 ms.
    const double full = levelDb (steady.extra.getReadPointer (0) + at (1.0), at (0.3));
    const double early = levelDb (run.extra.getReadPointer (0) + firstSound + at (0.03), at (0.1));
    INFO ("30 ms après son entrée : " << early << " dB pour " << full << " dB une fois installée");
    CHECK (std::abs (early - full) <= 1.5);
}

TEST_CASE ("cinq voix de la plus grave à la plus aiguë : aucun grain en retard", "[voices]")
{
    const float ratios[] = { 0.45f, 0.75f, 1.26f, 1.5f, 2.25f };
    const float delays[] = { 0.0f, 0.0075f, 0.015f, 0.0225f, 0.030f };
    const int inputDelay = timing::deEsserLookaheadSamples (sampleRate);
    juce::uint32 seed = 21;

    for (const double hz : { 58.0, 220.0, 1100.0 })
    {
        // An uneven voice: no two cycles the same length.
        const auto sound = synthPulses (sampleRate, at (1.0), hz, hz < 100.0 ? 0.03 : 0.1, seed++);

        for (const float formant : { 0.5f, 2.0f })
        {
            for (const float leadRatio : { 0.5f, 1.0f, 2.0f })
            {
                Choir choir (leadRatio, { ratios[0], ratios[1], ratios[2], ratios[3], ratios[4] });
                Bench bench (sampleRate, 1, inputDelay);
                bench.extraWanted = true;
                bench.shifter.setListener (&choir);
                bench.shifter.setFormantRatio (formant);

                for (int i = 0; i < PitchShifter::maxExtraVoices; ++i)
                    bench.shifter.setExtraVoice (i, { 0.4f, 0.3f, delays[i], i < 3 });

                const auto run = bench.run (sound);

                INFO ("voix à " << hz << " Hz, formant " << formant << ", rapport de la voix " << leadRatio);
                CHECK (run.lateGrains == 0);
                CHECK (allFinite (run.shifted));
                CHECK (allFinite (run.extra));
                CHECK (levelDb (run.extra.getReadPointer (0) + at (0.3), at (0.5)) > -60.0);
            }
        }
    }
}

TEST_CASE ("hors de leurs bornes, les réglages d'une voix en plus sont ramenés dedans", "[voices]")
{
    const auto sound = vowelAt (220.0, 1.0);
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float infinite = std::numeric_limits<float>::infinity();

    // A ratio beyond the bounds sings at the bound; one that is no number, with the voice itself.
    Choir choir (1.0f, { 10.0f, 0.01f, nan, infinite, 1.0f });
    Bench bench (sampleRate, 1);
    bench.extraWanted = true;
    bench.shifter.setListener (&choir);
    bench.shifter.setExtraVoice (0, { 1.0f, 0.0f, 5.0f, true });    // five seconds late: 30 ms
    bench.shifter.setExtraVoice (1, { nan, infinite, nan, true });  // no gain at all
    bench.shifter.setExtraVoice (2, { 0.0f, 1.0f, -1.0f, true });   // earlier than the voice: with it
    bench.shifter.setExtraVoice (-1, { 1.0f, 1.0f, 0.0f, false });  // no such voice
    bench.shifter.setExtraVoice (PitchShifter::maxExtraVoices, { 1.0f, 1.0f, 0.0f, false });
    const auto run = bench.run (sound);

    CHECK (allFinite (run.extra));
    CHECK (run.lateGrains == 0);

    const int from = at (0.3), length = at (0.5);
    const double high = measureFrequency (run.extra.getReadPointer (0) + from, length, sampleRate,
                                          220.0 * PitchShifter::maxExtraRatio);
    CHECK (std::abs (centsBetween (high, 220.0 * PitchShifter::maxExtraRatio)) <= 3.0);

    // The third voice sings with the voice itself, at the same moment.
    const double with = measureFrequency (run.extra.getReadPointer (1) + from, length, sampleRate, 220.0);
    CHECK (std::abs (centsBetween (with, 220.0)) <= 2.0);
    CHECK (measureDelay (run.shifted.getReadPointer (0) + from, run.extra.getReadPointer (1) + from, length, at (0.03)) <= 2);
}

TEST_CASE ("après reset, les voix en plus repartent de rien", "[voices]")
{
    const auto sound = vowelAt (220.0, 0.8);
    Choir choir (1.06f, { semitones (4.0), semitones (7.0), 0.5f, semitones (-0.1), semitones (0.1) });

    Bench bench (sampleRate, 1);
    bench.extraWanted = true;
    bench.shifter.setListener (&choir);
    bench.shifter.setFormantRatio (1.2f);

    for (int i = 0; i < PitchShifter::maxExtraVoices; ++i)
        bench.shifter.setExtraVoice (i, { 0.5f, 0.3f, 0.004f * (float) (i + 1), i < 3 });

    const auto first = bench.run (sound);
    bench.reset(); // in the middle of the note, the rings full
    const auto second = bench.run (sound);

    CHECK (identical (second.extra, 0, first.extra, 0));
    CHECK (identical (second.extra, 1, first.extra, 1));
    CHECK (identical (second.shifted, 0, first.shifted, 0));
    CHECK (first.lateGrains == 0);
    CHECK (second.lateGrains == 0);
}
