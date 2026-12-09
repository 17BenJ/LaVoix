#include "PluginProcessor.h"
#include "TestHelpers.h"
#include "dsp/SignalPath.h"
#include "dsp/Timing.h"
#include "music/KeyDetector.h"
#include "params/ParamIDs.h"
#include "support/AllocationGuard.h"
#include "support/Measure.h"
#include "support/Phrases.h"
#include "support/VoiceSynth.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <functional>
#include <vector>

using namespace testing;

// Formant, Harmonies and Doubleur as the plugin plays them. "The extra
// voices" of a test: what comes out with the effect, less what comes out
// without it.

namespace
{
constexpr double sampleRate = 48000.0;
constexpr double laHz = 220.0, doHz = 261.6256, doSharpHz = 277.1826, miHz = 329.6276;

int at (double seconds, double rate = sampleRate)
{
    return (int) std::lround (seconds * rate);
}

double cents (double count)
{
    return std::pow (2.0, count / 1200.0);
}

using Cleaner = LaVoixProcessor::Cleaner;

/** The plugin as a host runs it: La mineur locked, the cleaners and the
    de-esser off, so that only the autotune and the three effects are heard. */
struct Plugin
{
    explicit Plugin (int inputs = 1, int outputs = 1, double rate = sampleRate, int blockSize = 480)
        : outs (outputs), latency (timing::pluginLatencySamples (rate))
    {
        REQUIRE (prepare (processor, inputs, outputs, rate, blockSize));

        for (const auto cleaner : { Cleaner::antiPop, Cleaner::breaths, Cleaner::mouth })
            processor.setCleanerOn (cleaner, false);

        set (ParamIDs::deessOn, 0.0f);
        set (ParamIDs::tuneLock, 1.0f);
        set (ParamIDs::tuneKey, 9.0f);
        set (ParamIDs::tuneScale, (float) (int) scales::Type::minor);
    }

    void set (const char* id, float value) { setParam (processor, id, value); }

    void allThreeOn()
    {
        set (ParamIDs::harmOn, 1.0f);
        set (ParamIDs::dblOn, 1.0f);
        set (ParamIDs::fmtOn, 1.0f);
        set (ParamIDs::fmtShift, 4.0f);
    }

    juce::AudioBuffer<float> play (const juce::AudioBuffer<float>& in, const std::vector<int>& blocks = { 480 },
                                   const std::function<void (int)>& beforeBlock = nullptr)
    {
        return render (processor, in, outs, blocks, beforeBlock);
    }

    LaVoixProcessor processor;
    int outs, latency;
};

using Setup = std::function<void (Plugin&)>;

/** What a fresh plugin makes of a sound, once set up. */
juce::AudioBuffer<float> played (const juce::AudioBuffer<float>& in, const Setup& setup, int outputs = 1)
{
    Plugin plugin (in.getNumChannels(), outputs);

    if (setup != nullptr)
        setup (plugin);

    return plugin.play (in);
}

/** The sound, then silence long enough for all of it to come out. */
juce::AudioBuffer<float> withTail (const juce::AudioBuffer<float>& sound, double seconds = 0.4, double rate = sampleRate)
{
    juce::AudioBuffer<float> longer (sound.getNumChannels(), sound.getNumSamples() + at (seconds, rate));
    longer.clear();

    for (int ch = 0; ch < sound.getNumChannels(); ++ch)
        longer.copyFrom (ch, 0, sound, ch, 0, sound.getNumSamples());

    return longer;
}

juce::AudioBuffer<float> minus (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b)
{
    juce::AudioBuffer<float> difference;
    difference.makeCopyOf (a);

    for (int ch = 0; ch < a.getNumChannels(); ++ch)
        difference.addFrom (ch, 0, b, ch, 0, a.getNumSamples(), -1.0f);

    return difference;
}

const int latency = timing::pluginLatencySamples (sampleRate);

/** The stretch of what came out for the input between two instants. */
const float* heard (const juce::AudioBuffer<float>& out, double from, int channel = 0)
{
    return out.getReadPointer (channel) + latency + at (from);
}

double partialIn (const juce::AudioBuffer<float>& out, double hz, int channel = 0, double from = 0.4, double seconds = 1.0)
{
    return partialLevelDb (heard (out, from, channel), at (seconds), sampleRate, hz);
}

bool allFinite (const juce::AudioBuffer<float>& sound)
{
    for (int ch = 0; ch < sound.getNumChannels(); ++ch)
        for (int i = 0; i < sound.getNumSamples(); ++i)
            if (! std::isfinite (sound.getSample (ch, i)))
                return false;

    return true;
}

bool silentFrom (const juce::AudioBuffer<float>& sound, int from)
{
    for (int ch = 0; ch < sound.getNumChannels(); ++ch)
        for (int i = from; i < sound.getNumSamples(); ++i)
            if (! juce::exactlyEqual (sound.getSample (ch, i), 0.0f))
                return false;

    return true;
}

float largestJump (const juce::AudioBuffer<float>& sound)
{
    float largest = 0.0f;

    for (int ch = 0; ch < sound.getNumChannels(); ++ch)
        for (int i = 1; i < sound.getNumSamples(); ++i)
            largest = juce::jmax (largest, std::abs (sound.getSample (ch, i) - sound.getSample (ch, i - 1)));

    return largest;
}

/** The first sample that is not silence; -1 if there is none. */
int firstSound (const juce::AudioBuffer<float>& sound, int channel = 0, float above = 0.0f)
{
    for (int i = 0; i < sound.getNumSamples(); ++i)
        if (std::abs (sound.getSample (channel, i)) > above)
            return i;

    return -1;
}

/** True where `out` is, sample for sample, what went in `latency` earlier. */
bool sameAsItWentIn (const juce::AudioBuffer<float>& out, const juce::AudioBuffer<float>& in, double from, double to)
{
    for (int ch = 0; ch < in.getNumChannels(); ++ch)
        for (int i = at (from); i < at (to); ++i)
            if (! juce::exactlyEqual (out.getSample (ch, i + latency), in.getSample (ch, i)))
                return false;

    return true;
}

juce::AudioBuffer<float> excerpt (const juce::AudioBuffer<float>& sound, double seconds)
{
    juce::AudioBuffer<float> part (sound.getNumChannels(), at (seconds));

    for (int ch = 0; ch < sound.getNumChannels(); ++ch)
        part.copyFrom (ch, 0, sound, ch, 0, at (seconds));

    return part;
}

/** A held "a" on La, `centsOff` away from the note. */
juce::AudioBuffer<float> la (double seconds = 1.5, double centsOff = 0.0, double rate = sampleRate)
{
    return heldNote (57.0 + centsOff / 100.0, seconds, rate);
}

const char* const elevenSettings[] = { ParamIDs::harm1Int, ParamIDs::harm2Int, ParamIDs::harm3Int, ParamIDs::harm1Lvl,
                                       ParamIDs::harm2Lvl, ParamIDs::harm3Lvl, ParamIDs::harmWidth, ParamIDs::dblAmount,
                                       ParamIDs::dblDetune, ParamIDs::dblWidth, ParamIDs::fmtShift };

void onlyTheThird (Plugin& plugin)
{
    plugin.set (ParamIDs::harmOn, 1.0f);
    plugin.set (ParamIDs::harm1Lvl, 100.0f);
    plugin.set (ParamIDs::harm2Lvl, 0.0f);
}
} // namespace

