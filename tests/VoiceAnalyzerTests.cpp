#include "dsp/VoiceAnalyzer.h"
#include "support/Measure.h"
#include "support/Phrases.h"
#include "support/VoiceSynth.h"
#include "TestHelpers.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>
#include <vector>

using Catch::Approx;
using namespace testing;

namespace
{
struct TimedFrame
{
    std::int64_t time = 0;
    VoiceFrame frame;
};

/** Everything the analysis said while it listened to a signal. */
struct Listening
{
    std::vector<TimedFrame> frames;
    std::vector<float> sibilance; // one value per input sample
};

Listening listen (VoiceAnalyzer& analyzer, const juce::AudioBuffer<float>& signal)
{
    Listening result;
    std::int64_t seen = analyzer.getFrameCount();

    for (int i = 0; i < signal.getNumSamples(); ++i)
    {
        analyzer.push (signal.getSample (0, i));
        result.sibilance.push_back (analyzer.getSibilance());

        if (analyzer.getFrameCount() != seen)
        {
            seen = analyzer.getFrameCount();
            const auto time = analyzer.getNewestFrameTime();
            result.frames.push_back ({ time, analyzer.getFrameAt (time) });
        }
    }

    return result;
}

juce::AudioBuffer<float> voiceAt (double sampleRate, double midi, double seconds, float breath = 0.0f)
{
    VoiceSpec spec;
    spec.sampleRate = sampleRate;
    spec.midiNote = [midi] (double) { return midi; };
    spec.breath = breath;
    return synthVoice (spec, (int) (sampleRate * seconds));
}

juce::AudioBuffer<float> joined (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b)
{
    juce::AudioBuffer<float> result (1, a.getNumSamples() + b.getNumSamples());
    result.copyFrom (0, 0, a, 0, 0, a.getNumSamples());
    result.copyFrom (0, a.getNumSamples(), b, 0, 0, b.getNumSamples());
    return result;
}

float highest (const std::vector<float>& values, size_t from, size_t to)
{
    float result = 0.0f;

    for (size_t i = from; i < to; ++i)
        result = juce::jmax (result, values[i]);

    return result;
}

float lowest (const std::vector<float>& values, size_t from, size_t to)
{
    float result = 1.0e9f;

    for (size_t i = from; i < to; ++i)
        result = juce::jmin (result, values[i]);

    return result;
}

constexpr double sampleRate = 48000.0;
} // namespace

TEST_CASE ("plusieurs centaines de trames par seconde, régulièrement espacées", "[analyzer]")
{
    for (double rate : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        VoiceAnalyzer analyzer;
        analyzer.prepare (rate);
        CHECK (analyzer.getNewestFrameTime() < 0);
        CHECK (analyzer.getFrameCount() == 0);

        const auto heard = listen (analyzer, makeNoise (1, (int) rate / 2, 5u));

        INFO ("fréquence " << rate);
        CHECK ((double) heard.frames.size() >= 150.0);
        REQUIRE (heard.frames.size() > 2);
        CHECK (rate / analyzer.getFrameInterval() >= 300.0);

        for (size_t i = 1; i < heard.frames.size(); ++i)
            REQUIRE (heard.frames[i].time - heard.frames[i - 1].time == analyzer.getFrameInterval());
    }
}

