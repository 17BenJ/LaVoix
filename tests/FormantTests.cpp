#include "dsp/PitchShifter.h"
#include "dsp/Timing.h"
#include "support/Measure.h"
#include "support/ShifterBench.h"
#include "support/VoiceSynth.h"
#include "TestHelpers.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <utility>

using namespace testing;
using namespace testing::shifter;

namespace
{
/** The second in the middle of a 1.5 s sound, `delay` samples later. */
const float* middleOf (const juce::AudioBuffer<float>& sound, int delay = 0)
{
    return sound.getReadPointer (0) + at (0.25) + delay;
}

const int middleLength = at (1.0);

Run shiftTimbre (const juce::AudioBuffer<float>& in, float formant, PitchShifter::CycleListener* listener = nullptr,
                 double rate = sampleRate, int inputDelay = 0)
{
    Bench bench (rate, in.getNumChannels(), inputDelay);
    bench.shifter.setListener (listener);
    bench.shifter.setFormantRatio (formant);
    return bench.run (in);
}

/** Where the energy of the partials sits, from 200 to 4000 Hz. */
double centroidOf (const float* sound, double fundamentalHz)
{
    return harmonicCentroidHz (sound, middleLength, sampleRate, fundamentalHz, 200.0, 4000.0);
}

float largestStep (const juce::AudioBuffer<float>& sound)
{
    float largest = 0.0f;

    for (int i = 1; i < sound.getNumSamples(); ++i)
        largest = juce::jmax (largest, std::abs (sound.getSample (0, i) - sound.getSample (0, i - 1)));

    return largest;
}
} // namespace

TEST_CASE ("formant à 1 : pas un bit ne change", "[formant]")
{
    const std::pair<const char*, juce::AudioBuffer<float>> sounds[] = { { "voyelle", vowelAt (220.0, 1.0) },
                                                                        { "bruit", hiss (0.6, sampleRate, 5u) } };

    for (const auto& [name, sound] : sounds)
    {
        // Left where it is, then moved: the grains are then read between the samples.
        for (const float ratio : { 1.0f, 1.06f })
        {
            INFO (name << ", rapport de hauteur " << ratio);
            Fixed asked (ratio), askedAgain (ratio);
            const auto plain = shift (sound, sampleRate, &asked);
            const auto run = shiftTimbre (sound, 1.0f, &askedAgain);

            CHECK (identical (run.shifted, 0, plain.shifted, 0));
            CHECK (identical (run.dry, 0, plain.dry, 0));
        }
    }
}

TEST_CASE ("le timbre monte, la note reste", "[formant]")
{
    const auto sound = vowelAt (220.0, 1.5);
    const float formant = semitones (5.0);
    const auto run = shiftTimbre (sound, formant);

    const double note = measureFrequency (middleOf (run.shifted, run.latency), middleLength, sampleRate, 220.0);
    INFO ("note : " << note << " Hz");
    CHECK (std::abs (centsBetween (note, 220.0)) <= 2.0);

    const double moved = centroidOf (middleOf (run.shifted, run.latency), 220.0) / centroidOf (middleOf (sound), 220.0);
    INFO ("le timbre a bougé de " << moved << " pour " << formant << " demandé");
    CHECK (moved >= 0.88 * formant);
    CHECK (moved <= 1.12 * formant);
    CHECK (run.lateGrains == 0);
}

TEST_CASE ("le timbre descend, la note reste", "[formant]")
{
    const auto sound = vowelAt (220.0, 1.5);
    const float formant = semitones (-5.0);
    const auto run = shiftTimbre (sound, formant);

    const double note = measureFrequency (middleOf (run.shifted, run.latency), middleLength, sampleRate, 220.0);
    INFO ("note : " << note << " Hz");
    CHECK (std::abs (centsBetween (note, 220.0)) <= 2.0);

    const double moved = centroidOf (middleOf (run.shifted, run.latency), 220.0) / centroidOf (middleOf (sound), 220.0);
    INFO ("le timbre a bougé de " << moved << " pour " << formant << " demandé");
    CHECK (moved >= 0.88 * formant);
    CHECK (moved <= 1.12 * formant);
    CHECK (run.lateGrains == 0);
}

TEST_CASE ("le niveau reste le même", "[formant]")
{
    const auto sound = vowelAt (220.0, 1.5);
    const double before = levelDb (middleOf (sound), middleLength);

    for (const float formant : { 0.5f, 0.75f, 1.5f, 2.0f })
    {
        const auto run = shiftTimbre (sound, formant);
        const double after = levelDb (middleOf (run.shifted, run.latency), middleLength);

        // An octave darker, the partials of the note only meet every other
        // partial of the voice as it was sung: on this vowel the strongest
        // ones are skipped (see the next test).
        INFO ("formant " << formant << " : " << before << " dB avant, " << after << " dB après");
        CHECK (std::abs (after - before) <= (formant < 0.6f ? 6.0 : 1.5));
    }
}

TEST_CASE ("une octave plus sombre : chaque partiel prend la force de celui d'une octave plus haut", "[formant]")
{
    const auto sound = vowelAt (220.0, 1.5);
    const auto run = shiftTimbre (sound, 0.5f);

    // Twice as high in the voice as sung, and 3 dB more: half as many
    // partials carry the same power.
    for (int partial = 1; partial <= 6; ++partial)
    {
        const double sung = partialLevelDb (middleOf (sound), middleLength, sampleRate, 2.0 * partial * 220.0);
        const double moved = partialLevelDb (middleOf (run.shifted, run.latency), middleLength, sampleRate, partial * 220.0);

        INFO ("partiel " << partial << " : " << moved << " dB pour " << sung << " dB une octave plus haut");
        CHECK (std::abs (moved - (sung + 3.0103)) <= 1.0);
    }
}

