#include "PluginProcessor.h"
#include "TestHelpers.h"
#include "dsp/Timing.h"
#include "params/ParamIDs.h"
#include "scan/Engine.h"
#include "support/AllocationGuard.h"
#include "support/FakeHost.h"
#include "support/Measure.h"
#include "support/OrdersBench.h"
#include "support/ScanBench.h"
#include "support/Take.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <functional>
#include <thread>
#include <vector>

using Catch::Approx;
using namespace testing;

// Replaying in the plugin: a take that was scanned is played again, in a
// plugin that has just been opened and knows nothing but the scan. The
// cleaners do what the scan remembers - and what the Live would have done
// had it heard the take before.

namespace
{
using Mode = LaVoixProcessor::Mode;
using Cleaner = LaVoixProcessor::Cleaner;
using scan::Status;

constexpr double sampleRate = 48000.0;
constexpr int window = 480; // 10 ms

std::int64_t at (double seconds, double rate = sampleRate)
{
    return (std::int64_t) std::llround (seconds * rate);
}

int latencyAt (double rate = sampleRate)
{
    return timing::pluginLatencySamples (rate);
}

Play whole (const juce::AudioBuffer<float>& song)
{
    return { 0, song.getNumSamples() };
}

/** Three other notes where the take sings. */
juce::AudioBuffer<float> otherSong()
{
    auto other = quiet (Take::length + 0.3);
    addRoom (other, -80.0f, 5);
    mixIn (other, heldNote (64.0, 2.5), 0.4, sampleRate);
    mixIn (other, heldNote (55.0, 2.5), 3.2, sampleRate);
    mixIn (other, heldNote (67.0, 2.5), 6.0, sampleRate);
    return other;
}

/** Where the cleaners' knobs are, in percent. */
struct Knobs
{
    float popAmount = 100.0f, breathAmount = 100.0f, breathSensitivity = 50.0f, mouthSensitivity = 50.0f;
};

/** The plugin in a host, autotune and de-esser off: what changes the sound
    is the cleaners alone. Every order the scan gives them is counted on
    its way. */
struct Plugin
{
    explicit Plugin (const Knobs& knobs = {}, double rate = sampleRate, int channels = 1, int largestBlock = 512)
    {
        REQUIRE (prepare (processor, channels, channels, rate, largestBlock));
        processor.setPlayHead (&host);
        set (knobs);
        told.onwards = &processor.getSignalPath().getOrders();
        engine().setOrders (&told);
    }

    void set (const Knobs& knobs)
    {
        setParam (processor, ParamIDs::deessOn, 0.0f);
        setParam (processor, ParamIDs::tuneOn, 0.0f);
        setParam (processor, ParamIDs::popAmount, knobs.popAmount);
        setParam (processor, ParamIDs::breathAmount, knobs.breathAmount);
        setParam (processor, ParamIDs::mouthSens, knobs.mouthSensitivity);
        processor.setBreathSensitivity (knobs.breathSensitivity);
    }

    /** Opens a project, then puts the knobs where the test wants them. */
    void open (const juce::MemoryBlock& project, const Knobs& knobs = {})
    {
        processor.setStateInformation (project.getData(), (int) project.getSize());
        set (knobs);
    }

    scan::Engine& engine() { return processor.getScanEngine(); }

    FakeHost host;
    LaVoixProcessor processor;
    CountedOrders told;
};

/** What the test does to the plugin before each block of 512 is handed
    over; `seconds`: where that block begins in the song. */
using Moves = std::function<void (Plugin&, double seconds)>;

juce::AudioBuffer<float> playWith (Plugin& plugin, const juce::AudioBuffer<float>& song, Play stretch, const Moves& moves)
{
    const double rate = plugin.processor.getSampleRate();

    return play (plugin.processor, plugin.host, song, stretch, { 512 }, [&] (int block)
    {
        if (moves != nullptr)
            moves (plugin, (double) (stretch.from + 512 * (std::int64_t) block) / rate);
    });
}

/** The Live that has learnt: a plugin in Live mode hears the song once,
    then again. What came out the second time. */
juce::AudioBuffer<float> liveLearnt (const juce::AudioBuffer<float>& song, const Knobs& knobs = {}, const Moves& moves = nullptr,
                                     double rate = sampleRate, int channels = 1)
{
    Plugin plugin (knobs, rate, channels);
    play (plugin.processor, plugin.host, song, whole (song));
    idle (plugin.processor, plugin.host, 0.3);
    return playWith (plugin, song, whole (song), moves);
}

/** The project of a plugin that has heard the song once, then scanned all of it. */
juce::MemoryBlock scannedProject (const juce::AudioBuffer<float>& song, const Knobs& knobs = {}, double rate = sampleRate,
                                  int channels = 1)
{
    Plugin plugin (knobs, rate, channels);
    play (plugin.processor, plugin.host, song, whole (song));
    idle (plugin.processor, plugin.host, 0.3);
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, song, whole (song)));
    REQUIRE (plugin.engine().getScan()->getPassages().size() == 1);
    REQUIRE (plugin.told.saidNothing()); // not a thing was replayed on the way

    juce::MemoryBlock project;
    plugin.processor.getStateInformation (project);
    return project;
}

struct Learnt
{
    juce::AudioBuffer<float> live; // what the Live that has learnt gives
    juce::MemoryBlock project;     // Scan mode, the take scanned
};

const Take& theTake()
{
    static const Take take = makeTake();
    return take;
}

/** The take of the bench, the Quantités all the way up. */
const Learnt& learnt()
{
    static const Learnt known { liveLearnt (theTake().sound), scannedProject (theTake().sound) };
    return known;
}

//==============================================================================
// Measures. `startedAt`: where in the song the reading began; what comes
// out answers what went in `delay` samples earlier.

const float* outFrom (const juce::AudioBuffer<float>& out, std::int64_t position, std::int64_t startedAt, int delay, int length,
                      int channel = 0)
{
    const auto index = position - startedAt + delay;
    REQUIRE (index >= 0);
    REQUIRE (index + length <= out.getNumSamples());
    return out.getReadPointer (channel, (int) index);
}

double levelOf (const juce::AudioBuffer<float>& out, double from, double to, std::int64_t startedAt = 0, int delay = latencyAt())
{
    const int length = (int) (at (to) - at (from));
    return levelDb (outFrom (out, at (from), startedAt, delay, length), length);
}

double bandOf (const juce::AudioBuffer<float>& out, double from, double to, double lowHz, double highHz,
               std::int64_t startedAt = 0, int delay = latencyAt())
{
    const int length = (int) (at (to) - at (from));
    return bandLevelDb (outFrom (out, at (from), startedAt, delay, length), length, sampleRate, lowHz, highHz);
}

double peakOf (const juce::AudioBuffer<float>& out, double from, double to, std::int64_t startedAt = 0, int delay = latencyAt())
{
    const int length = (int) (at (to) - at (from));
    const float* samples = outFrom (out, at (from), startedAt, delay, length);
    float peak = 0.0f;

    for (int i = 0; i < length; ++i)
        peak = juce::jmax (peak, std::abs (samples[i]));

    return juce::Decibels::gainToDecibels ((double) peak, -200.0);
}

/** The same measures on the song itself. */
double levelIn (const juce::AudioBuffer<float>& song, double from, double to) { return levelOf (song, from, to, 0, 0); }
double peakIn (const juce::AudioBuffer<float>& song, double from, double to) { return peakOf (song, from, to, 0, 0); }

double bandIn (const juce::AudioBuffer<float>& song, double from, double to, double lowHz, double highHz)
{
    return bandOf (song, from, to, lowHz, highHz, 0, 0);
}

// The noises of the take, away from their edges.
constexpr double breathFrom = Take::breathAt + 0.03, breathTo = Take::breathAt + Take::breathLength - 0.03;
constexpr double popFrom = Take::popAt, popTo = Take::popAt + Take::popLength;
constexpr double clicksAt[] = { Take::clickOnNoteAt, Take::clickAloneAt };
constexpr double aroundClick = 0.002;

