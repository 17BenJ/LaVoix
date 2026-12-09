#include "PluginProcessor.h"
#include "TestHelpers.h"
#include "dsp/AntiPop.h"
#include "dsp/BreathControl.h"
#include "dsp/DeEsser.h"
#include "dsp/MouthCleaner.h"
#include "dsp/SignalPath.h"
#include "dsp/Timing.h"
#include "dsp/VoiceAnalyzer.h"
#include "params/ParamIDs.h"
#include "support/AllocationGuard.h"
#include "support/Measure.h"
#include "support/Noises.h"
#include "support/Phrases.h"
#include "support/Stage2Chain.h"
#include "support/Take.h"
#include "support/VoiceSynth.h"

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
//==============================================================================
// The three cleaners in the plugin.

using Cleaner = LaVoixProcessor::Cleaner;
constexpr Cleaner newCleaners[] = { Cleaner::antiPop, Cleaner::breaths, Cleaner::mouth };
const int latency = timing::pluginLatencySamples (sampleRate);

/** The plugin as a host runs it, on one channel, the three cleaners as
    wanted and their Quantités all the way up. */
struct Host
{
    explicit Host (bool cleanersOn, int blockSize = 480)
    {
        REQUIRE (prepare (processor, 1, 1, sampleRate, blockSize));

        for (const auto cleaner : newCleaners)
            processor.setCleanerOn (cleaner, cleanersOn);

        set (ParamIDs::popAmount, 100.0f);
        set (ParamIDs::breathAmount, 100.0f);
    }

    void set (const char* id, float value) { setParam (processor, id, value); }

    /** De-esser and autotune off: what is left is the cleaners alone. */
    void voiceOff()
    {
        set (ParamIDs::deessOn, 0.0f);
        set (ParamIDs::tuneOn, 0.0f);
    }

    juce::AudioBuffer<float> play (const juce::AudioBuffer<float>& in, const std::vector<int>& blocks = { 480 },
                                   const std::function<void (int)>& beforeBlock = nullptr)
    {
        return render (processor, in, 1, blocks, beforeBlock);
    }

    LaVoixProcessor processor;
};

/** The level of what came out for the stretch of the take between two instants. */
double outLevelDb (const juce::AudioBuffer<float>& out, double from, double to)
{
    return levelDb (out.getReadPointer (0, at (from) + latency), at (to - from));
}

double outBandDb (const juce::AudioBuffer<float>& out, double from, double to, double lowHz, double highHz)
{
    return bandLevelDb (out.getReadPointer (0, at (from) + latency), at (to - from), sampleRate, lowHz, highHz);
}

/** True where `out` is, sample for sample, the take `latency` earlier. */
bool sameAsItWentIn (const juce::AudioBuffer<float>& out, const juce::AudioBuffer<float>& in, double from, double to)
{
    for (int i = at (from); i < at (to); ++i)
        if (! juce::exactlyEqual (out.getSample (0, i + latency), in.getSample (0, i)))
            return false;

    return true;
}

/** How far the sung notes are from the nearest semitone, on average, in cents. */
double meanCentsOffSemitone (const juce::AudioBuffer<float>& sound)
{
    VoiceAnalyzer analyzer;
    analyzer.prepare (sampleRate);
    double sum = 0.0;
    std::int64_t count = 0, framesSeen = 0;

    for (int i = 0; i < sound.getNumSamples(); ++i)
    {
        analyzer.push (sound.getSample (0, i));

        if (analyzer.getFrameCount() == framesSeen)
            continue;

        framesSeen = analyzer.getFrameCount();
        const auto frame = analyzer.getFrameAt (analyzer.getNewestFrameTime());

        if (frame.voiced && frame.frequencyHz > 0.0f && frame.clarity > 0.9f)
        {
            const double note = hzToMidi (frame.frequencyHz);
            sum += 100.0 * std::abs (note - std::round (note));
            ++count;
        }
    }

    REQUIRE (count > 0);
    return sum / (double) count;
}

float largestJump (const juce::AudioBuffer<float>& sound)
{
    float largest = 0.0f;

    for (int i = 1; i < sound.getNumSamples(); ++i)
        largest = juce::jmax (largest, std::abs (sound.getSample (0, i) - sound.getSample (0, i - 1)));

    return largest;
}

