#include "PluginProcessor.h"
#include "dsp/SignalPath.h"
#include "dsp/Timing.h"
#include "music/KeyDetector.h"
#include "music/Scales.h"
#include "params/ParamIDs.h"
#include "support/AllocationGuard.h"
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

// Whole phrases sung through the plugin as a host would run it.

namespace
{
constexpr double sampleRate = 48000.0;
constexpr double allRates[] = { 44100.0, 48000.0, 96000.0, 192000.0 };
constexpr float minorScale = (float) (int) scales::Type::minor;
constexpr float majorScale = (float) (int) scales::Type::major;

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

juce::AudioBuffer<float> held (double midiNote, double seconds, double rate = sampleRate)
{
    return sung ([midiNote] (double) { return midiNote; }, seconds, rate);
}

/** Noise with nothing above 2 kHz: a breath, a "ch" far from the microphone. */
juce::AudioBuffer<float> dullNoise (double seconds, double rate, juce::uint32 seed)
{
    auto buffer = makeNoise (1, at (seconds, rate), seed);

    for (int pass = 0; pass < 2; ++pass)
    {
        juce::IIRFilter lowPass;
        lowPass.setCoefficients (juce::IIRCoefficients::makeLowPass (rate, 2000.0));
        lowPass.processSamples (buffer.getWritePointer (0), buffer.getNumSamples());
    }

    normalise (buffer, 0.25f);
    return buffer;
}

/** The plugin, prepared as a host would. */
struct Plugin
{
    explicit Plugin (double rate = sampleRate, int inputs = 1, int outputs = -1, int blockSize = 480)
    {
        REQUIRE (prepare (processor, inputs, outputs < 0 ? inputs : outputs, rate, blockSize));

        // These tests measure the de-esser and the autotune: the cleaners
        // that came after them stay out of it.
        for (const auto cleaner : { LaVoixProcessor::Cleaner::antiPop, LaVoixProcessor::Cleaner::breaths,
                                    LaVoixProcessor::Cleaner::mouth })
            processor.setCleanerOn (cleaner, false);
    }

    void set (const char* id, float value) { setParam (processor, id, value); }
    float get (const char* id) { return getParam (processor, id); }

    /** De-esser off, scale locked, correction immediate and complete: what
        the pitch measurements start from. */
    void lockOn (int key, float scale)
    {
        set (ParamIDs::deessOn, 0.0f);
        set (ParamIDs::tuneKey, (float) key);
        set (ParamIDs::tuneScale, scale);
        set (ParamIDs::tuneLock, 1.0f);
        set (ParamIDs::tuneSpeed, 100.0f);
        set (ParamIDs::tuneHuman, 0.0f);
    }

    juce::AudioBuffer<float> play (const juce::AudioBuffer<float>& in, const std::vector<int>& blocks = { 480 },
                                   const std::function<void (int)>& beforeBlock = nullptr)
    {
        return render (processor, in, processor.getTotalNumOutputChannels(), blocks, beforeBlock);
    }

    KeyDetector::Estimate key() { return processor.getSignalPath().getKeyEstimate(); }

    LaVoixProcessor processor;
};

double partialOf (const juce::AudioBuffer<float>& x, double from, double to, double nearHz, double rate = sampleRate)
{
    const float* stretch = x.getReadPointer (0) + at (from, rate);
    INFO ("partiel attendu vers " << nearHz << " Hz");
    REQUIRE (hasPartialNear (stretch, at (to - from, rate), rate, nearHz));
    return measureFrequency (stretch, at (to - from, rate), rate, nearHz);
}

double centsOff (const juce::AudioBuffer<float>& x, double from, double to, double expectedHz)
{
    return centsBetween (partialOf (x, from, to, expectedHz), expectedHz);
}

bool allFinite (const juce::AudioBuffer<float>& buffer)
{
    for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
        for (int i = 0; i < buffer.getNumSamples(); ++i)
            if (! std::isfinite (buffer.getSample (ch, i)))
                return false;

    return true;
}

bool allZero (const juce::AudioBuffer<float>& buffer, int from)
{
    for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
        for (int i = from; i < buffer.getNumSamples(); ++i)
            if (! juce::exactlyEqual (buffer.getSample (ch, i), 0.0f))
                return false;

    return true;
}

/** How a note wavers: its centre and how far it swings, in cents around `referenceHz`. */
struct Waver
{
    double centre = 0.0, swing = 0.0;
};

Waver waverOf (const juce::AudioBuffer<float>& x, double from, double to, double referenceHz)
{
    const auto track = trackFrequency (x.getReadPointer (0) + at (from), at (to - from), sampleRate, referenceHz, 1024, 128);
    double sum = 0.0, squares = 0.0;

    for (const double hz : track)
        sum += centsBetween (hz, referenceHz);

    Waver waver;
    waver.centre = sum / (double) track.size();

    for (const double hz : track)
        squares += std::pow (centsBetween (hz, referenceHz) - waver.centre, 2.0);

    waver.swing = std::sqrt (2.0 * squares / (double) track.size()); // of a sine: its amplitude
    return waver;
}

void pump (int milliseconds)
{
    juce::MessageManager::getInstance()->runDispatchLoopUntil (milliseconds);
}

juce::AudioBuffer<float> withSilenceAfter (const juce::AudioBuffer<float>& sound, double seconds, double rate = sampleRate)
{
    juce::AudioBuffer<float> buffer (sound.getNumChannels(), sound.getNumSamples() + at (seconds, rate));
    buffer.clear();

    for (int ch = 0; ch < sound.getNumChannels(); ++ch)
        buffer.copyFrom (ch, 0, sound, ch, 0, sound.getNumSamples());

    return buffer;
}
} // namespace