/** How much of the breath is gone, in dB. */
double breathRemoved (const juce::AudioBuffer<float>& song, const juce::AudioBuffer<float>& out, std::int64_t startedAt = 0)
{
    return levelIn (song, breathFrom, breathTo) - levelOf (out, breathFrom, breathTo, startedAt);
}

/** The largest difference of level between two readings over the same
    stretch of the song, 10 ms window by window, in dB; and where. */
struct Gap
{
    double db = 0.0, atSeconds = 0.0;
};

Gap largestGap (const juce::AudioBuffer<float>& a, std::int64_t aStartedAt, const juce::AudioBuffer<float>& b,
                std::int64_t bStartedAt, std::int64_t from, std::int64_t to)
{
    Gap largest;

    for (auto start = from; start + window <= to; start += window)
    {
        const double inA = levelDb (outFrom (a, start, aStartedAt, latencyAt(), window), window);
        const double inB = levelDb (outFrom (b, start, bStartedAt, latencyAt(), window), window);

        if (std::abs (inA - inB) > largest.db)
            largest = { std::abs (inA - inB), (double) start / sampleRate };
    }

    return largest;
}

/** The largest step, in dB, that the gain applied to the song takes from
    one sample to the next - read where the song is loud enough for a gain
    to be read, and where gains are all that is applied. */
double largestGainStepDb (const juce::AudioBuffer<float>& song, const juce::AudioBuffer<float>& out, double from, double to,
                          std::int64_t startedAt = 0)
{
    const int length = (int) (at (to) - at (from));
    const float* in = song.getReadPointer (0, (int) at (from));
    const float* after = outFrom (out, at (from), startedAt, latencyAt(), length);
    double largest = 0.0, before = 0.0;
    bool hasBefore = false;

    for (int i = 0; i < length; ++i)
    {
        if (std::abs (in[i]) < 1.0e-3f)
        {
            hasBefore = false;
            continue;
        }

        const double gainDb = juce::Decibels::gainToDecibels (std::abs ((double) after[i] / (double) in[i]), -120.0);

        if (hasBefore)
            largest = std::max (largest, std::abs (gainDb - before));

        before = gainDb;
        hasBefore = true;
    }

    return largest;
}

/** The largest jump, from one sample to the next, of what was taken out of the song. */
double largestRemovedJump (const juce::AudioBuffer<float>& song, const juce::AudioBuffer<float>& out, double from, double to)
{
    const int length = (int) (at (to) - at (from));
    const float* in = song.getReadPointer (0, (int) at (from));
    const float* after = outFrom (out, at (from), 0, latencyAt(), length);
    double largest = 0.0;

    for (int i = 1; i < length; ++i)
        largest = std::max (largest, std::abs (((double) in[i] - after[i]) - ((double) in[i - 1] - after[i - 1])));

    return largest;
}

double largestJump (const juce::AudioBuffer<float>& sound, std::int64_t from, std::int64_t to)
{
    double largest = 0.0;

    for (auto i = juce::jmax (std::int64_t (1), from); i < juce::jmin (to, (std::int64_t) sound.getNumSamples()); ++i)
        largest = std::max (largest, (double) std::abs (sound.getSample (0, (int) i) - sound.getSample (0, (int) i - 1)));

    return largest;
}

bool allFinite (const juce::AudioBuffer<float>& sound)
{
    for (int ch = 0; ch < sound.getNumChannels(); ++ch)
        for (int i = 0; i < sound.getNumSamples(); ++i)
            if (! std::isfinite (sound.getSample (ch, i)))
                return false;

    return true;
}

/** True where `out` is, sample for sample, the song 0.2 s earlier. */
bool sameAsItWentIn (const juce::AudioBuffer<float>& out, const juce::AudioBuffer<float>& song, double from, double to)
{
    for (auto i = at (from); i < at (to); ++i)
        if (! juce::exactlyEqual (out.getSample (0, (int) i + latencyAt()), song.getSample (0, (int) i)))
            return false;

    return true;
}

/** The song played at another sample rate: the same seconds, other samples. */
juce::AudioBuffer<float> atRate (const juce::AudioBuffer<float>& song, double rate)
{
    juce::AudioBuffer<float> result (1, (int) std::llround ((double) song.getNumSamples() * rate / sampleRate));
    result.clear();

    juce::AudioBuffer<float> padded (1, song.getNumSamples() + 64);
    padded.clear();
    padded.copyFrom (0, 0, song, 0, 0, song.getNumSamples());

    juce::LagrangeInterpolator interpolator;
    interpolator.process (sampleRate / rate, padded.getReadPointer (0), result.getWritePointer (0), result.getNumSamples());
    return result;
}
} // namespace

//==============================================================================
TEST_CASE ("en Scan, les mêmes bruits partent qu'en Live appris, à 1 dB près", "[replay]")
{
    const auto& take = theTake();
    const auto& known = learnt();

    Plugin fresh;
    fresh.open (known.project);
    REQUIRE (fresh.processor.getMode() == Mode::scan);
    const auto out = play (fresh.processor, fresh.host, take.sound, whole (take.sound));

    // The scan did the work: it told the cleaners of all three kinds.
    CHECK (fresh.engine().getStatus() == Status::recognised);
    CHECK (fresh.told.pops > 200);
    CHECK (fresh.told.clicks >= 2);
    CHECK (fresh.told.breaths > 5000);
    CHECK (fresh.told.hisses == 1);

    // The breath: gone, and as much as in Live.
    CHECK (breathRemoved (take.sound, known.live) > 30.0);
    CHECK (levelOf (out, breathFrom, breathTo) == Approx (levelOf (known.live, breathFrom, breathTo)).margin (1.0));

    // The clicks: their peak, and the band they live in.
    for (const double click : clicksAt)
    {
        INFO ("clic à " << click << " s");
        const double from = click - aroundClick, to = click + Take::clickLength + aroundClick;
        CHECK (bandIn (take.sound, from, to, 2000.0, 9000.0) - bandOf (known.live, from, to, 2000.0, 9000.0) > 12.0);
        CHECK (peakOf (out, from, to) == Approx (peakOf (known.live, from, to)).margin (1.0));
        CHECK (bandOf (out, from, to, 2000.0, 9000.0) == Approx (bandOf (known.live, from, to, 2000.0, 9000.0)).margin (1.0));
    }

    // The pop: its low end.
    CHECK (bandIn (take.sound, popFrom, popTo, 30.0, 150.0) - bandOf (known.live, popFrom, popTo, 30.0, 150.0) > 12.0);
    CHECK (bandOf (out, popFrom, popTo, 30.0, 150.0) == Approx (bandOf (known.live, popFrom, popTo, 30.0, 150.0)).margin (1.0));
}

TEST_CASE ("les consonnes sont protégées comme en Live", "[replay]")
{
    const auto& take = theTake();
    const auto& known = learnt();

    Plugin fresh;
    fresh.open (known.project);
    const auto out = play (fresh.processor, fresh.host, take.sound, whole (take.sound));

    // The words were under the scan's say, all of them...
    CHECK (fresh.told.claimed > at (Take::length - 0.5));

    // ...and came out as they went in: a tenth of a second at a time, from
    // the first note to the last.
    double worst = 0.0, worstInLive = 0.0;

    for (double from = 0.50; from + 0.1 <= 6.20 + 1.0e-9; from += 0.1)
    {
        const double in = levelIn (take.sound, from, from + 0.1);
        worst = std::max (worst, std::abs (levelOf (out, from, from + 0.1) - in));
        worstInLive = std::max (worstInLive, std::abs (levelOf (known.live, from, from + 0.1) - in));
    }

    INFO ("écart le plus grand : " << worst << " dB en Scan, " << worstInLive << " dB en Live appris");
    CHECK (worst <= 0.1);
}