TEST_CASE ("chaque trame porte la note chantée à l'instant qu'elle annonce", "[analyzer]")
{
    // A fast slide, two octaves per second: a time stamp off by a few
    // milliseconds would show as a wrong note. Plain harmonics, no vowel:
    // the resonances of a mouth hold each partial back by up to 3.5 ms,
    // which on such a slide is a note of its own.
    const auto noteAt = [] (double seconds) { return 50.0 + 24.0 * seconds; };

    for (double rate : { 44100.0, 48000.0, 96000.0 })
    {
        juce::AudioBuffer<float> slide (1, (int) (rate * 0.5));
        double phase = 0.0;

        for (int i = 0; i < slide.getNumSamples(); ++i)
        {
            float value = 0.0f;

            for (int harmonic = 1; harmonic <= 5; ++harmonic)
                value += (0.2f / (float) harmonic) * (float) std::sin (harmonic * phase);

            slide.setSample (0, i, value);
            phase += juce::MathConstants<double>::twoPi * midiToHz (noteAt (i / rate)) / rate;
        }

        VoiceAnalyzer analyzer;
        analyzer.prepare (rate);
        const auto heard = listen (analyzer, slide);
        int checked = 0;

        for (const auto& [time, frame] : heard.frames)
        {
            const double seconds = (double) time / rate;

            if (seconds < 0.1 || seconds > 0.4)
                continue;

            INFO ("fréquence " << rate << ", instant " << seconds << " s");
            REQUIRE (frame.voiced);
            CHECK (std::abs (centsBetween (frame.frequencyHz, midiToHz (noteAt (seconds)))) <= 6.0);
            ++checked;
        }

        CHECK (checked > 80);
    }
}

TEST_CASE ("getFrameAt rend la trame la plus proche de l'instant demandé", "[analyzer]")
{
    VoiceSpec spec;
    spec.midiNote = [] (double seconds) { return 50.0 + 24.0 * seconds; };

    VoiceAnalyzer analyzer;
    analyzer.prepare (sampleRate);
    const auto heard = listen (analyzer, synthVoice (spec, 24000));
    const auto interval = analyzer.getFrameInterval();
    const auto& late = heard.frames[heard.frames.size() - 10];
    const auto& later = heard.frames[heard.frames.size() - 9];

    CHECK (juce::exactlyEqual (analyzer.getFrameAt (late.time).frequencyHz, late.frame.frequencyHz));
    CHECK (juce::exactlyEqual (analyzer.getFrameAt (late.time + interval / 2 - 1).frequencyHz, late.frame.frequencyHz));
    CHECK (juce::exactlyEqual (analyzer.getFrameAt (late.time + interval / 2 + 1).frequencyHz, later.frame.frequencyHz));

    // Outside what is kept: the oldest or the newest frame, never garbage.
    CHECK (juce::exactlyEqual (analyzer.getFrameAt (1000000).frequencyHz, heard.frames.back().frame.frequencyHz));
    CHECK (analyzer.getFrameAt (-1000000).frequencyHz >= 0.0f);
}

TEST_CASE ("le signal décimé est aligné sur le temps d'entrée", "[analyzer]")
{
    for (double rate : { 44100.0, 96000.0, 192000.0 })
    {
        VoiceAnalyzer analyzer;
        analyzer.prepare (rate);
        const int factor = analyzer.getDecimation();

        for (int i = 0; i < 9600; ++i)
            analyzer.push (i == 4800 ? 1.0f : 0.0f);

        std::int64_t peak = 0;

        for (std::int64_t index = 0; index <= analyzer.getNewestDecimatedIndex(); ++index)
            if (std::abs (analyzer.getDecimated (index)) > std::abs (analyzer.getDecimated (peak)))
                peak = index;

        INFO ("fréquence " << rate);
        CHECK (std::abs ((double) (peak - 4800 / factor)) <= 1.0);
        CHECK (analyzer.getNewestDecimatedIndex() * factor <= 9599);
        CHECK (analyzer.getNewestDecimatedIndex() * factor >= 9599 - 8 * factor);
        CHECK (juce::exactlyEqual (analyzer.getDecimated (analyzer.getNewestDecimatedIndex() + 1), 0.0f));
        CHECK (juce::exactlyEqual (analyzer.getDecimated (-5000), 0.0f));
    }
}