TEST_CASE ("une note fausse est ramenée sur la note juste", "[voice]")
{
    const auto flat = held (57.0 - 0.35, 1.5);

    SECTION ("Vitesse 100 % : tout de suite")
    {
        Plugin plugin;
        plugin.lockOn (9, minorScale);
        const auto out = plugin.play (flat);

        CHECK (std::abs (centsOff (out, 0.4, 1.3, 220.0)) <= 3.0);
        CHECK (plugin.processor.getSignalPath().getLateGrainCount() == 0);
    }

    SECTION ("Vitesse 50 % : un peu plus tard")
    {
        Plugin plugin;
        plugin.lockOn (9, minorScale);
        plugin.set (ParamIDs::tuneSpeed, 50.0f);
        const auto out = plugin.play (flat);

        CHECK (std::abs (centsOff (out, 0.8, 1.3, 220.0)) <= 6.0);
    }

    SECTION ("autotune éteint : la note reste fausse")
    {
        Plugin plugin;
        plugin.lockOn (9, minorScale);
        plugin.set (ParamIDs::tuneOn, 0.0f);
        const auto out = plugin.play (flat);

        CHECK (identical (out, 0, delayed (flat, plugin.processor.getLatencySamples()), 0));
    }
}

TEST_CASE ("la note visée appartient à la gamme choisie", "[voice]")
{
    // Do♯ a little sharp: not in Do majeur, where Ré is the nearest note.
    const auto sound = held (61.2, 2.4);
    const double reHz = midiToHz (62.0), doDieseHz = midiToHz (61.0);

    Plugin plugin;
    plugin.lockOn (0, majorScale);

    // Halfway through, the tonic goes from Do to Ré: Ré majeur has a Do♯.
    const auto out = plugin.play (sound, { 480 }, [&plugin] (int block)
    {
        if (block == at (1.2) / 480)
            plugin.set (ParamIDs::tuneKey, 2.0f);
    });

    CHECK (std::abs (centsOff (out, 0.4, 1.1, reHz)) <= 3.0);
    CHECK (std::abs (centsOff (out, 1.6, 2.3, doDieseHz)) <= 5.0);
}

TEST_CASE ("gamme personnalisée : seules les notes cochées sont visées", "[voice]")
{
    // Only Do and Sol ticked: Ré a little sharp has to come down to Do.
    Plugin plugin;
    plugin.lockOn (0, (float) (int) scales::Type::custom);
    plugin.processor.setCustomNotes ((1 << 0) | (1 << 7));

    const auto out = plugin.play (held (62.2, 1.2));
    CHECK (std::abs (centsOff (out, 0.4, 1.1, midiToHz (60.0))) <= 3.0);
}

