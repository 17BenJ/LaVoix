#include "dsp/PitchCorrector.h"
#include "dsp/PitchShifter.h"
#include "dsp/Timing.h"
#include "dsp/VoiceAnalyzer.h"
#include "support/Measure.h"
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
constexpr double allRates[] = { 44100.0, 48000.0, 96000.0, 192000.0 };

float semitones (double count)
{
    return (float) std::pow (2.0, count / 12.0);
}

int at (double seconds, double rate = sampleRate)
{
    return (int) std::lround (seconds * rate);
}

juce::AudioBuffer<float> sung (const std::function<double (double)>& midiNote, double seconds, double rate = sampleRate)
{
    VoiceSpec spec;
    spec.sampleRate = rate;
    spec.midiNote = midiNote;
    return synthVoice (spec, at (seconds, rate));
}

juce::AudioBuffer<float> vowelAt (double hz, double seconds, double rate = sampleRate)
{
    return sung ([hz] (double) { return hzToMidi (hz); }, seconds, rate);
}

/** White noise peaking at 0.25. */
juce::AudioBuffer<float> hiss (double seconds, double rate, juce::uint32 seed)
{
    auto buffer = makeNoise (1, at (seconds, rate), seed);
    buffer.applyGain (0.5f);
    return buffer;
}

/** 0.4 s of "a" on La, 0.4 s of noise, 0.4 s of "a" again. */
juce::AudioBuffer<float> vowelNoiseVowel (double rate = sampleRate)
{
    const int part = at (0.4, rate);
    const auto voice = vowelAt (220.0, 0.4, rate);
    const auto noise = hiss (0.4, rate, 11u);

    juce::AudioBuffer<float> buffer (1, 3 * part);
    buffer.copyFrom (0, 0, voice, 0, 0, part);
    buffer.copyFrom (0, part, noise, 0, 0, part);
    buffer.copyFrom (0, 2 * part, voice, 0, 0, part);
    return buffer;
}

bool allFinite (const juce::AudioBuffer<float>& buffer)
{
    for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
        for (int i = 0; i < buffer.getNumSamples(); ++i)
            if (! std::isfinite (buffer.getSample (ch, i)))
                return false;

    return true;
}

struct Cycle
{
    bool voiced;
    float midiNote;
    float seconds;
};

/** Asks for the same ratio on every cycle and keeps what it was told. */
struct Fixed final : PitchShifter::CycleListener
{
    explicit Fixed (float ratioToAsk) : ratio (ratioToAsk) { cycles.reserve (1 << 18); }

    float cycleFound (bool voiced, float midiNote, float seconds) noexcept override
    {
        cycles.push_back ({ voiced, midiNote, seconds });
        return ratio;
    }

    int voicedCount() const
    {
        int count = 0;

        for (const auto& cycle : cycles)
            count += cycle.voiced ? 1 : 0;

        return count;
    }

    float ratio;
    std::vector<Cycle> cycles;
};

/** Asks, cycle by cycle, for whatever brings the voice back to one note. */
struct Flatten final : PitchShifter::CycleListener
{
    explicit Flatten (float noteToHold) : held (noteToHold) {}

    float cycleFound (bool voiced, float midiNote, float) noexcept override
    {
        return voiced ? semitones ((double) held - midiNote) : 1.0f;
    }

    float held;
};

struct Run
{
    juce::AudioBuffer<float> shifted, dry;
    int lateGrains = 0;
    int latency = 0;
};

/** The analysis and the pitch shifter wired as in the plugin: the shifter
    receives the sound `inputDelay` samples after the analysis heard it. */
struct Bench
{
    Bench (double rate, int channels, int inputDelayToUse = 0, int latencyToUse = -1)
        : latency (latencyToUse >= 0 ? latencyToUse : timing::engineLatencySamples (rate)), inputDelay (inputDelayToUse)
    {
        analyzer.prepare (rate);
        shifter.prepare (rate, channels, inputDelay, latency);
    }

    void reset()
    {
        analyzer.reset();
        shifter.reset();
    }

    Run run (const juce::AudioBuffer<float>& in)
    {
        const int channels = in.getNumChannels();
        const int length = in.getNumSamples();

        Run result;
        result.shifted.setSize (channels, length);
        result.dry.setSize (channels, length);
        result.latency = latency;

        for (int i = 0; i < length; ++i)
        {
            float input[PitchShifter::maxChannels] = {}, shifted[PitchShifter::maxChannels] = {},
                  dry[PitchShifter::maxChannels] = {};
            float mono = 0.0f;

            for (int ch = 0; ch < channels; ++ch)
            {
                mono += in.getSample (ch, i);
                input[ch] = i >= inputDelay ? in.getSample (ch, i - inputDelay) : 0.0f;
            }

            analyzer.push (mono / (float) channels);
            shifter.process (analyzer, input, shifted, dry, channels);

            for (int ch = 0; ch < channels; ++ch)
            {
                result.shifted.setSample (ch, i, shifted[ch]);
                result.dry.setSample (ch, i, dry[ch]);
            }
        }

        result.lateGrains = shifter.getLateGrainCount();
        return result;
    }

    VoiceAnalyzer analyzer;
    PitchShifter shifter;
    int latency, inputDelay;
};