TEST_CASE ("voix, bruit, silence", "[analyzer]")
{
    VoiceAnalyzer analyzer;
    analyzer.prepare (sampleRate);

    const auto voice = listen (analyzer, voiceAt (sampleRate, 57.0, 0.3));
    REQUIRE (voice.frames.back().frame.voiced);
    CHECK (std::abs (centsBetween (voice.frames.back().frame.frequencyHz, 220.0)) <= 3.0);
    CHECK (voice.frames.back().frame.clarity >= 0.9f);
    CHECK (voice.frames.back().frame.levelDb > -40.0f);

    analyzer.reset();
    const auto noise = listen (analyzer, makeNoise (1, 14400, 8u));

    for (size_t i = noise.frames.size() / 2; i < noise.frames.size(); ++i)
        REQUIRE_FALSE (noise.frames[i].frame.voiced);

    analyzer.reset();
    juce::AudioBuffer<float> nothing (1, 14400);
    nothing.clear();
    const auto silence = listen (analyzer, nothing);
    CHECK_FALSE (silence.frames.back().frame.voiced);
    CHECK (silence.frames.back().frame.levelDb <= -100.0f);
}

TEST_CASE ("une composante continue ne trouble pas la note", "[analyzer]")
{
    auto voice = voiceAt (sampleRate, 57.0, 0.3);

    for (int i = 0; i < voice.getNumSamples(); ++i)
        voice.setSample (0, i, voice.getSample (0, i) + 0.2f);

    VoiceAnalyzer analyzer;
    analyzer.prepare (sampleRate);
    const auto heard = listen (analyzer, voice);

    REQUIRE (heard.frames.back().frame.voiced);
    CHECK (std::abs (centsBetween (heard.frames.back().frame.frequencyHz, 220.0)) <= 3.0);
}

TEST_CASE ("une voix trop faible n'est pas suivie", "[analyzer]")
{
    auto voice = voiceAt (sampleRate, 57.0, 0.3);
    voice.applyGain (juce::Decibels::decibelsToGain (-70.0f));

    VoiceAnalyzer analyzer;
    analyzer.prepare (sampleRate);
    CHECK_FALSE (listen (analyzer, voice).frames.back().frame.voiced);
}

TEST_CASE ("indice de sifflance : fort sur un s, nul sur une voyelle", "[analyzer]")
{
    const auto sibilant = synthSibilant (sampleRate, 9600, 6500.0, 0.2f, 12u);
    const auto vowel = voiceAt (sampleRate, 57.0, 0.3);
    const auto breathy = voiceAt (sampleRate, 57.0, 0.3, 0.05f);

    for (float gainDb : { 0.0f, -40.0f })
    {
        const float gain = juce::Decibels::decibelsToGain (gainDb);
        INFO ("niveau " << gainDb << " dB");

        VoiceAnalyzer analyzer;
        analyzer.prepare (sampleRate);

        auto signal = sibilant;
        signal.applyGain (gain);
        const auto onSibilant = listen (analyzer, signal).sibilance;
        CHECK (lowest (onSibilant, 960, onSibilant.size()) >= 0.9f);

        analyzer.reset();
        signal = vowel;
        signal.applyGain (gain);
        const auto onVowel = listen (analyzer, signal).sibilance;
        // From its very first sample: a note that starts from nothing at
        // full level begins with a click, and a click is no consonant.
        CHECK (highest (onVowel, 0, onVowel.size()) <= 0.05f);

        analyzer.reset();
        signal = breathy;
        signal.applyGain (gain);
        const auto onBreathy = listen (analyzer, signal).sibilance;
        CHECK (highest (onBreathy, 2400, onBreathy.size()) <= 0.2f);
    }

    VoiceAnalyzer analyzer;
    analyzer.prepare (sampleRate);
    juce::AudioBuffer<float> nothing (1, 4800);
    nothing.clear();
    const auto onSilence = listen (analyzer, nothing).sibilance;
    CHECK (juce::exactlyEqual (highest (onSilence, 0, onSilence.size()), 0.0f));
}