TEST_CASE ("éteints, les trois effets ne changent pas un bit, quels que soient leurs réglages", "[effets]")
{
    const auto in = withTail (excerpt (tuneInAMinor(), 3.0));
    const auto usual = played (in, nullptr, 2);

    const auto extreme = played (in, [] (Plugin& plugin)
    {
        plugin.set (ParamIDs::harm1Int, 9.0f);
        plugin.set (ParamIDs::harm2Int, 0.0f);
        plugin.set (ParamIDs::harm3Int, 4.0f);
        plugin.set (ParamIDs::harm1Lvl, 100.0f);
        plugin.set (ParamIDs::harm2Lvl, 100.0f);
        plugin.set (ParamIDs::harm3Lvl, 100.0f);
        plugin.set (ParamIDs::harmWidth, 100.0f);
        plugin.set (ParamIDs::dblAmount, 100.0f);
        plugin.set (ParamIDs::dblDetune, 30.0f);
        plugin.set (ParamIDs::dblWidth, 0.0f);
        plugin.set (ParamIDs::fmtShift, 12.0f);
    }, 2);

    CHECK (identical (extreme, 0, usual, 0));
    CHECK (identical (extreme, 1, usual, 1));
}

TEST_CASE ("Harmonies : la tierce et la quinte de la gamme", "[effets]")
{
    const auto in = withTail (la());

    // La mineur: Do and Mi over the La.
    const auto minor = played (in, [] (Plugin& plugin) { plugin.set (ParamIDs::harmOn, 1.0f); });
    INFO ("La " << partialIn (minor, laHz) << " dB, Do " << partialIn (minor, doHz) << " dB, Mi " << partialIn (minor, miHz)
                << " dB");
    CHECK (partialIn (minor, doHz) >= partialIn (minor, laHz) - 20.0);
    CHECK (partialIn (minor, miHz) >= partialIn (minor, laHz) - 20.0);
    CHECK (partialIn (minor, doSharpHz) <= partialIn (minor, doHz) - 30.0);

    // La majeur: the third is Do dièse.
    const auto major = played (in, [] (Plugin& plugin)
    {
        plugin.set (ParamIDs::harmOn, 1.0f);
        plugin.set (ParamIDs::tuneScale, (float) (int) scales::Type::major);
    });
    CHECK (partialIn (major, doSharpHz) >= partialIn (major, laHz) - 20.0);
    CHECK (partialIn (major, doHz) <= partialIn (major, doSharpHz) - 30.0);
}

TEST_CASE ("Harmonies : justes quand l'autotune corrige, fidèles à la voix quand il est éteint", "[effets]")
{
    const auto in = withTail (la (1.5, -40.0));

    for (const bool tuned : { true, false })
    {
        const Setup voice = [tuned] (Plugin& plugin)
        {
            plugin.set (ParamIDs::tuneOn, tuned ? 1.0f : 0.0f);
            plugin.set (ParamIDs::tuneSpeed, 100.0f);
            plugin.set (ParamIDs::tuneHuman, 0.0f);
        };

        const auto without = played (in, voice);
        const auto with = played (in, [&voice] (Plugin& plugin) { voice (plugin); onlyTheThird (plugin); });
        const auto extra = minus (with, without);

        const double expected = tuned ? doHz : doHz * cents (-40.0);
        const double sung = measureFrequency (heard (extra, 0.5), at (0.8), sampleRate, expected);
        INFO ((tuned ? "autotune allumé" : "autotune éteint") << " : " << sung << " Hz pour " << expected << " Hz");
        CHECK (std::abs (centsBetween (sung, expected)) <= (tuned ? 5.0 : 8.0));
    }
}