Run shift (const juce::AudioBuffer<float>& in, double rate, PitchShifter::CycleListener* listener, int inputDelay = 0)
{
    Bench bench (rate, in.getNumChannels(), inputDelay);
    bench.shifter.setListener (listener);
    return bench.run (in);
}

/** The exact frequency of the partial near `nearHz` between two instants. */
double partialOf (const juce::AudioBuffer<float>& x, double from, double to, double nearHz, double rate = sampleRate)
{
    const float* stretch = x.getReadPointer (0) + at (from, rate);
    INFO ("partiel attendu vers " << nearHz << " Hz");
    REQUIRE (hasPartialNear (stretch, at (to - from, rate), rate, nearHz));
    return measureFrequency (stretch, at (to - from, rate), rate, nearHz);
}

double bandOf (const juce::AudioBuffer<float>& x, double lowHz, double highHz)
{
    return bandLevelDb (x.getReadPointer (0) + at (0.3), at (0.6), sampleRate, lowHz, highHz);
}
} // namespace

TEST_CASE ("sans consigne, le son ressort tel quel, 45 ms plus tard", "[shifter]")
{
    for (const double rate : allRates)
    {
        std::vector<std::pair<const char*, juce::AudioBuffer<float>>> sounds;
        sounds.emplace_back ("voyelle 110 Hz", vowelAt (110.0, 0.5, rate));
        sounds.emplace_back ("voyelle 220 Hz", vowelAt (220.0, 0.5, rate));
        sounds.emplace_back ("voyelle 880 Hz", vowelAt (880.0, 0.5, rate));
        sounds.emplace_back ("bruit blanc", hiss (0.5, rate, 3u));

        for (const auto& [name, sound] : sounds)
        {
            INFO ("fréquence " << rate << ", " << name);
            const auto run = shift (sound, rate, nullptr);
            const auto expected = delayed (sound, run.latency);

            REQUIRE (run.latency == timing::engineLatencySamples (rate));
            CHECK (identical (run.dry, 0, expected, 0));
            CHECK (maxDifferenceDb (run.shifted, expected, 0, sound.getNumSamples()) <= -100.0);
            CHECK (run.lateGrains == 0);
        }

        juce::AudioBuffer<float> silence (1, at (0.3, rate));
        silence.clear();
        const auto run = shift (silence, rate, nullptr);
        INFO ("fréquence " << rate << ", silence");
        CHECK (identical (run.dry, 0, silence, 0));
        CHECK (identical (run.shifted, 0, silence, 0));
    }
}

TEST_CASE ("derrière le de-esser, qui prend 5 ms, tout tombe encore juste", "[shifter]")
{
    const int inputDelay = timing::deEsserLookaheadSamples (sampleRate);

    for (const double hz : { 60.0, 220.0 })
    {
        const auto sound = vowelAt (hz, 1.0);
        INFO ("voyelle à " << hz << " Hz");

        const auto untouched = shift (sound, sampleRate, nullptr, inputDelay);
        CHECK (maxDifferenceDb (untouched.shifted, delayed (sound, untouched.latency), 0, sound.getNumSamples()) <= -100.0);

        Fixed asked (semitones (1.0));
        const auto moved = shift (sound, sampleRate, &asked, inputDelay);
        const double expected = hz * semitones (1.0);
        CHECK (std::abs (centsBetween (partialOf (moved.shifted, 0.3, 0.9, expected), expected)) <= 2.0);
        CHECK (moved.lateGrains == 0);
    }
}

TEST_CASE ("une consigne de 1 ne change rien non plus", "[shifter]")
{
    const auto sound = vowelAt (220.0, 0.5);
    Fixed unchanged (1.0f);
    const auto run = shift (sound, sampleRate, &unchanged);

    CHECK (unchanged.voicedCount() > 50);
    CHECK (maxDifferenceDb (run.shifted, delayed (sound, run.latency), 0, sound.getNumSamples()) <= -100.0);
}

TEST_CASE ("la note sort au rapport demandé, à 2 cents près", "[shifter]")
{
    const auto check = [] (double hz, double semitonesAsked)
    {
        Fixed asked (semitones (semitonesAsked));
        const auto run = shift (vowelAt (hz, 1.0), sampleRate, &asked);
        const double expected = hz * std::pow (2.0, semitonesAsked / 12.0);
        const double found = partialOf (run.shifted, 0.3, 0.9, expected);

        INFO ("voyelle à " << hz << " Hz, " << semitonesAsked << " demi-tons : " << found << " Hz");
        CHECK (std::abs (centsBetween (found, expected)) <= 2.0);
        CHECK (run.lateGrains == 0);
    };

    for (const double semitonesAsked : { 1.0, -2.0, 4.0 })
        check (220.0, semitonesAsked);

    for (const double hz : { 110.0, 440.0, 880.0 })
        check (hz, 1.0);

    // The lowest notes: two of their cycles nearly fill the 45 ms.
    for (const double hz : { 58.3, 65.4 })
        for (const double semitonesAsked : { 1.0, -12.0, 12.0 })
            check (hz, semitonesAsked);
}