TEST_CASE ("autotune allumé ou éteint en plein son : un fondu de 20 ms d'un son à l'autre", "[voice]")
{
    // A flat note: corrected and left alone, two sounds that drift apart.
    const auto flat = held (57.0 - 0.35, 1.2);
    const int switchBlock = at (0.6) / 480, fade = at (0.02);

    // The switch reaches the autotune when the sound of that moment does,
    // and the autotune's own 45 ms are behind it: it is heard this much later.
    const int switchAt = switchBlock * 480 + timing::pluginLatencySamples (sampleRate)
                       - timing::engineLatencySamples (sampleRate);

    Plugin on, off;
    on.lockOn (9, minorScale);
    off.lockOn (9, minorScale);
    off.set (ParamIDs::tuneOn, 0.0f);
    const auto corrected = on.play (flat), untouched = off.play (flat);

    const auto switched = [&] (float before, float after)
    {
        Plugin plugin;
        plugin.lockOn (9, minorScale);
        plugin.set (ParamIDs::tuneOn, before);

        return plugin.play (flat, { 480 }, [&plugin, after, switchBlock] (int block)
        {
            if (block == switchBlock)
                plugin.set (ParamIDs::tuneOn, after);
        });
    };

    // One sound bit for bit until the switch, a straight fade over 20 ms,
    // then the other sound.
    const auto checkFade = [&] (const juce::AudioBuffer<float>& out, const juce::AudioBuffer<float>& from,
                                const juce::AudioBuffer<float>& to)
    {
        float apart = 0.0f, worst = 0.0f;

        for (int i = 0; i < out.getNumSamples(); ++i)
        {
            const float mix = juce::jlimit (0.0f, 1.0f, (float) (i - switchAt + 1) / (float) fade);
            const float a = from.getSample (0, i), b = to.getSample (0, i);
            worst = juce::jmax (worst, std::abs (out.getSample (0, i) - (a + mix * (b - a))));

            if (i >= switchAt && i < switchAt + fade)
                apart = juce::jmax (apart, std::abs (b - a));
        }

        REQUIRE (apart > 0.05f); // the two sounds really differ where the fade is
        CHECK (worst <= 1.0e-4f);
    };

    SECTION ("allumé")
    {
        checkFade (switched (0.0f, 1.0f), untouched, corrected);
    }

    SECTION ("éteint")
    {
        checkFade (switched (1.0f, 0.0f), corrected, untouched);
    }
}

TEST_CASE ("Quantité 50 % : la moitié du chemin", "[voice]")
{
    Plugin plugin;
    plugin.lockOn (9, minorScale);
    plugin.set (ParamIDs::tuneAmount, 50.0f);
    const auto out = plugin.play (held (57.0 - 0.40, 1.5));

    CHECK (centsOff (out, 0.4, 1.3, 220.0) == Approx (-20.0).margin (4.0));
}

TEST_CASE ("Humaniser garde le vibrato, la correction dure l'aplatit", "[voice]")
{
    // A wide vibrato around a La sung 20 cents sharp.
    const auto sound = sung ([] (double t) { return 57.2 + 0.5 * std::sin (juce::MathConstants<double>::twoPi * 5.5 * t); },
                             1.6);
    const auto before = waverOf (sound, 0.4, 0.4 + 5.0 / 5.5, 220.0);
    REQUIRE (before.swing == Approx (50.0).margin (3.0));
    REQUIRE (before.centre == Approx (20.0).margin (2.0));

    SECTION ("Humaniser 100 %")
    {
        Plugin plugin;
        plugin.lockOn (9, minorScale);
        plugin.set (ParamIDs::tuneHuman, 100.0f);
        plugin.set (ParamIDs::tuneSpeed, 90.0f);
        const auto after = waverOf (plugin.play (sound), 0.6, 0.6 + 5.0 / 5.5, 220.0);

        INFO ("vibrato : " << after.swing << " cents autour de " << after.centre);
        CHECK (after.swing >= 0.85 * before.swing);
        CHECK (after.swing <= 1.05 * before.swing);
        CHECK (std::abs (after.centre) <= 6.0);
    }

    SECTION ("Humaniser 0 %")
    {
        Plugin plugin;
        plugin.lockOn (9, minorScale);
        const auto after = waverOf (plugin.play (sound), 0.6, 0.6 + 5.0 / 5.5, 220.0);

        INFO ("vibrato : " << after.swing << " cents autour de " << after.centre);
        CHECK (after.swing <= 0.10 * before.swing);
        CHECK (std::abs (after.centre) <= 3.0);
    }
}

TEST_CASE ("un bruit sans note ressort inchangé, autotune allumé", "[voice]")
{
    const auto noise = dullNoise (1.0, sampleRate, 9u);

    Plugin plugin;
    plugin.set (ParamIDs::deessOn, 0.0f);
    const auto out = plugin.play (noise);

    CHECK (maxDifferenceDb (out, delayed (noise, plugin.processor.getLatencySamples()), 0, noise.getNumSamples()) <= -80.0);
}

TEST_CASE ("le retard mesuré est le retard annoncé à l'hôte", "[voice]")
{
    for (const double rate : allRates)
    {
        INFO ("fréquence " << rate);

        Plugin plugin (rate);
        plugin.set (ParamIDs::deessOn, 0.0f);
        const int latency = plugin.processor.getLatencySamples();
        REQUIRE (latency == timing::pluginLatencySamples (rate));

        const auto noise = dullNoise (0.5, rate, 4u);
        const auto noiseOut = plugin.play (noise);
        CHECK (measureDelay (noise.getReadPointer (0), noiseOut.getReadPointer (0), noise.getNumSamples(), latency + 200)
               == latency);

        // A note too, with the autotune running but asked to change nothing.
        Plugin tuned (rate);
        tuned.set (ParamIDs::tuneAmount, 0.0f);
        const auto voice = held (57.0, 0.5, rate);
        const auto voiceOut = tuned.play (voice);
        CHECK (measureDelay (voice.getReadPointer (0), voiceOut.getReadPointer (0), voice.getNumSamples(), latency + 200)
               == latency);
        CHECK (tuned.processor.getSignalPath().getLateGrainCount() == 0);
    }
}