TEST_CASE ("Harmonies : les consonnes ne sont pas triplées", "[effets]")
{
    auto noise = makeNoise (1, at (0.5), 3u);
    noise.applyGain (0.25f);

    for (const auto& sound : { synthSibilant (sampleRate, at (0.4), 6500.0, 0.4f, 7u), noise })
    {
        const auto in = withTail (sound);
        const auto without = played (in, nullptr);
        const auto with = played (in, [] (Plugin& plugin)
        {
            plugin.set (ParamIDs::harmOn, 1.0f);
            plugin.set (ParamIDs::harm3Lvl, 100.0f);
        });

        CHECK (maxDifferenceDb (with, without, 0, in.getNumSamples()) <= -70.0);
    }
}

TEST_CASE ("Harmonies : Niveau à 0, la voix se tait", "[effets]")
{
    const auto in = withTail (la());
    const auto without = played (in, nullptr, 2);
    const auto with = played (in, [] (Plugin& plugin)
    {
        plugin.set (ParamIDs::harmOn, 1.0f);
        plugin.set (ParamIDs::harm1Lvl, 0.0f);
        plugin.set (ParamIDs::harm2Lvl, 0.0f);
    }, 2);

    CHECK (identical (with, 0, without, 0));
    CHECK (identical (with, 1, without, 1));
}

TEST_CASE ("Harmonies : Largeur écarte les voix", "[effets]")
{
    const auto in = withTail (la());

    const auto spread = [&in] (float width, int outputs)
    {
        return played (in, [width] (Plugin& plugin)
        {
            plugin.set (ParamIDs::harmOn, 1.0f);
            plugin.set (ParamIDs::harmWidth, width);
        }, outputs);
    };

    // The third on the left, the fifth on the right.
    const auto wide = spread (100.0f, 2);
    CHECK (partialIn (wide, doHz, 0) >= partialIn (wide, doHz, 1) + 30.0);
    CHECK (partialIn (wide, miHz, 1) >= partialIn (wide, miHz, 0) + 30.0);
    CHECK (partialIn (wide, doHz, 0) >= partialIn (wide, laHz, 0) - 20.0);
    CHECK (partialIn (wide, miHz, 1) >= partialIn (wide, laHz, 1) - 20.0);

    const auto centred = spread (0.0f, 2);
    CHECK (identical (centred, 0, centred, 1));
    CHECK (partialIn (centred, doHz) >= partialIn (centred, laHz) - 20.0);

    // One channel: both are there, whatever the width.
    const auto mono = spread (100.0f, 1);
    CHECK (partialIn (mono, doHz) >= partialIn (mono, laHz) - 20.0);
    CHECK (partialIn (mono, miHz) >= partialIn (mono, laHz) - 20.0);
}

TEST_CASE ("Harmonies : la gamme change en pleine note", "[effets]")
{
    const auto& tune = tuneInAMinor();
    const auto in = withTail (tune);
    const double length = tune.getNumSamples() / sampleRate;

    // Écoute: until the scale is sure every note is allowed, and the third
    // is the major one; once La mineur has been heard, it is the minor one.
    const Setup listening = [] (Plugin& plugin) { plugin.set (ParamIDs::tuneLock, 0.0f); };

    Plugin without, with;
    listening (without);
    listening (with);
    onlyTheThird (with);
    const auto plain = without.play (in);
    const auto sung = with.play (in);
    const auto extra = minus (sung, plain);

    REQUIRE (with.processor.getSignalPath().getKeyEstimate().confidence == KeyDetector::Confidence::sure);

    // The tune starts and ends on one second of La.
    const double early = 0.3, late = length - 0.8;
    INFO ("au début : Do dièse " << partialIn (extra, doSharpHz, 0, early, 0.5) << " dB, Do "
                                 << partialIn (extra, doHz, 0, early, 0.5) << " dB ; à la fin : Do dièse "
                                 << partialIn (extra, doSharpHz, 0, late, 0.5) << " dB, Do "
                                 << partialIn (extra, doHz, 0, late, 0.5) << " dB");
    CHECK (partialIn (extra, doSharpHz, 0, early, 0.5) >= partialIn (extra, doHz, 0, early, 0.5) + 20.0);
    CHECK (partialIn (extra, doHz, 0, late, 0.5) >= partialIn (extra, doSharpHz, 0, late, 0.5) + 20.0);

    CHECK (allFinite (sung));
    CHECK (with.processor.getSignalPath().getLateGrainCount() == 0);

    // The tonic turned at every block, through the twelve notes.
    Plugin turning;
    turning.set (ParamIDs::harmOn, 1.0f);
    turning.set (ParamIDs::harm3Lvl, 100.0f);
    const auto turned = turning.play (withTail (excerpt (tune, 4.0)), { 64 },
                                      [&turning] (int block) { turning.set (ParamIDs::tuneKey, (float) (block % 12)); });
    CHECK (allFinite (turned));
    CHECK (turning.processor.getSignalPath().getLateGrainCount() == 0);
}