TEST_CASE ("le rapport est borné entre une octave en dessous et une octave au-dessus", "[shifter]")
{
    const auto sound = vowelAt (220.0, 1.0);

    Fixed tooHigh (4.0f);
    CHECK (std::abs (centsBetween (partialOf (shift (sound, sampleRate, &tooHigh).shifted, 0.3, 0.9, 440.0), 440.0)) <= 3.0);

    // One octave down and no further: every partial is a multiple of 110 Hz.
    Fixed tooLow (0.1f);
    const auto low = shift (sound, sampleRate, &tooLow).shifted;
    CHECK (std::abs (centsBetween (partialOf (low, 0.3, 0.9, 110.0), 110.0)) <= 3.0);
    CHECK (offHarmonicDb (low.getReadPointer (0) + at (0.3), at (0.6), sampleRate, 110.0, 3000.0) <= -20.0);

    // An answer that is not a number is no answer.
    Fixed nonsense (std::numeric_limits<float>::quiet_NaN());
    const auto run = shift (sound, sampleRate, &nonsense);
    CHECK (allFinite (run.shifted));
    CHECK (maxDifferenceDb (run.shifted, delayed (sound, run.latency), 0, sound.getNumSamples()) <= -100.0);
}

TEST_CASE ("le timbre reste celui de la voix", "[shifter]")
{
    const auto sound = vowelAt (110.0, 1.0);
    const std::pair<double, double> bands[] = { { 300.0, 1000.0 }, { 1000.0, 2000.0 }, { 2000.0, 3500.0 } };

    for (const double semitonesAsked : { 1.0, -2.0 })
    {
        Fixed asked (semitones (semitonesAsked));
        const auto run = shift (sound, sampleRate, &asked);

        // The same pulses, more or fewer of them per second.
        const double moreOften = 10.0 * std::log10 (std::pow (2.0, semitonesAsked / 12.0));

        for (const auto& [lowHz, highHz] : bands)
        {
            const double change = bandOf (run.shifted, lowHz, highHz) - bandOf (sound, lowHz, highHz) - moreOften;
            INFO (semitonesAsked << " demi-tons, bande " << lowHz << "-" << highHz << " Hz : " << change << " dB");
            CHECK (std::abs (change) <= 2.5);
        }
    }
}

TEST_CASE ("la note déplacée reste une note propre", "[shifter]")
{
    Fixed asked (semitones (1.0));
    const auto run = shift (vowelAt (220.0, 1.0), sampleRate, &asked);

    const double fundamental = partialOf (run.shifted, 0.3, 0.9, 220.0 * semitones (1.0));
    const double offHarmonic = offHarmonicDb (run.shifted.getReadPointer (0) + at (0.3), at (0.6), sampleRate,
                                              fundamental, 6000.0);
    INFO ("hors harmoniques : " << offHarmonic << " dB");
    CHECK (offHarmonic <= -35.0);
}

TEST_CASE ("le vibrato ressort avec la même forme, un demi-ton plus haut", "[shifter]")
{
    const auto sound = sung ([] (double t) { return 57.0 + 0.5 * std::sin (juce::MathConstants<double>::twoPi * 5.5 * t); },
                             1.2);
    Fixed asked (semitones (1.0));
    const auto run = shift (sound, sampleRate, &asked);

    constexpr int window = 2048, hop = 512;
    const int length = sound.getNumSamples() - run.latency;
    const auto before = trackFrequency (sound.getReadPointer (0), length, sampleRate, 220.0, window, hop);
    const auto after = trackFrequency (run.shifted.getReadPointer (0) + run.latency, length, sampleRate,
                                       220.0 * semitones (1.0), window, hop);
    REQUIRE (before.size() == after.size());

    double sum = 0.0;
    int count = 0;

    for (size_t i = 0; i < before.size(); ++i)
    {
        const double centre = ((double) i * hop + window / 2) / sampleRate;

        if (centre >= 0.3 && centre <= 1.0)
        {
            const double error = centsBetween (after[i], before[i]) - 100.0;
            sum += error * error;
            ++count;
        }
    }

    REQUIRE (count > 30);
    INFO ("écart : " << std::sqrt (sum / count) << " cents RMS");
    CHECK (std::sqrt (sum / count) <= 6.0);
}

TEST_CASE ("ramené cycle par cycle à la même note, un vibrato disparaît", "[shifter]")
{
    // What the hard correction asks for. The note told for a cycle has to be
    // the note of that very cycle: told half a cycle early, the faster the
    // voice moves, the more of its movement is left in the result.
    for (const double vibratoHz : { 3.0, 5.5, 7.0 })
    {
        INFO ("vibrato de 50 cents à " << vibratoHz << " Hz");

        const auto sound = sung ([vibratoHz] (double t)
                                 { return 57.0 + 0.5 * std::sin (juce::MathConstants<double>::twoPi * vibratoHz * t); },
                                 1.4);
        Flatten asked (57.0f);
        const auto run = shift (sound, sampleRate, &asked);
        CHECK (run.lateGrains == 0);

        const auto track = trackFrequency (run.shifted.getReadPointer (0) + run.latency + at (0.3), at (0.9), sampleRate,
                                           220.0, 1024, 128);
        REQUIRE (track.size() > 200);

        double sum = 0.0, squares = 0.0;

        for (const double hz : track)
            sum += centsBetween (hz, 220.0);

        const double centre = sum / (double) track.size();

        for (const double hz : track)
            squares += std::pow (centsBetween (hz, 220.0) - centre, 2.0);

        const double swing = std::sqrt (2.0 * squares / (double) track.size()); // of a sine: its amplitude
        INFO ("reste : " << swing << " cents autour de " << centre);
        CHECK (swing <= 3.5); // 7 % of the movement; told half a cycle early: 4 to 8 cents
        CHECK (std::abs (centre) <= 1.5);
    }
}