TEST_CASE ("Écoute : la gamme est trouvée, puis sert à corriger", "[voice]")
{
    Plugin plugin;
    plugin.set (ParamIDs::deessOn, 0.0f);
    plugin.set (ParamIDs::tuneSpeed, 100.0f);
    plugin.set (ParamIDs::tuneHuman, 0.0f);

    SECTION ("avant d'être sûr : au demi-ton le plus proche")
    {
        // Do♯ 40 cents sharp, in no scale yet: brought down to Do♯.
        const auto out = plugin.play (held (61.4, 1.2));

        CHECK (plugin.key().confidence != KeyDetector::Confidence::sure);
        CHECK (std::abs (centsOff (out, 0.4, 1.1, midiToHz (61.0))) <= 3.0);
    }

    SECTION ("gamme seulement probable : toujours au demi-ton le plus proche")
    {
        // A few notes of Do majeur: a likely scale, not yet a sure one.
        for (const double note : { 60.0, 64.0, 67.0, 60.0, 62.0, 65.0, 67.0, 64.0 })
            plugin.play (held (note, 0.35));

        REQUIRE (plugin.key().confidence == KeyDetector::Confidence::probable);
        REQUIRE_FALSE (scales::contains (plugin.key().mask, 1));

        juce::AudioBuffer<float> breath (1, at (0.2));
        breath.clear();
        plugin.play (breath);

        // Do♯ 40 cents sharp is not in that scale; it still goes to Do♯.
        const auto out = plugin.play (held (61.4, 1.2));
        CHECK (plugin.key().confidence == KeyDetector::Confidence::probable);
        CHECK (std::abs (centsOff (out, 0.4, 1.1, midiToHz (61.0))) <= 3.0);
    }

    SECTION ("après une mélodie en La mineur")
    {
        plugin.play (tuneInAMinor());

        const auto found = plugin.key();
        REQUIRE (found.confidence == KeyDetector::Confidence::sure);
        CHECK (found.tonic == 9);
        CHECK (found.minor);
        CHECK (found.mask == scales::maskFor (0, scales::Type::major, 0));

        // After a breath (tied to the tune, the note would be heard as a
        // slide from its last one), Do♯ a little sharp: not in the scale,
        // up to Ré. And one wrong note does not shake the scale.
        juce::AudioBuffer<float> breath (1, at (0.2));
        breath.clear();
        plugin.play (breath);

        const auto out = plugin.play (held (61.2, 1.2));
        CHECK (std::abs (centsOff (out, 0.4, 1.1, midiToHz (62.0))) <= 3.0);
        CHECK (plugin.key().confidence == KeyDetector::Confidence::sure);
        CHECK (plugin.key().mask == found.mask);
    }
}