bool allFinite (const juce::AudioBuffer<float>& sound)
{
    for (int i = 0; i < sound.getNumSamples(); ++i)
        if (! std::isfinite (sound.getSample (0, i)))
            return false;

    return true;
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

        // A level that jumps and then stands still is no voice: to the
        // anti-pop it is a thump. The gains are what is looked at here.
        for (const auto cleaner : newCleaners)
            processor.setCleanerOn (cleaner, false);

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

//==============================================================================
TEST_CASE ("les trois modules nettoient la prise et laissent les notes où l'autotune les met", "[cleaning]")
{
    const auto take = makeTake();
    Host without (false), with (true);
    const auto before = without.play (take.sound);
    const auto after = with.play (take.sound);

    // The pop, where a pop is.
    CHECK (outBandDb (before, Take::popAt - 0.02, Take::popAt + Take::popLength + 0.03, 30.0, 150.0)
               - outBandDb (after, Take::popAt - 0.02, Take::popAt + Take::popLength + 0.03, 30.0, 150.0) >= 12.0);

    // The breath, whole.
    CHECK (outLevelDb (before, Take::breathAt + 0.05, Take::breathAt + Take::breathLength - 0.05)
               - outLevelDb (after, Take::breathAt + 0.05, Take::breathAt + Take::breathLength - 0.05) >= 30.0);

    // Both clicks, where a click is.
    for (const double click : { Take::clickOnNoteAt, Take::clickAloneAt })
    {
        INFO ("clic à " << click << " s");
        CHECK (outBandDb (before, click - 0.004, click + Take::clickLength + 0.004, 2000.0, 9000.0)
                   - outBandDb (after, click - 0.004, click + Take::clickLength + 0.004, 2000.0, 9000.0) >= 12.0);
    }

    // The notes: corrected as they were without the cleaners.
    const double sung = meanCentsOffSemitone (take.sound);
    const double corrected = meanCentsOffSemitone (before);
    const double cleaned = meanCentsOffSemitone (after);
    CHECK (corrected < 0.5 * sung);
    CHECK (std::abs (cleaned - corrected) <= 1.0);
    CHECK (with.processor.getSignalPath().getLateGrainCount() == 0);
}

TEST_CASE ("la fenêtre apprend ce que fait chaque module au moment où on l'entend", "[cleaning]")
{
    const auto take = makeTake();
    Host host (true, 64);
    auto& path = host.processor.getSignalPath();
    std::vector<double> pops, breaths, clicks; // the instants of the take being heard when each reading spoke
    juce::MidiBuffer midi;

    for (int position = 0; position + 64 <= take.sound.getNumSamples(); position += 64)
    {
        juce::AudioBuffer<float> block (1, 64);
        block.copyFrom (0, 0, take.sound, 0, position, 64);
        host.processor.processBlock (block, midi);

        const double heard = (position + 64 - latency) / sampleRate;

        if (path.readPopReductionDb() > 3.0f)
            pops.push_back (heard);

        if (path.readBreathReductionDb() > 10.0f)
            breaths.push_back (heard);

        if (path.readMouthClick())
            clicks.push_back (heard);
    }

    // Each event is reported from at most 60 ms before it is heard to at
    // most 50 ms after (the cleaners work 45 ms before the sound comes
    // out), and nothing is reported where nothing happens. The anti-pop
    // is the early one: its cut is open up to 30 ms before the pop.
    REQUIRE_FALSE (pops.empty());
    CHECK (pops.front() >= Take::popAt - 0.08);
    CHECK (pops.front() <= Take::popAt + 0.05);
    CHECK (pops.back() <= Take::popAt + Take::popLength + 0.10);

    REQUIRE_FALSE (breaths.empty());
    CHECK (breaths.front() >= Take::breathAt - 0.06);
    CHECK (breaths.front() <= Take::breathAt + 0.05);
    CHECK (breaths.back() >= Take::breathAt + Take::breathLength - 0.15);
    CHECK (breaths.back() <= Take::breathAt + Take::breathLength + 0.05);

    int onNote = 0, alone = 0;

    for (const double heard : clicks)
    {
        INFO ("clic signalé à " << heard << " s");
        const bool first = heard >= Take::clickOnNoteAt - 0.06 && heard <= Take::clickOnNoteAt + 0.05;
        const bool second = heard >= Take::clickAloneAt - 0.06 && heard <= Take::clickAloneAt + 0.05;
        CHECK ((first || second));
        onNote += first ? 1 : 0;
        alone += second ? 1 : 0;
    }

    CHECK (onNote > 0);
    CHECK (alone > 0);

    // Read once, a reading starts again from nothing.
    CHECK (juce::exactlyEqual (path.readPopReductionDb(), 0.0f));
    CHECK (juce::exactlyEqual (path.readBreathReductionDb(), 0.0f));
    CHECK_FALSE (path.readMouthClick());
}

TEST_CASE ("les trois modules éteints : l'étape 2, plus tard, quels que soient leurs réglages", "[cleaning]")
{
    const auto take = makeTake();

    for (const int channels : { 1, 2 })
    {
        INFO ("canaux " << channels);
        checkSameLater (take.sound, channels, [] (int block)
        {
            // Everything of theirs moves, except their switches.
            juce::Random random (1000 + block);
            SignalPath::Settings settings;
            settings.popAmount = random.nextFloat();
            settings.breathAmount = random.nextFloat();
            settings.breathSensitivity = random.nextFloat();
            settings.mouthSensitivity = random.nextFloat();
            settings.popListen = random.nextBool();
            settings.breathListen = random.nextBool();
            settings.mouthListen = random.nextBool();
            return settings;
        });
    }
}

TEST_CASE ("latence : 200 ms, quels que soient les nettoyages allumés", "[cleaning]")
{
    // An impulse would do for the latency, but to the mouth cleaner an
    // impulse is a click. A sung note is nobody's business: it must come
    // out as it went in, sample for sample, `latency` later.
    for (const double rate : { 44100.0, 48000.0, 96000.0 })
    {
        auto note = heldNote (57.0, 0.6, rate);
        note.applyGainRamp (0, at (0.01, rate), 0.0f, 1.0f);
        note.applyGainRamp (note.getNumSamples() - at (0.01, rate), at (0.01, rate), 1.0f, 0.0f);

        for (int combination = 0; combination < 8; ++combination)
        {
            INFO ("fréquence " << rate << ", interrupteurs " << combination);
            SignalPath path;
            path.prepare (rate, 2);
            const int late = timing::pluginLatencySamples (rate);
            REQUIRE (path.getLatencySamples() == late);

            auto settings = allOff();
            settings.popOn = (combination & 1) != 0;
            settings.breathOn = (combination & 2) != 0;
            settings.mouthOn = (combination & 4) != 0;
            settings.popAmount = settings.breathAmount = 1.0f;

            const auto input = onChannels (note, 2, late + 2000);
            const auto output = through (path, input, [&settings] (int) { return settings; });
            CHECK (differences (output, input, late, note.getNumSamples() + 2000) == 0);
        }
    }
}

TEST_CASE ("les réglages du nettoyage agissent en face du son", "[cleaning]")
{
    SECTION ("Quantité de l'anti-pop montée entre deux pops")
    {
        auto in = quiet (2.0);
        addRoom (in, -80.0f);

        for (const double start : { 0.50, 1.00 })
            mixIn (in, synthPop (sampleRate, 0.05, 40.0, 120.0, 0.5f), start, sampleRate);

        // Turned up 30 ms after the first pop went in: it is still waiting
        // inside the plugin, and must come out as it was.
        Host host (true);
        host.voiceOff();
        host.set (ParamIDs::popAmount, 0.0f);
        const auto out = host.play (in, { 480 }, [&host] (int block)
        {
            if (block * 480 == at (0.58))
                host.set (ParamIDs::popAmount, 100.0f);
        });

        CHECK (sameAsItWentIn (out, in, 0.40, 0.575));
        CHECK (bandLevelDb (in.getReadPointer (0, at (0.98)), at (0.10), sampleRate, 30.0, 150.0)
                   - outBandDb (out, 0.98, 1.08, 30.0, 150.0) >= 12.0);
    }

    SECTION ("Quantité des respirations montée entre deux souffles")
    {
        auto in = quiet (3.0);
        auto note = heldNote (57.0, 0.8);
        softenEdges (note);
        mixIn (in, note, 0.20, sampleRate);
        addRoom (in, -80.0f);

        for (const double start : { 1.30, 2.00 })
            mixIn (in, breathUnderTheVoice (0.40), start, sampleRate);

        Host host (true);
        host.voiceOff();
        host.set (ParamIDs::breathAmount, 0.0f);
        const auto out = host.play (in, { 480 }, [&host] (int block)
        {
            if (block * 480 == at (1.74))
                host.set (ParamIDs::breathAmount, 100.0f);
        });

        CHECK (sameAsItWentIn (out, in, 1.20, 1.735));
        CHECK (levelDb (in.getReadPointer (0, at (2.05)), at (0.30)) - outLevelDb (out, 2.05, 2.35) >= 30.0);
    }

    SECTION ("Sensibilité de la bouche changée entre deux clics")
    {
        auto in = quiet (2.0);
        addRoom (in, -80.0f);

        for (const double start : { 0.50, 1.00 })
            mixIn (in, synthClick (sampleRate, 0.004, 3000.0, 0.2f, 2), start, sampleRate);

        // How much of a click is gone.
        const auto clickLoss = [&in] (const juce::AudioBuffer<float>& out, double start)
        {
            const double from = start - 0.004, to = start + 0.008;
            return bandLevelDb (in.getReadPointer (0, at (from)), at (to - from), sampleRate, 2000.0, 9000.0)
                       - outBandDb (out, from, to, 2000.0, 9000.0);
        };

        for (const bool raised : { false, true })
        {
            INFO ((raised ? "de 0 à 100 %" : "de 50 % à 0"));
            Host host (false);
            host.voiceOff();
            host.processor.setCleanerOn (Cleaner::mouth, true);
            host.set (ParamIDs::mouthSens, raised ? 0.0f : 50.0f);

            // Changed 60 ms after the first click went in: the cleaner has
            // not made up its mind about it yet. Each click is judged with
            // the setting of its own instant all the same.
            const auto out = host.play (in, { 480 }, [&host, raised] (int block)
            {
                if (block * 480 == at (0.56))
                    host.set (ParamIDs::mouthSens, raised ? 100.0f : 0.0f);
            });

            if (raised)
            {
                CHECK (clickLoss (out, 0.50) == Approx (0.0).margin (0.01));
                CHECK (clickLoss (out, 1.00) >= 12.0);
            }
            else
            {
                CHECK (clickLoss (out, 0.50) >= 12.0);
                CHECK (clickLoss (out, 1.00) == Approx (0.0).margin (0.01));
            }
        }
    }
}

TEST_CASE ("Écoute de chaque module de nettoyage : on n'entend que ce qu'il retire", "[cleaning]")
{
    const auto take = makeTake();

    for (const auto cleaner : newCleaners)
    {
        INFO ("module " << (int) cleaner);
        Host normal (true), listening (true), without (true);

        for (auto* host : { &normal, &listening, &without })
            host->voiceOff();

        listening.processor.setCleanerListening (cleaner, true);
        without.processor.setCleanerOn (cleaner, false);

        const auto kept = normal.play (take.sound);
        auto removed = listening.play (take.sound);
        const auto whole = without.play (take.sound);

        // Something is removed...
        CHECK (levelDb (removed.getReadPointer (0), removed.getNumSamples()) > -70.0);

        // ...and with what is kept, it makes the sound without the module.
        removed.addFrom (0, 0, kept, 0, 0, kept.getNumSamples());
        CHECK (maxDifferenceDb (removed, whole, 0, whole.getNumSamples()) <= -60.0);
    }
}

TEST_CASE ("à l'export, une Écoute du nettoyage restée allumée ne s'entend pas", "[cleaning]")
{
    const auto take = makeTake();

    for (const auto cleaner : newCleaners)
    {
        INFO ("module " << (int) cleaner);
        Host normal (true), forgotten (true);

        for (auto* host : { &normal, &forgotten })
        {
            host->voiceOff();
            host->processor.setNonRealtime (true); // the host renders: an export, a freeze
        }

        forgotten.processor.setCleanerListening (cleaner, true);

        const auto wanted = normal.play (take.sound);
        const auto exported = forgotten.play (take.sound);
        CHECK (differences (exported, wanted, 0, wanted.getNumSamples()) == 0);
    }
}

TEST_CASE ("reset au milieu d'un souffle : la suite sort comme d'un plugin neuf", "[cleaning]")
{
    const auto take = makeTake();
    auto vowel = quiet (1.5);
    auto note = heldNote (57.0, 1.0);
    softenEdges (note);
    mixIn (vowel, note, 0.1, sampleRate);

    // Played up to the middle of the breath: part of it has come out
    // lowered, the rest is waiting inside the plugin.
    juce::AudioBuffer<float> beginning (1, at (Take::breathAt + 0.30));
    beginning.copyFrom (0, 0, take.sound, 0, 0, beginning.getNumSamples());

    for (const bool nothingToDo : { true, false })
    {
        INFO ((nothingToDo ? "Quantités à 0" : "Quantités à 100 %"));
        Host used (true), fresh (true);

        for (auto* host : { &used, &fresh })
        {
            // The scale is chosen: what was heard of it before is not the point here.
            host->set (ParamIDs::tuneKey, 9.0f);
            host->set (ParamIDs::tuneScale, (float) (int) scales::Type::minor);
            host->set (ParamIDs::tuneLock, 1.0f);

            if (nothingToDo)
            {
                host->set (ParamIDs::popAmount, 0.0f);
                host->set (ParamIDs::breathAmount, 0.0f);
                host->set (ParamIDs::mouthSens, 0.0f);
            }
        }

        used.play (beginning);
        used.processor.reset();
        const auto afterReset = used.play (vowel);
        const auto fromFresh = fresh.play (vowel);

        // Nothing of the take comes out again, and no reduction lingers.
        // What the cleaners learnt of the voice stays: with something to
        // do, they may do it a hair differently.
        if (nothingToDo)
            CHECK (maxDifferenceDb (afterReset, fromFresh, 0, vowel.getNumSamples()) <= -200.0);
        else
            CHECK (maxDifferenceDb (afterReset, fromFresh, 0, vowel.getNumSamples()) <= -60.0);

        CHECK (levelDb (afterReset.getReadPointer (0, at (0.4) + latency), at (0.5)) > -30.0);
    }
}

TEST_CASE ("nettoyage : même son quelle que soit la taille des blocs", "[cleaning]")
{
    const auto take = makeTake();
    Host reference (true, 480);
    const auto expected = reference.play (take.sound, { 480 });

    for (const int blockSize : { 1, 7, 64, 4096 })
    {
        INFO ("blocs de " << blockSize);
        Host host (true, blockSize);
        const auto out = host.play (take.sound, { blockSize });
        CHECK (identical (expected, 0, out, 0));
    }
}

TEST_CASE ("automation brutale du nettoyage : ni saut ni valeur folle", "[cleaning]")
{
    const auto take = makeTake();
    Host host (true, 64);
    juce::Random random (17);

    const auto out = host.play (take.sound, { 64 }, [&host, &random] (int block)
    {
        host.set (ParamIDs::popAmount, 100.0f * random.nextFloat());
        host.set (ParamIDs::breathAmount, 100.0f * random.nextFloat());
        host.set (ParamIDs::mouthSens, 100.0f * random.nextFloat());
        host.processor.setBreathSensitivity (100.0f * random.nextFloat());

        if (block % 5 == 0)
        {
            for (const auto cleaner : newCleaners)
                host.processor.setCleanerOn (cleaner, random.nextBool());

            host.processor.setCleanerListening (newCleaners[random.nextInt (3)], random.nextBool());
        }
    });

    CHECK (allFinite (out));
    CHECK (largestJump (out) <= 1.5f * largestJump (take.sound));
}

TEST_CASE ("nettoyage : aucune allocation pendant le son", "[cleaning]")
{
    const auto take = makeTake();
    constexpr int blockSize = 512;
    Host host (true, blockSize);
    juce::AudioBuffer<float> block (1, blockSize);
    juce::MidiBuffer midi;
    long allocations = 0;

    for (int position = 0; position + blockSize <= take.sound.getNumSamples(); position += blockSize)
    {
        block.copyFrom (0, 0, take.sound, 0, position, blockSize);

        const AllocationGuard guard;
        host.processor.processBlock (block, midi);
        allocations += guard.getCount();
    }

    CHECK (allocations == 0);
}

TEST_CASE ("des échantillons invalides en entrée, les trois modules allumés : la sortie reste saine", "[cleaning]")
{
    const auto take = makeTake();
    auto poisoned = take.sound, silenced = take.sound;
    const float invalid[] = { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), -1.0e30f };

    for (int i = 0; i < 3; ++i)
    {
        poisoned.setSample (0, at (0.10 + 0.02 * i), invalid[i]);
        silenced.setSample (0, at (0.10 + 0.02 * i), 0.0f);
    }

    // What is not a sound is silence, to the cleaners as to the rest.
    Host first (true), second (true);
    const auto out = first.play (poisoned);
    CHECK (allFinite (out));
    CHECK (identical (out, 0, second.play (silenced), 0));

    // A sample that is a sound, however absurd (+39 dB), goes through
    // them: nothing is poisoned, and the breath further on goes as usual.
    auto absurd = take.sound;
    absurd.setSample (0, at (0.15), 90.0f);
    Host with (true), without (false);
    const auto cleaned = with.play (absurd);
    const auto left = without.play (absurd);
    CHECK (allFinite (cleaned));
    CHECK (outLevelDb (left, Take::breathAt + 0.05, Take::breathAt + Take::breathLength - 0.05)
               - outLevelDb (cleaned, Take::breathAt + 0.05, Take::breathAt + Take::breathLength - 0.05) >= 30.0);
}