TEST_CASE ("la respiration d'avant le premier mot descend de 40 dB au moins à Quantité 100 %", "[replay]")
{
    const auto take = Take::withLeadingBreath (-80.0f);
    const auto project = scannedProject (take.sound);
    const double from = Take::leadingBreathAt + 0.03, to = Take::leadingBreathAt + Take::breathLength - 0.03;
    const double in = levelIn (take.sound, from, to);

    Plugin fresh;
    fresh.open (project);
    const auto out = play (fresh.processor, fresh.host, take.sound, whole (take.sound));
    CHECK (in - levelOf (out, from, to) >= 40.0);

    // The Live cannot: when the breath comes, it has not heard the voice yet.
    Plugin inLive;
    const auto outInLive = play (inLive.processor, inLive.host, take.sound, whole (take.sound));
    CHECK (in - levelOf (outInLive, from, to) < 6.0);
}

TEST_CASE ("un bruit de fond présent dès le début n'est pas baissé", "[replay]")
{
    const auto take = Take::withLeadingBreath (-60.0f);
    const auto project = scannedProject (take.sound);

    Plugin fresh;
    fresh.open (project);
    const auto out = play (fresh.processor, fresh.host, take.sound, whole (take.sound));
    REQUIRE (fresh.told.breaths > 5000);

    // The first second: the room before the breath, and between it and the first word.
    CHECK (levelOf (out, 0.02, 0.27) == Approx (levelIn (take.sound, 0.02, 0.27)).margin (0.5));
    CHECK (levelOf (out, 0.75, 0.88) == Approx (levelIn (take.sound, 0.75, 0.88)).margin (0.5));

    // The breath goes down towards the room, as far as it does in the Live
    // that has learnt.
    const double from = Take::leadingBreathAt + 0.03, to = Take::leadingBreathAt + Take::breathLength - 0.03;
    const auto live = liveLearnt (take.sound);
    CHECK (levelOf (out, from, to) < levelIn (take.sound, from, to) - 10.0);
    CHECK (levelOf (out, from, to) == Approx (levelOf (live, from, to)).margin (1.0));
}

TEST_CASE ("d'où qu'on parte, le même son dès le premier échantillon", "[replay]")
{
    const auto& take = theTake();
    const auto& known = learnt();
    const std::int64_t end = at (Take::length);

    const auto readFrom = [&] (double seconds)
    {
        Plugin fresh;
        fresh.open (known.project);
        return play (fresh.processor, fresh.host, take.sound, { at (seconds), take.sound.getNumSamples() });
    };

    const auto early = readFrom (2.000);

    // In the middle of a word, off every grid; then a moment before the breath.
    for (const double start : { 3.3712, 6.6212 })
    {
        const auto late = readFrom (start);
        const auto gap = largestGap (early, at (2.000), late, at (start), at (start), end);
        INFO ("lecture lancée à " << start << " s : " << gap.db << " dB d'écart à " << gap.atSeconds << " s");
        CHECK (gap.db <= 0.1);

        // The breath went, in the one as in the other.
        CHECK (breathRemoved (take.sound, late, at (start)) > 30.0);
    }
}

TEST_CASE ("un rendu hors temps réel donne le même son que la lecture", "[replay]")
{
    const auto& take = theTake();
    const auto& known = learnt();

    Plugin heard, rendered;
    heard.open (known.project);
    rendered.open (known.project);
    rendered.processor.setNonRealtime (true);

    const auto forTheEar = play (heard.processor, heard.host, take.sound, whole (take.sound));
    const auto exported = play (rendered.processor, rendered.host, take.sound, whole (take.sound));

    CHECK (identical (forTheEar, 0, exported, 0));
    CHECK (rendered.told.breaths > 5000);
    CHECK (rendered.told.breaths == heard.told.breaths);
    CHECK (breathRemoved (take.sound, exported) > 30.0);

    const auto summary = rendered.engine().getExportSummary();
    CHECK (summary.known);
    CHECK (summary.recognised >= 99);
}

TEST_CASE ("en boucle, chaque tour sonne comme la lecture droite", "[replay]")
{
    const auto& take = theTake();
    const auto& known = learnt();

    // The loop begins in the middle of the breath.
    const Play loop { at (6.9), at (8.0) };
    const std::int64_t turnLength = loop.to - loop.from;

    Plugin straight;
    straight.open (known.project);
    const auto direct = play (straight.processor, straight.host, take.sound, { at (6.0), take.sound.getNumSamples() });

    Plugin looping;
    looping.open (known.project);
    const auto turns = playLoop (looping.processor, looping.host, take.sound, loop, 3, loop.to + at (0.3));

    // The second turn and the third: every 10 ms of them, the first and
    // the last included.
    for (int turn = 1; turn < 3; ++turn)
    {
        const std::int64_t turnStartedAt = loop.from - turn * turnLength;
        const auto gap = largestGap (direct, at (6.0), turns, turnStartedAt, loop.from, loop.to);
        INFO ("tour " << turn + 1 << " : " << gap.db << " dB d'écart à " << gap.atSeconds << " s");
        CHECK (gap.db <= 0.1);

        // What is left of the breath is down from the first 10 ms on.
        CHECK (levelIn (take.sound, 6.9, 6.91) - levelOf (turns, 6.9, 6.91, turnStartedAt) > 30.0);
    }
}

TEST_CASE ("un son qui n'est pas la prise est traité comme en Live, bit pour bit", "[replay]")
{
    const auto& take = theTake();
    const auto& known = learnt();

    struct Case
    {
        const char* name;
        juce::AudioBuffer<float> sound;
    };

    const Case cases[] = { { "une autre prise", otherSong() },
                           { "la prise 50 ms plus tard", moved (take.sound, 2400) },
                           { "un silence", quiet (Take::length + 0.3) } };

    for (const auto& one : cases)
    {
        INFO (one.name);
        Plugin inScan, inLive;
        inScan.open (known.project);
        inLive.open (known.project);
        inLive.processor.setMode (Mode::live);

        const auto fromScan = play (inScan.processor, inScan.host, one.sound, whole (one.sound));
        const auto fromLive = play (inLive.processor, inLive.host, one.sound, whole (one.sound));

        CHECK (identical (fromScan, 0, fromLive, 0));
        CHECK (inLive.told.saidNothing());
        CHECK (inScan.told.pops + inScan.told.clicks + inScan.told.breaths == 0);
    }

    // The take itself is not treated as in Live: it is replayed.
    Plugin inScan;
    inScan.open (known.project);
    play (inScan.processor, inScan.host, take.sound, whole (take.sound));
    CHECK (inScan.told.breaths > 5000);
}

TEST_CASE ("d'un passage reconnu à un passage qui ne l'est plus, pas de saut", "[replay]")
{
    const auto& take = theTake();
    const auto& known = learnt();
    const auto other = otherSong();

    struct Case
    {
        const char* name;
        double from, length;
    };

    // Two seconds of another take in the middle of the words; then another
    // take from the middle of the breath on.
    const Case cases[] = { { "de 4 s à 6 s", 4.0, 2.0 }, { "de 6,9 s à 8 s", 6.9, 1.1 } };

    for (const auto& one : cases)
    {
        INFO (one.name);
        juce::AudioBuffer<float> patched;
        patched.makeCopyOf (take.sound);
        patched.copyFrom (0, (int) at (one.from), other, 0, (int) at (one.from), (int) at (one.length));

        Plugin inScan, inLive;
        inScan.open (known.project);
        inLive.open (known.project);
        inLive.processor.setMode (Mode::live);

        const auto fromScan = play (inScan.processor, inScan.host, patched, whole (patched));
        const auto fromLive = play (inLive.processor, inLive.host, patched, whole (patched));

        // The take was replayed up to the other one, not through it.
        CHECK (inScan.told.claimed > at (one.from - 0.5));
        CHECK (inScan.told.claimed < at (Take::length) - at (one.length));
        CHECK (allFinite (fromScan));

        // What is taken out never jumps more than it does in Live.
        const double inScanJump = largestRemovedJump (patched, fromScan, 0.0, Take::length);
        const double inLiveJump = largestRemovedJump (patched, fromLive, 0.0, Take::length);
        INFO ("saut le plus grand de ce qui est retiré : " << inScanJump << " en Scan, " << inLiveJump << " en Live");
        CHECK (inScanJump <= 2.0 * inLiveJump);

        // Around the place where the say goes back to the Live: the gain glides.
        const double around = largestGainStepDb (patched, fromScan, one.from - 0.3, one.from);
        const double aroundInLive = largestGainStepDb (patched, fromLive, one.from - 0.3, one.from);
        INFO ("plus grand pas du gain avant la bascule : " << around << " dB en Scan, " << aroundInLive << " dB en Live");
        CHECK (around <= 2.0 * aroundInLive + 0.5);
    }
}