TEST_CASE ("Verrou : la gamme entendue est recopiée dans les réglages", "[voice]")
{
    Plugin plugin;
    plugin.set (ParamIDs::deessOn, 0.0f);
    plugin.set (ParamIDs::tuneKey, 4.0f);
    plugin.set (ParamIDs::tuneScale, (float) (int) scales::Type::dorian);

    SECTION ("rien d'entendu : les réglages restent")
    {
        plugin.processor.lockScale (true);

        CHECK (plugin.get (ParamIDs::tuneLock) == Approx (1.0f));
        CHECK (plugin.get (ParamIDs::tuneKey) == Approx (4.0f));
        CHECK (plugin.get (ParamIDs::tuneScale) == Approx ((float) (int) scales::Type::dorian));
    }

    SECTION ("après une mélodie")
    {
        plugin.play (tuneInAMinor());
        REQUIRE (plugin.key().confidence == KeyDetector::Confidence::sure);

        SECTION ("bouton Verrou")
        {
            plugin.processor.lockScale (true);

            CHECK (plugin.get (ParamIDs::tuneLock) == Approx (1.0f));
            CHECK (plugin.get (ParamIDs::tuneKey) == Approx (9.0f));
            CHECK (plugin.get (ParamIDs::tuneScale) == Approx (minorScale));
        }

        SECTION ("choix à la main : rien n'est recopié")
        {
            pump (120); // the plugin has seen the switch on Écoute
            plugin.processor.lockScale (false);

            CHECK (plugin.get (ParamIDs::tuneLock) == Approx (1.0f));
            CHECK (plugin.get (ParamIDs::tuneKey) == Approx (4.0f));
            CHECK (plugin.get (ParamIDs::tuneScale) == Approx ((float) (int) scales::Type::dorian));

            // Nor a moment later, as if the lock had come from the host.
            pump (200);
            CHECK (plugin.get (ParamIDs::tuneKey) == Approx (4.0f));
            CHECK (plugin.get (ParamIDs::tuneScale) == Approx ((float) (int) scales::Type::dorian));
        }

        SECTION ("déjà verrouillé : le bouton ne recopie pas une seconde fois")
        {
            plugin.processor.lockScale (true);
            plugin.set (ParamIDs::tuneKey, 2.0f); // changed by hand since
            plugin.processor.lockScale (true);

            CHECK (plugin.get (ParamIDs::tuneLock) == Approx (1.0f));
            CHECK (plugin.get (ParamIDs::tuneKey) == Approx (2.0f));
        }

        SECTION ("reset de l'hôte : le son est effacé, la gamme apprise reste")
        {
            plugin.processor.reset();

            CHECK (plugin.key().confidence == KeyDetector::Confidence::sure);
            CHECK (plugin.key().tonic == 9);
            CHECK (plugin.key().minor);
        }

        SECTION ("verrou engagé depuis l'hôte")
        {
            pump (120); // the plugin has seen the switch on Écoute
            plugin.set (ParamIDs::tuneLock, 1.0f);
            pump (200);

            CHECK (plugin.get (ParamIDs::tuneKey) == Approx (9.0f));
            CHECK (plugin.get (ParamIDs::tuneScale) == Approx (minorScale));
        }

        SECTION ("retour en Écoute : on repart de zéro")
        {
            // Each change takes the 0.2 s of the wait to reach the listening.
            plugin.set (ParamIDs::tuneLock, 1.0f);
            plugin.play (held (57.0, 0.3));
            plugin.set (ParamIDs::tuneLock, 0.0f);
            plugin.play (held (57.0, 0.3));

            CHECK (plugin.key().confidence == KeyDetector::Confidence::none);
        }

        SECTION ("recommencer l'écoute")
        {
            plugin.processor.restartListening();
            CHECK (plugin.key().confidence == KeyDetector::Confidence::none);

            plugin.play (held (57.0, 0.1));
            CHECK (plugin.key().confidence == KeyDetector::Confidence::none);

            // Asked once, done once: the listening goes on from there.
            plugin.play (tuneInAMinor());
            CHECK (plugin.key().confidence == KeyDetector::Confidence::sure);
        }

        SECTION ("pendant le verrou, l'écoute est en pause")
        {
            plugin.processor.lockScale (true);
            plugin.play (held (58.0, 3.0)); // a note outside La mineur, at length
            plugin.play (held (61.0, 3.0));

            // What had been found is still there: nothing was added to it.
            CHECK (plugin.key().confidence == KeyDetector::Confidence::sure);
            CHECK (plugin.key().tonic == 9);
        }
    }
}

TEST_CASE ("un état chargé avec le verrou mis ne recopie rien", "[voice]")
{
    juce::MemoryBlock saved;

    {
        Plugin source;
        source.set (ParamIDs::tuneKey, 4.0f);
        source.set (ParamIDs::tuneLock, 1.0f);
        source.processor.getStateInformation (saved);
    }

    Plugin plugin;
    plugin.set (ParamIDs::deessOn, 0.0f);
    plugin.play (tuneInAMinor());
    pump (120);

    plugin.processor.setStateInformation (saved.getData(), (int) saved.getSize());
    pump (200);

    CHECK (plugin.get (ParamIDs::tuneLock) == Approx (1.0f));
    CHECK (plugin.get (ParamIDs::tuneKey) == Approx (4.0f));
    CHECK (plugin.key().confidence == KeyDetector::Confidence::none);
}

TEST_CASE ("le de-esser agit dans le plugin", "[voice]")
{
    const auto phrase = phraseWithSibilant();

    Plugin plugin;
    const auto out = plugin.play (phrase);
    const int latency = plugin.processor.getLatencySamples();

    const double before = bandLevelDb (phrase.getReadPointer (0) + at (0.55), at (0.13), sampleRate, 5000.0, 8000.0);
    const double after = bandLevelDb (out.getReadPointer (0) + at (0.55) + latency, at (0.13), sampleRate, 5000.0, 8000.0);
    INFO ("sifflante : " << before << " dB avant, " << after << " dB après");
    CHECK (before - after >= 5.0);

    auto& path = plugin.processor.getSignalPath();
    CHECK (path.readDeEsserReductionDb() >= 5.0f);
    CHECK (juce::exactlyEqual (path.readDeEsserReductionDb(), 0.0f));

    // The vowel on its own is left alone.
    const double vowelBefore = bandLevelDb (phrase.getReadPointer (0) + at (0.1), at (0.3), sampleRate, 100.0, 4000.0);
    const double vowelAfter = bandLevelDb (out.getReadPointer (0) + at (0.1) + latency, at (0.3), sampleRate, 100.0, 4000.0);
    CHECK (vowelAfter == Approx (vowelBefore).margin (0.5));
}