TEST_CASE ("la voix au timbre déplacé reste une note propre", "[formant]")
{
    const auto sound = vowelAt (220.0, 1.5);

    for (const float formant : { 1.5f, 0.67f })
    {
        const auto run = shiftTimbre (sound, formant);
        const double offHarmonic = offHarmonicDb (middleOf (run.shifted, run.latency), middleLength, sampleRate, 220.0,
                                                  6000.0);
        INFO ("formant " << formant << ", hors harmoniques : " << offHarmonic << " dB");
        CHECK (offHarmonic <= -35.0);
    }
}

TEST_CASE ("une voix grave garde un timbre stable, même quand il ne peut pas descendre autant que demandé", "[formant]")
{
    // The grains of a low voice cannot all be laid down as long as an octave
    // darker asks. How much longer must not depend on when the analysis
    // answers, or the timbre flutters from one cycle to the next.
    const auto sound = vowelAt (80.0, 1.5);
    const auto run = shiftTimbre (sound, 0.5f, nullptr, sampleRate, timing::deEsserLookaheadSamples (sampleRate));

    const double offHarmonic = offHarmonicDb (middleOf (run.shifted, run.latency), middleLength, sampleRate, 80.0, 6000.0);
    INFO ("hors harmoniques : " << offHarmonic << " dB");
    CHECK (offHarmonic <= -35.0);

    const double moved = centroidOf (middleOf (run.shifted, run.latency), 80.0) / centroidOf (middleOf (sound), 80.0);
    INFO ("le timbre a bougé de " << moved);
    CHECK (moved < 0.75);
    CHECK (run.lateGrains == 0);
}

TEST_CASE ("un bruit garde son timbre", "[formant]")
{
    const auto sound = hiss (0.6, sampleRate, 5u);
    const auto run = shiftTimbre (sound, 2.0f);

    CHECK (maxDifferenceDb (run.shifted, delayed (sound, run.latency), 0, sound.getNumSamples()) <= -80.0);
    CHECK (run.lateGrains == 0);
}

TEST_CASE ("timbre et note bougent ensemble sans se gêner", "[formant]")
{
    const auto sound = vowelAt (220.0, 1.5);
    Fixed asked (1.5f);
    const auto run = shiftTimbre (sound, 0.8f, &asked);

    const double note = measureFrequency (middleOf (run.shifted, run.latency), middleLength, sampleRate, 330.0);
    INFO ("note : " << note << " Hz");
    CHECK (std::abs (centsBetween (note, 330.0)) <= 2.0);

    const double moved = centroidOf (middleOf (run.shifted, run.latency), 330.0) / centroidOf (middleOf (sound), 220.0);
    INFO ("le timbre a bougé de " << moved << " pour 0,8 demandé");
    CHECK (moved >= 0.88 * 0.8);
    CHECK (moved <= 1.12 * 0.8);
    CHECK (run.lateGrains == 0);
}

TEST_CASE ("aucun grain en retard, de la voix la plus grave à la plus aiguë", "[formant]")
{
    // As in the plugin, where the de-esser comes first and takes 5 ms.
    const int inputDelay = timing::deEsserLookaheadSamples (sampleRate);
    const int from = at (0.2), length = at (0.6);
    constexpr int slices = 4; // 150 ms each: four cycles of the lowest voice an octave down

    for (const double hz : { 58.0, 80.0, 110.0, 220.0, 440.0, 880.0, 1100.0 })
    {
        const auto sound = vowelAt (hz, 1.0);

        for (const float ratio : { 0.5f, 1.0f, 2.0f })
        {
            for (const float formant : { 0.5f, 2.0f })
            {
                Fixed asked (ratio);
                const auto run = shiftTimbre (sound, formant, &asked, sampleRate, inputDelay);
                const float* out = run.shifted.getReadPointer (0) + from + run.latency;
                const double level = levelDb (out, length);

                INFO ("voyelle " << hz << " Hz, rapport de hauteur " << ratio << ", formant " << formant << " : " << level
                                 << " dB");
                CHECK (run.lateGrains == 0);
                CHECK (asked.voicedCount() > 15);
                CHECK (allFinite (run.shifted));

                // No hole: the held note is as loud from one moment to the
                // next. (How loud depends on where its partials fall in the
                // moved timbre: on the highest notes, very little is left.)
                CHECK (level > -120.0);

                for (int slice = 0; slice < slices; ++slice)
                {
                    const double there = levelDb (out + slice * (length / slices), length / slices);
                    INFO ("tranche " << slice << " : " << there << " dB");
                    CHECK (std::abs (there - level) <= 3.0);
                }
            }
        }
    }
}

TEST_CASE ("le formant glissé pendant la note ne fait pas de clic", "[formant]")
{
    const auto sound = vowelAt (220.0, 1.5);

    // The brightest timbre has the steepest wave: nothing steeper may come
    // out on the way there.
    const float steepest = largestStep (shiftTimbre (sound, 2.0f).shifted);

    Bench bench (sampleRate, 1);
    bench.eachSample = [&bench] (int sample)
    {
        // From an octave down to an octave up in one second, block by block.
        if (sample % 64 == 0)
            bench.shifter.setFormantRatio (juce::jmin (2.0f, 0.5f * std::pow (4.0f, (float) sample / (float) sampleRate)));
    };
    const auto run = bench.run (sound);

    INFO ("plus grand saut : " << largestStep (run.shifted) << ", au timbre le plus aigu : " << steepest);
    CHECK (largestStep (run.shifted) <= 1.5f * steepest);
    CHECK (allFinite (run.shifted));
    CHECK (run.lateGrains == 0);
}