TEST_CASE ("une voix très brillante n'est pas prise pour un s", "[analyzer]")
{
    // As bright as a sawtooth: every partial up to 12 kHz, 6 dB less per
    // octave. No sung vowel is that bright, and still it is no consonant.
    for (double hz : { 70.0, 110.0, 220.0, 440.0, 880.0, 1100.0 })
    {
        juce::AudioBuffer<float> bright (1, 14400);
        bright.clear();

        for (int harmonic = 1; harmonic * hz < 12000.0; ++harmonic)
            for (int i = 0; i < bright.getNumSamples(); ++i)
                bright.addSample (0, i, (float) (0.1 / harmonic
                                                 * std::sin (juce::MathConstants<double>::twoPi * hz * harmonic * i / sampleRate)));

        VoiceAnalyzer analyzer;
        analyzer.prepare (sampleRate);
        const auto heard = listen (analyzer, bright);

        INFO ("note " << hz << " Hz");
        CHECK (highest (heard.sibilance, 2400, heard.sibilance.size()) <= 0.05f);
    }
}

TEST_CASE ("un s mêlé à une voyelle est entendu, un s très faible sous la voyelle ne l'est pas", "[analyzer]")
{
    for (double midi : { 45.0, 57.0, 69.0 })
    {
        const auto vowel = voiceAt (sampleRate, midi, 0.4);
        INFO ("note " << midi);

        // As loud as the vowel (same RMS level, within a few dB).
        auto mixed = vowel;
        mixed.addFrom (0, 9600, synthSibilant (sampleRate, 9600, 6500.0, 0.4f, 12u), 0, 0, 9600);

        VoiceAnalyzer analyzer;
        analyzer.prepare (sampleRate);
        const auto loud = listen (analyzer, mixed).sibilance;
        CHECK (highest (loud, 0, 9600) <= 0.05f);

        // Hiss is restless: over a few milliseconds its share of the sound
        // dips now and then. Nearly always certain, never in doubt.
        double sum = 0.0;

        for (size_t i = 9600 + 240; i < 19200; ++i)
            sum += loud[i];

        CHECK (sum / (19200 - 9600 - 240) >= 0.95);
        CHECK (lowest (loud, 9600 + 240, 19200) >= 0.7f);

        // Some 25 dB under the vowel: part of the sound, not a consonant.
        auto faint = vowel;
        faint.addFrom (0, 9600, synthSibilant (sampleRate, 9600, 6500.0, 0.03f, 12u), 0, 0, 9600);

        analyzer.reset();
        const auto quiet = listen (analyzer, faint).sibilance;
        CHECK (highest (quiet, 0, quiet.size()) <= 0.05f);
    }
}

TEST_CASE ("une voix qui devient rauque garde sa note", "[analyzer]")
{
    // From 0.3 s on, every other cycle is 40 % weaker. Heard from nowhere
    // that repeats best an octave down; a singer who was on La stays on La.
    VoiceSpec spec;
    spec.midiNote = [] (double) { return 57.0; };
    spec.gain = [] (double seconds)
    {
        return seconds < 0.3 || ((int) std::floor (seconds * 220.0 + 0.5)) % 2 == 0 ? 1.0 : 0.6;
    };

    VoiceAnalyzer analyzer;
    analyzer.prepare (sampleRate);
    const auto heard = listen (analyzer, synthVoice (spec, 28800));
    int checked = 0;

    for (const auto& [time, frame] : heard.frames)
    {
        if (time < 16800 || time > 26400)
            continue;

        INFO ("instant " << (double) time / sampleRate << " s");
        REQUIRE (frame.voiced);
        CHECK (std::abs (centsBetween (frame.frequencyHz, 220.0)) <= 10.0);
        ++checked;
    }

    CHECK (checked > 50);
}

TEST_CASE ("un clic n'est pas un s", "[analyzer]")
{
    // Clicks in a held vowel: a bad edit, a digital glitch. All high
    // frequencies, but gone within a few samples.
    auto clicked = voiceAt (sampleRate, 57.0, 0.5);

    for (int position : { 6000, 12000, 18000 })
        clicked.setSample (0, position, clicked.getSample (0, position) + 0.5f);

    VoiceAnalyzer analyzer;
    analyzer.prepare (sampleRate);
    const auto heard = listen (analyzer, clicked).sibilance;
    CHECK (highest (heard, 0, heard.size()) <= 0.05f);

    // A consonant as short as 5 ms is still heard.
    auto brief = voiceAt (sampleRate, 57.0, 0.5);
    brief.addFrom (0, 12000, synthSibilant (sampleRate, 240, 6500.0, 0.4f, 9u), 0, 0, 240);

    analyzer.reset();
    const auto onBrief = listen (analyzer, brief).sibilance;
    CHECK (highest (onBrief, 12000, 12480) >= 0.9f);
}