TEST_CASE ("Harmonies : l'octave reste sur la note quand l'autotune déplace beaucoup la voix", "[effets]")
{
    // A scale of one note: a voice on Do is pulled three semitones down to La,
    // or four up to Mi, and the octave asked for is further than the engine
    // sings. The harmony comes an octave nearer; it does not sing a note beside.
    const auto in = withTail (heldNote (60.0, 1.5));

    struct Case
    {
        const char* name;
        int scaleNote;
        double scaleHz; // where the autotune takes the voice
        scales::Interval interval;
        double pinned;  // the ratio the engine stops at, where the wrong note was
    };

    for (const auto& c : { Case { "La seul, octave en dessous", 9, laHz, scales::Interval::octaveDown, 0.45 },
                           Case { "Mi seul, octave au-dessus", 4, miHz, scales::Interval::octaveUp, 2.25 } })
    {
        const Setup voice = [&c] (Plugin& plugin)
        {
            plugin.set (ParamIDs::tuneKey, 0.0f);
            plugin.set (ParamIDs::tuneScale, (float) (int) scales::Type::custom);
            plugin.processor.setCustomNotes (1 << c.scaleNote);
            plugin.set (ParamIDs::tuneSpeed, 100.0f);
            plugin.set (ParamIDs::tuneHuman, 0.0f);
        };

        const auto without = played (in, voice);
        const auto with = played (in, [&] (Plugin& plugin)
        {
            voice (plugin);
            plugin.set (ParamIDs::harmOn, 1.0f);
            plugin.set (ParamIDs::harm1Int, (float) (int) c.interval);
            plugin.set (ParamIDs::harm1Lvl, 100.0f);
            plugin.set (ParamIDs::harm2Lvl, 0.0f);
            plugin.set (ParamIDs::harm3Lvl, 0.0f);
        });
        const auto extra = minus (with, without);

        const double tuned = measureFrequency (heard (without, 0.5), at (0.8), sampleRate, c.scaleHz);
        const double wrongHz = c.pinned * doHz;
        INFO (c.name << " : la voix sort à " << tuned << " Hz ; voix en plus : " << partialIn (extra, tuned) << " dB sur la note, "
                     << partialIn (extra, wrongHz) << " dB à " << wrongHz << " Hz");

        // The voice itself has moved by three or four semitones, onto the only note of the scale...
        CHECK (std::abs (centsBetween (tuned, c.scaleHz)) <= 10.0);
        CHECK (partialIn (without, tuned) >= partialIn (without, doHz) + 30.0);
        // ...the added voice sings, on that very note...
        CHECK (partialIn (extra, tuned) >= partialIn (without, tuned) - 12.0);
        // ...and nothing is left where the engine used to stop.
        CHECK (partialIn (extra, wrongHz) <= partialIn (extra, tuned) - 30.0);
    }
}

TEST_CASE ("Doubleur : une copie plus basse à gauche, une plus haute à droite", "[effets]")
{
    const auto in = withTail (la());
    const Setup doubled = [] (Plugin& plugin)
    {
        plugin.set (ParamIDs::dblOn, 1.0f);
        plugin.set (ParamIDs::dblAmount, 100.0f);
        plugin.set (ParamIDs::dblDetune, 10.0f);
    };

    const auto without = played (in, nullptr, 2);
    const auto extra = minus (played (in, doubled, 2), without);

    const double low = measureFrequency (heard (extra, 0.5, 0), at (0.8), sampleRate, laHz * cents (-10.0));
    const double high = measureFrequency (heard (extra, 0.5, 1), at (0.8), sampleRate, laHz * cents (10.0));
    INFO ("à gauche " << low << " Hz, à droite " << high << " Hz");
    CHECK (std::abs (centsBetween (low, laHz * cents (-10.0))) <= 2.0);
    CHECK (std::abs (centsBetween (high, laHz * cents (10.0))) <= 2.0);

    // Each copy comes in a little after the voice: 12 and 19 ms.
    const int voice = firstSound (without, 0, 0.01f);
    const int left = firstSound (extra, 0, 0.01f), right = firstSound (extra, 1, 0.01f);
    INFO ("la voix à " << voice << ", la copie de gauche à " << left << ", celle de droite à " << right);
    REQUIRE (voice >= 0);
    CHECK (std::abs ((left - voice) - at (0.012)) <= at (0.002));
    CHECK (std::abs ((right - voice) - at (0.019)) <= at (0.002));
}

TEST_CASE ("Doubleur : Quantité à 0 n'ajoute rien", "[effets]")
{
    const auto in = withTail (la());
    const auto without = played (in, nullptr, 2);
    const auto with = played (in, [] (Plugin& plugin)
    {
        plugin.set (ParamIDs::dblOn, 1.0f);
        plugin.set (ParamIDs::dblAmount, 0.0f);
    }, 2);

    CHECK (identical (with, 0, without, 0));
    CHECK (identical (with, 1, without, 1));
}