TEST_CASE ("un bruit n'est pas une note : il ressort inchangé quoi qu'on demande", "[shifter]")
{
    const auto sound = hiss (0.6, sampleRate, 5u);

    for (const float ratio : { 1.06f, 0.8f, 2.0f })
    {
        INFO ("rapport demandé : " << ratio);
        Fixed asked (ratio);
        const auto run = shift (sound, sampleRate, &asked);

        CHECK (asked.voicedCount() == 0);
        CHECK (asked.cycles.size() > 100);
        CHECK (maxDifferenceDb (run.shifted, delayed (sound, run.latency), 0, sound.getNumSamples()) <= -100.0);
    }
}

TEST_CASE ("entre deux voyelles, une consonne retrouve sa place exacte", "[shifter]")
{
    const auto sound = vowelNoiseVowel();
    Fixed asked (1.06f);
    const auto run = shift (sound, sampleRate, &asked);
    const auto expected = delayed (sound, run.latency);

    CHECK (maxDifferenceDb (run.shifted, expected, run.latency + at (0.5), run.latency + at (0.75)) <= -80.0);

    // The vowels on both sides are moved.
    CHECK (std::abs (centsBetween (partialOf (run.shifted, 0.15, 0.4, 220.0 * 1.06), 220.0 * 1.06)) <= 3.0);
    CHECK (std::abs (centsBetween (partialOf (run.shifted, 0.95, 1.2, 220.0 * 1.06), 220.0 * 1.06)) <= 3.0);
    CHECK (run.lateGrains == 0);
}

TEST_CASE ("une attaque sort au bon moment", "[shifter]")
{
    VoiceSpec spec;
    spec.midiNote = [] (double) { return 57.0; };
    spec.gain = [] (double t) { return t < 0.3 ? 0.0 : 1.0; };
    const auto sound = synthVoice (spec, at (1.0));

    Fixed asked (semitones (1.0));
    const auto run = shift (sound, sampleRate, &asked);

    const int window = at (0.005);
    const auto energyAt = [&] (int index)
    {
        double sum = 0.0;

        for (int i = 0; i < window; ++i)
            sum += (double) run.shifted.getSample (0, index * window + i) * run.shifted.getSample (0, index * window + i);

        return sum;
    };

    double settled = 0.0;

    for (int index = at (0.6) / window; index < at (0.9) / window; ++index)
        settled += energyAt (index) / (at (0.9) / window - at (0.6) / window);

    int first = 0;

    while (first < at (0.9) / window && energyAt (first) < 0.5 * settled)
        ++first;

    const double seconds = (double) first * window / sampleRate;
    INFO ("attaque entendue à " << seconds << " s");
    CHECK (seconds == Approx (0.3 + timing::engineLatencySeconds).margin (0.010));
}

TEST_CASE ("la note est suivie dès ses premiers cycles", "[shifter]")
{
    VoiceSpec spec;
    spec.midiNote = [] (double) { return 57.0; };
    spec.gain = [] (double t) { return t < 0.3 ? 0.0 : 1.0; };

    Fixed heard (1.0f);
    shift (synthVoice (spec, at (0.6)), sampleRate, &heard);

    double elapsed = 0.0, firstVoiced = -1.0;

    for (const auto& cycle : heard.cycles)
    {
        if (cycle.voiced && firstVoiced < 0.0)
            firstVoiced = elapsed;

        elapsed += cycle.seconds;
    }

    INFO ("premier cycle suivi à " << firstVoiced << " s");
    CHECK (firstVoiced >= 0.3);
    CHECK (firstVoiced <= 0.312);
}

TEST_CASE ("une voix soufflée est déplacée comme une autre", "[shifter]")
{
    for (const double hz : { 110.0, 880.0 })
    {
        VoiceSpec spec;
        spec.midiNote = [hz] (double) { return hzToMidi (hz); };
        spec.breath = 0.1f;

        Fixed asked (semitones (1.0));
        const auto run = shift (synthVoice (spec, at (1.0)), sampleRate, &asked);
        const double expected = hz * semitones (1.0);

        INFO ("voyelle soufflée à " << hz << " Hz : " << asked.voicedCount() << " cycles suivis");
        CHECK (asked.voicedCount() >= (int) (0.9 * hz));
        CHECK (std::abs (centsBetween (partialOf (run.shifted, 0.3, 0.9, expected), expected)) <= 3.0);
    }
}