TEST_CASE ("la prise plus fort ou moins fort : reconnue, et nettoyée d'autant", "[replay]")
{
    const auto& take = theTake();
    const auto& known = learnt();

    Plugin usual;
    usual.open (known.project);
    const double removedUsually = breathRemoved (take.sound, play (usual.processor, usual.host, take.sound, whole (take.sound)));
    REQUIRE (removedUsually > 30.0);

    for (const float gainDb : { 6.0f, -6.0f })
    {
        INFO (gainDb << " dB");
        juce::AudioBuffer<float> other;
        other.makeCopyOf (take.sound);
        other.applyGain (juce::Decibels::decibelsToGain (gainDb));

        Plugin fresh;
        fresh.open (known.project);
        const auto out = play (fresh.processor, fresh.host, other, whole (other));

        CHECK (fresh.engine().getStatus() == Status::recognised);
        CHECK (fresh.told.breaths > 5000);
        CHECK (breathRemoved (other, out) == Approx (removedUsually).margin (1.0));
    }
}

TEST_CASE ("les réglages changés après le scan agissent sans re-scanner", "[replay]")
{
    const auto& take = theTake();
    const Knobs atScan { 40.0f, 40.0f, 50.0f, 50.0f }, after { 100.0f, 100.0f, 90.0f, 90.0f };

    const auto project = scannedProject (take.sound, atScan);
    const auto live = liveLearnt (take.sound, after);

    Plugin fresh;
    fresh.open (project, after);
    const auto out = play (fresh.processor, fresh.host, take.sound, whole (take.sound));
    REQUIRE (fresh.told.breaths > 5000);

    // As the Live that has learnt does with the knobs where they are now.
    CHECK (breathRemoved (take.sound, out) > 30.0);
    CHECK (levelOf (out, breathFrom, breathTo) == Approx (levelOf (live, breathFrom, breathTo)).margin (1.5));

    for (const double click : clicksAt)
    {
        INFO ("clic à " << click << " s");
        const double from = click - aroundClick, to = click + Take::clickLength + aroundClick;
        CHECK (peakOf (out, from, to) == Approx (peakOf (live, from, to)).margin (1.5));
        CHECK (bandOf (out, from, to, 2000.0, 9000.0) == Approx (bandOf (live, from, to, 2000.0, 9000.0)).margin (1.5));
    }

    CHECK (bandOf (out, popFrom, popTo, 30.0, 150.0) == Approx (bandOf (live, popFrom, popTo, 30.0, 150.0)).margin (1.5));

    // And not as they were when the take was scanned: at 40 %, most of the breath stays.
    Plugin asScanned;
    asScanned.open (project, atScan);
    const auto modest = play (asScanned.processor, asScanned.host, take.sound, whole (take.sound));
    CHECK (breathRemoved (take.sound, modest) < 15.0);
    CHECK (breathRemoved (take.sound, modest) > 2.0);
}

TEST_CASE ("une automation agit en face du son, sans saut", "[replay]")
{
    const auto& take = theTake();
    const auto& known = learnt();

    SECTION ("Sensibilité de la bouche à 0 pile sur le clic isolé : il passe, l'autre part")
    {
        const Moves zeroOnTheClick = [] (Plugin& plugin, double seconds)
        {
            const bool onTheClick = seconds + 512.0 / sampleRate > Take::clickAloneAt - 0.02
                                 && seconds < Take::clickAloneAt + Take::clickLength + 0.02;
            setParam (plugin.processor, ParamIDs::mouthSens, onTheClick ? 0.0f : 50.0f);
        };

        Plugin fresh;
        fresh.open (known.project);
        const auto out = playWith (fresh, take.sound, whole (take.sound), zeroOnTheClick);
        CHECK (fresh.told.clicks >= 1);

        const double alone = Take::clickAloneAt - aroundClick, aloneEnd = Take::clickAloneAt + Take::clickLength + aroundClick;
        CHECK (bandOf (out, alone, aloneEnd, 2000.0, 9000.0) == Approx (bandIn (take.sound, alone, aloneEnd, 2000.0, 9000.0)).margin (1.0));
        CHECK (peakOf (out, alone, aloneEnd) == Approx (peakIn (take.sound, alone, aloneEnd)).margin (0.5));

        const double onNote = Take::clickOnNoteAt - aroundClick, onNoteEnd = Take::clickOnNoteAt + Take::clickLength + aroundClick;
        CHECK (bandOf (out, onNote, onNoteEnd, 2000.0, 9000.0)
               == Approx (bandOf (known.live, onNote, onNoteEnd, 2000.0, 9000.0)).margin (1.0));
    }

    SECTION ("Quantité des respirations qui saute de 20 % à 100 %, puis l'interrupteur coupé")
    {
        const Moves jumpThenOff = [] (Plugin& plugin, double seconds)
        {
            setParam (plugin.processor, ParamIDs::breathAmount, seconds < 6.95 ? 20.0f : 100.0f);
            plugin.processor.setCleanerOn (Cleaner::breaths, seconds < 7.05);
        };

        Plugin fresh;
        fresh.open (known.project);
        const auto out = playWith (fresh, take.sound, whole (take.sound), jumpThenOff);
        REQUIRE (fresh.told.breaths > 5000);

        const auto live = liveLearnt (take.sound, {}, jumpThenOff);

        const double step = largestGainStepDb (take.sound, out, Take::breathAt - 0.05, Take::breathAt + Take::breathLength + 0.05);
        const double stepInLive = largestGainStepDb (take.sound, live, Take::breathAt - 0.05,
                                                     Take::breathAt + Take::breathLength + 0.05);
        INFO ("plus grand pas du gain : " << step << " dB en Scan, " << stepInLive << " dB en Live appris");
        CHECK (step <= 2.0 * stepInLive + 0.5);

        // The automation was heard, and where the Live hears it: 10 ms at
        // a time, the breath is left alone, then goes, then is left alone
        // again, as it does in the Live that has learnt.
        double least = 1000.0, most = 0.0, apart = 0.0;

        for (auto start = at (Take::breathAt + 0.02); start + window <= at (Take::breathAt + Take::breathLength - 0.02);
             start += window)
        {
            const double from = (double) start / sampleRate, to = (double) (start + window) / sampleRate;
            const double in = levelIn (take.sound, from, to);
            const double removed = in - levelOf (out, from, to);
            least = std::min (least, removed);
            most = std::max (most, removed);
            apart = std::max (apart, std::abs (removed - (in - levelOf (live, from, to))));
        }

        INFO ("retiré, par 10 ms : de " << least << " à " << most << " dB ; au plus " << apart << " dB d'écart avec le Live appris");
        CHECK (least < 3.0);
        CHECK (most > 10.0);
        CHECK (apart <= 1.5);
    }
}