TEST_CASE ("après la voix, le silence est un vrai silence", "[voice]")
{
    const auto sound = withSilenceAfter (phraseWithSibilant(), 1.0);

    Plugin plugin;
    plugin.set (ParamIDs::outGain, -6.0f);
    const auto out = plugin.play (sound);

    CHECK (allFinite (out));
    CHECK (allZero (out, at (1.2) + plugin.processor.getLatencySamples() + at (0.05)));
}

TEST_CASE ("le résultat ne dépend pas de la taille des blocs", "[voice]")
{
    const auto sound = phraseWithSibilant();
    const std::vector<std::vector<int>> patterns { { 1 }, { 64 }, { 7, 1, 512, 0, 33, 4096 } };
    std::vector<juce::AudioBuffer<float>> outputs;

    for (const auto& pattern : patterns)
    {
        Plugin plugin (sampleRate, 1, 1, 4096);
        plugin.set (ParamIDs::outGain, -6.0f);
        plugin.set (ParamIDs::tuneKey, 10.0f);
        plugin.set (ParamIDs::tuneLock, 1.0f);
        outputs.push_back (plugin.play (sound, pattern));
    }

    CHECK (outputs[0].getMagnitude (0, at (0.2), at (0.5)) > 0.05f);
    CHECK (identical (outputs[0], 0, outputs[1], 0));
    CHECK (identical (outputs[0], 0, outputs[2], 0));
}

TEST_CASE ("aucune allocation de mémoire pendant le traitement", "[voice]")
{
    const auto sound = withSilenceAfter (phraseWithSibilant(), 0.8);
    constexpr int blockSize = 480;

    for (const bool bypassed : { false, true })
    {
        Plugin plugin (sampleRate, 2, 2, blockSize);
        juce::AudioBuffer<float> block (2, blockSize);
        juce::MidiBuffer midi;
        long allocations = 0;

        for (int position = 0; position + blockSize <= sound.getNumSamples(); position += blockSize)
        {
            block.copyFrom (0, 0, sound, 0, position, blockSize);
            block.copyFrom (1, 0, sound, 0, position, blockSize);

            const AllocationGuard guard;

            if (bypassed)
                plugin.processor.processBlockBypassed (block, midi);
            else
                plugin.processor.processBlock (block, midi);

            allocations += guard.getCount();
        }

        INFO ((bypassed ? "en bypass" : "en marche"));
        CHECK (allocations == 0);
    }

    // The guard itself sees what it should. Asked for directly: a compiler
    // may drop a `new` whose result is never used, and the guard would then
    // rightly count nothing.
    const AllocationGuard guard;
    void* const probe = ::operator new (16);
    CHECK (guard.getCount() == 1);
    ::operator delete (probe);
}

TEST_CASE ("bypass de l'hôte : le son passe intact, au même retard", "[voice]")
{
    const auto sound = phraseWithSibilant();
    constexpr int blockSize = 256;

    Plugin plugin (sampleRate, 1, 2, blockSize);
    plugin.set (ParamIDs::inGain, 6.0f);
    plugin.set (ParamIDs::outGain, -3.0f);

    juce::AudioBuffer<float> out (2, sound.getNumSamples());
    out.clear();
    juce::MidiBuffer midi;

    for (int position = 0; position < sound.getNumSamples(); position += blockSize)
    {
        const int count = juce::jmin (blockSize, sound.getNumSamples() - position);
        juce::AudioBuffer<float> block (2, count);
        block.copyFrom (0, 0, sound, 0, position, count);
        juce::FloatVectorOperations::fill (block.getWritePointer (1), 123.0f, count);

        plugin.processor.processBlockBypassed (block, midi);

        out.copyFrom (0, position, block, 0, 0, count);
        out.copyFrom (1, position, block, 1, 0, count);
    }

    const auto expected = delayed (sound, plugin.processor.getLatencySamples());
    CHECK (identical (out, 0, expected, 0));
    CHECK (identical (out, 1, expected, 0));
}