TEST_CASE ("le souffle entre deux phrases n'est pas pris pour un s", "[analyzer]")
{
    auto hiss = makeNoise (1, 24000, 31u);
    hiss.applyGain (0.25f * 2.0f * juce::Decibels::decibelsToGain (-60.0f));

    VoiceAnalyzer analyzer;
    analyzer.prepare (sampleRate);
    const auto heard = listen (analyzer, joined (voiceAt (sampleRate, 57.0, 0.5), hiss)).sibilance;

    CHECK (highest (heard, 24000 + 2400, heard.size()) <= 0.05f);
}

TEST_CASE ("la fréquence des sifflantes suit la voix", "[analyzer]")
{
    VoiceAnalyzer analyzer;
    analyzer.prepare (sampleRate);
    CHECK (analyzer.getSibilantFrequencyHz() == Approx (6500.0f));

    listen (analyzer, voiceAt (sampleRate, 57.0, 0.2));
    CHECK (analyzer.getSibilantFrequencyHz() == Approx (6500.0f));

    listen (analyzer, synthSibilant (sampleRate, 14400, 5000.0, 0.2f, 3u));
    CHECK (analyzer.getSibilantFrequencyHz() >= 4200.0f);
    CHECK (analyzer.getSibilantFrequencyHz() <= 6000.0f);

    analyzer.reset();
    CHECK (analyzer.getSibilantFrequencyHz() == Approx (6500.0f));
    listen (analyzer, synthSibilant (sampleRate, 14400, 8000.0, 0.2f, 3u));
    CHECK (analyzer.getSibilantFrequencyHz() >= 6800.0f);
    CHECK (analyzer.getSibilantFrequencyHz() <= 9600.0f);
}

TEST_CASE ("une place des sifflantes soufflée ne sert que si rien n'a été appris", "[analyzer]")
{
    VoiceAnalyzer analyzer;
    analyzer.prepare (sampleRate);

    // Nothing heard yet: what is whispered is taken, and what comes later too.
    analyzer.suggestSibilantFrequencyHz (5200.0f);
    CHECK (analyzer.getSibilantFrequencyHz() == Approx (5200.0f));
    analyzer.suggestSibilantFrequencyHz (5400.0f);
    CHECK (analyzer.getSibilantFrequencyHz() == Approx (5400.0f));

    // A note teaches nothing about the hiss.
    listen (analyzer, voiceAt (sampleRate, 57.0, 0.2));
    CHECK (analyzer.getSibilantFrequencyHz() == Approx (5400.0f));

    // The analysis goes on learning from there...
    listen (analyzer, synthSibilant (sampleRate, 14400, 8000.0, 0.2f, 3u));
    const float learnt = analyzer.getSibilantFrequencyHz();
    CHECK (learnt >= 6800.0f);
    CHECK (learnt <= 9600.0f);

    // ...and once it has heard this voice hiss, it knows better.
    analyzer.suggestSibilantFrequencyHz (5200.0f);
    CHECK (analyzer.getSibilantFrequencyHz() == Approx (learnt).margin (0.0));

    // Forgotten: taken again.
    analyzer.reset();
    CHECK (analyzer.getSibilantFrequencyHz() == Approx (6500.0f));
    analyzer.suggestSibilantFrequencyHz (5200.0f);
    CHECK (analyzer.getSibilantFrequencyHz() == Approx (5200.0f));

    // Nonsense is not taken; out of bounds is brought back to them.
    analyzer.reset();
    analyzer.suggestSibilantFrequencyHz (std::numeric_limits<float>::quiet_NaN());
    CHECK (analyzer.getSibilantFrequencyHz() == Approx (6500.0f));
    analyzer.suggestSibilantFrequencyHz (0.0f);
    CHECK (analyzer.getSibilantFrequencyHz() == Approx (6500.0f));
    analyzer.suggestSibilantFrequencyHz (100000.0f);
    CHECK (analyzer.getSibilantFrequencyHz() == Approx (10000.0f));
    analyzer.suggestSibilantFrequencyHz (50.0f);
    CHECK (analyzer.getSibilantFrequencyHz() == Approx (4000.0f));
}