TEST_CASE ("chaque cycle de la voix est annoncé, avec sa note et sa durée", "[shifter]")
{
    Fixed heard (1.0f);
    shift (vowelAt (220.0, 1.0), sampleRate, &heard);

    double elapsed = 0.0;
    int voiced = 0;

    for (const auto& cycle : heard.cycles)
    {
        REQUIRE (cycle.seconds > 0.0f);

        if (cycle.voiced)
        {
            ++voiced;
            INFO ("cycle à " << elapsed << " s : note " << cycle.midiNote << ", durée " << cycle.seconds << " s");
            CHECK (cycle.midiNote == Approx (57.0f).margin (0.1));

            // The very first cycles are still looking for their place.
            if (elapsed >= 0.1)
                CHECK (cycle.seconds == Approx (1.0 / 220.0).epsilon (0.02));
        }

        elapsed += cycle.seconds;
    }

    // Almost every cycle of the second was found, and none twice.
    CHECK (voiced >= 195);
    CHECK (voiced <= 220);
    CHECK (elapsed <= 1.0);
    CHECK (elapsed >= 0.95);
}

TEST_CASE ("les deux canaux sont déplacés ensemble, chacun avec son contenu", "[shifter]")
{
    const auto voice = vowelAt (220.0, 1.0);
    const int length = voice.getNumSamples();

    // The same voice at half the level on the right.
    juce::AudioBuffer<float> wide (2, length);
    wide.copyFrom (0, 0, voice, 0, 0, length);
    wide.copyFrom (1, 0, voice, 0, 0, length);
    wide.applyGain (1, 0, length, 0.5f);

    Fixed asked (semitones (1.0));
    const auto run = shift (wide, sampleRate, &asked);

    juce::AudioBuffer<float> left (1, length), rightDoubled (1, length);
    left.copyFrom (0, 0, run.shifted, 0, 0, length);
    rightDoubled.copyFrom (0, 0, run.shifted, 1, 0, length);
    rightDoubled.applyGain (2.0f);

    CHECK (std::abs (centsBetween (partialOf (left, 0.3, 0.9, 220.0 * semitones (1.0)), 220.0 * semitones (1.0))) <= 2.0);
    CHECK (maxDifferenceDb (left, rightDoubled, 0, length) <= -120.0);
    CHECK (identical (run.dry, 1, delayed (wide, run.latency), 1));

    // A silent channel stays silent.
    juce::AudioBuffer<float> oneSided (2, length);
    oneSided.clear();
    oneSided.copyFrom (0, 0, voice, 0, 0, length);

    Fixed askedAgain (semitones (1.0));
    const auto lopsided = shift (oneSided, sampleRate, &askedAgain);
    CHECK (askedAgain.voicedCount() > 150);
    CHECK (juce::exactlyEqual (lopsided.shifted.getMagnitude (1, 0, length), 0.0f));
    CHECK (lopsided.shifted.getMagnitude (0, 0, length) > 0.1f);
}

TEST_CASE ("le retard de 45 ms suffit toujours : aucun grain en retard", "[shifter]")
{
    for (const double rate : allRates)
    {
        std::vector<std::pair<const char*, juce::AudioBuffer<float>>> sounds;
        sounds.emplace_back ("voyelle 58 Hz", vowelAt (58.0, 0.6, rate));
        sounds.emplace_back ("voyelle 60 Hz", vowelAt (60.0, 0.6, rate));
        sounds.emplace_back ("voyelle 110 Hz", vowelAt (110.0, 0.6, rate));
        sounds.emplace_back ("voyelle 1100 Hz", vowelAt (1100.0, 0.6, rate));
        sounds.emplace_back ("glissando 60-240 Hz",
                             sung ([] (double t) { return hzToMidi (60.0) + 24.0 * t; }, 1.0, rate));
        sounds.emplace_back ("voyelle, bruit, voyelle", vowelNoiseVowel (rate));

        // As in the plugin, where the de-esser comes first and takes 5 ms;
        // and without it.
        for (const int inputDelay : { timing::deEsserLookaheadSamples (rate), 0 })
        {
            for (const auto& [name, sound] : sounds)
            {
                Fixed asked (1.06f);
                const auto run = shift (sound, rate, &asked, inputDelay);

                INFO ("fréquence " << rate << ", " << name << ", son reçu " << inputDelay << " échantillons après l'analyse");
                CHECK (run.lateGrains == 0);
                CHECK (asked.voicedCount() > 15);
                CHECK (allFinite (run.shifted));
                CHECK (identical (run.dry, 0, delayed (sound, run.latency), 0));
            }
        }

        // The lowest notes leave the least room, and how much depends on
        // where the grains fall between the marks: at every ratio, then.
        for (const double hz : { 58.3, 59.0, 60.0 })
        {
            const auto sound = vowelAt (hz, 0.6, rate);

            for (const float ratio : { 0.5f, 1.0f, 2.0f })
            {
                Fixed asked (ratio);
                const auto run = shift (sound, rate, &asked, timing::deEsserLookaheadSamples (rate));

                INFO ("fréquence " << rate << ", voyelle " << hz << " Hz, rapport " << ratio);
                CHECK (run.lateGrains == 0);
                CHECK (asked.voicedCount() > 25);
            }
        }
    }
}