TEST_CASE ("des échantillons invalides ne cassent rien", "[voice]")
{
    auto sound = held (57.0 - 0.35, 1.5);

    for (int i = 0; i < 100; ++i)
    {
        sound.setSample (0, at (0.5) + i, std::numeric_limits<float>::quiet_NaN());
        sound.setSample (0, at (0.5) + 100 + i, std::numeric_limits<float>::infinity());
        sound.setSample (0, at (0.5) + 200 + i, i % 2 == 0 ? 1.0e30f : -1.0e30f);
    }

    Plugin plugin;
    plugin.lockOn (9, minorScale);
    plugin.set (ParamIDs::deessOn, 1.0f);
    const auto out = plugin.play (sound);

    CHECK (allFinite (out));
    CHECK (out.getMagnitude (0, 0, out.getNumSamples()) <= 1.0f);

    // 0.3 s later the note is right again.
    CHECK (std::abs (centsOff (out, 0.85, 1.4, 220.0)) <= 5.0);

    // The meters have come down too.
    plugin.processor.getInputMeter().read();
    plugin.processor.getOutputMeter().read();
    plugin.play (held (57.0, 0.2));
    CHECK (plugin.processor.getInputMeter().read() <= 0.3f);
    CHECK (plugin.processor.getOutputMeter().read() <= 0.5f);
}

TEST_CASE ("stéréo en opposition de phase : le son ressort intact", "[voice]")
{
    const auto voice = phraseWithSibilant();
    const int length = voice.getNumSamples();

    juce::AudioBuffer<float> opposed (2, length);
    opposed.copyFrom (0, 0, voice, 0, 0, length);
    opposed.copyFrom (1, 0, voice, 0, 0, length);
    opposed.applyGain (1, 0, length, -1.0f);

    Plugin plugin (sampleRate, 2);
    const auto out = plugin.play (opposed);
    const auto expected = delayed (opposed, plugin.processor.getLatencySamples());

    CHECK (maxDifferenceDb (out, expected, 0, length) <= -80.0);
}

TEST_CASE ("des réglages bousculés ne font pas de clic", "[voice]")
{
    // A note sung 38 cents flat, hard-tune: the corrected sound and the
    // plain one differ, so switching between them carelessly would show.
    auto sound = held (56.62, 2.0);
    sound.applyGainRamp (0, at (0.02), 0.0f, 1.0f); // no step of its own at the start
    const auto largestStepOf = [] (const juce::AudioBuffer<float>& buffer)
    {
        float largest = 0.0f;

        for (int i = 1; i < buffer.getNumSamples(); ++i)
            largest = juce::jmax (largest, std::abs (buffer.getSample (0, i) - buffer.getSample (0, i - 1)));

        return largest;
    };

    const float ownStep = largestStepOf (sound);

    // Everything switched every 1.3 ms, every 5 ms, every 20 ms, every 50 ms.
    for (const int blocksPerTurn : { 1, 4, 15, 37 })
    {
        Plugin plugin (sampleRate, 1, 1, 64);
        plugin.set (ParamIDs::tuneSpeed, 100.0f);
        plugin.set (ParamIDs::tuneHuman, 0.0f);

        const auto out = plugin.play (sound, { 64 }, [&plugin, blocksPerTurn] (int block)
        {
            const int turn = block / blocksPerTurn;
            const float flip = turn % 2 == 0 ? 1.0f : 0.0f;
            plugin.set (ParamIDs::deessOn, flip);
            plugin.set (ParamIDs::tuneOn, 1.0f - flip);
            plugin.set (ParamIDs::deessListen, turn % 3 == 0 ? 1.0f : 0.0f);
            plugin.set (ParamIDs::tuneLock, turn % 5 < 3 ? 1.0f : 0.0f);
            plugin.set (ParamIDs::tuneKey, (float) (turn % 12));
        });

        REQUIRE (allFinite (out));

        // A click is a step the voice itself never takes.
        const float largestStep = largestStepOf (out);
        INFO ("toutes les " << blocksPerTurn * 64 / 48.0 << " ms : plus grand saut " << largestStep
              << ", celui de la voix " << ownStep);
        CHECK (largestStep <= 1.5f * ownStep);
        CHECK (out.getMagnitude (0, at (0.3), at (1.5)) > 0.05f);
    }
}

TEST_CASE ("changement de fréquence d'échantillonnage et reset : rien ne reste de l'ancien son", "[voice]")
{
    Plugin plugin (44100.0);
    CHECK (plugin.processor.getLatencySamples() == 8820);
    plugin.play (held (57.0, 0.5, 44100.0));

    REQUIRE (prepare (plugin.processor, 1, 1, 96000.0, 512));
    CHECK (plugin.processor.getLatencySamples() == 19200);

    juce::AudioBuffer<float> silence (1, at (0.5, 96000.0));
    silence.clear();
    CHECK (allZero (plugin.play (silence, { 512 }), 0));

    // The same after reset() in the middle of a sound.
    plugin.play (held (57.0, 0.5, 96000.0), { 512 });
    plugin.processor.reset();
    CHECK (allZero (plugin.play (silence, { 512 }), 0));

    // And the plugin still works.
    Plugin fresh (96000.0, 1, 1, 512);
    const auto voice = held (57.0, 0.5, 96000.0);
    CHECK (identical (plugin.play (voice, { 512 }), 0, fresh.play (voice, { 512 }), 0));
}