TEST_CASE ("Écoute fait entendre ce que le scan retire", "[replay]")
{
    const auto& take = theTake();
    const auto& known = learnt();

    const Moves listen = [] (Plugin& plugin, double) { plugin.processor.setCleanerListening (Cleaner::breaths, true); };
    const auto live = liveLearnt (take.sound, {}, listen);

    Plugin fresh;
    fresh.open (known.project);
    const auto out = playWith (fresh, take.sound, whole (take.sound), listen);
    REQUIRE (fresh.told.breaths > 5000);

    // The breath, as loud as the Live lets it be heard - and nearly all of it.
    CHECK (levelOf (out, breathFrom, breathTo) == Approx (levelOf (live, breathFrom, breathTo)).margin (0.5));
    CHECK (levelOf (out, breathFrom, breathTo) == Approx (levelIn (take.sound, breathFrom, breathTo)).margin (1.0));

    // Nothing else: the held note is not a breath.
    CHECK (levelOf (out, 7.60, 7.85) < -100.0);
}

TEST_CASE ("changer de mode au milieu d'une respiration : pas de saut", "[replay]")
{
    const auto& take = theTake();
    const auto& known = learnt();

    const Moves thereAndBack = [] (Plugin& plugin, double seconds)
    {
        plugin.processor.setMode (seconds >= 6.85 && seconds < 6.95 ? Mode::live : Mode::scan);
    };

    Plugin fresh;
    fresh.open (known.project);
    const auto out = playWith (fresh, take.sound, whole (take.sound), thereAndBack);
    REQUIRE (fresh.told.breaths > 1000);

    Plugin steady;
    steady.open (known.project);
    const auto unmoved = play (steady.processor, steady.host, take.sound, whole (take.sound));

    const double from = Take::breathAt - 0.05, to = Take::breathAt + Take::breathLength + 0.05;
    const double step = largestGainStepDb (take.sound, out, from, to);
    const double stepUnmoved = largestGainStepDb (take.sound, unmoved, from, to);
    INFO ("plus grand pas du gain : " << step << " dB en changeant de mode, " << stepUnmoved << " dB sans");
    CHECK (step <= 2.0 * stepUnmoved + 0.5);

    // The Live had the say for a while, and the breath is gone all the same.
    CHECK (fresh.told.claimed < steady.told.claimed - at (0.1));
    CHECK (breathRemoved (take.sound, out) > 30.0);
}

TEST_CASE ("le son sort 0,2 s plus tard dans les deux modes, et pendant une relecture", "[replay]")
{
    auto song = quiet (1.0);
    song.setSample (0, 4800, 0.5f);

    for (const auto mode : { Mode::live, Mode::scan })
    {
        Plugin plugin;

        for (const auto cleaner : { Cleaner::antiPop, Cleaner::breaths, Cleaner::mouth })
            plugin.processor.setCleanerOn (cleaner, false);

        plugin.processor.setMode (mode);
        const auto out = play (plugin.processor, plugin.host, song, whole (song));
        int wrong = 0;

        for (int i = 0; i < out.getNumSamples(); ++i)
            wrong += juce::exactlyEqual (out.getSample (0, i), i == 4800 + latencyAt() ? 0.5f : 0.0f) ? 0 : 1;

        CHECK (wrong == 0);
        CHECK (plugin.processor.getLatencySamples() == latencyAt());
    }

    // During a replay: the held note, where nothing is to go, comes out
    // sample for sample as it went in.
    const auto& take = theTake();
    Plugin fresh;
    fresh.open (learnt().project);
    const auto out = play (fresh.processor, fresh.host, take.sound, whole (take.sound));
    REQUIRE (fresh.told.breaths > 5000);
    CHECK (fresh.processor.getLatencySamples() == latencyAt());
    CHECK (sameAsItWentIn (out, take.sound, 7.60, 7.85));
}

TEST_CASE ("re-scanner un passage déjà scanné : le son est celui du Live, bit pour bit", "[replay]")
{
    const auto& take = theTake();
    const auto& known = learnt();

    Plugin scanning, inLive;
    scanning.open (known.project);
    inLive.open (known.project);
    inLive.processor.setMode (Mode::live);
    scanning.engine().setArmed (true);

    const auto scanned = play (scanning.processor, scanning.host, take.sound, whole (take.sound));
    const auto scannedTail = idle (scanning.processor, scanning.host, 0.3);
    const auto live = play (inLive.processor, inLive.host, take.sound, whole (take.sound));
    const auto liveTail = idle (inLive.processor, inLive.host, 0.3);

    CHECK (identical (scanned, 0, live, 0));
    CHECK (identical (scannedTail, 0, liveTail, 0));
    CHECK (scanning.told.saidNothing());
    REQUIRE (scanning.engine().waitForDigestion (20000));

    // Once it is scanned again, it is replayed again.
    idle (scanning.processor, scanning.host, 0.1);
    play (scanning.processor, scanning.host, take.sound, whole (take.sound));
    CHECK (scanning.told.breaths > 5000);
}

TEST_CASE ("une boucle qui tombe au milieu d'un bloc : du Live un instant, puis la prise de nouveau", "[replay]")
{
    const auto& take = theTake();
    const auto& known = learnt();

    // From the held note back into the silence before the breath: two
    // seconds a turn, and blocks that do not stop where the song loops.
    const Play loop { at (6.0), at (8.0) };
    const std::int64_t turnLength = loop.to - loop.from, until = loop.to + at (0.5);
    const int turns = 4;
    REQUIRE (turnLength % 512 != 0);

    Plugin looping;
    looping.open (known.project);
    looping.host.splitsAtLoop = false;
    std::vector<bool> recognised;

    const auto out = playLoop (looping.processor, looping.host, take.sound, loop, turns, until, { 512 }, [&] (int)
    {
        // What the block before left behind.
        recognised.push_back (looping.engine().getStatus() == Status::recognised);
    });

    CHECK (allFinite (out));
    CHECK (looping.told.breaths > 5000);

    // After each jump the take is recognised again within 1.2 s, and stays so until the next.
    for (int jump = 1; jump < turns; ++jump)
    {
        INFO ("saut " << jump);
        const std::int64_t jumpAt = jump * turnLength;
        const auto firstBlock = (size_t) ((jumpAt + at (1.2)) / 512 + 2), lastBlock = (size_t) ((jumpAt + turnLength) / 512);
        REQUIRE (lastBlock < recognised.size());
        bool always = true;

        for (size_t block = firstBlock; block <= lastBlock; ++block)
            always = always && recognised[block];

        CHECK (always);
    }

    // No jump in the sound that the song itself does not make there.
    const auto fed = looped (take.sound, loop, turns, until);

    for (int jump = 1; jump < turns; ++jump)
    {
        INFO ("saut " << jump);
        const std::int64_t jumpAt = jump * turnLength, around = at (0.05);
        CHECK (largestJump (out, jumpAt + latencyAt() - around, jumpAt + latencyAt() + around)
               <= 1.05 * largestJump (fed, jumpAt - around, jumpAt + around) + 1.0e-4);
    }

    // The breath of the later turns goes down all the same.
    const std::int64_t thirdTurnStartedAt = loop.from - 2 * turnLength;
    CHECK (levelIn (take.sound, breathFrom, breathTo) - levelOf (out, breathFrom, breathTo, thirdTurnStartedAt) > 30.0);
}

TEST_CASE ("la prise décalée de dix échantillons : rien de pire que l'entrée", "[replay]")
{
    const auto& take = theTake();
    const auto& known = learnt();
    const auto nudged = moved (take.sound, 10);

    Plugin usual;
    usual.open (known.project);
    const auto usually = play (usual.processor, usual.host, take.sound, whole (take.sound));

    Plugin fresh;
    fresh.open (known.project);
    const auto out = play (fresh.processor, fresh.host, nudged, whole (nudged));

    // Too small a move to be seen: the take is recognised, and replayed.
    CHECK (fresh.engine().getStatus() == Status::recognised);
    CHECK (fresh.told.breaths > 5000);

    // The breath goes down as it should.
    CHECK (breathRemoved (nudged, out) == Approx (breathRemoved (take.sound, usually)).margin (1.0));

    // No jump.
    const double from = Take::breathAt - 0.05, to = Take::breathAt + Take::breathLength + 0.05;
    const double step = largestGainStepDb (nudged, out, from, to);
    const double stepUsually = largestGainStepDb (take.sound, usually, from, to);
    INFO ("plus grand pas du gain : " << step << " dB décalée, " << stepUsually << " dB à sa place");
    CHECK (step <= 2.0 * stepUsually + 0.5);

    // A click may be badly erased - never worse than it went in.
    for (const double click : clicksAt)
    {
        INFO ("clic à " << click << " s");
        const double clickFrom = click - 0.005, clickTo = click + Take::clickLength + 0.005;
        CHECK (peakOf (out, clickFrom, clickTo) <= peakIn (nudged, clickFrom, clickTo) + 0.01);
    }
}