TEST_CASE ("les trois modules coûtent moins que l'autotune seul", "[cleaning][cout]")
{
    // Against the stage-2 wiring kept for the tests: the cleaners listen
    // whether they are switched on or not, so "off" is not "without".
    const auto take = makeTake();
    const int length = take.sound.getNumSamples();
    SignalPath::Settings cleaning;
    cleaning.popOn = cleaning.breathOn = cleaning.mouthOn = true;
    cleaning.popAmount = cleaning.breathAmount = 1.0f;

    const auto timeOf = [&take] (auto& chain, const SignalPath::Settings& settings)
    {
        chain.prepare (sampleRate, 1);
        const double start = juce::Time::getMillisecondCounterHiRes();
        through (chain, take.sound, [&settings] (int) { return settings; });
        return juce::Time::getMillisecondCounterHiRes() - start;
    };

    // Stage 2 is the autotune (with the analysis it needs) and the de-esser:
    // the de-esser is timed by itself, fed what the analysis says of the
    // take, to be taken out.
    std::vector<float> sibilance ((size_t) length), sibilantHz ((size_t) length);
    {
        VoiceAnalyzer analyzer;
        analyzer.prepare (sampleRate);

        for (int i = 0; i < length; ++i)
        {
            analyzer.push (take.sound.getSample (0, i));
            sibilance[(size_t) i] = analyzer.getSibilance();
            sibilantHz[(size_t) i] = analyzer.getSibilantFrequencyHz();
        }
    }

    float heard = 0.0f;

    const auto timeOfDeEsser = [&take, &sibilance, &sibilantHz, &heard, length]
    {
        DeEsser deEsser;
        deEsser.prepare (sampleRate, 1);
        const float* in = take.sound.getReadPointer (0);
        const double start = juce::Time::getMillisecondCounterHiRes();

        for (int i = 0; i < length; ++i)
        {
            float out = 0.0f;
            deEsser.process (in + i, &out, 1, sibilance[(size_t) i], sibilantHz[(size_t) i]);
            heard += std::abs (out);
        }

        return juce::Time::getMillisecondCounterHiRes() - start;
    };

    // Best of five, turn and turn about: the machine has other things to do.
    double before = 1.0e9, switchedOff = 1.0e9, switchedOn = 1.0e9, deEsserAlone = 1.0e9;

    for (int attempt = 0; attempt < 5; ++attempt)
    {
        Stage2Chain stage2;
        SignalPath off, on;
        before = juce::jmin (before, timeOf (stage2, SignalPath::Settings()));
        switchedOff = juce::jmin (switchedOff, timeOf (off, SignalPath::Settings()));
        switchedOn = juce::jmin (switchedOn, timeOf (on, cleaning));
        deEsserAlone = juce::jmin (deEsserAlone, timeOfDeEsser());
    }

    CHECK (heard > 0.0f);

    const double modules = switchedOn - before;
    const double autotune = before - deEsserAlone;
    WARN ("coût des trois modules : " << juce::String (modules, 1) << " ms, soit "
          << juce::String (100.0 * modules / autotune, 1) << " % de l'autotune seul ("
          << juce::String (before, 1) << " ms à l'étape 2 dont " << juce::String (deEsserAlone, 1) << " ms de de-esser, "
          << juce::String (switchedOff, 1) << " ms modules éteints, " << juce::String (switchedOn, 1)
          << " ms modules allumés, pour " << juce::String (length / sampleRate, 1) << " s de son)");

   #if defined (NDEBUG)
    CHECK (modules < autotune);
   #endif
}

