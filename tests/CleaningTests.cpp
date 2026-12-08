#include "PluginProcessor.h"
#include "TestHelpers.h"
#include "dsp/SignalPath.h"
#include "dsp/Timing.h"
#include "params/ParamIDs.h"
#include "support/Measure.h"
#include "support/Phrases.h"
#include "support/Stage2Chain.h"
#include "support/VoiceSynth.h"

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

/** `mono`, on one channel or on two (the right one at half the level). */
juce::AudioBuffer<float> onChannels (const juce::AudioBuffer<float>& mono, int channels, int extraSamples)
{
    juce::AudioBuffer<float> buffer (channels, mono.getNumSamples() + extraSamples);
    buffer.clear();

    for (int ch = 0; ch < channels; ++ch)
        buffer.addFrom (ch, 0, mono, 0, 0, mono.getNumSamples(), ch == 0 ? 1.0f : 0.5f);

    return buffer;
}

using SettingsAt = std::function<SignalPath::Settings (int blockIndex)>;

/** Runs `chain` over `input` by blocks of 480, with the settings of each block. */
template <typename Chain>
juce::AudioBuffer<float> through (Chain& chain, const juce::AudioBuffer<float>& input, const SettingsAt& settingsAt)
{
    juce::AudioBuffer<float> output;
    output.makeCopyOf (input);
    const int total = output.getNumSamples();
    int block = 0;

    for (int position = 0; position < total; position += 480, ++block)
    {
        float* pointers[2] = {};

        for (int ch = 0; ch < output.getNumChannels(); ++ch)
            pointers[ch] = output.getWritePointer (ch, position);

        chain.process (pointers, output.getNumChannels(), juce::jmin (480, total - position), settingsAt (block));
    }

    return output;
}

/** How many samples of `late`, read `shift` further on, are not those of `reference`. */
int differences (const juce::AudioBuffer<float>& late, const juce::AudioBuffer<float>& reference, int shift, int length)
{
    int count = 0;

    for (int ch = 0; ch < reference.getNumChannels(); ++ch)
    {
        const float* a = late.getReadPointer (ch);
        const float* b = reference.getReadPointer (ch);

        for (int n = 0; n < shift; ++n)
            count += juce::exactlyEqual (a[n], 0.0f) ? 0 : 1;

        for (int n = 0; n < length; ++n)
            count += juce::exactlyEqual (a[n + shift], b[n]) ? 0 : 1;
    }

    return count;
}

/** The plugin's path against the stage-2 wiring: the same sound, later. */
void checkSameLater (const juce::AudioBuffer<float>& mono, int channels, const SettingsAt& settingsAt)
{
    SignalPath path;
    Stage2Chain reference;
    path.prepare (sampleRate, channels);
    reference.prepare (sampleRate, channels);

    const int shift = path.getLatencySamples() - reference.latency;
    REQUIRE (shift > 0);

    const auto input = onChannels (mono, channels, shift);
    const auto late = through (path, input, settingsAt);
    const auto expected = through (reference, input, settingsAt);

    CHECK (differences (late, expected, shift, mono.getNumSamples()) == 0);
    CHECK (path.getLateGrainCount() == 0);

    // There was something to compare (listening to the "s" of a phrase that
    // has none is silence, and rightly so).
    if (! settingsAt (0).deEsserListen)
        CHECK (levelDb (expected.getReadPointer (0), mono.getNumSamples()) > -40.0);
}

SignalPath::Settings lockedOnAMinor()
{
    SignalPath::Settings settings;
    settings.scaleLocked = true;
    settings.lockedMask = scales::maskFor (9, scales::Type::minor, scales::allNotes);
    settings.tuneSpeed = 1.0f;
    settings.tuneHumanize = 0.0f;
    return settings;
}

SignalPath::Settings listeningToTheS()
{
    SignalPath::Settings settings;
    settings.deEsserListen = true;
    return settings;
}

SignalPath::Settings allOff()
{
    SignalPath::Settings settings;
    settings.deEsserOn = false;
    settings.tuneOn = false;
    return settings;
}