TEST_CASE ("la taille des blocs ne change pas le son de la relecture", "[replay]")
{
    const auto& take = theTake();
    const auto& known = learnt();

    const auto readBy = [&] (const std::vector<int>& blocks)
    {
        Plugin fresh ({}, sampleRate, 1, 4096);
        fresh.open (known.project);
        auto out = play (fresh.processor, fresh.host, take.sound, whole (take.sound), blocks);
        REQUIRE (fresh.told.breaths > 5000);
        return out;
    };

    const auto usual = readBy ({ 512 });
    CHECK (breathRemoved (take.sound, usual) > 30.0);
    CHECK (identical (readBy ({ 64 }), 0, usual, 0));
    CHECK (identical (readBy ({ 4096 }), 0, usual, 0));
    CHECK (identical (readBy ({ 64, 1, 4096, 37, 480, 2048, 511, 240, 3 }), 0, usual, 0));
}

TEST_CASE ("mono et stéréo : la même relecture", "[replay]")
{
    const auto& take = theTake();
    const auto& known = learnt();

    Plugin mono;
    mono.open (known.project);
    const auto one = play (mono.processor, mono.host, take.sound, whole (take.sound));

    // A stereo track with the take on both sides: scanned in stereo, replayed in stereo.
    const auto project = scannedProject (take.sound, {}, sampleRate, 2);
    Plugin stereo ({}, sampleRate, 2);
    stereo.open (project);
    const auto two = play (stereo.processor, stereo.host, take.sound, whole (take.sound));

    REQUIRE (two.getNumChannels() == 2);
    CHECK (stereo.told.breaths > 5000);
    CHECK (identical (two, 0, two, 1));
    CHECK (breathRemoved (take.sound, two) == Approx (breathRemoved (take.sound, one)).margin (1.0));

    // And the project of the one opens in the other.
    Plugin widened ({}, sampleRate, 2);
    widened.open (known.project);
    const auto wide = play (widened.processor, widened.host, take.sound, whole (take.sound));
    CHECK (widened.told.breaths > 5000);
    CHECK (breathRemoved (take.sound, wide) == Approx (breathRemoved (take.sound, one)).margin (1.0));
}

TEST_CASE ("à 44,1 et à 96 kHz la respiration descend comme à 48", "[replay]")
{
    const auto& take = theTake();
    const auto& known = learnt();

    Plugin usual;
    usual.open (known.project);
    const double at48 = breathRemoved (take.sound, play (usual.processor, usual.host, take.sound, whole (take.sound)));
    REQUIRE (at48 > 30.0);

    for (const double rate : { 44100.0, 96000.0 })
    {
        INFO (rate << " Hz");
        const auto song = atRate (take.sound, rate);
        const auto project = scannedProject (song, {}, rate);

        Plugin fresh ({}, rate);
        fresh.open (project);
        const auto out = play (fresh.processor, fresh.host, song, whole (song));
        CHECK (fresh.engine().getStatus() == Status::recognised);
        CHECK (fresh.told.breaths > 5000);

        const int from = (int) at (breathFrom, rate), length = (int) at (breathTo - breathFrom, rate);
        const double removed = levelDb (song.getReadPointer (0, from), length)
                             - levelDb (out.getReadPointer (0, from + latencyAt (rate)), length);
        CHECK (removed == Approx (at48).margin (1.5));
    }
}

TEST_CASE ("aucune allocation pendant une relecture", "[replay]")
{
    const auto& take = theTake();
    Plugin fresh;
    fresh.open (learnt().project);

    juce::AudioBuffer<float> block (1, 512);
    juce::MidiBuffer midi;
    long allocations = 0;

    const auto run = [&] (bool hostPlays, int numBlocks)
    {
        fresh.host.playing = hostPlays;

        for (int i = 0; i < numBlocks; ++i)
        {
            block.clear();

            if (hostPlays)
                block.copyFrom (0, 0, take.sound, 0, 512 * i, 512);

            fresh.host.position = hostPlays ? 512 * i : fresh.host.position;

            const AllocationGuard guard;
            fresh.processor.processBlock (block, midi);
            allocations += guard.getCount();
        }
    };

    // A first pass so that everything that settles has settled.
    run (true, 20);
    run (false, 40);
    allocations = 0;
    fresh.told.forget();

    run (true, take.sound.getNumSamples() / 512);
    run (false, 40);

    CHECK (allocations == 0);
    CHECK (fresh.told.breaths > 5000);
    CHECK (fresh.told.clicks >= 2);
    CHECK (fresh.told.pops > 200);
}

#ifdef NDEBUG
TEST_CASE ("rejouer ne coûte pas plus de 15 % de plus que le Live", "[replay]")
{
    const auto& take = theTake();
    const auto& known = learnt();

    // Two plugins that have both heard the take once: one in Live, one that replays.
    Plugin inLive, replaying;
    inLive.open (known.project);
    inLive.processor.setMode (Mode::live);
    replaying.open (known.project);

    for (auto* plugin : { &inLive, &replaying })
    {
        play (plugin->processor, plugin->host, take.sound, whole (take.sound));
        idle (plugin->processor, plugin->host, 0.3);
    }

    replaying.told.forget();

    // The machine is never alone, and never the same for long: the two are
    // handed each block in turn, so that a slow moment weighs on both alike.
    Plugin* const plugins[] = { &inLive, &replaying };
    std::chrono::steady_clock::duration spent[2] {};
    juce::AudioBuffer<float> block (1, 512);
    juce::MidiBuffer midi;
    const int length = take.sound.getNumSamples();

    for (auto* plugin : plugins)
        plugin->host.playing = true;

    for (int round = 0; round < 3; ++round)
    {
        for (int position = 0, turn = 0; position < length; position += 512, ++turn)
        {
            const int count = juce::jmin (512, length - position);

            for (int i = 0; i < 2; ++i)
            {
                const int which = (turn + i) % 2;
                auto& plugin = *plugins[which];
                block.setSize (1, count, false, false, true);
                block.copyFrom (0, 0, take.sound, 0, position, count);

                plugin.host.position = position;
                const auto start = std::chrono::steady_clock::now();
                plugin.processor.processBlock (block, midi);
                spent[which] += std::chrono::steady_clock::now() - start;
            }
        }
    }

    CHECK (replaying.engine().getStatus() == Status::recognised);
    CHECK (replaying.told.breaths > 3 * 5000);

    const double live = std::chrono::duration<double> (spent[0]).count();
    const double replay = std::chrono::duration<double> (spent[1]).count();
    INFO ("Live " << live << " s ; relecture " << replay << " s");
    CHECK (replay < 1.15 * live);
}
#endif

//==============================================================================
// The choices made by hand: a noise kept, a noise removed, whatever the
// settings say of it.