TEST_CASE ("Doubleur : les consonnes sont doublées aussi", "[effets]")
{
    const auto in = withTail (synthSibilant (sampleRate, at (0.4), 6500.0, 0.4f, 7u));
    const auto without = played (in, nullptr, 2);
    const auto extra = minus (played (in, [] (Plugin& plugin) { plugin.set (ParamIDs::dblOn, 1.0f); }, 2), without);

    // The "s" itself, 12 ms later, at the gain of Quantité 50 % hard left.
    const int length = at (0.4);
    const int delay = measureDelay (without.getReadPointer (0) + latency, extra.getReadPointer (0) + latency,
                                    length + at (0.05), at (0.03));
    CHECK (std::abs (delay - at (0.012)) <= 2);

    const double gainDb = 20.0 * std::log10 (std::pow (0.5, 1.5) * std::sqrt (2.0));
    const double voice = levelDb (without.getReadPointer (0) + latency, length);
    const double copy = levelDb (extra.getReadPointer (0) + latency + at (0.012), length);
    INFO ("le « s » à " << voice << " dB, sa copie à " << copy << " dB");
    CHECK (std::abs (copy - (voice + gainDb)) <= 1.0);
}

TEST_CASE ("Formant : le timbre bouge, la note reste, autotune éteint", "[effets]")
{
    const auto in = withTail (la());
    const double before = harmonicCentroidHz (in.getReadPointer (0) + at (0.4), at (1.0), sampleRate, laHz, 200.0, 4000.0);

    for (const float shift : { 7.0f, -7.0f })
    {
        const auto out = played (in, [shift] (Plugin& plugin)
        {
            plugin.set (ParamIDs::tuneOn, 0.0f);
            plugin.set (ParamIDs::fmtOn, 1.0f);
            plugin.set (ParamIDs::fmtShift, shift);
        });

        const double note = measureFrequency (heard (out, 0.4), at (1.0), sampleRate, laHz);
        const double moved = harmonicCentroidHz (heard (out, 0.4), at (1.0), sampleRate, laHz, 200.0, 4000.0) / before;
        const double asked = std::pow (2.0, shift / 12.0);

        INFO ("décalage " << shift << " : note " << note << " Hz, timbre x" << moved << " pour x" << asked);
        CHECK (std::abs (centsBetween (note, laHz)) <= 2.0);
        CHECK (moved >= 0.88 * asked);
        CHECK (moved <= 1.12 * asked);
    }
}

TEST_CASE ("Formant à 0 allumé : la voix reste la voix", "[effets]")
{
    const auto in = withTail (la());
    const auto out = played (in, [] (Plugin& plugin)
    {
        plugin.set (ParamIDs::tuneOn, 0.0f);
        plugin.set (ParamIDs::fmtOn, 1.0f);
    });

    CHECK (maxDifferenceDb (out, delayed (in, latency), 0, in.getNumSamples()) <= -40.0);
}

TEST_CASE ("Formant allumé en pleine note fausse, autotune éteint : à aucun moment la note ne bouge", "[effets]")
{
    const auto in = withTail (la (1.6, -40.0));
    const double sungHz = laHz * cents (-40.0);

    Plugin plugin;
    plugin.set (ParamIDs::tuneOn, 0.0f);
    plugin.set (ParamIDs::fmtShift, 5.0f);

    const auto out = plugin.play (in, { 64 }, [&plugin] (int block)
    {
        if (block == at (0.5) / 64)
            plugin.set (ParamIDs::fmtOn, 1.0f);

        if (block == at (1.0) / 64)
            plugin.set (ParamIDs::fmtOn, 0.0f);
    });

    // The autotune is off: what it would have done must never be heard,
    // not even while the engine takes the voice over or hands it back.
    double furthest = 0.0;

    for (const double hz : trackFrequency (heard (out, 0.2), at (1.3), sampleRate, sungHz, 2048, 256))
        furthest = juce::jmax (furthest, std::abs (centsBetween (hz, sungHz)));

    INFO ("écart le plus grand : " << furthest << " cents");
    CHECK (furthest <= 10.0);

    // In between, the timbre did move.
    const double before = harmonicCentroidHz (in.getReadPointer (0) + at (0.65), at (0.25), sampleRate, sungHz, 200.0, 4000.0);
    const double during = harmonicCentroidHz (heard (out, 0.65), at (0.25), sampleRate, sungHz, 200.0, 4000.0);
    CHECK (during >= 1.15 * before);

    // Before and after: the sound as it went in, bit for bit.
    CHECK (sameAsItWentIn (out, in, 0.0, 0.4));
    CHECK (sameAsItWentIn (out, in, 1.15, 1.6));
    CHECK (plugin.processor.getSignalPath().getLateGrainCount() == 0);
}

TEST_CASE ("Formant allumé, l'autotune qui bascule fait glisser la note au lieu de sauter", "[effets]")
{
    const auto in = withTail (la (1.6, -40.0));
    const double sungHz = laHz * cents (-40.0);

    const Setup formant = [] (Plugin& plugin)
    {
        plugin.set (ParamIDs::fmtOn, 1.0f);
        plugin.set (ParamIDs::fmtShift, 5.0f);
        plugin.set (ParamIDs::tuneSpeed, 100.0f);
        plugin.set (ParamIDs::tuneHuman, 0.0f);
    };

    // The steepest the wave gets with the autotune on all along.
    const float usual = largestJump (played (in, formant));

    Plugin plugin;
    formant (plugin);
    plugin.set (ParamIDs::tuneOn, 0.0f);
    const auto out = plugin.play (in, { 64 }, [&plugin] (int block)
    {
        if (block == at (0.5) / 64)
            plugin.set (ParamIDs::tuneOn, 1.0f);
    });

    const double before = measureFrequency (heard (out, 0.15), at (0.25), sampleRate, sungHz);
    const double after = measureFrequency (heard (out, 0.9), at (0.6), sampleRate, laHz);
    INFO ("avant " << before << " Hz, après " << after << " Hz ; plus grand saut " << largestJump (out) << " pour "
                   << usual << " d'habitude");
    CHECK (std::abs (centsBetween (before, sungHz)) <= 5.0);
    CHECK (std::abs (centsBetween (after, laHz)) <= 5.0);
    CHECK (largestJump (out) <= 1.5f * usual);
}