TEST_CASE ("un cycle que le retard ne laisse pas mesurer en entier n'est pas annoncé", "[shifter]")
{
    // 41.5 ms of latency and a 62 Hz voice: once two cycles are known, what
    // is left to wait for stops just short of one cycle further. Better no
    // note for that cycle than the shorter one that would fit.
    constexpr double hz = 62.0;
    Bench bench (sampleRate, 1, 0, 1992);
    Fixed asked (1.0f);
    bench.shifter.setListener (&asked);
    bench.run (vowelAt (hz, 0.6));

    int voiced = 0, wrong = 0;

    for (const auto& cycle : asked.cycles)
    {
        voiced += cycle.voiced ? 1 : 0;
        wrong += cycle.voiced && std::abs (cycle.midiNote - hzToMidi (hz)) > 0.1 ? 1 : 0;
    }

    CHECK (voiced > 10); // a cycle that follows a shorter step has the room
    CHECK (wrong == 0);
}

TEST_CASE ("le compteur de grains en retard compte vraiment", "[shifter]")
{
    // 20 ms of latency cannot hold the two 17 ms cycles a low note needs.
    Bench bench (sampleRate, 1, 0, at (0.020));
    Fixed asked (1.06f);
    bench.shifter.setListener (&asked);

    juce::AudioBuffer<float> sound (1, at (1.0));
    sound.clear();
    sound.copyFrom (0, 0, vowelAt (60.0, 0.6), 0, 0, at (0.6));
    const auto run = bench.run (sound);

    CHECK (run.lateGrains > 10);
    CHECK (allFinite (run.shifted));

    // What comes too late is dropped, not played later: once the voice has
    // stopped and its 20 ms have gone by, nothing comes out any more.
    const int quietFrom = at (0.6) + at (0.020) + at (0.010);
    CHECK (juce::exactlyEqual (run.shifted.getMagnitude (0, quietFrom, at (1.0) - quietFrom), 0.0f));

    // prepare() starts the count again.
    bench.shifter.prepare (sampleRate, 1, 0, timing::engineLatencySamples (sampleRate));
    CHECK (bench.shifter.getLateGrainCount() == 0);
}

TEST_CASE ("une voix irrégulière reste une voix", "[shifter]")
{
    // Cycles longer or shorter at random: from a slightly rough voice (3 %)
    // to a creaky one (15 %), on three notes, three draws of each. The
    // rougher and the lower the voice, the fewer cycles can be followed;
    // `followed` is the least share of the time that must be (measured, less
    // a margin). What is not followed passes unshifted.
    struct Voice { double hz, jitter, followed; };
    const Voice voices[] = { { 110.0, 0.03, 0.95 }, { 220.0, 0.03, 0.95 }, { 330.0, 0.03, 0.95 },
                             { 110.0, 0.05, 0.60 }, { 220.0, 0.05, 0.90 }, { 330.0, 0.05, 0.90 },
                             { 110.0, 0.10, 0.30 }, { 220.0, 0.10, 0.75 }, { 330.0, 0.10, 0.90 },
                             { 110.0, 0.15, 0.15 }, { 220.0, 0.15, 0.25 }, { 330.0, 0.15, 0.85 } };

    for (const auto& voice : voices)
    {
        for (const juce::uint32 seed : { 5u, 6u, 7u })
        {
            INFO (voice.hz << " Hz, cycles irréguliers de " << voice.jitter * 100.0 << " %, tirage " << seed);
            const auto sound = synthPulses (sampleRate, at (1.0), voice.hz, voice.jitter, seed);
            Fixed asked (1.06f);
            const auto run = shift (sound, sampleRate, &asked);

            CHECK (allFinite (run.shifted));
            CHECK (run.lateGrains == 0);

            double followed = 0.0, all = 0.0;

            for (const auto& cycle : asked.cycles)
            {
                all += (double) cycle.seconds;
                followed += cycle.voiced ? (double) cycle.seconds : 0.0;
            }

            INFO ("suivi " << 100.0 * followed / all << " % du temps");
            CHECK (followed >= voice.followed * all);

            // Neither louder nor quieter for it, and no stray peak.
            const double levelIn = levelDb (sound.getReadPointer (0) + at (0.2), at (0.7));
            const double levelOut = levelDb (run.shifted.getReadPointer (0) + at (0.2) + run.latency, at (0.7));
            INFO ("niveau : " << levelIn << " dB en entrée, " << levelOut << " dB en sortie");
            CHECK (std::abs (levelOut - levelIn) <= 2.0);
            CHECK (run.shifted.getMagnitude (0, 0, run.shifted.getNumSamples()) <= 1.5f * 0.25f);
        }
    }
}

TEST_CASE ("après reset, tout recommence comme au premier jour", "[shifter]")
{
    const auto sound = vowelAt (220.0, 1.0);

    Fixed fresh (semitones (1.0));
    const auto expected = shift (sound, sampleRate, &fresh);

    Bench bench (sampleRate, 1);
    Fixed asked (semitones (1.0));
    bench.shifter.setListener (&asked);

    juce::AudioBuffer<float> firstHalf (1, at (0.5));
    firstHalf.copyFrom (0, 0, sound, 0, 0, at (0.5));
    CHECK (allFinite (bench.run (firstHalf).shifted));

    bench.reset();
    const auto again = bench.run (sound);

    CHECK (allFinite (again.shifted));
    CHECK (identical (again.shifted, 0, expected.shifted, 0));
    CHECK (identical (again.dry, 0, expected.dry, 0));
}