namespace
{
using scan::Choice;
using scan::Kind;

/** A noise of the take: where it lies in the song, in seconds. */
struct Noise
{
    Kind kind;
    double from, to;
};

constexpr Noise thePop { Kind::pop, Take::popAt, Take::popAt + Take::popLength };
constexpr Noise theBreath { Kind::breath, Take::breathAt, Take::breathAt + Take::breathLength };
constexpr Noise theClickOnTheNote { Kind::click, Take::clickOnNoteAt, Take::clickOnNoteAt + Take::clickLength };
constexpr Noise theClickAlone { Kind::click, Take::clickAloneAt, Take::clickAloneAt + Take::clickLength };
constexpr Noise theNoises[] = { thePop, theBreath, theClickOnTheNote, theClickAlone };

/** The mark the scan has for a noise. */
scan::Mark markOf (Plugin& plugin, const Noise& noise)
{
    const auto scanned = plugin.engine().getScan();
    const auto* mark = markNear (*scanned, noise.kind, noise.from, 0.05);
    REQUIRE (mark != nullptr);
    return *mark;
}

void choose (Plugin& plugin, const Noise& noise, Choice choice)
{
    plugin.processor.setMarkChoice (noise.kind, markOf (plugin, noise).start, choice);
}

/** The stretch of the song a noise and its mark lie in, with 5 ms either side: in seconds. */
struct Stretch
{
    double from, to;
};

Stretch stretchOf (Plugin& plugin, const Noise& noise)
{
    const auto mark = markOf (plugin, noise);
    return { std::min (noise.from, (double) mark.start / sampleRate) - 0.005,
             std::max (noise.to, (double) (mark.start + mark.length) / sampleRate) + 0.005 };
}

const char* nameOf (Kind kind)
{
    return kind == Kind::pop ? "pop" : kind == Kind::breath ? "respiration" : "clic";
}
} // namespace

TEST_CASE ("un bruit gardé à la main ressort identique à l'entrée", "[replay]")
{
    const auto& take = theTake();
    const auto& known = learnt();

    // Left to the settings, all four go.
    Plugin automatic;
    automatic.open (known.project);
    const auto cleaned = play (automatic.processor, automatic.host, take.sound, whole (take.sound));

    Plugin fresh;
    fresh.open (known.project);

    for (const auto& noise : theNoises)
        choose (fresh, noise, Choice::kept);

    REQUIRE (fresh.engine().getScan()->hasChoices());
    const auto out = play (fresh.processor, fresh.host, take.sound, whole (take.sound));
    CHECK (fresh.engine().getStatus() == Status::recognised);

    for (const auto& noise : theNoises)
    {
        const auto stretch = stretchOf (fresh, noise);
        INFO (nameOf (noise.kind) << " à " << noise.from << " s, de " << stretch.from << " à " << stretch.to << " s");
        CHECK (markOf (fresh, noise).choice == Choice::kept);
        CHECK_FALSE (sameAsItWentIn (cleaned, take.sound, stretch.from, stretch.to));
        CHECK (sameAsItWentIn (out, take.sound, stretch.from, stretch.to));
    }

    // Handed back to the settings, they go again.
    for (const auto& noise : theNoises)
        choose (fresh, noise, Choice::automatic);

    CHECK_FALSE (fresh.engine().getScan()->hasChoices());
    idle (fresh.processor, fresh.host, 0.3);
    const auto again = play (fresh.processor, fresh.host, take.sound, whole (take.sound));
    CHECK (levelOf (again, breathFrom, breathTo) == Approx (levelOf (cleaned, breathFrom, breathTo)).margin (0.1));
}

TEST_CASE ("une respiration faible retirée à la main descend au bruit de fond", "[replay]")
{
    // A breath 35 dB under the singing: with Quantité at 40 %, it is under
    // the ceiling already, and stays where it is.
    auto song = quiet (Take::length + 0.3);
    mixIn (song, demoPhrase(), Take::phraseAt, sampleRate);
    addRoom (song, -80.0f);
    mixIn (song, breathUnderTheVoice (Take::breathLength, 35.0), Take::breathAt, sampleRate);

    const Knobs knobs { 100.0f, 40.0f, 50.0f, 50.0f };
    const auto project = scannedProject (song, knobs);
    const double in = levelIn (song, breathFrom, breathTo);
    const double room = levelIn (song, 7.60, 8.60);
    REQUIRE (in > room + 15.0);

    Plugin left (knobs);
    left.open (project, knobs);
    const auto leftOut = play (left.processor, left.host, song, whole (song));
    REQUIRE (left.told.breaths > 5000);
    CHECK (levelOf (leftOut, breathFrom, breathTo) == Approx (in).margin (0.5));

    Plugin removed (knobs);
    removed.open (project, knobs);
    choose (removed, theBreath, Choice::removed);
    const auto removedOut = play (removed.processor, removed.host, song, whole (song));
    const double after = levelOf (removedOut, breathFrom, breathTo);
    INFO ("la respiration : " << in << " dB à l'entrée, " << after << " dB retirée à la main ; la pièce : " << room << " dB");
    CHECK (after == Approx (room).margin (3.0));

    // The words are none of its business.
    for (double from = 0.50; from + 0.1 <= 6.20 + 1.0e-9; from += 0.1)
        CHECK (levelOf (removedOut, from, from + 0.1) == Approx (levelIn (song, from, from + 0.1)).margin (0.1));
}

TEST_CASE ("module éteint ou réglage à 0 : rien n'est retiré, choix compris", "[replay]")
{
    const auto& take = theTake();
    const auto& known = learnt();

    // Every noise removed by hand; then its module put out of play.
    const auto readWith = [&] (const std::function<void (Plugin&)>& outOfPlay)
    {
        Plugin fresh;
        fresh.open (known.project);

        for (const auto& noise : theNoises)
            choose (fresh, noise, Choice::removed);

        outOfPlay (fresh);
        auto out = play (fresh.processor, fresh.host, take.sound, whole (take.sound));
        CHECK (fresh.engine().getStatus() == Status::recognised);
        return out;
    };

    SECTION ("en jeu, ils partent")
    {
        const auto out = readWith ([] (Plugin&) {});
        Plugin fresh;
        fresh.open (known.project);

        for (const auto& noise : theNoises)
        {
            const auto stretch = stretchOf (fresh, noise);
            INFO (nameOf (noise.kind) << " à " << noise.from << " s");
            CHECK_FALSE (sameAsItWentIn (out, take.sound, stretch.from, stretch.to));
        }
    }

    SECTION ("les trois modules éteints")
    {
        const auto out = readWith ([] (Plugin& plugin)
        {
            for (const auto cleaner : { Cleaner::antiPop, Cleaner::breaths, Cleaner::mouth })
                plugin.processor.setCleanerOn (cleaner, false);
        });

        CHECK (sameAsItWentIn (out, take.sound, 0.0, Take::length));
    }

    SECTION ("les deux Quantités et la Sensibilité de la bouche à 0")
    {
        const auto out = readWith ([] (Plugin& plugin) { plugin.set ({ 0.0f, 0.0f, 50.0f, 0.0f }); });
        CHECK (sameAsItWentIn (out, take.sound, 0.0, Take::length));
    }
}