//==============================================================================
// The wiring, rule by rule.

namespace
{
/** A cleaner run by hand: it hears `take` as it comes and is handed each
    sample `wait` later; it keeps the sound `delay` itself. What comes out,
    by the instant of the take. */
template <typename Hear, typename Process>
juce::AudioBuffer<float> byHand (const juce::AudioBuffer<float>& take, int wait, int delay, Hear&& hear, Process&& process)
{
    VoiceAnalyzer analyzer;
    analyzer.prepare (sampleRate);
    const int length = take.getNumSamples();
    juce::AudioBuffer<float> out (1, length);
    out.clear();

    for (int n = 0; n < length + wait + delay; ++n)
    {
        const float now = n < length ? take.getSample (0, n) : 0.0f;
        analyzer.push (now);
        hear (now, analyzer);

        if (n < wait)
            continue;

        const float in = n - wait < length ? take.getSample (0, n - wait) : 0.0f;
        float cleaned = 0.0f;
        process (&in, &cleaned, analyzer);

        if (n - wait - delay >= 0)
            out.setSample (0, n - wait - delay, cleaned);
    }

    return out;
}
} // namespace

TEST_CASE ("dans le plugin, chaque nettoyage fait à la prise exactement ce qu'il fait seul, au même endroit", "[cleaning]")
{
    const auto take = makeTake();
    const int length = take.sound.getNumSamples();

    SignalPath path;
    path.prepare (sampleRate, 1);
    const int late = path.getLatencySamples();
    const int foresight = path.getForesightSamples();
    const SignalPath::Settings defaults;

    MouthCleaner mouth;
    mouth.prepare (sampleRate, 1, foresight);
    const int kept = mouth.getDelaySamples();
    REQUIRE (kept > 0);

    auto settings = allOff();
    juce::AudioBuffer<float> alone;

    SECTION ("anti-pop : il travaille juste avant la bouche")
    {
        AntiPop antiPop;
        antiPop.prepare (sampleRate, 1, foresight - kept);
        AntiPop::Settings pops;
        pops.amount = 1.0f;
        antiPop.setSettings (pops);
        antiPop.reset();

        settings.popOn = true;
        settings.popAmount = 1.0f;
        alone = byHand (take.sound, foresight - kept, 0,
                        [&antiPop] (float now, const VoiceAnalyzer& analyzer) { antiPop.hear (now, analyzer); },
                        [&antiPop] (const float* in, float* out, const VoiceAnalyzer& analyzer) { antiPop.process (in, out, 1, analyzer); });
    }

    SECTION ("bouche : elle garde le son un instant")
    {
        mouth.setSensitivity (defaults.mouthSensitivity);
        mouth.setSettings ({});
        mouth.reset();

        settings.mouthOn = true;
        alone = byHand (take.sound, foresight - kept, kept,
                        [&mouth] (float now, const VoiceAnalyzer& analyzer) { mouth.hear (now, analyzer); },
                        [&mouth] (const float* in, float* out, const VoiceAnalyzer&) { mouth.process (in, out, 1); });
    }

    SECTION ("respirations : au bout de l'attente")
    {
        BreathControl breaths;
        breaths.prepare (sampleRate, 1, foresight);
        BreathControl::Settings breathing;
        breathing.amount = 1.0f;
        breaths.setSensitivity (defaults.breathSensitivity);
        breaths.setSettings (breathing);
        breaths.reset();

        settings.breathOn = true;
        settings.breathAmount = 1.0f;
        alone = byHand (take.sound, foresight, 0,
                        [&breaths] (float now, const VoiceAnalyzer& analyzer) { breaths.hear (now, analyzer); },
                        [&breaths] (const float* in, float* out, const VoiceAnalyzer&) { breaths.process (in, out, 1); });
    }

    const auto out = through (path, onChannels (take.sound, 1, late), [&settings] (int) { return settings; });
    CHECK (differences (out, alone, late, length) == 0);

    // ...and it had something to do.
    CHECK (differences (alone, take.sound, 0, length) > 100);
}