TEST_CASE ("seuls les cycles de la voix sont annoncés, pas ce qui la précède", "[shifter]")
{
    // A phrase with silences and "s" between its notes. Just before a note
    // starts, the analysis already hears it coming while the sound there is
    // still silence, or the tail of a filter: nothing to take for a cycle,
    // and no note to hand to the correction.
    struct Sung { double start, end, midiNote, sway; };
    const Sung notes[] = { { 0.10, 1.00, 56.65, 0.0 }, { 1.20, 2.10, 60.25, 0.0 }, { 2.35, 3.25, 63.55, 0.0 },
                           { 3.35, 4.40, 62.30, 0.0 }, { 4.70, 5.90, 56.80, 0.4 } };

    const auto sound = demoPhrase();
    Fixed asked (1.0f);
    const auto run = shift (sound, sampleRate, &asked, at (0.005));
    CHECK (run.lateGrains == 0);

    double time = 0.0;
    int outside = 0, wrong = 0, voiced = 0;

    for (const auto& cycle : asked.cycles)
    {
        if (cycle.voiced)
        {
            const Sung* sung = nullptr;

            for (const auto& note : notes)
                if (time >= note.start - 0.002 && time <= note.end + 0.002)
                    sung = &note;

            ++voiced;

            if (sung == nullptr)
            {
                ++outside;
                UNSCOPED_INFO ("cycle hors de toute note à " << time << " s : note " << cycle.midiNote);
            }
            else if (std::abs ((double) cycle.midiNote - sung->midiNote) > sung->sway + 0.3)
            {
                ++wrong;
                UNSCOPED_INFO ("cycle à " << time << " s : note " << cycle.midiNote << " au lieu de " << sung->midiNote);
            }
        }

        time += cycle.seconds;
    }

    CHECK (outside == 0);
    CHECK (wrong == 0);

    // And the notes themselves are still followed, nearly from their first cycle.
    CHECK (voiced > 1150);
}

namespace
{
/** Where a partial is in its cycle around an instant, in degrees: the angle
    of the sound against a sine of exactly `hz`, over four of its cycles. */
double phaseOf (const juce::AudioBuffer<float>& x, int centre, double hz)
{
    const int half = (int) std::lround (2.0 * sampleRate / hz);
    double real = 0.0, imaginary = 0.0;

    for (int k = -half; k <= half; ++k)
    {
        const double weight = 0.5 + 0.5 * std::cos (juce::MathConstants<double>::pi * k / half);
        const double angle = juce::MathConstants<double>::twoPi * hz * (centre + k) / sampleRate;
        real += weight * x.getSample (0, centre + k) * std::cos (angle);
        imaginary -= weight * x.getSample (0, centre + k) * std::sin (angle);
    }

    return juce::radiansToDegrees (std::atan2 (imaginary, real));
}
} // namespace

TEST_CASE ("un repère recalé sur l'impulsion de la voix ne décale pas le son", "[shifter]")
{
    // As a note settles, the marks are moved onto the pulses of its cycles.
    // Whatever the ratio asked, the cycles that come out must stay evenly
    // spaced through that: against a sine of the note asked, the sound keeps
    // its place in the cycle. A grain skipped or laid twice at the wrong
    // moment shifts it by tens of degrees at once.
    const double starts[] = { 0.10, 1.20, 2.35, 3.35, 4.70 };
    const double sung[] = { 56.65, 60.25, 63.55, 62.30, 56.80 };
    const auto sound = demoPhrase();

    for (const float ratio : { 1.012f, 1.06f, 0.97f })
    {
        Fixed asked (ratio);
        const auto run = shift (sound, sampleRate, &asked);
        CHECK (run.lateGrains == 0);

        for (int note = 0; note < 5; ++note)
        {
            const double hz = midiToHz (sung[note]) * ratio;
            const int first = at (starts[note] + 0.020) + run.latency;
            const double reference = phaseOf (run.shifted, first, hz);
            double widest = 0.0;

            for (int step = 1; step <= 20; ++step)
            {
                double away = phaseOf (run.shifted, first + step * at (0.004), hz) - reference;
                away -= 360.0 * std::round (away / 360.0);
                widest = juce::jmax (widest, std::abs (away));
            }

            INFO ("rapport " << ratio << ", note " << note + 1 << " : " << widest << " degrés d'écart");
            CHECK (widest <= 12.0);
        }
    }
}

namespace
{
/** The corrector on the end of the shifter, as in the plugin, keeping what
    each cycle of the voice was told. */
struct Tuned final : PitchShifter::CycleListener
{
    struct Told
    {
        double seconds; // since the start of the sound
        bool voiced;
        float measured, correction, target;
    };

    Tuned (float speed, float humanize, scales::Mask mask)
    {
        PitchCorrector::Settings settings;
        settings.speed = speed;
        settings.humanize = humanize;
        settings.mask = mask;
        corrector.setSettings (settings);
        told.reserve (1 << 16);
    }

    float cycleFound (bool voiced, float midiNote, float seconds) noexcept override
    {
        const float correction = corrector.process (voiced, midiNote, seconds);
        told.push_back ({ time, voiced, midiNote, correction, corrector.getTargetNote() });
        time += (double) seconds;
        return semitones ((double) correction);
    }