TEST_CASE ("un réglage illisible dans un état sauvegardé reprend sa valeur par défaut", "[voice]")
{
    juce::MemoryBlock saved;

    {
        Plugin source;
        source.set (ParamIDs::tuneSpeed, 73.0f);
        source.set (ParamIDs::tuneAmount, 40.0f);
        source.set (ParamIDs::tuneHuman, 80.0f);
        source.set (ParamIDs::deessAmount, 30.0f);
        source.processor.getStateInformation (saved);
    }

    auto xml = juce::AudioProcessor::getXmlFromBinary (saved.getData(), (int) saved.getSize());
    REQUIRE (xml != nullptr);
    int damaged = 0;

    for (auto* child : xml->getChildIterator())
    {
        if (child->getStringAttribute ("id") == ParamIDs::tuneSpeed)
        {
            child->setAttribute ("value", "abc");
            ++damaged;
        }
        else if (child->getStringAttribute ("id") == ParamIDs::tuneAmount)
        {
            child->setAttribute ("value", "nan");
            ++damaged;
        }
    }

    REQUIRE (damaged == 2);
    juce::MemoryBlock block;
    juce::AudioProcessor::copyXmlToBinary (*xml, block);

    Plugin plugin;
    plugin.processor.setStateInformation (block.getData(), (int) block.getSize());

    CHECK (plugin.get (ParamIDs::tuneSpeed) == Approx (50.0f));
    CHECK (plugin.get (ParamIDs::tuneAmount) == Approx (100.0f));
    CHECK (plugin.get (ParamIDs::tuneHuman) == Approx (80.0f));
    CHECK (plugin.get (ParamIDs::deessAmount) == Approx (30.0f));
}

TEST_CASE ("la fenêtre reçoit cent points par seconde de la note chantée et corrigée", "[voice]")
{
    // The curve starts when the first sound reaches the autotune, at the
    // end of the wait: one second of it takes a little more than a second.
    Plugin plugin;
    plugin.lockOn (9, minorScale);
    const int wait = plugin.processor.getSignalPath().getForesightSamples();
    plugin.play (held (57.0 - 0.35, 1.0 + wait / sampleRate));

    std::vector<PitchPoint> points (512);
    const int count = plugin.processor.getSignalPath().getPitchHistory().pull (points.data(), (int) points.size());
    CHECK (count >= 90);
    CHECK (count <= 110);

    int sungPoints = 0;

    for (int i = 0; i < count; ++i)
    {
        if (points[(size_t) i].sung < 0.0f)
        {
            CHECK (points[(size_t) i].corrected < 0.0f);
            continue;
        }

        ++sungPoints;
        CHECK (points[(size_t) i].sung == Approx (56.65f).margin (0.1));
        CHECK (points[(size_t) i].corrected == Approx (57.0f).margin (0.1));
    }

    CHECK (sungPoints >= 80);

    // Read once, gone.
    CHECK (plugin.processor.getSignalPath().getPitchHistory().pull (points.data(), (int) points.size()) == 0);

    // What the window shows at this instant.
    auto& path = plugin.processor.getSignalPath();
    CHECK (path.getSungNote() == Approx (56.65f).margin (0.1));
    CHECK (path.getTargetNote() == Approx (57.0f));

    // Autotune off. The switch reaches the autotune at the end of the wait…
    plugin.set (ParamIDs::tuneOn, 0.0f);
    plugin.play (held (57.0 - 0.35, 0.2));
    path.getPitchHistory().pull (points.data(), (int) points.size());

    // …and from there the sung curve goes on, the corrected one stops.
    plugin.play (held (57.0 - 0.35, 0.3));
    CHECK (path.getSungNote() == Approx (56.65f).margin (0.1));
    CHECK (juce::exactlyEqual (path.getTargetNote(), -1.0f));

    const int offCount = path.getPitchHistory().pull (points.data(), (int) points.size());
    int sungWhileOff = 0;

    for (int i = 0; i < offCount; ++i)
    {
        sungWhileOff += points[(size_t) i].sung >= 0.0f ? 1 : 0;
        CHECK (points[(size_t) i].corrected < 0.0f);
    }

    CHECK (sungWhileOff >= 15);
}