/** The first block (of 64) at whose end `reading` goes over `threshold`; -1 if none. */
int firstBlockOver (LaVoixProcessor& processor, const juce::AudioBuffer<float>& input, float threshold,
                    const std::function<float()>& reading)
{
    juce::MidiBuffer midi;

    for (int position = 0; position + 64 <= input.getNumSamples(); position += 64)
    {
        juce::AudioBuffer<float> block (input.getNumChannels(), 64);

        for (int ch = 0; ch < input.getNumChannels(); ++ch)
            block.copyFrom (ch, 0, input, ch, position, 64);

        processor.processBlock (block, midi);

        if (reading() > threshold)
            return position;
    }

    return -1;
}
} // namespace

TEST_CASE ("modules de nettoyage absents : l'étape 2, plus tard", "[cleaning]")
{
    const juce::AudioBuffer<float> phrases[] = { demoPhrase(), phraseWithSibilant(), tuneInAMinor() };
    const SignalPath::Settings sets[] = { SignalPath::Settings(), lockedOnAMinor(), listeningToTheS(), allOff() };

    for (int phrase = 0; phrase < 3; ++phrase)
        for (int channels = 1; channels <= 2; ++channels)
            for (int set = 0; set < 4; ++set)
            {
                INFO ("phrase " << phrase << ", " << channels << " canal(aux), réglages " << set);
                const auto settings = sets[set];
                checkSameLater (phrases[phrase], channels, [settings] (int) { return settings; });
            }
}

TEST_CASE ("réglages changés en route : toujours l'étape 2, plus tard", "[cleaning]")
{
    const auto changing = [] (int block)
    {
        SignalPath::Settings settings;

        if (block >= 100)
        {
            settings = lockedOnAMinor();
            settings.deEsserAmount = 1.0f;
        }

        if (block >= 300)
            settings.tuneOn = false;

        if (block >= 400)
        {
            settings.tuneOn = true;
            settings.scaleLocked = false;
            settings.deEsserOn = false;
        }

        return settings;
    };

    checkSameLater (demoPhrase(), 1, changing);
    checkSameLater (demoPhrase(), 2, changing);
}

TEST_CASE ("latence : 200 ms, quoi qu'on allume", "[cleaning]")
{
    for (const double rate : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        INFO ("fréquence " << rate);
        SignalPath path;
        path.prepare (rate, 1);

        const int latency = timing::pluginLatencySamples (rate);
        CHECK (path.getLatencySamples() == latency);

        VoiceAnalyzer analyzer;
        analyzer.prepare (rate);
        const int interval = analyzer.getFrameInterval();
        const int foresight = path.getForesightSamples();
        const int tail = latency - timing::engineLatencySamples (rate) - foresight;
        CHECK (foresight > 0);
        CHECK (foresight % interval == 0);
        CHECK (tail >= 0);
        CHECK (tail < interval);

        // One sample goes in; it comes out alone, exactly `latency` later.
        std::vector<float> sound ((size_t) (latency + 2000), 0.0f);
        sound[100] = 0.5f;
        float* channel[] = { sound.data() };
        path.process (channel, 1, (int) sound.size(), allOff());

        int others = 0;

        for (size_t n = 0; n < sound.size(); ++n)
            if (n != (size_t) (100 + latency) && ! juce::exactlyEqual (sound[n], 0.0f))
                ++others;

        CHECK (juce::exactlyEqual (sound[(size_t) (100 + latency)], 0.5f));
        CHECK (others == 0);
    }
}

TEST_CASE ("après reset, rien du son d'avant ne ressort", "[cleaning]")
{
    SignalPath path;
    path.prepare (sampleRate, 1);

    auto noise = makeNoise (1, 20000, 3u);
    float* channel[] = { noise.getWritePointer (0) };
    path.process (channel, 1, 20000, SignalPath::Settings());
    path.reset();

    // The same phrase then comes out as from a path just prepared.
    SignalPath fresh;
    fresh.prepare (sampleRate, 1);
    const auto input = onChannels (phraseWithSibilant(), 1, 12000);
    const auto constant = [] (int) { return SignalPath::Settings(); };
    const auto afterReset = through (path, input, constant);
    const auto fromFresh = through (fresh, input, constant);
    CHECK (differences (afterReset, fromFresh, 0, input.getNumSamples()) == 0);
}