TEST_CASE ("reset : la même écoute donne exactement le même résultat", "[analyzer]")
{
    const auto signal = joined (voiceAt (sampleRate, 60.0, 0.2), synthSibilant (sampleRate, 4800, 6500.0, 0.2f, 4u));

    VoiceAnalyzer analyzer;
    analyzer.prepare (sampleRate);
    const auto first = listen (analyzer, signal);

    analyzer.reset();
    CHECK (analyzer.getFrameCount() == 0);
    CHECK (analyzer.getNewestFrameTime() < 0);
    const auto second = listen (analyzer, signal);

    REQUIRE (first.frames.size() == second.frames.size());

    for (size_t i = 0; i < first.frames.size(); ++i)
    {
        REQUIRE (first.frames[i].time == second.frames[i].time);
        REQUIRE (juce::exactlyEqual (first.frames[i].frame.frequencyHz, second.frames[i].frame.frequencyHz));
        REQUIRE (juce::exactlyEqual (first.frames[i].frame.clarity, second.frames[i].frame.clarity));
    }

    REQUIRE (first.sibilance == second.sibilance);
}

TEST_CASE ("l'analyse tient à toutes les fréquences, même inhabituelles", "[analyzer]")
{
    for (double rate : { 8000.0, 22050.0, 32000.0, 384000.0 })
    {
        VoiceSpec spec;
        spec.sampleRate = rate;
        spec.midiNote = [] (double) { return 57.0; };

        VoiceAnalyzer analyzer;
        analyzer.prepare (rate);
        const auto heard = listen (analyzer, synthVoice (spec, (int) (rate * 0.3)));

        INFO ("fréquence " << rate);
        REQUIRE_FALSE (heard.frames.empty());
        CHECK (std::isfinite (heard.frames.back().frame.frequencyHz));
        CHECK (std::isfinite (analyzer.getSibilance()));
        CHECK (analyzer.getSibilantFrequencyHz() >= 4000.0f);
        CHECK (analyzer.getSibilantFrequencyHz() <= 10000.0f);
    }
}

namespace
{
/** White noise at a given level (RMS, in dB below full scale). */
juce::AudioBuffer<float> backgroundNoise (double seconds, float levelDb, juce::uint32 seed)
{
    auto noise = makeNoise (1, (int) (seconds * sampleRate), seed);
    // makeNoise is uniform in [-0.5, 0.5]: its RMS is 0.5 / sqrt (3).
    noise.applyGain (juce::Decibels::decibelsToGain (levelDb) * std::sqrt (3.0f) * 2.0f);
    return noise;
}
} // namespace

TEST_CASE ("un bruit de fond seul n'est pas une sifflante", "[analyzer][floor]")
{
    for (const float noiseDb : { -60.0f, -40.0f })
    {
        INFO ("bruit à " << noiseDb << " dB");
        const auto noise = backgroundNoise (8.0, noiseDb, 41u);
        REQUIRE (levelDb (noise.getReadPointer (0), noise.getNumSamples()) == Approx (noiseDb).margin (0.2));

        // Nothing tells a hiss that has just begun from an "s"; one that
        // has lasted four seconds is no consonant.
        VoiceAnalyzer analyzer;
        analyzer.prepare (sampleRate);
        const auto fromTheStart = listen (analyzer, noise).sibilance;
        CHECK (juce::exactlyEqual (highest (fromTheStart, 4 * 48000, fromTheStart.size()), 0.0f));

        // The same after half a second of digital silence.
        juce::AudioBuffer<float> silence (1, 24000);
        silence.clear();
        analyzer.reset();
        const auto afterSilence = listen (analyzer, joined (silence, noise)).sibilance;
        CHECK (juce::exactlyEqual (highest (afterSilence, 24000 + 4 * 48000, afterSilence.size()), 0.0f));
    }
}