TEST_CASE ("bypass de l'hôte, nettoyages allumés : la prise passe intacte", "[cleaning]")
{
    const auto take = makeTake();
    Host host (true);
    auto out = onChannels (take.sound, 1, latency);
    juce::MidiBuffer midi;

    for (int position = 0; position < out.getNumSamples(); position += 480)
    {
        juce::AudioBuffer<float> block (out.getArrayOfWritePointers(), 1, position, juce::jmin (480, out.getNumSamples() - position));
        host.processor.processBlockBypassed (block, midi);
    }

    CHECK (differences (out, take.sound, latency, take.sound.getNumSamples()) == 0);
}

TEST_CASE ("la Sensibilité des respirations réglée dans le plugin arrive au module", "[cleaning]")
{
    // A noise of 70 ms after a word: too short for a breath at 50 % (90 ms),
    // long enough at 100 % (50 ms).
    auto in = quiet (3.0);
    auto note = heldNote (57.0, 0.8);
    softenEdges (note);
    mixIn (in, note, 0.20, sampleRate);
    addRoom (in, -80.0f);

    auto noise = testing::detail::bandNoise (sampleRate, at (0.07), 300.0, 3500.0, 2, 3, 3);
    noise.applyGain (juce::Decibels::decibelsToGain ((float) (levelDb (note.getReadPointer (0), note.getNumSamples()) - 20.0
                                                               - levelDb (noise.getReadPointer (0), noise.getNumSamples()))));
    mixIn (in, noise, 1.50, sampleRate);

    const auto lossAt = [&in] (float sensitivity)
    {
        Host host (false);
        host.voiceOff();
        host.processor.setCleanerOn (Cleaner::breaths, true);
        host.processor.setBreathSensitivity (sensitivity);
        const auto out = host.play (in);
        return levelDb (in.getReadPointer (0, at (1.51)), at (0.05)) - outLevelDb (out, 1.51, 1.56);
    };

    CHECK (lossAt (50.0f) <= 0.5);
    CHECK (lossAt (100.0f) >= 10.0);
}