TEST_CASE ("entrée en opposition de phase : les voix en plus se taisent, la voix ressort intacte", "[effets]")
{
    const auto voice = la();
    juce::AudioBuffer<float> opposed (2, voice.getNumSamples());
    opposed.copyFrom (0, 0, voice, 0, 0, voice.getNumSamples());
    opposed.copyFrom (1, 0, voice, 0, 0, voice.getNumSamples());
    opposed.applyGain (1, 0, voice.getNumSamples(), -1.0f);
    const auto in = withTail (opposed);

    const auto out = played (in, [] (Plugin& plugin)
    {
        plugin.set (ParamIDs::tuneOn, 0.0f);
        plugin.set (ParamIDs::harmOn, 1.0f);
        plugin.set (ParamIDs::harm3Lvl, 100.0f);
        plugin.set (ParamIDs::dblOn, 1.0f);
        plugin.set (ParamIDs::dblAmount, 100.0f);
    }, 2);

    CHECK (sameAsItWentIn (out, in, 0.0, 1.5));
    CHECK (silentFrom (out, at (1.5) + latency));
}

TEST_CASE ("des réglages bousculés ne font pas de clic", "[effets]")
{
    const auto in = withTail (excerpt (tuneInAMinor(), 3.0));

    // The steepest the wave gets when nothing moves: every voice at its
    // loudest and highest, the timbre at its brightest.
    const float steepest = largestJump (played (in, [] (Plugin& plugin)
    {
        plugin.allThreeOn();
        plugin.set (ParamIDs::fmtShift, 12.0f);
        plugin.set (ParamIDs::dblAmount, 100.0f);

        for (const char* id : { ParamIDs::harm1Int, ParamIDs::harm2Int, ParamIDs::harm3Int })
            plugin.set (id, 9.0f);

        for (const char* id : { ParamIDs::harm1Lvl, ParamIDs::harm2Lvl, ParamIDs::harm3Lvl })
            plugin.set (id, 100.0f);
    }));

    Plugin plugin;
    juce::Random random (20261208);

    const auto out = plugin.play (in, { 64 }, [&plugin, &random] (int block)
    {
        for (const char* id : elevenSettings)
        {
            const auto range = findParam (plugin.processor, id).getNormalisableRange();
            plugin.set (id, range.convertFrom0to1 (random.nextFloat()));
        }

        // Each switch flipped every 100 ms, not all at the same moment.
        const int blocksPerFlip = at (0.1) / 64;
        plugin.set (ParamIDs::harmOn, ((block / blocksPerFlip) % 2) == 0 ? 1.0f : 0.0f);
        plugin.set (ParamIDs::dblOn, (((block + 25) / blocksPerFlip) % 2) == 0 ? 1.0f : 0.0f);
        plugin.set (ParamIDs::fmtOn, (((block + 50) / blocksPerFlip) % 2) == 0 ? 1.0f : 0.0f);
        plugin.set (ParamIDs::tuneOn, (((block + 10) / (3 * blocksPerFlip)) % 2) == 0 ? 1.0f : 0.0f);
    });

    INFO ("plus grand saut : " << largestJump (out) << ", sans rien bouger : " << steepest);
    CHECK (allFinite (out));
    CHECK (largestJump (out) <= 1.5f * steepest);
    CHECK (plugin.processor.getSignalPath().getLateGrainCount() == 0);
}

TEST_CASE ("reset en pleine note : rien de l'ancien son ne ressort", "[effets]")
{
    juce::AudioBuffer<float> silence (1, at (0.5));
    silence.clear();
    const auto vowel = withTail (la (1.0));

    Plugin plugin (1, 2);
    plugin.allThreeOn();
    plugin.play (excerpt (la (1.0), 0.7));
    plugin.processor.reset();

    const auto quiet = plugin.play (silence);
    CHECK (silentFrom (quiet, 0));

    // Then the vowel alone: as a plugin just switched on plays it.
    const auto after = plugin.play (vowel);

    Plugin cold (1, 2);
    cold.allThreeOn();
    cold.play (silence);
    const auto fresh = cold.play (vowel);

    CHECK (identical (after, 0, fresh, 0));
    CHECK (identical (after, 1, fresh, 1));
}

TEST_CASE ("après la voix, le silence est un vrai silence", "[effets]")
{
    const auto in = withTail (la (1.0), 0.6);
    const auto out = played (in, [] (Plugin& plugin) { plugin.allThreeOn(); }, 2);

    CHECK (silentFrom (out, at (1.0) + at (0.3)));
    CHECK_FALSE (silentFrom (out, at (1.0) + at (0.15)));
}