TEST_CASE ("une sifflante sur un fond de bruit reste une sifflante", "[analyzer][floor]")
{
    // Five seconds of hiss alone, then twice: the phrase with its "s" (from
    // 0.5 to 0.7 s of the phrase), and a second of hiss alone.
    const auto phrase = phraseWithSibilant();
    const int phraseLength = phrase.getNumSamples();
    const int firstPhrase = 5 * 48000, secondPhrase = firstPhrase + phraseLength + 48000;

    auto sound = backgroundNoise (5.0 + 2.0 * (1.2 + 1.0), -60.0f, 43u);
    sound.addFrom (0, firstPhrase, phrase, 0, 0, phraseLength);
    sound.addFrom (0, secondPhrase, phrase, 0, 0, phraseLength);

    VoiceAnalyzer analyzer;
    analyzer.prepare (sampleRate);
    const auto heard = listen (analyzer, sound).sibilance;

    for (const int start : { firstPhrase, secondPhrase })
    {
        INFO ("phrase à " << start);
        // Every "s" is heard in full…
        CHECK (lowest (heard, (size_t) start + 24000 + 960, (size_t) start + 33600 - 480) >= 0.9f);
        // …the vowel around it is none…
        CHECK (highest (heard, (size_t) start + 2400, (size_t) start + 24000 - 480) <= 0.05f);
        // …and the hiss that follows the phrase is none either.
        CHECK (juce::exactlyEqual (highest (heard, (size_t) (start + phraseLength) + 2400, (size_t) (start + phraseLength) + 48000), 0.0f));
    }

    // Nor was the hiss before the first phrase, once it had lasted.
    CHECK (juce::exactlyEqual (highest (heard, 4 * 48000, (size_t) firstPhrase), 0.0f));
}

TEST_CASE ("le s qui termine une longue note tenue est entendu en entier", "[analyzer][floor]")
{
    // A voice as bright as a sawtooth holds a note for six seconds…
    constexpr int noteLength = 6 * 48000, sibilantLength = 9600;
    juce::AudioBuffer<float> sound (1, noteLength + sibilantLength);
    sound.clear();

    for (int harmonic = 1; harmonic * 220.0 < 12000.0; ++harmonic)
        for (int i = 0; i < noteLength; ++i)
            sound.addSample (0, i, (float) (0.1 / harmonic
                                            * std::sin (juce::MathConstants<double>::twoPi * 220.0 * harmonic * i / sampleRate)));

    // …and ends on an "s" only 8 dB above what the note itself had up there.
    const double brightnessDb = bandLevelDb (sound.getReadPointer (0, 48000), 48000, sampleRate, 4500.0, 24000.0);
    auto sibilant = synthSibilant (sampleRate, sibilantLength, 6500.0, 0.1f, 9u);
    sibilant.applyGain (juce::Decibels::decibelsToGain ((float) (brightnessDb + 8.0
                                                                   - levelDb (sibilant.getReadPointer (0), sibilantLength))));
    sound.addFrom (0, noteLength, sibilant, 0, 0, sibilantLength);

    // A faint hiss under it all.
    const auto hiss = backgroundNoise (6.2, -80.0f, 45u);
    sound.addFrom (0, 0, hiss, 0, 0, sound.getNumSamples());

    VoiceAnalyzer analyzer;
    analyzer.prepare (sampleRate);
    const auto heard = listen (analyzer, sound).sibilance;

    // The brightness of the note is not the background, however long it lasts.
    CHECK (lowest (heard, (size_t) noteLength + 960, (size_t) (noteLength + sibilantLength) - 480) >= 0.9f);
}