TEST_CASE ("un choix posé pendant la lecture n'interrompt pas la reconnaissance", "[replay]")
{
    const auto& take = theTake();
    const auto& known = learnt();

    // A reading nobody touches, to compare with.
    Plugin calm;
    calm.open (known.project);
    const auto calmOut = play (calm.processor, calm.host, take.sound, whole (take.sound));
    REQUIRE (calm.told.claimed == calm.told.lastClaimed - calm.told.firstClaimed + 1); // not a hole in what the scan had its say on

    // The gesture is made at the first block that begins `secondsIntoBreath`
    // after the breath does, as the host counts.
    const auto readWithGestureAt = [&] (Plugin& plugin, double secondsIntoBreath, double& madeAt)
    {
        const double due = (double) markOf (plugin, theBreath).start / sampleRate + secondsIntoBreath;
        madeAt = -1.0;

        return playWith (plugin, take.sound, whole (take.sound), [&] (Plugin& p, double seconds)
        {
            if (madeAt < 0.0 && seconds >= due)
            {
                choose (p, theBreath, Choice::kept);
                madeAt = seconds;
            }
        });
    };

    const auto notInterrupted = [&] (Plugin& plugin)
    {
        // Not a cell held against the take, and the scan had its say on every sample, as in the calm reading.
        plugin.engine().tick();
        CHECK (plugin.engine().getChangedSpans().empty());
        CHECK (plugin.engine().getStatus() == Status::recognised);
        CHECK (plugin.told.claims == calm.told.claims);
        CHECK (plugin.told.claimed == calm.told.claimed);
        CHECK (plugin.told.firstClaimed == calm.told.firstClaimed);
        CHECK (plugin.told.lastClaimed == calm.told.lastClaimed);
        CHECK (plugin.told.hisses == 1);
    };

    // Whether two readings gave the same samples for this stretch of the song.
    const auto sameOut = [] (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b, double from, double to)
    {
        for (auto i = at (from) + latencyAt(); i < at (to) + latencyAt(); ++i)
            if (! juce::exactlyEqual (a.getSample (0, (int) i), b.getSample (0, (int) i)))
                return false;

        return true;
    };

    SECTION ("0,3 s avant qu'on l'entende : la respiration reste entière")
    {
        // What is heard 0.3 s after the gesture went in 0.1 s after it.
        Plugin fresh;
        fresh.open (known.project);
        double madeAt = 0.0;
        const auto out = readWithGestureAt (fresh, -0.1 - 512.0 / sampleRate, madeAt);
        const auto stretch = stretchOf (fresh, theBreath);
        const double start = (double) markOf (fresh, theBreath).start / sampleRate;
        REQUIRE (madeAt > 0.0);
        REQUIRE (madeAt + 0.1 <= start);

        notInterrupted (fresh);
        CHECK_FALSE (sameAsItWentIn (calmOut, take.sound, stretch.from, stretch.to));
        CHECK (sameAsItWentIn (out, take.sound, stretch.from, stretch.to));

        // Before the breath, the two readings are one.
        CHECK (sameOut (out, calmOut, 0.0, stretch.from));
    }

    SECTION ("le premier choix après que l'hôte a préparé le plugin de nouveau")
    {
        // A host prepares a plugin again whenever it pleases - its blocks
        // change size, a render begins or ends - long after the project
        // was opened and its scan taken in hand.
        Plugin fresh;
        fresh.open (known.project);
        idle (fresh.processor, fresh.host, 0.1);
        fresh.processor.prepareToPlay (sampleRate, 512);
        double madeAt = 0.0;
        const auto out = readWithGestureAt (fresh, -0.1 - 512.0 / sampleRate, madeAt);
        const auto stretch = stretchOf (fresh, theBreath);
        REQUIRE (madeAt > 0.0);

        notInterrupted (fresh);
        CHECK (sameAsItWentIn (out, take.sound, stretch.from, stretch.to));
        CHECK (sameOut (out, calmOut, 0.0, stretch.from));
    }

    SECTION ("au milieu de la respiration : entière 0,3 s plus tard, et jamais plus forte qu'à l'entrée")
    {
        Plugin fresh;
        fresh.open (known.project);
        double madeAt = 0.0;
        const auto out = readWithGestureAt (fresh, 0.25, madeAt);
        const auto stretch = stretchOf (fresh, theBreath);
        const double start = (double) markOf (fresh, theBreath).start / sampleRate;
        REQUIRE (madeAt >= start + 0.25);
        REQUIRE (madeAt < start + 0.27);

        notInterrupted (fresh);

        // What the scan had told of already - what came in up to a tenth
        // of a second before the gesture - went as in the calm reading...
        CHECK (sameOut (out, calmOut, 0.0, madeAt - 0.11));
        CHECK (levelIn (take.sound, start + 0.03, madeAt - 0.11) - levelOf (out, start + 0.03, madeAt - 0.11) > 20.0);

        // ...and what came in later is left as it was sung: heard a tenth
        // of a second after the gesture.
        CHECK (sameAsItWentIn (out, take.sound, madeAt - 0.09, stretch.to));

        bool neverLouder = true;

        for (auto i = at (stretch.from); i < at (stretch.to); ++i)
            neverLouder = neverLouder
                       && std::abs (out.getSample (0, (int) i + latencyAt())) <= std::abs (take.sound.getSample (0, (int) i));

        CHECK (neverLouder);
        CHECK (allFinite (out));
    }
}

TEST_CASE ("des choix en rafale pendant la lecture et la digestion", "[replay]")
{
    const auto& take = theTake();
    Plugin fresh;
    fresh.open (learnt().project);
    auto& engine = fresh.engine();

    juce::AudioBuffer<float> block (1, 512);
    juce::MidiBuffer midi;
    long allocations = 0;

    const auto run = [&] (bool hostPlays, int numBlocks)
    {
        fresh.host.playing = hostPlays;

        for (int i = 0; i < numBlocks; ++i)
        {
            block.clear();

            if (hostPlays)
                block.copyFrom (0, 0, take.sound, 0, 512 * i, 512);

            fresh.host.position = hostPlays ? 512 * i : fresh.host.position;

            const AllocationGuard guard;
            fresh.processor.processBlock (block, midi);
            allocations += guard.getCount();
        }
    };

    const int blocksInTake = take.sound.getNumSamples() / 512;

    // A first pass so that everything that settles has settled.
    run (true, 20);
    run (false, 40);
    allocations = 0;

    // The window, as fast as it can: the breath kept, removed, kept... and
    // a click now and then. It looks the mark up each time, as a window
    // does: a take scanned again may have it a moment earlier or later.
    std::atomic<bool> stop { false };
    std::atomic<int> gestures { 0 }, lastSeen { (int) Choice::automatic };

    std::thread window ([&]
    {
        for (int i = 0; ! stop.load(); ++i)
        {
            const auto choice = i % 2 == 0 ? Choice::kept : Choice::removed;

            {
                const auto scanned = engine.getScan();

                if (const auto* mark = markNear (*scanned, Kind::breath, Take::breathAt, 0.05))
                    fresh.processor.setMarkChoice (Kind::breath, mark->start, choice);

                if (i % 7 == 0)
                    if (const auto* click = markNear (*scanned, Kind::click, Take::clickAloneAt, 0.05))
                        fresh.processor.setMarkChoice (Kind::click, click->start, i % 14 == 0 ? Choice::removed : Choice::automatic);
            }

            // What the scan says of the breath once the gesture is made.
            const auto scanned = engine.getScan();

            if (const auto* mark = markNear (*scanned, Kind::breath, Take::breathAt, 0.05))
                lastSeen.store ((int) mark->choice);

            gestures.fetch_add (1);
            std::this_thread::yield();
        }
    });

    // Scanner: the take is scanned again, and digested, under the rain.
    const auto serialBefore = engine.getScan()->getTakeSerial();
    engine.setArmed (true);
    run (true, blocksInTake);
    CHECK (engine.getStatus() == Status::scanning);
    run (false, 40);
    const bool digested = engine.waitForDigestion (20000);

    // Then it is replayed, still under the rain.
    fresh.told.forget();
    run (true, blocksInTake);
    const auto statusWhilePlaying = engine.getStatus();
    run (false, 40);

    while (gestures.load() < 200)
        std::this_thread::sleep_for (std::chrono::milliseconds (1));

    stop.store (true);
    window.join();

    // The new scan got in, and no gesture was lost on the way: the last
    // one made is the scan's.
    REQUIRE (digested);
    CHECK (engine.getScan()->getTakeSerial() != serialBefore);
    CHECK (engine.getScan()->getPassages().size() == 1);
    const auto breath = markOf (fresh, theBreath);
    CHECK (breath.choice != Choice::automatic);
    CHECK ((int) breath.choice == lastSeen.load());

    // The take stayed recognised all along the replay.
    CHECK (statusWhilePlaying == Status::recognised);
    engine.tick();
    CHECK (engine.getChangedSpans().empty());
    CHECK (fresh.told.claimed > at (Take::length - 0.5));
    CHECK (fresh.told.claimed == fresh.told.lastClaimed - fresh.told.firstClaimed + 1);

    CHECK (allocations == 0);
    INFO (gestures.load() << " gestes");
    CHECK (gestures.load() >= 200);
}