TEST_CASE ("les gains agissent en face du son", "[cleaning]")
{
    constexpr int changeAt = 24000; // a multiple of 64
    juce::AudioBuffer<float> steady (1, 48000);
    juce::FloatVectorOperations::fill (steady.getWritePointer (0), 0.5f, steady.getNumSamples());

    for (const char* id : { ParamIDs::outGain, ParamIDs::inGain })
    {
        INFO (id);
        LaVoixProcessor processor;
        REQUIRE (prepare (processor, 1, 1, sampleRate, 64));
        setParam (processor, ParamIDs::deessOn, 0.0f);
        setParam (processor, ParamIDs::tuneOn, 0.0f);

        const auto out = render (processor, steady, 1, { 64 }, [&] (int block)
        {
            if (block == changeAt / 64)
                setParam (processor, id, -12.0f);
        });

        const int latency = processor.getLatencySamples();
        const float* y = out.getReadPointer (0);
        const float lowered = 0.5f * juce::Decibels::decibelsToGain (-12.0f);

        // The sound that came in before the change keeps its level…
        int wrongBefore = 0, wrongAfter = 0;

        for (int n = latency; n <= changeAt + latency - 64; ++n)
            wrongBefore += std::abs (y[n] - 0.5f) <= 0.005f ? 0 : 1;

        // …and what came in after it has the new one, once the 20 ms glide is over.
        for (int n = changeAt + latency + 64 + at (0.02); n < out.getNumSamples(); ++n)
            wrongAfter += std::abs (y[n] - lowered) <= 0.02f * lowered ? 0 : 1;

        CHECK (wrongBefore == 0);
        CHECK (wrongAfter == 0);
    }
}

TEST_CASE ("le vumètre d'entrée montre le son qui sort", "[cleaning]")
{
    constexpr int burstAt = 24000;

    juce::AudioBuffer<float> sound (1, 48000);
    sound.clear();
    juce::FloatVectorOperations::fill (sound.getWritePointer (0, burstAt), 0.8f, at (0.01));

    const auto firstSeen = [&sound] (bool input)
    {
        LaVoixProcessor processor;
        REQUIRE (prepare (processor, 1, 1, sampleRate, 64));
        setParam (processor, ParamIDs::deessOn, 0.0f);
        setParam (processor, ParamIDs::tuneOn, 0.0f);

        return firstBlockOver (processor, sound, 0.5f, [&processor, input]
        {
            const float in = processor.getInputMeter().read();
            const float out = processor.getOutputMeter().read();
            return input ? in : out;
        });
    };

    const int latency = timing::pluginLatencySamples (sampleRate);
    const int inputSeen = firstSeen (true), outputSeen = firstSeen (false);

    CHECK (outputSeen >= burstAt + latency - 64);
    CHECK (outputSeen <= burstAt + latency);
    CHECK (inputSeen >= burstAt + latency - at (0.05));
    CHECK (inputSeen <= burstAt + latency + at (0.05));
}

TEST_CASE ("la barre du de-esser bouge quand le s sort", "[cleaning]")
{
    LaVoixProcessor processor;
    REQUIRE (prepare (processor, 1, 1, sampleRate, 64));

    juce::AudioBuffer<float> sound (1, at (2.0));
    sound.clear();
    const auto phrase = phraseWithSibilant();
    sound.copyFrom (0, 0, phrase, 0, 0, phrase.getNumSamples());

    const int seen = firstBlockOver (processor, sound, 3.0f, [&processor]
    {
        return processor.getSignalPath().readDeEsserReductionDb();
    });

    const int sibilantOut = at (0.5) + processor.getLatencySamples();
    CHECK (seen >= sibilantOut - at (0.06));
    CHECK (seen <= sibilantOut + at (0.05));
}