TEST_CASE ("la Sensibilité de la bouche réglée dans le plugin arrive au module : à 0 rien, à 100 % le clic s'en va", "[cleaning]")
{
    const auto take = makeTake();

    const auto clickLossAt = [&take] (float sensitivity)
    {
        Host host (false);
        host.voiceOff();
        host.processor.setCleanerOn (Cleaner::mouth, true);
        host.set (ParamIDs::mouthSens, sensitivity);
        const auto out = host.play (take.sound);
        const double from = Take::clickAloneAt - 0.004, to = Take::clickAloneAt + Take::clickLength + 0.004;
        return bandLevelDb (take.sound.getReadPointer (0, at (from)), at (to - from), sampleRate, 2000.0, 9000.0)
                   - outBandDb (out, from, to, 2000.0, 9000.0);
    };

    CHECK (clickLossAt (0.0f) == Approx (0.0).margin (0.01));
    CHECK (clickLossAt (100.0f) >= 12.0);
}

TEST_CASE ("après reset, les nettoyages partent des réglages du moment, pas de ceux d'avant", "[cleaning]")
{
    // Écoute was on before the reset and is off after it: the note that
    // follows comes out whole from its first sample.
    const auto note = heldNote (57.0, 0.5);

    for (int cleaner = 0; cleaner < 3; ++cleaner)
    {
        INFO ("module " << cleaner);
        SignalPath path;
        path.prepare (sampleRate, 1);
        const int late = path.getLatencySamples();

        auto normal = allOff();
        normal.popOn = cleaner == 0;
        normal.mouthOn = cleaner == 1;
        normal.breathOn = cleaner == 2;
        normal.popAmount = normal.breathAmount = 1.0f;

        auto listening = normal;
        listening.popListen = listening.mouthListen = listening.breathListen = true;

        const auto input = onChannels (note, 1, late);
        through (path, input, [&listening] (int) { return listening; });
        path.reset();
        const auto out = through (path, input, [&normal] (int) { return normal; });
        CHECK (differences (out, input, late, note.getNumSamples()) == 0);
    }
}