//==============================================================================
namespace
{
bool sameFrame (const VoiceFrame& a, const VoiceFrame& b)
{
    return juce::exactlyEqual (a.frequencyHz, b.frequencyHz) && juce::exactlyEqual (a.clarity, b.clarity)
        && juce::exactlyEqual (a.levelDb, b.levelDb) && a.voiced == b.voiced;
}

/** Two seconds of a gliding voice with a hole in the middle. */
juce::AudioBuffer<float> voiceWithSilence (double rate)
{
    VoiceSpec spec;
    spec.sampleRate = rate;
    spec.midiNote = [] (double t) { return 57.0 + 2.0 * t; };
    spec.gain = [] (double t) { return t > 0.85 && t < 1.15 ? 0.0 : 1.0; };
    spec.breath = 0.02f;
    return synthVoice (spec, (int) (2.0 * rate));
}

/** How many of the answers of `view` differ from those of `reference`. */
template <typename Reference>
int differences (const VoiceView& view, const Reference& reference, bool everything)
{
    int count = 0;
    count += view.getFrameCount() != reference.getFrameCount() ? 1 : 0;
    count += view.getNewestFrameTime() != reference.getNewestFrameTime() ? 1 : 0;
    count += view.getNewestDecimatedIndex() != reference.getNewestDecimatedIndex() ? 1 : 0;
    count += view.getFrameInterval() != reference.getFrameInterval() ? 1 : 0;
    count += view.getDecimation() != reference.getDecimation() ? 1 : 0;
    count += view.getDecimatedWait() != reference.getDecimatedWait() ? 1 : 0;

    if (everything)
    {
        const std::int64_t now = reference.getNewestFrameTime();

        // Before the first frame the newest time is far in the past: ask around 0.
        const std::int64_t around = reference.getFrameCount() > 0 ? now : 0;

        for (std::int64_t time = around - 12000; time <= around + 2000; time += 97)
            count += sameFrame (view.getFrameAt (time), reference.getFrameAt (time)) ? 0 : 1;

        const std::int64_t newest = reference.getNewestDecimatedIndex();

        for (std::int64_t index = newest - 5000; index <= newest + 50; index += 7)
            count += juce::exactlyEqual (view.getDecimated (index), reference.getDecimated (index)) ? 0 : 1;
    }

    return count;
}
} // namespace

TEST_CASE ("une vue du passé montre l'analyse telle qu'elle était", "[analyzer][view]")
{
    for (const double rate : { 44100.0, 48000.0, 96000.0 })
    {
        INFO ("fréquence " << rate);
        const auto sound = voiceWithSilence (rate);
        const int length = sound.getNumSamples();

        // `past` hears the same sound, `delay` samples behind `present`.
        VoiceAnalyzer present, past;
        present.prepare (rate);
        past.prepare (rate);

        const int delay = 58 * present.getFrameInterval();
        const VoiceView view (present, delay);
        int wrong = 0, voiced = 0;

        for (int i = 0; i < length; ++i)
        {
            present.push (sound.getSample (0, i));

            if (i >= delay)
                past.push (sound.getSample (0, i - delay));

            wrong += differences (view, past, i % 64 == 0);

            if (i % 64 == 0 && view.getFrameAt (view.getNewestFrameTime()).voiced)
                ++voiced;
        }

        CHECK (wrong == 0);
        CHECK (voiced > 100); // the comparison did see a voice go by
    }
}

TEST_CASE ("une vue sans retard est l'analyse elle-même", "[analyzer][view]")
{
    const auto sound = voiceWithSilence (48000.0);
    VoiceAnalyzer analyzer;
    analyzer.prepare (48000.0);
    const VoiceView view (analyzer);
    int wrong = 0;

    for (int i = 0; i < sound.getNumSamples(); ++i)
    {
        analyzer.push (sound.getSample (0, i));
        wrong += differences (view, analyzer, i % 64 == 0);
        wrong += analyzer.getSampleCount() != i + 1 ? 1 : 0;
    }

    CHECK (wrong == 0);

    analyzer.reset();
    CHECK (analyzer.getSampleCount() == 0);
}