    /** The cycles of the note that starts at `from`, up to `to`. */
    std::vector<Told> noteFrom (double from, double to) const
    {
        std::vector<Told> note;

        for (const auto& cycle : told)
            if (cycle.voiced && cycle.seconds >= from - 0.005 && cycle.seconds < to)
                note.push_back (cycle);

        return note;
    }

    PitchCorrector corrector;
    std::vector<Told> told;
    double time = 0.0;
};

/** A note attacked at once, no fade: silence, then glottal pulses through
    the resonances of "a" from the very first cycle. */
juce::AudioBuffer<float> attacked (double silenceSeconds, double midiNote, double seconds)
{
    const auto voice = synthPulses (sampleRate, at (seconds), midiToHz (midiNote), 0.0, 3u);
    juce::AudioBuffer<float> buffer (1, at (silenceSeconds) + at (seconds));
    buffer.clear();
    buffer.copyFrom (0, at (silenceSeconds), voice, 0, 0, at (seconds));
    return buffer;
}
} // namespace

TEST_CASE ("une note attaquée franchement est visée juste dès ses premiers instants", "[shifter][corrector]")
{
    // Sung a quarter of a semitone flat, hard-tune, any note allowed. The
    // first cycles of a note are the hardest to measure. At worst one is
    // sent half a semitone the wrong way (0.75 from the right note, with
    // the quarter sung flat), never further; and 15 ms in, the right note
    // is the one played.
    for (const int right : { 45, 48, 57, 60, 64, 67, 69, 72, 76, 79, 84 })
    {
        INFO ("note visée : " << right);
        const double sungNote = right - 0.25;
        Tuned tuned (1.0f, 0.0f, scales::allNotes);
        const auto run = shift (attacked (0.2, sungNote, 0.4), sampleRate, &tuned);
        CHECK (run.lateGrains == 0);

        const auto note = tuned.noteFrom (0.2, 0.5);
        REQUIRE (note.size() > 30);
        const double start = note.front().seconds;
        CHECK (start <= 0.2 + 0.012);

        float worstEarly = 0.0f, worstLate = 0.0f;

        for (const auto& cycle : note)
        {
            const float off = std::abs ((float) sungNote + cycle.correction - (float) right);

            if (cycle.seconds < start + 0.015)
                worstEarly = juce::jmax (worstEarly, off);
            else
            {
                worstLate = juce::jmax (worstLate, off);
                CHECK (cycle.target == Approx ((float) right));
            }
        }

        INFO ("au pire " << worstEarly << " demi-ton dans les 15 premières ms, " << worstLate << " ensuite");
        CHECK (worstEarly <= 0.75f);
        CHECK (worstLate <= 0.05f);
    }
}

TEST_CASE ("après une consonne brève, la note suivante n'est pas tirée vers la précédente", "[shifter][corrector]")
{
    // La grave, 30 ms without voice, then Mi two octaves up, a tenth of a
    // semitone sharp. In La mineur.
    const auto low = synthPulses (sampleRate, at (0.5), midiToHz (45.0), 0.0, 3u);
    const auto high = synthPulses (sampleRate, at (0.5), midiToHz (64.1), 0.0, 4u);
    juce::AudioBuffer<float> phrase (1, at (1.03));
    phrase.clear();
    phrase.copyFrom (0, 0, low, 0, 0, at (0.5));
    phrase.copyFrom (0, at (0.53), high, 0, 0, at (0.5));

    const auto laMineur = scales::maskFor (9, scales::Type::minor, 0);

    SECTION ("hard-tune")
    {
        Tuned tuned (1.0f, 0.0f, laMineur);
        const auto run = shift (phrase, sampleRate, &tuned);
        CHECK (run.lateGrains == 0);

        const auto note = tuned.noteFrom (0.53, 0.9);
        REQUIRE (note.size() > 60);
        float worstEarly = 0.0f, worstLate = 0.0f;

        for (const auto& cycle : note)
        {
            const float off = std::abs (64.1f + cycle.correction - 64.0f);
            (cycle.seconds < note.front().seconds + 0.015 ? worstEarly : worstLate)
                = juce::jmax (cycle.seconds < note.front().seconds + 0.015 ? worstEarly : worstLate, off);
        }

        INFO ("au pire " << worstEarly << " demi-ton dans les 15 premières ms, " << worstLate << " ensuite");
        CHECK (worstEarly <= 0.6f);
        CHECK (worstLate <= 0.05f);
    }

    SECTION ("réglages d'origine")
    {
        Tuned tuned (0.5f, 0.5f, laMineur);
        shift (phrase, sampleRate, &tuned);

        float lowest = 0.0f, highest = 0.0f;

        for (const auto& cycle : tuned.noteFrom (0.53, 0.9))
        {
            lowest = juce::jmin (lowest, cycle.correction);
            highest = juce::jmax (highest, cycle.correction);
        }

        // A tenth of a semitone sharp: nothing but a gentle pull down.
        INFO ("corrections de " << lowest << " à " << highest << " demi-ton");
        CHECK (lowest >= -0.2f);
        CHECK (highest <= 0.05f);
    }
}