//==============================================================================
// Orders: what a scan knows of the sound, told to the path while the sound
// is still waiting in it.
namespace
{
struct Told
{
    juce::AudioBuffer<float> out;
    float pop = 0.0f, breath = 0.0f; // the strongest reductions read
    bool click = false;
    long allocations = 0;
};

/** The cleaners alone, all the way up. */
SignalPath::Settings cleanersOnly()
{
    SignalPath::Settings settings;
    settings.deEsserOn = settings.tuneOn = false;
    settings.popOn = settings.mouthOn = settings.breathOn = true;
    settings.popAmount = settings.breathAmount = 1.0f;
    return settings;
}

using GiveOrders = std::function<void (CleanerOrders&, std::int64_t first, std::int64_t last)>;

/** `in` through the path by blocks of 240. Before each block, `orders` is
    handed the 240 samples that came in about a tenth of a second earlier,
    as the plugin does. */
Told throughTold (const juce::AudioBuffer<float>& in, const GiveOrders& orders,
                  const SignalPath::Settings& settings = cleanersOnly())
{
    SignalPath path;
    path.prepare (sampleRate, 1);

    Told told;
    told.out.makeCopyOf (in);

    for (int position = 0; position + 240 <= in.getNumSamples(); position += 240)
    {
        float* channel[1] = { told.out.getWritePointer (0, position) };
        const std::int64_t last = path.getInputTime() - 1 - at (0.105);

        {
            const AllocationGuard guard;

            if (orders != nullptr && last >= 239)
                orders (path.getOrders(), last - 239, last);

            path.process (channel, 1, 240, settings);
            told.allocations += guard.getCount();
        }

        told.pop = juce::jmax (told.pop, path.readPopReductionDb());
        told.breath = juce::jmax (told.breath, path.readBreathReductionDb());
        told.click = told.click || path.readMouthClick();
    }

    return told;
}

juce::AudioBuffer<float> roomAlone (double seconds)
{
    auto room = quiet (seconds);
    addRoom (room, -70.0f);
    return room;
}
} // namespace

TEST_CASE ("les ordres passent par la chaîne", "[cleaning]")
{
    const auto room = roomAlone (1.2);

    // Left alone, the cleaners find nothing in a room.
    const auto alone = throughTold (room, nullptr);
    REQUIRE (juce::exactlyEqual (alone.pop, 0.0f));
    REQUIRE (juce::exactlyEqual (alone.breath, 0.0f));
    REQUIRE_FALSE (alone.click);

    const auto told = throughTold (room, [] (CleanerOrders& orders, std::int64_t first, std::int64_t last)
    {
        if (first < at (0.2) || last >= at (0.9))
            return;

        orders.claim (first, last);

        for (auto time = first; time <= last; ++time)
        {
            if (time >= at (0.30) && time < at (0.36))
                orders.pop (time, 1.0f, false);

            if (time == at (0.42))
                orders.click (time, time + at (0.004), 0.9f, false);

            if (time >= at (0.50) && time < at (0.70))
                orders.breath (time, 1.0f, -20.0f, 30.0f, false);
        }
    });

    CHECK (told.pop >= 23.0f);
    CHECK (told.click);
    CHECK (told.breath == Approx (30.0f).margin (0.1f));

    // And it is heard, in front of the sound it was said of.
    CHECK (outLevelDb (alone.out, 0.52, 0.68) - outLevelDb (told.out, 0.52, 0.68) == Approx (30.0).margin (0.5));
    CHECK (outLevelDb (alone.out, 0.4205, 0.4235) - outLevelDb (told.out, 0.4205, 0.4235) >= 15.0);
    CHECK (sameAsItWentIn (told.out, room, 0.0, 0.25));
    CHECK (sameAsItWentIn (told.out, room, 0.75, 0.95));
}