TEST_CASE ("la queue annoncée couvre les copies du doubleur", "[effets]")
{
    // What a host asks before it stops feeding a plugin at the end of a clip
    // or of an export: how long the sound goes on after the last input.
    const int finDeLaNote = at (0.5);
    const auto in = withTail (la (0.5), 0.5);

    Plugin plugin (1, 2);
    plugin.set (ParamIDs::dblOn, 1.0f);
    plugin.set (ParamIDs::dblAmount, 100.0f);
    plugin.set (ParamIDs::dblDetune, 20.0f);
    plugin.set (ParamIDs::dblWidth, 100.0f);
    const auto out = plugin.play (in);

    const float floor = juce::Decibels::decibelsToGain (-90.0f);
    int dernier = -1;

    for (int ch = 0; ch < out.getNumChannels(); ++ch)
        for (int i = 0; i < out.getNumSamples(); ++i)
            if (std::abs (out.getSample (ch, i)) > floor)
                dernier = juce::jmax (dernier, i);

    const double queue = plugin.processor.getTailLengthSeconds();
    INFO ("fin de la note " << finDeLaNote << ", dernier son " << dernier << " soit "
          << (dernier - finDeLaNote - plugin.latency) * 1000.0 / sampleRate << " ms après le retard ; queue annoncée "
          << queue << " s");
    REQUIRE (dernier > finDeLaNote + plugin.latency);
    CHECK (queue > 0.0);
    CHECK (dernier <= finDeLaNote + plugin.latency + (int) std::ceil (queue * sampleRate));
}

TEST_CASE ("le résultat ne dépend pas de la taille des blocs, les trois effets allumés", "[effets]")
{
    const auto in = withTail (excerpt (tuneInAMinor(), 1.5));

    const auto with = [&in] (int blockSize)
    {
        Plugin plugin (1, 2, sampleRate, blockSize);
        plugin.allThreeOn();
        return plugin.play (in, { blockSize });
    };

    const auto reference = with (480);

    for (const int blockSize : { 1, 7, 64, 4096 })
    {
        INFO ("blocs de " << blockSize);
        const auto out = with (blockSize);
        CHECK (identical (out, 0, reference, 0));
        CHECK (identical (out, 1, reference, 1));
    }
}

TEST_CASE ("à toutes les fréquences d'échantillonnage", "[effets]")
{
    for (const double rate : { 44100.0, 96000.0, 192000.0 })
    {
        INFO ("fréquence " << rate);
        const auto in = withTail (la (1.2, 0.0, rate), 0.4, rate);
        const int delay = timing::pluginLatencySamples (rate);
        const int from = delay + at (0.4, rate), length = at (0.7, rate);

        const auto playedAt = [&in, rate] (const Setup& setup, int& lateGrains)
        {
            Plugin plugin (1, 1, rate);

            if (setup != nullptr)
                setup (plugin);

            const auto out = plugin.play (in);
            lateGrains += plugin.processor.getSignalPath().getLateGrainCount();
            return out;
        };

        int lateGrains = 0;
        const auto without = playedAt (nullptr, lateGrains);
        const auto extra = minus (playedAt (onlyTheThird, lateGrains), without);
        const double third = measureFrequency (extra.getReadPointer (0) + from, length, rate, doHz);
        CHECK (std::abs (centsBetween (third, doHz)) <= 3.0);

        const auto bright = playedAt ([] (Plugin& plugin)
        {
            plugin.set (ParamIDs::fmtOn, 1.0f);
            plugin.set (ParamIDs::fmtShift, 7.0f);
        }, lateGrains);
        const double note = measureFrequency (bright.getReadPointer (0) + from, length, rate, laHz);
        CHECK (std::abs (centsBetween (note, laHz)) <= 3.0);

        const double before = harmonicCentroidHz (in.getReadPointer (0) + at (0.4, rate), length, rate, laHz, 200.0, 4000.0);
        const double after = harmonicCentroidHz (bright.getReadPointer (0) + from, length, rate, laHz, 200.0, 4000.0);
        CHECK (after >= 1.3 * before);
        CHECK (lateGrains == 0);
    }
}

TEST_CASE ("un réglage agit en face du son", "[effets]")
{
    const auto in = withTail (la (1.6));
    const auto without = played (in, nullptr);

    Plugin plugin;
    plugin.set (ParamIDs::harm1Lvl, 100.0f);
    const auto with = plugin.play (in, { 64 }, [&plugin] (int block)
    {
        if (block == at (0.5) / 64)
            plugin.set (ParamIDs::harmOn, 1.0f);
    });
    const auto extra = minus (with, without);

    // The harmonies come in with the sound of the moment they were switched on.
    const int first = firstSound (extra);
    INFO ("premières harmonies à " << first << " échantillons, pour un son sorti à " << at (0.5) + latency);
    REQUIRE (first >= 0);
    CHECK (std::abs (first - (at (0.5) + latency)) <= at (0.05));

    const double soon = levelDb (extra.getReadPointer (0) + at (0.5) + latency + at (0.06), at (0.2));
    const double settled = levelDb (extra.getReadPointer (0) + at (1.1) + latency, at (0.2));
    CHECK (std::abs (soon - settled) <= 2.0);
}