TEST_CASE ("une prise entièrement prise sans ordre ressort telle qu'elle est entrée", "[cleaning]")
{
    const auto take = makeTake();

    // The cleaners do find things in it...
    const auto alone = throughTold (take.sound, nullptr);
    REQUIRE (alone.pop > 3.0f);
    REQUIRE (alone.breath > 10.0f);
    REQUIRE (alone.click);

    // ...and none of it is done where somebody else has the say.
    const auto claimed = throughTold (take.sound, [] (CleanerOrders& orders, std::int64_t first, std::int64_t last)
    {
        orders.claim (first, last);
    });

    CHECK (juce::exactlyEqual (claimed.pop, 0.0f));
    CHECK (juce::exactlyEqual (claimed.breath, 0.0f));
    CHECK_FALSE (claimed.click);
    CHECK (sameAsItWentIn (claimed.out, take.sound, 0.0, Take::length));
}

TEST_CASE ("des ordres hors de portée sont ignorés", "[cleaning]")
{
    const auto take = makeTake();
    const float nothing = std::numeric_limits<float>::quiet_NaN();
    const float endless = std::numeric_limits<float>::infinity();

    SECTION ("pas encore entendu, trop ancien, à l'envers : le son est celui des modules seuls")
    {
        const auto alone = throughTold (take.sound, nullptr);

        const auto told = throughTold (take.sound, [=] (CleanerOrders& orders, std::int64_t first, std::int64_t last)
        {
            const std::int64_t now = last + at (0.105);

            // Not heard yet
            orders.claim (now + 1, now + 100000);
            orders.pop (now + 1, 1.0f, true);
            orders.click (now + 1, now + 200, 0.9f, false);
            orders.breath (now + 1, 1.0f, -20.0f, 40.0f, true);

            // Long gone
            orders.claim (now - 200000, now - 100000);
            orders.pop (now - 100000, 1.0f, true);
            orders.click (now - 100000, now - 99800, 0.9f, true);
            orders.breath (now - 100000, 1.0f, -20.0f, 40.0f, true);
            orders.claim (std::numeric_limits<std::int64_t>::min(), -1);

            // The wrong way round
            orders.claim (last, first);
            orders.click (last, first, 0.9f, false);

            // No numbers at all
            orders.pop (first, nothing, true);
            orders.click (first, last, nothing, false);
            orders.breath (first, nothing, nothing, nothing, true);
            orders.voiceHisses (nothing);
        });

        CHECK (identical (alone.out, 0, told.out, 0));
    }

    SECTION ("des ordres sans queue ni tête dans une étendue prise : comme si rien n'avait été ordonné")
    {
        const auto claimed = throughTold (take.sound, [] (CleanerOrders& orders, std::int64_t first, std::int64_t last)
        {
            orders.claim (first, last);
        });

        const auto told = throughTold (take.sound, [=] (CleanerOrders& orders, std::int64_t first, std::int64_t last)
        {
            orders.claim (first, last);

            for (auto time = first; time <= last; ++time)
            {
                orders.pop (time, nothing, true);
                orders.pop (time, -1.0f, true);
                orders.breath (time, nothing, -20.0f, 40.0f, true);
                orders.breath (time, 1.0f, nothing, 40.0f, false);
                orders.breath (time, 1.0f, -20.0f, endless, false);
                orders.breath (time, -1.0f, -20.0f, 40.0f, true);
            }

            orders.click (first, last, nothing, true);
            orders.click (first, last, endless, false);
            orders.click (first, last, -0.5f, false);
        });

        CHECK (allFinite (told.out));
        CHECK (identical (claimed.out, 0, told.out, 0));
    }

    SECTION ("un ordre trop fort est ramené dans les bornes")
    {
        const auto room = roomAlone (1.0);

        const auto told = throughTold (room, [] (CleanerOrders& orders, std::int64_t first, std::int64_t last)
        {
            orders.claim (first, last);

            for (auto time = first; time <= last; ++time)
            {
                if (time >= at (0.30) && time < at (0.36))
                    orders.pop (time, 50.0f, false);

                if (time >= at (0.50) && time < at (0.70))
                    orders.breath (time, 50.0f, 500.0f, 500.0f, true);
            }

            if (first <= at (0.42) && at (0.42) <= last)
                orders.click (at (0.42), at (0.424), 50.0f, false);
        });

        CHECK (allFinite (told.out));
        CHECK (told.pop <= AntiPop::maxReductionDb + 0.01f);
        CHECK (told.breath <= BreathControl::maxReductionDb + 0.01f);

        // The click: 30 dB at the deepest, not a hole.
        CHECK (levelDb (told.out.getReadPointer (0, at (0.4205) + latency), at (0.003)) >= -70.0 - 31.0);
    }
}

TEST_CASE ("donner des ordres : aucune allocation", "[cleaning]")
{
    const auto take = makeTake();

    const auto told = throughTold (take.sound, [] (CleanerOrders& orders, std::int64_t first, std::int64_t last)
    {
        orders.claim (first, last);
        orders.voiceHisses (5200.0f);

        for (auto time = first; time <= last; ++time)
        {
            orders.pop (time, 0.5f, (time & 1024) != 0);
            orders.breath (time, 0.5f, -20.0f, 40.0f, (time & 2048) != 0);
        }

        orders.click (first, first + 96, 0.9f, false);
        orders.click (first + 120, last, 0.9f, true);
    });

    CHECK (told.allocations == 0);
    CHECK (told.pop > 0.0f);
    CHECK (told.breath > 0.0f);
    CHECK (told.click);
}