TEST_CASE ("le retard est le même, effets allumés", "[effets]")
{
    const auto delayOf = [] (const juce::AudioBuffer<float>& sound, bool voicesToo)
    {
        const auto in = withTail (sound);
        Plugin plugin;
        plugin.set (ParamIDs::tuneOn, 0.0f);
        plugin.set (ParamIDs::fmtOn, 1.0f); // at 0: the voice goes through the engine and stays itself
        plugin.set (ParamIDs::harmOn, voicesToo ? 1.0f : 0.0f);
        plugin.set (ParamIDs::dblOn, voicesToo ? 1.0f : 0.0f);
        const auto out = plugin.play (in);

        CHECK (plugin.processor.getLatencySamples() == latency);
        return measureDelay (in.getReadPointer (0), out.getReadPointer (0), sound.getNumSamples(), latency + 2000);
    };

    // A noise never repeats: where the voice itself comes out is plain,
    // even under its two doubles.
    auto noise = makeNoise (1, at (1.0), 5u);
    noise.applyGain (0.25f);
    CHECK (delayOf (noise, true) == latency);

    // A note looks like itself one cycle later, and like its doubles: the
    // voice itself is measured without them.
    CHECK (delayOf (la (1.0), false) == latency);
    delayOf (la (1.0), true);
}

TEST_CASE ("aucune allocation de mémoire, les trois effets allumés", "[effets]")
{
    const auto in = excerpt (tuneInAMinor(), 3.0);
    constexpr int blockSize = 256;

    Plugin plugin (1, 2, sampleRate, blockSize);
    plugin.allThreeOn();
    plugin.set (ParamIDs::harm3Lvl, 100.0f);

    juce::MidiBuffer midi;
    int allocations = 0;

    for (int position = 0; position + blockSize <= in.getNumSamples(); position += blockSize)
    {
        juce::AudioBuffer<float> block (2, blockSize);
        block.clear();
        block.copyFrom (0, 0, in, 0, position, blockSize);

        const AllocationGuard guard;
        plugin.processor.processBlock (block, midi);
        allocations += guard.getCount();
    }

    CHECK (allocations == 0);
}

TEST_CASE ("les trois effets coûtent moins que le reste du plugin, et moins du double à leur plus cher", "[effets][cout]")
{
    const auto in = excerpt (tuneInAMinor(), 5.0);

    enum class Effects { off, usual, dearest };

    const auto timeOf = [&in] (Effects effects)
    {
        Plugin plugin (1, 2);

        // The rest of the plugin as it ships: everything else switched on.
        for (const auto cleaner : { Cleaner::antiPop, Cleaner::breaths, Cleaner::mouth })
            plugin.processor.setCleanerOn (cleaner, true);

        plugin.set (ParamIDs::deessOn, 1.0f);

        if (effects != Effects::off)
        {
            plugin.allThreeOn();

            for (const char* level : { ParamIDs::harm1Lvl, ParamIDs::harm2Lvl, ParamIDs::harm3Lvl })
                plugin.set (level, 100.0f);
        }

        if (effects == Effects::dearest)
        {
            // The timbre an octave darker: every grain twice as long. The
            // three harmonies an octave up: twice as many grains each.
            plugin.set (ParamIDs::fmtShift, -12.0f);

            for (const char* interval : { ParamIDs::harm1Int, ParamIDs::harm2Int, ParamIDs::harm3Int })
                plugin.set (interval, (float) (int) scales::Interval::octaveUp);
        }

        const double start = juce::Time::getMillisecondCounterHiRes();
        plugin.play (in);
        return juce::Time::getMillisecondCounterHiRes() - start;
    };

    // Best of five, turn and turn about: the machine has other things to do.
    double without = 1.0e9, usual = 1.0e9, dearest = 1.0e9;

    for (int attempt = 0; attempt < 5; ++attempt)
    {
        without = juce::jmin (without, timeOf (Effects::off));
        usual = juce::jmin (usual, timeOf (Effects::usual));
        dearest = juce::jmin (dearest, timeOf (Effects::dearest));
    }

    WARN ("coût des trois effets : " << juce::String (usual - without, 1) << " ms, et " << juce::String (dearest - without, 1)
          << " ms au plus cher (Formant à -12, harmonies à l'octave du dessus), pour " << juce::String (without, 1)
          << " ms sans eux (" << juce::String (in.getNumSamples() / sampleRate, 1) << " s de son)");

   #if defined (NDEBUG)
    // Less than the rest of the plugin. At their dearest the effects also cost
    // less than the rest where its analysis is slow, but that rest is three
    // times cheaper on a Mac, and they are 1.3 times it there: less than twice.
    CHECK (usual < 2.0 * without);
    CHECK (dearest < 3.0 * without);
   #endif
}

TEST_CASE ("bypass de l'hôte : les trois effets se taisent", "[effets]")
{
    const auto in = withTail (la());
    constexpr int blockSize = 480;

    Plugin plugin (1, 2);
    plugin.allThreeOn();

    juce::AudioBuffer<float> out (2, in.getNumSamples());
    juce::MidiBuffer midi;

    for (int position = 0; position + blockSize <= in.getNumSamples(); position += blockSize)
    {
        juce::AudioBuffer<float> block (2, blockSize);
        block.clear();
        block.copyFrom (0, 0, in, 0, position, blockSize);
        plugin.processor.processBlockBypassed (block, midi);

        for (int ch = 0; ch < 2; ++ch)
            out.copyFrom (ch, position, block, ch, 0, blockSize);
    }

    const int whole = (in.getNumSamples() / blockSize) * blockSize;

    for (int ch = 0; ch < 2; ++ch)
    {
        bool same = true;

        for (int i = 0; i < whole; ++i)
            same = same && juce::exactlyEqual (out.getSample (ch, i), i >= latency ? in.getSample (0, i - latency) : 0.0f);

        CHECK (same);
    }
}
