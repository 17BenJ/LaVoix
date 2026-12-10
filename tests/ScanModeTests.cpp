#include "PluginProcessor.h"
#include "TestHelpers.h"
#include "params/ParamIDs.h"
#include "scan/Engine.h"
#include "scan/Handover.h"
#include "support/AllocationGuard.h"
#include "support/FakeHost.h"
#include "support/ScanBench.h"
#include "support/Take.h"
#include "support/WindowBench.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <future>
#include <memory>
#include <thread>
#include <vector>

using namespace testing;

// The Scan mode as the plugin lives it: a host that plays, stops, jumps,
// renders; a window that arms, erases, changes mode; a project that is saved
// and reopened. Nothing of it may change the sound.

namespace
{
using Mode = LaVoixProcessor::Mode;
using scan::Status;

constexpr double sampleRate = 48000.0;

std::int64_t at (double seconds, double rate = sampleRate)
{
    return (std::int64_t) std::llround (seconds * rate);
}

Play whole (const juce::AudioBuffer<float>& song)
{
    return { 0, song.getNumSamples() };
}

/** Three other notes where the take sings. */
juce::AudioBuffer<float> otherSong()
{
    auto other = quiet (9.5);
    addRoom (other, -80.0f, 5);
    mixIn (other, heldNote (64.0, 2.5), 0.4, sampleRate);
    mixIn (other, heldNote (55.0, 2.5), 3.2, sampleRate);
    mixIn (other, heldNote (67.0, 2.5), 6.0, sampleRate);
    return other;
}

/** The plugin in a host. */
struct Plugin
{
    explicit Plugin (double rate = sampleRate, int channels = 2, int largestBlock = 512)
    {
        REQUIRE (prepare (processor, channels, channels, rate, largestBlock));
        processor.setPlayHead (&host);
    }

    scan::Engine& engine() { return processor.getScanEngine(); }

    FakeHost host;
    LaVoixProcessor processor;
};

juce::MemoryBlock saved (LaVoixProcessor& processor)
{
    juce::MemoryBlock block;
    processor.getStateInformation (block);
    return block;
}

void load (LaVoixProcessor& processor, const juce::MemoryBlock& block)
{
    processor.setStateInformation (block.getData(), (int) block.getSize());
}

/** The window's timer goes by this many times. */
void idleTicks (Plugin& plugin, int ticks)
{
    for (int i = 0; i < ticks; ++i)
        plugin.engine().tick();
}

/** A saved project with one of its properties changed (removed if `value` is null). */
juce::MemoryBlock withProperty (const juce::MemoryBlock& project, const char* name, const char* value)
{
    auto xml = juce::AudioProcessor::getXmlFromBinary (project.getData(), (int) project.getSize());
    REQUIRE (xml != nullptr);

    if (value == nullptr)
        xml->removeAttribute (name);
    else
        xml->setAttribute (name, value);

    juce::MemoryBlock changed;
    juce::AudioProcessor::copyXmlToBinary (*xml, changed);
    return changed;
}

juce::String propertyOf (const juce::MemoryBlock& project, const char* name)
{
    const auto xml = juce::AudioProcessor::getXmlFromBinary (project.getData(), (int) project.getSize());
    REQUIRE (xml != nullptr);
    return xml->getStringAttribute (name);
}

bool sameSound (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b)
{
    if (a.getNumChannels() != b.getNumChannels())
        return false;

    for (int ch = 0; ch < a.getNumChannels(); ++ch)
        if (! identical (a, ch, b, ch))
            return false;

    return true;
}

/** A scan of this many seconds that holds nothing but cells, far from the start of the song. */
scan::Scan fabricatedScan (double seconds, std::int64_t firstCell = 200000)
{
    scan::Passage passage;
    passage.firstCell = firstCell;
    passage.cells.assign ((size_t) std::llround (seconds * 100.0), scan::Cell { 120, 90 });
    passage.stepSamples = 96;
    passage.popInterval = 48;
    return scan::Scan (sampleRate, { passage });
}

/** An object that counts how many of its kind are alive. */
struct Counted
{
    Counted() { ++alive; }
    explicit Counted (int number) : value (number) { ++alive; }
    Counted (const Counted& other) : value (other.value) { ++alive; }
    ~Counted() { --alive; }

    int value = 0;
    static std::atomic<int> alive;
};

std::atomic<int> Counted::alive { 0 };

std::shared_ptr<const Counted> counted (int value)
{
    return std::make_shared<const Counted> (value);
}

/** Somebody else, who adds a thousand to the object from a thread of their
    own each time they are asked to. */
struct Meddler
{
    explicit Meddler (scan::Handover<Counted>& toChange) : handover (toChange) {}
    ~Meddler() { finish(); }

    /** Asks for a change and waits a while for it: false if it is still
        waiting to get in. */
    bool meddle()
    {
        auto done = std::make_shared<std::promise<void>>();
        auto landed = done->get_future();

        threads.emplace_back ([this, done]
        {
            handover.change ([] (const Counted& latestOne) { return counted (latestOne.value + 1000); });
            done->set_value();
        });

        return landed.wait_for (std::chrono::seconds (1)) == std::future_status::ready;
    }

    /** Every change asked for has got in. */
    void finish()
    {
        for (auto& thread : threads)
            thread.join();

        threads.clear();
    }

    scan::Handover<Counted>& handover;
    std::vector<std::thread> threads;
};
} // namespace

//==============================================================================
TEST_CASE ("le lecteur voit le dernier publié", "[handover]")
{
    scan::Handover<Counted> handover;
    CHECK (handover.read().value == 0);
    CHECK (handover.latest()->value == 0);

    handover.change ([] (const Counted&) { return counted (1); });
    handover.change ([] (const Counted& current) { return counted (current.value + 1); });
    CHECK (handover.latest()->value == 2);
    CHECK (handover.read().value == 2);

    // Nothing to change: nothing changes.
    handover.change ([] (const Counted&) { return std::shared_ptr<const Counted>(); });
    CHECK (handover.latest()->value == 2);
    CHECK (handover.read().value == 2);
}

TEST_CASE ("le lecteur sait qu'il a changé d'objet", "[handover]")
{
    scan::Handover<Counted> handover;
    (void) handover.read();
    const auto before = handover.getTakeCount();

    (void) handover.read();
    CHECK (handover.getTakeCount() == before);

    handover.change ([] (const Counted&) { return counted (1); });
    handover.change ([] (const Counted&) { return counted (2); });
    (void) handover.read();
    CHECK (handover.getTakeCount() == before + 1);
    (void) handover.read();
    CHECK (handover.getTakeCount() == before + 1);
}

TEST_CASE ("un objet n'est libéré qu'une fois rendu par le lecteur", "[handover]")
{
    REQUIRE (Counted::alive.load() == 0);

    {
        scan::Handover<Counted> handover;
        (void) handover.read();
        CHECK (Counted::alive.load() == 1); // A, in the reader's hand

        handover.change ([] (const Counted&) { return counted (1); });
        CHECK (Counted::alive.load() == 2); // B is offered, the reader still holds A

        handover.change ([] (const Counted&) { return counted (2); });
        CHECK (Counted::alive.load() == 2); // B was never taken: gone at once; A and C

        CHECK (handover.read().value == 2);
        CHECK (Counted::alive.load() == 2); // A is given back, and freed by no reader

        handover.change ([] (const Counted&) { return counted (3); });
        CHECK (Counted::alive.load() == 2); // A is gone; C in hand, D offered

        // Someone else still holds one: it outlives its turn.
        const auto kept = handover.latest();
        handover.change ([] (const Counted&) { return counted (4); });
        CHECK (Counted::alive.load() == 3);
        CHECK (kept->value == 3);
    }

    CHECK (Counted::alive.load() == 0);
}

TEST_CASE ("publier sans lecteur ne fuit pas", "[handover]")
{
    REQUIRE (Counted::alive.load() == 0);

    {
        scan::Handover<Counted> handover;

        for (int i = 1; i <= 100; ++i)
        {
            handover.change ([i] (const Counted&) { return counted (i); });
            CHECK (Counted::alive.load() == 2);
        }

        CHECK (handover.latest()->value == 100);
    }

    CHECK (Counted::alive.load() == 0);
}

TEST_CASE ("mille publications pendant qu'un fil lit sans arrêt", "[handover]")
{
    REQUIRE (Counted::alive.load() == 0);

    {
        scan::Handover<Counted> handover;
        std::atomic<bool> stop { false };
        std::atomic<int> lastRead { 0 }, wentBack { 0 };

        std::thread reader ([&]
        {
            int last = 0;

            while (! stop.load())
            {
                const int value = handover.read().value;
                wentBack += value < last ? 1 : 0;
                last = value;
                lastRead.store (value);
            }
        });

        for (int i = 1; i <= 1000; ++i)
        {
            handover.change ([i] (const Counted&) { return counted (i); });
            CHECK (Counted::alive.load() <= 4);
        }

        for (int waited = 0; waited < 5000 && lastRead.load() != 1000; ++waited)
            std::this_thread::sleep_for (std::chrono::milliseconds (1));

        stop.store (true);
        reader.join();

        CHECK (lastRead.load() == 1000);
        CHECK (wentBack.load() == 0);
    }

    CHECK (Counted::alive.load() == 0);
}

TEST_CASE ("ce qui est long à faire se fait à l'écart, et se publie si personne n'est passé", "[handover]")
{
    scan::Handover<Counted> handover;
    handover.change ([] (const Counted&) { return counted (5); });
    Meddler meddler (handover);
    int made = 0, asked = 0;

    const bool published = handover.changeAtLength (
        [&] (const Counted& latestOne)
        {
            ++made;
            return counted (latestOne.value + 1);
        },
        [&]
        {
            ++asked;
            return true;
        });

    CHECK (published);
    CHECK (made == 1);
    CHECK (asked == 1);
    CHECK (handover.latest()->value == 6);
    CHECK (handover.read().value == 6);

    // Nothing to make: nothing changes, and nothing more is asked.
    CHECK_FALSE (handover.changeAtLength ([&] (const Counted&) { ++made; return std::shared_ptr<const Counted>(); },
                                          [&] { ++asked; return true; }));
    CHECK (made == 2);
    CHECK (asked == 1);
    CHECK (handover.latest()->value == 6);

    // Not wanted any more once made: it is dropped, and not made again.
    CHECK_FALSE (handover.changeAtLength ([&] (const Counted& latestOne) { ++made; return counted (latestOne.value + 1); },
                                          [&] { ++asked; return false; }));
    CHECK (made == 3);
    CHECK (asked == 2);
    CHECK (handover.latest()->value == 6);

    // While it is being made, anybody else can still get in.
    bool othersGotIn = false;

    CHECK (handover.changeAtLength (
        [&] (const Counted& latestOne)
        {
            othersGotIn = othersGotIn || (made == 3 && meddler.meddle());
            ++made;
            return counted (latestOne.value + 1);
        },
        [] { return true; }));

    CHECK (othersGotIn);
    CHECK (made == 5);                          // overtaken once, made again from what the other left
    CHECK (handover.latest()->value == 1007);
}

TEST_CASE ("ce qui est long à faire finit par passer, même doublé sans arrêt", "[handover]")
{
    scan::Handover<Counted> handover;
    Meddler meddler (handover);
    int made = 0, overtaken = 0, shutOut = 0;

    // Somebody changes the object every time a next one is being made. (Ten
    // times at most, so that a handover that never shuts them out comes to
    // an end too.)
    const bool published = handover.changeAtLength (
        [&] (const Counted& latestOne)
        {
            if (++made <= 10)
                ++(meddler.meddle() ? overtaken : shutOut);

            return counted (latestOne.value + 1);
        },
        [] { return true; });

    // Three tries were overtaken; the fourth was made with the others shut out.
    CHECK (published);
    CHECK (made == 4);
    CHECK (overtaken == 3);
    CHECK (shutOut == 1);
    CHECK (handover.latest()->value % 1000 == 1);

    // And nobody's change was lost: the one that was kept waiting got in after.
    meddler.finish();
    CHECK (handover.latest()->value == 4001);
    CHECK (handover.read().value == 4001);
}

TEST_CASE ("ce qui n'est plus voulu ne se fait pas, même les autres tenus à l'écart", "[handover]")
{
    scan::Handover<Counted> handover;
    Meddler meddler (handover);
    int made = 0, asked = 0;

    // Overtaken three times, then no longer wanted.
    const bool published = handover.changeAtLength (
        [&] (const Counted& latestOne)
        {
            if (++made <= 3)
                meddler.meddle();

            return counted (latestOne.value + 1);
        },
        [&] { return ++asked <= 3; });

    CHECK_FALSE (published);
    CHECK (made == 3);
    CHECK (asked == 4);

    meddler.finish();
    CHECK (handover.latest()->value == 3000);
}

//==============================================================================
TEST_CASE ("armé, rien ne se passe tant que l'hôte ne joue pas", "[scanmode]")
{
    Plugin plugin;
    auto& engine = plugin.engine();
    plugin.processor.setMode (Mode::scan);
    CHECK (engine.getStatus() == Status::noScan);
    CHECK_FALSE (engine.isArmed());

    engine.setArmed (true);
    CHECK (engine.isArmed());
    idle (plugin.processor, plugin.host, 1.0);
    CHECK (engine.getStatus() == Status::waiting);
    CHECK (engine.waitForDigestion (5000));
    CHECK (engine.getScan()->isEmpty());
    CHECK (engine.isArmed());
}

TEST_CASE ("le témoin ne dit jamais « analyse en cours » quand il n'y a rien à analyser", "[scanmode]")
{
    Plugin plugin;
    auto& engine = plugin.engine();
    plugin.processor.setMode (Mode::scan);
    std::atomic<bool> stop { false };

    // The background thread is woken and asked to finish again and again,
    // as it is each time the plugin is prepared: with nothing to digest,
    // whoever looks at the status meanwhile never reads "analyse en cours".
    std::thread waker ([&]
    {
        while (! stop.load())
            engine.waitForDigestion (1000);
    });

    int wrong = 0;

    for (int i = 0; i < 200000; ++i)
        wrong += engine.getStatus() == Status::digesting ? 1 : 0;

    stop.store (true);
    waker.join();

    CHECK (wrong == 0);
    CHECK (engine.getStatus() == Status::noScan);
}

TEST_CASE ("un scan fait ou effacé prévient l'hôte que le projet a changé", "[scanmode]")
{
    struct Ears final : juce::AudioProcessorListener
    {
        void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override {}

        void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails& details) override
        {
            if (details.nonParameterStateChanged)
                ++stateChanges;
        }

        int stateChanges = 0;
    };

    const auto take = makeTake();
    Plugin plugin;
    Ears ears;
    plugin.processor.addListener (&ears);
    plugin.processor.setMode (Mode::scan);
    const int before = ears.stateChanges;

    // A take is scanned: the project now holds something it must be saved
    // with. The plugin looks twenty times a second, away from the sound.
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, { 0, take.sound.getNumSamples() }));
    REQUIRE_FALSE (plugin.engine().getScan()->isEmpty());
    CHECK (pumpUntil ([&] { return ears.stateChanges > before; }));
    pump (200);
    const int scanned = ears.stateChanges;
    CHECK (scanned > before);

    // Nothing more happens: nothing more is told.
    pump (200);
    CHECK (ears.stateChanges == scanned);

    const auto project = saved (plugin.processor);

    // Effacer: told once; with nothing left to erase, not again.
    plugin.engine().erase();
    CHECK (pumpUntil ([&] { return ears.stateChanges == scanned + 1; }));
    plugin.engine().erase();
    pump (200);
    CHECK (ears.stateChanges == scanned + 1);

    // A project being opened brings its scan: that is the host's doing, not a change to save.
    load (plugin.processor, project);
    REQUIRE_FALSE (plugin.engine().getScan()->isEmpty());
    pump (200);
    CHECK (ears.stateChanges == scanned + 1);

    plugin.processor.removeListener (&ears);
}

TEST_CASE ("la lecture démarre le scan, son arrêt le termine et désarme", "[scanmode]")
{
    const auto take = makeTake();
    Plugin plugin;
    auto& engine = plugin.engine();
    plugin.processor.setMode (Mode::scan);
    engine.setArmed (true);

    play (plugin.processor, plugin.host, take.sound, { 0, at (3.0) });
    CHECK (engine.getStatus() == Status::scanning);
    CHECK (engine.isArmed());
    CHECK (engine.isPlaying());

    idle (plugin.processor, plugin.host, 0.3);
    CHECK_FALSE (engine.isArmed());
    CHECK_FALSE (engine.isPlaying());
    CHECK (engine.waitForDigestion (20000));

    const auto scanned = engine.getScan();
    REQUIRE (scanned->getPassages().size() == 1);
    CHECK (scanned->getStart() <= at (0.02));
    CHECK (scanned->getEnd() >= at (2.9));
    CHECK (scanned->getEnd() <= at (3.0));
    CHECK (engine.getStatus() == Status::stopped);
}

TEST_CASE ("rappuyer sur Scanner arrête le scan en pleine lecture", "[scanmode]")
{
    const auto take = makeTake();
    Plugin plugin;
    auto& engine = plugin.engine();
    plugin.processor.setMode (Mode::scan);
    engine.setArmed (true);

    play (plugin.processor, plugin.host, take.sound, { 0, at (2.0) });
    CHECK (engine.getStatus() == Status::scanning);
    engine.setArmed (false);
    play (plugin.processor, plugin.host, take.sound, { at (2.0), at (4.0) });
    CHECK (engine.getStatus() != Status::scanning);
    CHECK_FALSE (engine.isArmed());

    idle (plugin.processor, plugin.host, 0.3);
    CHECK (engine.waitForDigestion (20000));
    const auto scanned = engine.getScan();
    REQUIRE (scanned->getPassages().size() == 1);
    CHECK (scanned->getEnd() >= at (1.9));
    CHECK (scanned->getEnd() <= at (2.0));
}

TEST_CASE ("quitter le mode Scan désarme", "[scanmode]")
{
    Plugin plugin;
    plugin.processor.setMode (Mode::scan);
    plugin.engine().setArmed (true);
    plugin.processor.setMode (Mode::live);
    CHECK_FALSE (plugin.engine().isArmed());

    // And Scanner means nothing in Live.
    plugin.engine().setArmed (true);
    CHECK_FALSE (plugin.engine().isArmed());
}

TEST_CASE ("le scan du plugin est celui du banc", "[scanmode]")
{
    const auto take = makeTake();
    const auto bench = scanSong (take.sound, { whole (take.sound) });
    REQUIRE (bench.scan.getPassages().size() == 1);
    REQUIRE (bench.scan.getMarks().size() >= 4);

    for (const int channels : { 1, 2 })
    {
        Plugin plugin (sampleRate, channels);
        REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, whole (take.sound)));
        const auto scanned = plugin.engine().getScan();
        INFO (channels << " canal(aux)");
        CHECK (scanned->getPassages() == bench.scan.getPassages());
        CHECK (scanned->getMarks().size() == bench.scan.getMarks().size());
        CHECK (juce::exactlyEqual (scanned->getSampleRate(), sampleRate));
    }
}

TEST_CASE ("le son ne change pas", "[scanmode]")
{
    const auto take = makeTake();
    const auto other = otherSong();

    // The same evening in the host, in Live: the take, a stop, the take
    // again, a stop, another song at the same place.
    struct Evening
    {
        juce::AudioBuffer<float> first, second, third;
    };

    const auto evening = [&] (Plugin& plugin, bool scanning, const std::function<void (int)>& beforeBlock)
    {
        auto& engine = plugin.engine();
        Evening result;

        if (scanning)
        {
            plugin.processor.setMode (Mode::scan);
            engine.setArmed (true);
        }

        result.first = play (plugin.processor, plugin.host, take.sound, whole (take.sound), { 512 }, beforeBlock);

        if (scanning)
            CHECK (engine.getStatus() == Status::scanning);

        idle (plugin.processor, plugin.host, 0.3);
        REQUIRE (engine.waitForDigestion (20000));

        result.second = play (plugin.processor, plugin.host, take.sound, whole (take.sound), { 512 }, beforeBlock);

        if (scanning)
            CHECK (engine.getStatus() == Status::recognised);

        idle (plugin.processor, plugin.host, 0.3);
        result.third = play (plugin.processor, plugin.host, other, whole (other), { 512 }, beforeBlock);

        if (scanning)
            CHECK (engine.getStatus() == Status::changed);

        return result;
    };

    Plugin live;
    const auto reference = evening (live, false, nullptr);
    REQUIRE (reference.first.getMagnitude (0, reference.first.getNumSamples()) > 0.01f);

    SECTION ("pendant le scan, et quand ce n'est pas la prise")
    {
        Plugin plugin;
        const auto heard = evening (plugin, true, nullptr);
        CHECK_FALSE (plugin.engine().getScan()->isEmpty());
        CHECK (sameSound (heard.first, reference.first));
        CHECK (sameSound (heard.third, reference.third));

        // The take, once recognised, is replayed: the cleaners do what the
        // scan remembers. That is what the Live does here too, but not bit
        // for bit: how close is the business of the replay's own tests.
        REQUIRE (heard.second.getNumSamples() == reference.second.getNumSamples());

        for (int ch = 0; ch < reference.second.getNumChannels(); ++ch)
            CHECK (std::abs (levelDb (heard.second.getReadPointer (ch), heard.second.getNumSamples())
                             - levelDb (reference.second.getReadPointer (ch), reference.second.getNumSamples())) < 0.1);
    }

    SECTION ("en changeant de mode tous les 50 blocs, Scanner avec")
    {
        Plugin plugin;

        const auto heard = evening (plugin, false, [&] (int index)
        {
            if (index % 50 != 0)
                return;

            const bool toScan = plugin.processor.getMode() == Mode::live;
            plugin.processor.setMode (toScan ? Mode::scan : Mode::live);
            plugin.engine().setArmed (toScan && index % 200 == 0);
        });

        CHECK (sameSound (heard.first, reference.first));
        CHECK (sameSound (heard.second, reference.second));
        CHECK (sameSound (heard.third, reference.third));
    }
}

TEST_CASE ("la latence annoncée ne change jamais", "[scanmode]")
{
    const auto take = makeTake();
    Plugin plugin;
    const int latency = plugin.processor.getLatencySamples();
    REQUIRE (latency == 9600);

    plugin.processor.setMode (Mode::scan);
    CHECK (plugin.processor.getLatencySamples() == latency);
    plugin.engine().setArmed (true);
    play (plugin.processor, plugin.host, take.sound, { 0, at (2.0) });
    CHECK (plugin.processor.getLatencySamples() == latency);
    idle (plugin.processor, plugin.host, 0.1);
    CHECK (plugin.processor.getLatencySamples() == latency);
    REQUIRE (plugin.engine().waitForDigestion (20000));
    CHECK (plugin.processor.getLatencySamples() == latency);
    plugin.processor.setMode (Mode::live);
    CHECK (plugin.processor.getLatencySamples() == latency);
}

TEST_CASE ("un export ne scanne jamais", "[scanmode]")
{
    const auto take = makeTake();
    Plugin plugin;
    plugin.processor.setMode (Mode::scan);
    plugin.processor.setNonRealtime (true);
    plugin.engine().setArmed (true);

    play (plugin.processor, plugin.host, take.sound, { 0, at (3.0) });
    CHECK (plugin.engine().getStatus() != Status::scanning);
    idle (plugin.processor, plugin.host, 0.3);
    CHECK (plugin.engine().waitForDigestion (5000));
    CHECK (plugin.engine().getScan()->isEmpty());
}

TEST_CASE ("en Live le scan est gardé et ignoré", "[scanmode]")
{
    const auto take = makeTake();
    const auto other = otherSong();
    Plugin plugin;
    auto& engine = plugin.engine();
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, whole (take.sound)));
    const auto scanned = engine.getScan();
    REQUIRE_FALSE (scanned->isEmpty());

    plugin.processor.setMode (Mode::live);

    // Another song where the take was scanned: in Scan mode it would be told.
    play (plugin.processor, plugin.host, other, whole (other));
    engine.tick();
    CHECK (engine.getChangedSpans().empty());

    plugin.processor.setNonRealtime (true);
    play (plugin.processor, plugin.host, other, whole (other));
    CHECK_FALSE (engine.getExportSummary().known);
    plugin.processor.setNonRealtime (false);

    CHECK (engine.getScan() == scanned);

    // Kept with the project all the same.
    LaVoixProcessor reopened;
    load (reopened, saved (plugin.processor));
    CHECK (reopened.getMode() == Mode::live);
    CHECK (reopened.getScanEngine().getScan()->getPassages() == scanned->getPassages());
}

TEST_CASE ("le témoin suit ce qui se passe", "[scanmode]")
{
    const auto take = makeTake();
    const auto other = otherSong();
    const auto late = moved (take.sound, 2400);

    Plugin plugin;
    auto& engine = plugin.engine();
    plugin.processor.setMode (Mode::scan);
    CHECK (engine.getStatus() == Status::noScan);

    engine.setArmed (true);
    CHECK (engine.getStatus() == Status::waiting);

    play (plugin.processor, plugin.host, take.sound, whole (take.sound));
    CHECK (engine.getStatus() == Status::scanning);

    idle (plugin.processor, plugin.host, 0.1);
    CHECK (engine.getStatus() == Status::digesting);
    idle (plugin.processor, plugin.host, 0.2);
    REQUIRE (engine.waitForDigestion (20000));
    CHECK (engine.getStatus() == Status::stopped);

    play (plugin.processor, plugin.host, take.sound, whole (take.sound));
    CHECK (engine.getStatus() == Status::recognised);
    CHECK (engine.getShiftMs() == 0);

    play (plugin.processor, plugin.host, take.sound, { at (12.0), at (14.0) });
    CHECK (engine.getStatus() == Status::outside);

    play (plugin.processor, plugin.host, other, whole (other));
    CHECK (engine.getStatus() == Status::changed);

    play (plugin.processor, plugin.host, late, whole (late));
    CHECK (engine.getStatus() == Status::shifted);
    CHECK (engine.getShiftMs() == 50);

    idle (plugin.processor, plugin.host, 0.1);
    CHECK (engine.getStatus() == Status::stopped);
    CHECK (engine.getShiftMs() == 0);
}

TEST_CASE ("la position de lecture est dite à la fenêtre", "[scanmode]")
{
    const auto take = makeTake();
    Plugin plugin;
    auto& engine = plugin.engine();
    CHECK_FALSE (engine.isPlaying());

    play (plugin.processor, plugin.host, take.sound, { at (1.0), at (2.0) });
    CHECK (engine.isPlaying());
    CHECK (engine.getPlayPosition() == at (2.0));

    plugin.host.givesPosition = false;
    idle (plugin.processor, plugin.host, 0.1);
    CHECK_FALSE (engine.isPlaying());
    CHECK (engine.getPlayPosition() == -1);
}

TEST_CASE ("quand l'hôte n'appelle plus, la lecture est tenue pour arrêtée", "[scanmode]")
{
    const auto take = makeTake();
    Plugin plugin;
    auto& engine = plugin.engine();
    plugin.processor.setMode (Mode::scan);
    engine.setArmed (true);
    play (plugin.processor, plugin.host, take.sound, { 0, at (2.0) });
    REQUIRE (engine.getStatus() == Status::scanning);

    // Not one block more: the host has switched the track off.
    for (int i = 0; i < 5; ++i)
        engine.tick();

    CHECK (engine.isPlaying());

    for (int i = 0; i < 5; ++i)
        engine.tick();

    CHECK_FALSE (engine.isPlaying());
    CHECK_FALSE (engine.isArmed());
    CHECK (engine.waitForDigestion (20000));
    CHECK (engine.getScan()->getPassages().size() == 1);
    CHECK (engine.getStatus() == Status::stopped);
}

TEST_CASE ("les passages non reconnus sont retenus pour la bande", "[scanmode]")
{
    const auto take = makeTake();
    const auto other = otherSong();
    Plugin plugin;
    auto& engine = plugin.engine();
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, whole (take.sound)));
    engine.tick();
    CHECK (engine.getChangedSpans().empty());

    // The take as it was scanned: nothing to hold against it.
    play (plugin.processor, plugin.host, take.sound, { at (2.0), at (4.0) });
    engine.tick();
    CHECK (engine.getChangedSpans().empty());

    play (plugin.processor, plugin.host, other, { at (2.0), at (4.0) });
    engine.tick();
    const auto spans = engine.getChangedSpans();
    REQUIRE_FALSE (spans.empty());
    CHECK (std::abs (spans.front().first - at (2.0)) <= at (0.2));
    CHECK (std::abs (spans.back().second - at (4.0)) <= at (0.2));

    std::int64_t covered = 0;

    for (const auto& span : spans)
    {
        CHECK (span.second > span.first);
        covered += span.second - span.first;
    }

    CHECK (covered >= at (1.6));

    // Heard again as it was scanned: no longer held against it.
    idle (plugin.processor, plugin.host, 0.1);
    play (plugin.processor, plugin.host, take.sound, { at (1.0), at (5.0) });
    engine.tick();
    CHECK (engine.getChangedSpans().empty());

    // A new scan of the place wipes them too.
    idle (plugin.processor, plugin.host, 0.1);
    play (plugin.processor, plugin.host, other, { at (2.0), at (4.0) });
    engine.tick();
    REQUIRE_FALSE (engine.getChangedSpans().empty());
    idle (plugin.processor, plugin.host, 0.1);
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, other, { at (2.0), at (4.0) }));
    engine.tick();
    CHECK (engine.getChangedSpans().empty());
}

TEST_CASE ("bilan d'export : 100 % sur la prise scannée", "[scanmode]")
{
    const auto take = makeTake();
    Plugin plugin;
    auto& engine = plugin.engine();
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, whole (take.sound)));
    CHECK_FALSE (engine.getExportSummary().known);

    plugin.processor.setNonRealtime (true);
    play (plugin.processor, plugin.host, take.sound, whole (take.sound));
    const auto summary = engine.getExportSummary();
    CHECK (summary.known);
    CHECK (summary.recognised == 100);
    CHECK (summary.changed == 0);
    CHECK (summary.outside == 0);
    CHECK_FALSE (summary.shiftKnown);
}

TEST_CASE ("bilan d'export : ce qui dépasse du scan est compté hors scan", "[scanmode]")
{
    const auto take = makeTake();
    Plugin plugin;
    auto& engine = plugin.engine();
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, { 0, at (4.0) }));

    plugin.processor.setNonRealtime (true);
    play (plugin.processor, plugin.host, take.sound, { 0, at (8.0) });
    const auto summary = engine.getExportSummary();
    CHECK (summary.known);
    CHECK (summary.recognised + summary.changed + summary.outside == 100);
    CHECK (summary.recognised >= 48);
    CHECK (summary.recognised <= 51);
    CHECK (summary.outside >= 49);
    CHECK (summary.changed <= 1);
}

TEST_CASE ("prise déplacée de 50 ms : le bilan dit non, et de combien", "[scanmode]")
{
    const auto take = makeTake();
    const auto late = moved (take.sound, 2400);
    Plugin plugin;
    auto& engine = plugin.engine();
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, whole (take.sound)));

    plugin.processor.setNonRealtime (true);
    play (plugin.processor, plugin.host, late, whole (late));
    const auto summary = engine.getExportSummary();
    CHECK (summary.known);
    CHECK (summary.recognised < 40);
    CHECK (summary.shiftKnown);
    CHECK (summary.shiftMs == 50);
}

TEST_CASE ("une lecture ordinaire ne touche pas au bilan, un nouvel export repart de zéro", "[scanmode]")
{
    const auto take = makeTake();
    const auto other = otherSong();
    Plugin plugin;
    auto& engine = plugin.engine();
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, whole (take.sound)));

    plugin.processor.setNonRealtime (true);
    play (plugin.processor, plugin.host, take.sound, whole (take.sound));
    REQUIRE (engine.getExportSummary().recognised == 100);

    // Back to work: what is played now is not an export.
    plugin.processor.setNonRealtime (false);
    idle (plugin.processor, plugin.host, 0.1);
    play (plugin.processor, plugin.host, other, whole (other));
    CHECK (engine.getExportSummary().known);
    CHECK (engine.getExportSummary().recognised == 100);

    // Another export, of something else: its own figures.
    plugin.processor.setNonRealtime (true);
    play (plugin.processor, plugin.host, other, whole (other));
    CHECK (engine.getExportSummary().known);
    CHECK (engine.getExportSummary().recognised < 5);
    CHECK (engine.getExportSummary().changed > 95);

    // And one right after the other, without a stop in between: the host starts again from the top.
    play (plugin.processor, plugin.host, take.sound, whole (take.sound));
    CHECK (engine.getExportSummary().recognised >= 85);
}

//==============================================================================
TEST_CASE ("le mode, le scan et l'échelle de la bande sont enregistrés avec le projet", "[scanmode]")
{
    const auto take = makeTake();
    Plugin plugin;
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, whole (take.sound)));
    CHECK (juce::exactlyEqual (plugin.processor.getStripSeconds(), 10.0));
    plugin.processor.setStripSeconds (20.0);
    const auto scanned = plugin.engine().getScan();

    LaVoixProcessor reopened;
    load (reopened, saved (plugin.processor));
    CHECK (reopened.getMode() == Mode::scan);
    CHECK (reopened.getScanEngine().getScan()->getPassages() == scanned->getPassages());
    CHECK (juce::exactlyEqual (reopened.getScanEngine().getScan()->getSampleRate(), sampleRate));
    CHECK (juce::exactlyEqual (reopened.getStripSeconds(), 20.0));

    // And the scan is found again once the reopened plugin plays.
    FakeHost host;
    REQUIRE (prepare (reopened, 2, 2, sampleRate, 512));
    play (reopened, host, take.sound, whole (take.sound));
    CHECK (reopened.getScanEngine().getStatus() == Status::recognised);
}

TEST_CASE ("l'échelle de la bande reste dans ses limites", "[scanmode]")
{
    LaVoixProcessor processor;
    processor.setStripSeconds (0.1);
    CHECK (juce::exactlyEqual (processor.getStripSeconds(), 2.5));
    processor.setStripSeconds (1.0e9);
    CHECK (juce::exactlyEqual (processor.getStripSeconds(), 2560.0));

    for (const char* nonsense : { "abc", "", "nan", "-4", "1e99" })
    {
        LaVoixProcessor reopened;
        reopened.setStripSeconds (40.0);
        load (reopened, withProperty (saved (processor), "stripSeconds", nonsense));
        INFO ("« " << nonsense << " »");
        CHECK (reopened.getStripSeconds() >= 2.5);
        CHECK (reopened.getStripSeconds() <= 2560.0);
    }
}

TEST_CASE ("ni l'état armé ni le bilan ne sont enregistrés", "[scanmode]")
{
    const auto take = makeTake();
    Plugin plugin;
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, whole (take.sound)));
    plugin.processor.setNonRealtime (true);
    play (plugin.processor, plugin.host, take.sound, whole (take.sound));
    plugin.processor.setNonRealtime (false);
    REQUIRE (plugin.engine().getExportSummary().known);
    plugin.engine().setArmed (true);
    REQUIRE (plugin.engine().isArmed());
    const auto project = saved (plugin.processor);

    LaVoixProcessor reopened;
    load (reopened, project);
    CHECK (reopened.getMode() == Mode::scan);
    CHECK_FALSE (reopened.getScanEngine().isArmed());
    CHECK_FALSE (reopened.getScanEngine().getExportSummary().known);

    // Reopening a project over a plugin that was about to scan: it no longer is.
    load (plugin.processor, project);
    CHECK_FALSE (plugin.engine().isArmed());
}

TEST_CASE ("un projet d'avant s'ouvre en Live, sans scan", "[scanmode]")
{
    const auto take = makeTake();
    Plugin plugin;
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, whole (take.sound)));
    plugin.processor.setStripSeconds (80.0);

    LaVoixProcessor fresh;
    auto old = saved (fresh);
    REQUIRE (propertyOf (old, "scan").isEmpty());

    for (const char* property : { "mode", "scan", "stripSeconds" })
        old = withProperty (old, property, nullptr);

    load (plugin.processor, old);
    CHECK (plugin.processor.getMode() == Mode::live);
    CHECK (plugin.engine().getScan()->isEmpty());
    CHECK (juce::exactlyEqual (plugin.processor.getStripSeconds(), 10.0));
}

TEST_CASE ("la prise scannée pèse moins de 100 ko par minute dans le projet", "[scanmode]")
{
    const auto take = makeTake();
    Plugin plugin;
    const auto before = saved (plugin.processor).getSize();
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, whole (take.sound)));
    const auto after = saved (plugin.processor).getSize();
    const double seconds = plugin.engine().getScan()->getScannedSeconds();
    REQUIRE (seconds > 9.0);
    REQUIRE (after > before);

    const double perMinute = (double) (after - before) * 60.0 / seconds;
    INFO (perMinute << " octets par minute");
    CHECK (perMinute < 100000.0);
}

TEST_CASE ("vingt minutes tiennent ; à trente le plugin le dit et n'efface rien", "[scanmode]")
{
    const auto take = makeTake();

    SECTION ("vingt minutes, et dix secondes de plus")
    {
        Plugin plugin;
        auto& engine = plugin.engine();
        plugin.processor.setMode (Mode::scan);
        engine.setScan (fabricatedScan (1200.0));
        REQUIRE (engine.getScan()->getScannedSeconds() > 1199.0);

        REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, whole (take.sound)));
        CHECK (engine.getStatus() == Status::stopped);
        CHECK (engine.getScan()->getPassages().size() == 2);
        CHECK (engine.getScan()->getScannedSeconds() > 1209.0);

        // And all of it goes into the project and comes back.
        LaVoixProcessor reopened;
        load (reopened, saved (plugin.processor));
        CHECK (reopened.getScanEngine().getScan()->getPassages() == engine.getScan()->getPassages());
    }

    SECTION ("à deux secondes de la limite")
    {
        Plugin plugin;
        auto& engine = plugin.engine();
        plugin.processor.setMode (Mode::scan);
        engine.setScan (fabricatedScan (1798.0));
        engine.setArmed (true);

        play (plugin.processor, plugin.host, take.sound, whole (take.sound));
        CHECK_FALSE (engine.isArmed());
        idle (plugin.processor, plugin.host, 0.3);
        REQUIRE (engine.waitForDigestion (20000));
        CHECK (engine.getStatus() == Status::full);

        // While the host plays, the witness says what it always says.
        play (plugin.processor, plugin.host, take.sound, { 0, at (1.5) });
        CHECK (engine.getStatus() == Status::recognised);
        idle (plugin.processor, plugin.host, 0.3);
        CHECK (engine.getStatus() == Status::full);

        const auto scanned = engine.getScan();
        CHECK (scanned->getScannedSeconds() <= 1801.0);
        CHECK (scanned->getScannedSeconds() >= 1798.0);

        scan::Cell cell;
        CHECK (scanned->cellAt (200000, cell));
        CHECK (scanned->cellAt (200000 + 179799, cell));

        // Said, at rest, until the next Scanner or Effacer.
        engine.setArmed (true);
        CHECK (engine.getStatus() != Status::full);
        engine.setArmed (false);
        play (plugin.processor, plugin.host, take.sound, { 0, at (1.0) });
        engine.setArmed (true);
        play (plugin.processor, plugin.host, take.sound, { at (1.0), at (2.0) });
        CHECK_FALSE (engine.isArmed());
        idle (plugin.processor, plugin.host, 0.3);
        REQUIRE (engine.waitForDigestion (20000));
        CHECK (engine.getStatus() == Status::full);
        engine.erase();
        CHECK (engine.getStatus() != Status::full);
    }
}

TEST_CASE ("Effacer oublie tout", "[scanmode]")
{
    const auto take = makeTake();
    Plugin plugin;
    auto& engine = plugin.engine();
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, whole (take.sound)));
    REQUIRE_FALSE (engine.getScan()->isEmpty());
    engine.setArmed (true);

    engine.erase();
    CHECK (engine.getScan()->isEmpty());
    CHECK_FALSE (engine.isArmed());
    CHECK (engine.getStatus() == Status::noScan);
    CHECK (propertyOf (saved (plugin.processor), "scan").isEmpty());

    // What is played next is recognised as nothing.
    play (plugin.processor, plugin.host, take.sound, { 0, at (2.0) });
    CHECK (engine.getStatus() == Status::noScan);
    engine.tick();
    CHECK (engine.getChangedSpans().empty());
}

TEST_CASE ("un passage capté avant Effacer ne revient pas", "[scanmode]")
{
    const auto take = makeTake();
    Plugin plugin;
    auto& engine = plugin.engine();
    plugin.processor.setMode (Mode::scan);
    engine.setArmed (true);
    play (plugin.processor, plugin.host, take.sound, { 0, at (3.0) });

    // Effacer as soon as the playback stops: nothing has been digested yet.
    engine.erase();
    idle (plugin.processor, plugin.host, 0.3);
    CHECK (engine.waitForDigestion (20000));
    CHECK (engine.getScan()->isEmpty());

    // Nor does a project loaded meanwhile get it.
    engine.setArmed (true);
    play (plugin.processor, plugin.host, take.sound, { 0, at (3.0) });
    LaVoixProcessor empty;
    empty.setMode (Mode::scan);
    load (plugin.processor, saved (empty));
    idle (plugin.processor, plugin.host, 0.3);
    CHECK (engine.waitForDigestion (20000));
    CHECK (engine.getScan()->isEmpty());

    // The next scan is a good one.
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, { 0, at (3.0) }));
    CHECK (engine.getScan()->getPassages().size() == 1);
}

TEST_CASE ("Scanner, mode et Effacer en rafale pendant la lecture : rien ne plante", "[scanmode]")
{
    const auto take = makeTake();
    Plugin plugin;
    auto& engine = plugin.engine();
    juce::Random random (20261209);
    int gestures = 0;

    for (int pass = 0; pass < 3; ++pass)
    {
        play (plugin.processor, plugin.host, take.sound, { 0, at (3.0) }, { 512 }, [&] (int index)
        {
            if (index % 2 != 0)
                return;

            ++gestures;

            switch (random.nextInt (6))
            {
                case 0:  engine.setArmed (! engine.isArmed()); break;
                case 1:  plugin.processor.setMode (plugin.processor.getMode() == Mode::live ? Mode::scan : Mode::live); break;
                case 2:  engine.erase(); break;
                case 3:  engine.tick(); break;
                case 4:  (void) engine.getStatus(); (void) engine.getChangedSpans(); break;
                default: plugin.processor.setMode (Mode::scan); engine.setArmed (true); break;
            }
        });

        idle (plugin.processor, plugin.host, 0.05);
    }

    CHECK (gestures >= 100);
    idle (plugin.processor, plugin.host, 0.3);
    CHECK (engine.waitForDigestion (20000));
    CHECK (plugin.processor.getLatencySamples() == 9600);

    // After all that, a scan still works.
    engine.erase();
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, { 0, at (3.0) }));
    CHECK (engine.getScan()->getPassages().size() == 1);
}

TEST_CASE ("le plugin détruit en plein scan", "[scanmode]")
{
    const auto take = makeTake();

    for (int i = 0; i < 3; ++i)
    {
        Plugin plugin;
        plugin.processor.setMode (Mode::scan);
        plugin.engine().setArmed (true);
        play (plugin.processor, plugin.host, take.sound, { 0, at (1.0 + i) });

        if (i == 1)
            plugin.engine().tick(); // the digestion is under way when everything goes
    }

    SUCCEED();
}

//==============================================================================
TEST_CASE ("l'hôte ne donne pas la position : aucun scan, le témoin le dit", "[scanmode]")
{
    const auto take = makeTake();
    Plugin plugin;
    auto& engine = plugin.engine();
    plugin.processor.setMode (Mode::scan);
    plugin.host.givesPosition = false;
    engine.setArmed (true);

    play (plugin.processor, plugin.host, take.sound, { 0, at (3.0) });
    CHECK (engine.getStatus() == Status::noPosition);
    CHECK (engine.getPlayPosition() == -1);
    idle (plugin.processor, plugin.host, 0.3);
    CHECK (engine.waitForDigestion (5000));
    CHECK (engine.getScan()->isEmpty());

    // With a scan, and a host that stops saying where it is: said too.
    plugin.host.givesPosition = true;
    engine.setArmed (false);
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, { 0, at (3.0) }));
    plugin.host.givesPosition = false;
    play (plugin.processor, plugin.host, take.sound, { 0, at (3.0) });
    CHECK (engine.getStatus() == Status::noPosition);
    engine.tick();
    CHECK (engine.getChangedSpans().empty());
}

TEST_CASE ("positions négatives : rien n'est scanné", "[scanmode]")
{
    const auto take = makeTake();
    Plugin plugin;
    auto& engine = plugin.engine();
    plugin.processor.setMode (Mode::scan);
    engine.setArmed (true);

    // The count-in before the song.
    play (plugin.processor, plugin.host, take.sound, { -at (2.0), -at (0.5) });
    CHECK (engine.getStatus() == Status::noPosition);
    idle (plugin.processor, plugin.host, 0.3);
    CHECK (engine.waitForDigestion (5000));
    CHECK (engine.getScan()->isEmpty());

    // A count-in that runs into the song: scanned from the song's start.
    engine.setArmed (true);
    play (plugin.processor, plugin.host, take.sound, { -at (1.0) - 100, at (3.0) });
    CHECK (engine.getStatus() == Status::scanning);
    idle (plugin.processor, plugin.host, 0.3);
    REQUIRE (engine.waitForDigestion (20000));
    REQUIRE (engine.getScan()->getPassages().size() == 1);
    CHECK (engine.getScan()->getStart() >= 0);
    CHECK (engine.getScan()->getStart() <= at (0.05));
    CHECK (engine.getScan()->getEnd() >= at (2.9));
}

TEST_CASE ("l'hôte dit lecture sans avancer : rien n'est scanné, rien ne plante", "[scanmode]")
{
    const auto take = makeTake();
    Plugin plugin;
    auto& engine = plugin.engine();
    plugin.processor.setMode (Mode::scan);
    engine.setArmed (true);

    juce::AudioBuffer<float> block (2, 512);
    juce::MidiBuffer midi;
    plugin.host.playing = true;
    plugin.host.position = at (1.0);

    for (int i = 0; i < 300; ++i)
    {
        for (int ch = 0; ch < 2; ++ch)
            block.copyFrom (ch, 0, take.sound, 0, 512 * i, 512);

        plugin.processor.processBlock (block, midi);
    }

    CHECK (engine.getStatus() == Status::noPosition);
    idle (plugin.processor, plugin.host, 0.3);
    CHECK (engine.waitForDigestion (5000));
    CHECK (engine.getScan()->isEmpty());

    // Once it moves again, it is scanned.
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, { 0, at (3.0) }));
    CHECK (engine.getScan()->getPassages().size() == 1);
}

TEST_CASE ("la fréquence a changé depuis le scan", "[scanmode]")
{
    const auto take = makeTake();
    Plugin plugin;
    auto& engine = plugin.engine();
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, whole (take.sound)));
    const auto scanned = engine.getScan();

    // The project goes from 48 to 44.1 kHz.
    REQUIRE (prepare (plugin.processor, 2, 2, 44100.0, 512));
    CHECK (engine.getStatus() == Status::otherRate);
    CHECK (engine.getScan() == scanned);

    play (plugin.processor, plugin.host, take.sound, whole (take.sound));
    CHECK (engine.getStatus() == Status::otherRate);
    engine.tick();
    CHECK (engine.getChangedSpans().empty());

    // Saved again as it is.
    LaVoixProcessor reopened;
    load (reopened, saved (plugin.processor));
    CHECK (reopened.getScanEngine().getScan()->getPassages() == scanned->getPassages());
    CHECK (juce::exactlyEqual (reopened.getScanEngine().getScan()->getSampleRate(), 48000.0));
}

TEST_CASE ("Scanner ne s'arme pas tant qu'un scan fait à une autre fréquence est là", "[scanmode]")
{
    const auto take = makeTake();
    Plugin plugin;
    auto& engine = plugin.engine();
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, whole (take.sound)));
    const auto scanned = engine.getScan();

    REQUIRE (prepare (plugin.processor, 2, 2, 44100.0, 512));
    CHECK (juce::exactlyEqual (engine.getSampleRate(), 44100.0));
    idle (plugin.processor, plugin.host, 0.1);

    // Nothing is replaced behind the user's back: the old scan must be erased first.
    engine.setArmed (true);
    CHECK_FALSE (engine.isArmed());
    play (plugin.processor, plugin.host, take.sound, { 0, at (3.0, 44100.0) });
    idle (plugin.processor, plugin.host, 0.3);
    REQUIRE (engine.waitForDigestion (20000));
    CHECK (engine.getScan() == scanned);
    CHECK (engine.getStatus() == Status::otherRate);

    engine.erase();
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, { 0, at (3.0, 44100.0) }));
    CHECK (juce::exactlyEqual (engine.getScan()->getSampleRate(), 44100.0));
    CHECK (engine.getScan()->getPassages().size() == 1);
    CHECK (engine.getStatus() == Status::stopped);
}

TEST_CASE ("un rendu fait à une autre fréquence que le scan le dit", "[scanmode]")
{
    const auto take = makeTake();
    Plugin plugin;
    auto& engine = plugin.engine();
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, whole (take.sound)));

    // At the scan's own rate, nothing of the sort.
    plugin.processor.setNonRealtime (true);
    play (plugin.processor, plugin.host, take.sound, whole (take.sound));
    CHECK (engine.getExportSummary().known);
    CHECK_FALSE (engine.getExportSummary().otherRate);
    plugin.processor.setNonRealtime (false);
    idle (plugin.processor, plugin.host, 0.1);

    // The host renders at 44.1 kHz a project scanned at 48.
    REQUIRE (prepare (plugin.processor, 2, 2, 44100.0, 512));
    plugin.processor.setNonRealtime (true);
    play (plugin.processor, plugin.host, take.sound, whole (take.sound));

    const auto summary = engine.getExportSummary();
    CHECK (summary.known);
    CHECK (summary.otherRate);
    CHECK (juce::exactlyEqual (summary.renderRate, 44100.0));
    CHECK (juce::exactlyEqual (summary.scanRate, 48000.0));
    CHECK (summary.recognised == 0);

    // In Live, the scan is nobody's business.
    plugin.processor.setNonRealtime (false);
    idle (plugin.processor, plugin.host, 0.1);
    plugin.processor.setMode (Mode::live);
    plugin.processor.setNonRealtime (true);
    play (plugin.processor, plugin.host, take.sound, whole (take.sound));
    CHECK (engine.getExportSummary().otherRate); // the last render made in Scan mode still stands
    plugin.processor.setNonRealtime (false);
}

TEST_CASE ("le bilan d'export s'efface quand le scan change", "[scanmode]")
{
    const auto take = makeTake();
    Plugin plugin;
    auto& engine = plugin.engine();
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, whole (take.sound)));

    const auto render = [&]
    {
        plugin.processor.setNonRealtime (true);
        play (plugin.processor, plugin.host, take.sound, whole (take.sound));
        plugin.processor.setNonRealtime (false);
        idle (plugin.processor, plugin.host, 0.1);
        REQUIRE (engine.getExportSummary().known);
    };

    // A passage scanned again: what the export said was said of another scan.
    render();
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, { at (2.0), at (4.0) }));
    CHECK_FALSE (engine.getExportSummary().known);

    render();
    engine.erase();
    CHECK_FALSE (engine.getExportSummary().known);

    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, whole (take.sound)));
    render();
    const auto project = saved (plugin.processor);
    load (plugin.processor, project);
    CHECK_FALSE (engine.getExportSummary().known);
}

TEST_CASE ("le bilan d'export voit une fin de prise qui a changé", "[scanmode]")
{
    const auto take = makeTake();
    Plugin plugin;
    auto& engine = plugin.engine();
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, whole (take.sound)));

    // The last 50 ms of what is rendered are no longer what was scanned.
    juce::AudioBuffer<float> song;
    song.makeCopyOf (take.sound);
    const auto other = heldNote (71.0, 0.2);

    for (int i = 0; i < (int) at (0.05); ++i)
        song.setSample (0, (int) at (7.95) + i, 0.2f * other.getSample (0, i));

    plugin.processor.setNonRealtime (true);
    play (plugin.processor, plugin.host, song, { at (7.0), at (8.0) });
    plugin.processor.setNonRealtime (false);
    idle (plugin.processor, plugin.host, 0.1);

    const auto summary = engine.getExportSummary();
    // 99 cells were read: 85 hold, and the 14 that had or followed the
    // change do not - the last nine among them, judged when the render ends.
    REQUIRE (summary.known);
    CHECK (summary.changed >= 12);
    CHECK (summary.recognised <= 88);
    CHECK (summary.recognised >= 80);
}

TEST_CASE ("près de la limite, re-scanner la même boucle ne remplit pas le scan", "[scanmode]")
{
    const auto take = makeTake();
    Plugin plugin;
    auto& engine = plugin.engine();
    plugin.processor.setMode (Mode::scan);
    engine.setScan (fabricatedScan (1790.0));
    CHECK (std::abs (engine.getRoomSeconds() - 10.0) < 0.1);

    // Eight passes of two seconds over the same place: sixteen seconds
    // heard, two seconds more in the scan.
    engine.setArmed (true);

    for (int pass = 0; pass < 8; ++pass)
    {
        play (plugin.processor, plugin.host, take.sound, { at (6.0), at (8.0) });
        REQUIRE (engine.waitForDigestion (20000));
        idleTicks (plugin, 1);
    }

    CHECK (engine.isArmed());
    idle (plugin.processor, plugin.host, 0.3);
    REQUIRE (engine.waitForDigestion (20000));
    CHECK (engine.getStatus() != Status::full);
    CHECK (engine.getScan()->getScannedSeconds() < 1792.5);
    CHECK (engine.getScan()->getScannedSeconds() > 1791.5);
    CHECK (std::abs (engine.getRoomSeconds() - (1800.0 - engine.getScan()->getScannedSeconds())) < 0.01);
}

TEST_CASE ("un hôte aux très gros blocs n'est pas pris pour arrêté entre deux blocs", "[scanmode]")
{
    // 16384 samples at 44.1 kHz: a block every 371 ms, seven ticks apart.
    const double rate = 44100.0;
    auto song = quiet (6.0);
    Plugin plugin (rate, 2, 16384);
    auto& engine = plugin.engine();
    plugin.processor.setMode (Mode::scan);
    engine.setArmed (true);

    for (int block = 0; block < 12; ++block)
    {
        play (plugin.processor, plugin.host, song, { 16384 * block, 16384 * (block + 1) }, { 16384 });

        for (int tick = 0; tick < 8; ++tick)
        {
            engine.tick();
            CHECK (engine.isPlaying());
            CHECK (engine.isArmed());
        }
    }

    // And when it does stop calling: three blocks' worth of silence, no more.
    for (int tick = 0; tick < 23; ++tick)
        engine.tick();

    CHECK_FALSE (engine.isPlaying());
    CHECK_FALSE (engine.isArmed());
}

TEST_CASE ("un scan illisible dans le projet : le plugin s'ouvre sans scan, le reste est lu", "[scanmode]")
{
    const auto take = makeTake();
    Plugin plugin;
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, whole (take.sound)));
    plugin.processor.setBreathSensitivity (73.0f);
    const auto project = saved (plugin.processor);
    const auto text = propertyOf (project, "scan");
    REQUIRE (text.length() > 100);

    // Cut short, its start missing, something else altogether, twice over,
    // and one character of its header changed.
    const juce::String damaged[] = { text.substring (0, text.length() / 2), text.substring (3),
                                     "n'importe quoi", text + text,
                                     text.substring (0, 12) + (text[12] == 'A' ? "B" : "A") + text.substring (13) };

    for (const auto& unreadable : damaged)
    {
        Plugin other;
        REQUIRE (scanWithPlugin (other.processor, other.host, take.sound, { 0, at (2.0) }));
        other.processor.setMode (Mode::live);
        load (other.processor, withProperty (project, "scan", unreadable.toRawUTF8()));

        CHECK (other.processor.getMode() == Mode::scan);
        CHECK (juce::exactlyEqual (other.processor.getBreathSensitivity(), 73.0f));
        CHECK (other.engine().getScan()->isEmpty());
        CHECK (other.engine().getStatus() == Status::noScan);

        // And it plays.
        play (other.processor, other.host, take.sound, { 0, at (1.0) });
        CHECK (other.engine().getStatus() == Status::noScan);
    }
}

TEST_CASE ("blocs de 1, 0 et 8192 échantillons pendant le scan : le même scan", "[scanmode]")
{
    const auto take = makeTake();

    const auto scanWith = [&] (const std::vector<int>& blocks)
    {
        Plugin plugin (sampleRate, 2, 8192);
        plugin.processor.setMode (Mode::scan);
        plugin.engine().setArmed (true);
        play (plugin.processor, plugin.host, take.sound, whole (take.sound), blocks);
        idle (plugin.processor, plugin.host, 0.3);
        REQUIRE (plugin.engine().waitForDigestion (20000));
        return plugin.engine().getScan();
    };

    const auto reference = scanWith ({ 512 });
    REQUIRE (reference->getPassages().size() == 1);

    CHECK (scanWith ({ 1, 0, 8192, 333 })->getPassages() == reference->getPassages());
    CHECK (scanWith ({ 8192 })->getPassages() == reference->getPassages());
    CHECK (scanWith ({ 64, 0, 0, 7 })->getPassages() == reference->getPassages());
}

TEST_CASE ("la file déborde pendant le scan : le passage est abandonné, le suivant est bon", "[scanmode]")
{
    // Nobody empties the queue for a whole long reading: it overflows.
    auto longSong = quiet (150.0);
    const auto take = makeTake();

    for (int i = 0; i < 15; ++i)
        mixIn (longSong, take.sound, 10.0 * i, sampleRate);

    Plugin plugin;
    auto& engine = plugin.engine();
    plugin.processor.setMode (Mode::scan);
    engine.setArmed (true);
    play (plugin.processor, plugin.host, longSong, whole (longSong));
    idle (plugin.processor, plugin.host, 0.3);
    REQUIRE (engine.waitForDigestion (30000));

    // Never a passage with holes: whatever was kept is whole cells in a row.
    for (const auto& passage : engine.getScan()->getPassages())
        CHECK (passage.cells.size() >= 50);

    CHECK (engine.getScan()->getScannedSeconds() < 149.0);

    // And it is known, until the next press on Scanner or Effacer.
    CHECK_FALSE (engine.hasDroppedPassage());
    engine.tick();
    CHECK (engine.hasDroppedPassage());
    engine.setArmed (true);
    CHECK_FALSE (engine.hasDroppedPassage());
    engine.setArmed (false);

    engine.erase();
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, whole (take.sound)));
    engine.tick();
    CHECK_FALSE (engine.hasDroppedPassage());
    REQUIRE (engine.getScan()->getPassages().size() == 1);
    CHECK (engine.getScan()->getScannedSeconds() > 9.0);
}

TEST_CASE ("aucune allocation pendant le scan, la comparaison, et au bloc où un scan arrive", "[scanmode]")
{
    const auto take = makeTake();
    const auto late = moved (take.sound, 2400);
    Plugin plugin;
    auto& engine = plugin.engine();
    plugin.processor.setMode (Mode::scan);

    juce::AudioBuffer<float> block (2, 512);
    juce::MidiBuffer midi;
    long allocations = 0;

    const auto run = [&] (const juce::AudioBuffer<float>* song, int numBlocks)
    {
        plugin.host.playing = song != nullptr;

        for (int i = 0; i < numBlocks; ++i)
        {
            block.clear();

            if (song != nullptr)
                for (int ch = 0; ch < 2; ++ch)
                    block.copyFrom (ch, 0, *song, 0, 512 * i, 512);

            plugin.host.position = song != nullptr ? 512 * i : plugin.host.position;

            const AllocationGuard guard;
            plugin.processor.processBlock (block, midi);
            allocations += guard.getCount();
        }
    };

    const int blocksInTake = take.sound.getNumSamples() / 512;

    // A first pass so that everything that settles has settled.
    run (&take.sound, 20);
    run (nullptr, 40);
    allocations = 0;

    engine.setArmed (true);
    run (&take.sound, blocksInTake);
    CHECK (engine.getStatus() == Status::scanning);
    run (nullptr, 40);

    // The scan arrives between two blocks.
    REQUIRE (engine.waitForDigestion (20000));
    REQUIRE_FALSE (engine.getScan()->isEmpty());
    run (&take.sound, blocksInTake);
    CHECK (engine.getStatus() == Status::recognised);

    // Another one arrives while the host plays; then the take, moved.
    engine.erase();
    run (&late, blocksInTake);
    engine.setScan (fabricatedScan (60.0, 0));
    run (&late, blocksInTake);

    CHECK (allocations == 0);
}

TEST_CASE ("le de-esser part de la place des sifflantes du scan", "[scanmode]")
{
    const auto take = makeTake();
    Plugin scanning;
    REQUIRE (scanWithPlugin (scanning.processor, scanning.host, take.sound, whole (take.sound)));

    // The scan as it is, but for the place where the voice hisses.
    auto passages = scanning.engine().getScan()->getPassages();
    REQUIRE (passages.size() == 1);
    passages[0].sibilantHz = 7300.0f;

    // A plugin that has heard nothing of the voice: the analysis is where it starts.
    Plugin fresh;
    const float atStart = fresh.processor.getSignalPath().getSibilantFrequencyHz();
    REQUIRE (std::abs (atStart - 7300.0f) > 500.0f);
    fresh.processor.setMode (Mode::scan);
    fresh.engine().setScan (scan::Scan (sampleRate, passages));

    // A reading started in the middle of the held note, where nothing hisses.
    play (fresh.processor, fresh.host, take.sound, { at (7.55), at (7.75) });
    CHECK (std::abs (fresh.processor.getSignalPath().getSibilantFrequencyHz() - 7300.0f) < 1.0f);

    // In Live, nothing of the sort.
    Plugin inLive;
    inLive.engine().setScan (scan::Scan (sampleRate, passages));
    play (inLive.processor, inLive.host, take.sound, { at (7.55), at (7.75) });
    CHECK (juce::exactlyEqual (inLive.processor.getSignalPath().getSibilantFrequencyHz(), atStart));
}

#ifdef NDEBUG
TEST_CASE ("scanner et comparer ne coûtent pas plus que le Live", "[scanmode]")
{
    const auto take = makeTake();
    auto song = quiet (19.0);
    mixIn (song, take.sound, 0.0, sampleRate);
    mixIn (song, take.sound, 9.5, sampleRate);

    // Three plugins with the same past: one in Live, one that scans, one
    // that hears the take it has scanned.
    Plugin inLive, scanningOne, recognisingOne;
    play (inLive.processor, inLive.host, song, whole (song));
    idle (inLive.processor, inLive.host, 0.3);
    play (scanningOne.processor, scanningOne.host, song, whole (song));
    idle (scanningOne.processor, scanningOne.host, 0.3);
    scanningOne.processor.setMode (Mode::scan);
    scanningOne.engine().setArmed (true);
    REQUIRE (scanWithPlugin (recognisingOne.processor, recognisingOne.host, song, whole (song)));

    // The machine is never alone, and never the same for long: the three
    // are handed each block in turn, so that a slow moment weighs on all
    // of them alike.
    Plugin* const plugins[] = { &inLive, &scanningOne, &recognisingOne };
    std::chrono::steady_clock::duration spent[3] {};
    juce::AudioBuffer<float> block (2, 512);
    juce::MidiBuffer midi;
    const int length = song.getNumSamples();

    for (auto* plugin : plugins)
    {
        plugin->processor.setPlayHead (&plugin->host);
        plugin->host.playing = true;
    }

    for (int position = 0, turn = 0; position < length; position += 512, ++turn)
    {
        const int count = juce::jmin (512, length - position);

        for (int i = 0; i < 3; ++i)
        {
            const int which = (turn + i) % 3;
            auto& plugin = *plugins[which];
            block.setSize (2, count, false, false, true);

            for (int ch = 0; ch < 2; ++ch)
                block.copyFrom (ch, 0, song, 0, position, count);

            plugin.host.position = position;
            const auto start = std::chrono::steady_clock::now();
            plugin.processor.processBlock (block, midi);
            spent[which] += std::chrono::steady_clock::now() - start;
        }
    }

    CHECK (inLive.engine().getStatus() == Status::noScan);
    CHECK (scanningOne.engine().getStatus() == Status::scanning);
    CHECK (recognisingOne.engine().getStatus() == Status::recognised);

    const double live = std::chrono::duration<double> (spent[0]).count();
    const double scanning = std::chrono::duration<double> (spent[1]).count();
    const double recognising = std::chrono::duration<double> (spent[2]).count();
    INFO ("Live " << live << " s ; scan en cours " << scanning << " s ; prise reconnue " << recognising << " s");
    CHECK (scanning < 1.15 * live);
    CHECK (recognising < 1.15 * live);
}
#endif

//==============================================================================
// The choices made by hand: kept through a new scan, saved with the project.

namespace
{
using scan::Choice;
using scan::Kind;

/** The mark the scan has for the noise of this kind that starts around `seconds`. */
scan::Mark markOf (scan::Engine& engine, Kind kind, double seconds)
{
    const auto scanned = engine.getScan();
    const auto* mark = markNear (*scanned, kind, seconds, 0.05);
    REQUIRE (mark != nullptr);
    return *mark;
}

Choice choiceOf (Plugin& plugin, Kind kind, double seconds)
{
    return markOf (plugin.engine(), kind, seconds).choice;
}

void choose (Plugin& plugin, Kind kind, double seconds, Choice choice)
{
    plugin.processor.setMarkChoice (kind, markOf (plugin.engine(), kind, seconds).start, choice);
}

/** Three choices, one of each kind. */
void chooseThree (Plugin& plugin)
{
    choose (plugin, Kind::breath, Take::breathAt, Choice::kept);
    choose (plugin, Kind::click, Take::clickAloneAt, Choice::removed);
    choose (plugin, Kind::pop, Take::popAt, Choice::kept);
}

int numChoices (const scan::Scan& scanned)
{
    int count = 0;

    for (const auto& mark : scanned.getMarks())
        count += mark.choice != Choice::automatic ? 1 : 0;

    return count;
}

/** The same noises at the same places, with the same choices. */
bool sameMarks (const scan::Scan& a, const scan::Scan& b)
{
    const auto& ours = a.getMarks();
    const auto& theirs = b.getMarks();

    if (ours.size() != theirs.size())
        return false;

    for (size_t i = 0; i < ours.size(); ++i)
        if (ours[i].kind != theirs[i].kind || ours[i].start != theirs[i].start || ours[i].length != theirs[i].length
            || ours[i].choice != theirs[i].choice)
            return false;

    return true;
}

bool hasProperty (const juce::MemoryBlock& project, const char* name)
{
    const auto xml = juce::AudioProcessor::getXmlFromBinary (project.getData(), (int) project.getSize());
    REQUIRE (xml != nullptr);
    return xml->hasAttribute (name);
}
} // namespace

TEST_CASE ("re-scanner une prise inchangée garde les choix", "[scanmode]")
{
    const auto take = makeTake();
    Plugin plugin;
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, whole (take.sound)));
    chooseThree (plugin);
    const auto before = plugin.engine().getScan();
    REQUIRE (numChoices (*before) == 3);

    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, whole (take.sound)));
    const auto after = plugin.engine().getScan();
    REQUIRE (after->getTakeSerial() != before->getTakeSerial()); // it was scanned again
    CHECK (after->hasChoices());
    CHECK (numChoices (*after) == 3);
    CHECK (choiceOf (plugin, Kind::breath, Take::breathAt) == Choice::kept);
    CHECK (choiceOf (plugin, Kind::click, Take::clickAloneAt) == Choice::removed);
    CHECK (choiceOf (plugin, Kind::pop, Take::popAt) == Choice::kept);
}

TEST_CASE ("re-scanner un passage ne touche pas aux choix des autres", "[scanmode]")
{
    const auto take = makeTake();
    Plugin plugin;
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, whole (take.sound)));
    chooseThree (plugin);
    const auto before = plugin.engine().getScan();

    // The middle of the take, where the breath is: the pop lies before it, the click alone after.
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, { at (6.0), at (8.3) }));
    const auto after = plugin.engine().getScan();
    REQUIRE (after->getTakeSerial() != before->getTakeSerial());
    REQUIRE (after->getPassages().size() == 3);
    CHECK (choiceOf (plugin, Kind::pop, Take::popAt) == Choice::kept);
    CHECK (choiceOf (plugin, Kind::click, Take::clickAloneAt) == Choice::removed);

    // The breath was heard again where it was: its choice is its own still.
    CHECK (choiceOf (plugin, Kind::breath, Take::breathAt) == Choice::kept);
    CHECK (numChoices (*after) == 3);
}

TEST_CASE ("Effacer oublie les choix", "[scanmode]")
{
    const auto take = makeTake();
    Plugin plugin;
    auto& engine = plugin.engine();
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, whole (take.sound)));
    chooseThree (plugin);
    REQUIRE (engine.getScan()->hasChoices());
    REQUIRE (hasProperty (saved (plugin.processor), "scanChoices"));

    engine.erase();
    CHECK_FALSE (engine.getScan()->hasChoices());
    CHECK_FALSE (hasProperty (saved (plugin.processor), "scanChoices"));

    // The take scanned anew: nothing was decided for it.
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, whole (take.sound)));
    CHECK_FALSE (engine.getScan()->hasChoices());
    CHECK (numChoices (*engine.getScan()) == 0);
    CHECK_FALSE (hasProperty (saved (plugin.processor), "scanChoices"));
}

TEST_CASE ("le projet rechargé donne le même son et les mêmes choix", "[scanmode]")
{
    const auto take = makeTake();
    Plugin plugin;
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, whole (take.sound)));
    const auto bare = saved (plugin.processor); // the scan, and not a choice
    chooseThree (plugin);
    const auto project = saved (plugin.processor);
    REQUIRE (hasProperty (project, "scanChoices"));

    // A plugin just opened on the project: the same marks, the same choices...
    Plugin reopened;
    load (reopened.processor, project);
    REQUIRE (reopened.processor.getMode() == Mode::scan);
    CHECK (reopened.engine().getScan()->getPassages() == plugin.engine().getScan()->getPassages());
    CHECK (numChoices (*reopened.engine().getScan()) == 3);
    CHECK (sameMarks (*reopened.engine().getScan(), *plugin.engine().getScan()));

    // ...and the sound of a plugin just opened on the scan, where the same
    // choices are made by hand.
    Plugin byHand;
    load (byHand.processor, bare);
    chooseThree (byHand);

    const auto fromProject = play (reopened.processor, reopened.host, take.sound, whole (take.sound));
    const auto madeByHand = play (byHand.processor, byHand.host, take.sound, whole (take.sound));
    CHECK (reopened.engine().getStatus() == Status::recognised);
    CHECK (sameSound (fromProject, madeByHand));

    // Which is not the sound of the scan left to itself.
    Plugin untouched;
    load (untouched.processor, bare);
    CHECK_FALSE (sameSound (fromProject, play (untouched.processor, untouched.host, take.sound, whole (take.sound))));

    // Saved again, the project says the same.
    CHECK (propertyOf (saved (reopened.processor), "scanChoices") == propertyOf (project, "scanChoices"));
}

TEST_CASE ("un projet de la version 0.5.0 s'ouvre avec son scan", "[scanmode]")
{
    const auto take = makeTake();
    Plugin plugin;
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, whole (take.sound)));
    plugin.processor.setBreathSensitivity (73.0f);
    const auto scanned = plugin.engine().getScan();

    // What 0.5.0 wrote: the scan, and nothing about choices.
    const auto old = saved (plugin.processor);
    REQUIRE_FALSE (hasProperty (old, "scanChoices"));

    // It opens in a plugin where choices had been made: none of them stays.
    Plugin other;
    REQUIRE (scanWithPlugin (other.processor, other.host, take.sound, whole (take.sound)));
    chooseThree (other);
    other.processor.setMode (Mode::live);
    load (other.processor, old);

    CHECK (other.processor.getMode() == Mode::scan);
    CHECK (juce::exactlyEqual (other.processor.getBreathSensitivity(), 73.0f));
    CHECK (other.engine().getScan()->getPassages() == scanned->getPassages());
    CHECK_FALSE (other.engine().getScan()->hasChoices());
    CHECK_FALSE (hasProperty (saved (other.processor), "scanChoices"));

    play (other.processor, other.host, take.sound, whole (take.sound));
    CHECK (other.engine().getStatus() == Status::recognised);
}

TEST_CASE ("des choix illisibles ou orphelins sont ignorés", "[scanmode]")
{
    const auto take = makeTake();
    Plugin plugin;
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, whole (take.sound)));
    plugin.processor.setBreathSensitivity (73.0f);
    choose (plugin, Kind::breath, Take::breathAt, Choice::kept);
    const auto project = saved (plugin.processor);
    const auto text = propertyOf (project, "scanChoices");
    REQUIRE (text.isNotEmpty());
    const auto scanned = plugin.engine().getScan();

    // The rest of the project opens as if nothing was wrong.
    const auto opensWith = [&] (Plugin& other, const juce::String& choices)
    {
        other.processor.setMode (Mode::live);
        load (other.processor, withProperty (project, "scanChoices", choices.toRawUTF8()));
        CHECK (other.processor.getMode() == Mode::scan);
        CHECK (juce::exactlyEqual (other.processor.getBreathSensitivity(), 73.0f));
        CHECK (other.engine().getScan()->getPassages() == scanned->getPassages());
    };

    SECTION ("un texte abîmé")
    {
        // Cut short, something else altogether, a format of later days,
        // a place before the song, a kind nobody knows.
        const juce::String damaged[] = { text.dropLastCharacters (2), "n'importe quoi", "9" + text.substring (1),
                                         "1;b:-5:k", "1;x:12:k", text + ";;", ";" };

        for (const auto& unreadable : damaged)
        {
            INFO ("« " << unreadable << " »");
            Plugin other;
            opensWith (other, unreadable);
            CHECK_FALSE (other.engine().getScan()->hasChoices());

            play (other.processor, other.host, take.sound, whole (take.sound));
            CHECK (other.engine().getStatus() == Status::recognised);
            CHECK_FALSE (hasProperty (saved (other.processor), "scanChoices"));
        }
    }

    SECTION ("le choix d'une marque qui n'est pas là")
    {
        Plugin other;
        opensWith (other, "1;b:999999999:r;c:7:k");
        CHECK_FALSE (other.engine().getScan()->hasChoices());

        // Beside one that is: that one is taken.
        Plugin mixed;
        opensWith (mixed, text + ";p:999999999:r");
        CHECK (numChoices (*mixed.engine().getScan()) == 1);
        CHECK (choiceOf (mixed, Kind::breath, Take::breathAt) == Choice::kept);
        CHECK (propertyOf (saved (mixed.processor), "scanChoices") == text);
    }

    SECTION ("des choix sans scan")
    {
        for (const char* noScan : { (const char*) nullptr, "", "n'importe quoi" })
        {
            Plugin other;
            other.processor.setMode (Mode::live);
            load (other.processor, withProperty (project, "scan", noScan));
            CHECK (other.processor.getMode() == Mode::scan);
            CHECK (juce::exactlyEqual (other.processor.getBreathSensitivity(), 73.0f));
            CHECK (other.engine().getScan()->isEmpty());
            CHECK_FALSE (other.engine().getScan()->hasChoices());
            CHECK_FALSE (hasProperty (saved (other.processor), "scanChoices"));

            play (other.processor, other.host, take.sound, { 0, at (1.0) });
            CHECK (other.engine().getStatus() == Status::noScan);
        }
    }
}

TEST_CASE ("sans choix, rien de plus n'est écrit dans l'état", "[scanmode]")
{
    const auto take = makeTake();
    Plugin plugin;
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, whole (take.sound)));
    const auto bare = saved (plugin.processor);
    CHECK_FALSE (hasProperty (bare, "scanChoices"));

    // A choice: a few bytes more.
    choose (plugin, Kind::breath, Take::breathAt, Choice::kept);
    const auto chosen = saved (plugin.processor);
    CHECK (hasProperty (chosen, "scanChoices"));
    CHECK (chosen.getSize() > bare.getSize());
    CHECK (chosen.getSize() < bare.getSize() + 64);

    // Handed back to the settings: the project is what it was.
    choose (plugin, Kind::breath, Take::breathAt, Choice::automatic);
    CHECK (saved (plugin.processor) == bare);

    // Nor does a project opened with its choices leave any behind once they are given up.
    load (plugin.processor, chosen);
    REQUIRE (plugin.engine().getScan()->hasChoices());
    plugin.processor.clearMarkChoices();
    CHECK_FALSE (plugin.engine().getScan()->hasChoices());
    CHECK (saved (plugin.processor) == bare);
}

TEST_CASE ("l'hôte est prévenu quand un choix change, et seulement alors", "[scanmode]")
{
    struct Ears final : juce::AudioProcessorListener
    {
        void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override {}

        void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails& details) override
        {
            if (details.nonParameterStateChanged)
                ++stateChanges;
        }

        int stateChanges = 0;
    };

    const auto take = makeTake();
    Plugin plugin;
    Ears ears;
    plugin.processor.addListener (&ears);
    REQUIRE (scanWithPlugin (plugin.processor, plugin.host, take.sound, whole (take.sound)));
    pump (300);
    const int scanned = ears.stateChanges;

    // A choice: the project has something else to save.
    choose (plugin, Kind::breath, Take::breathAt, Choice::kept);
    CHECK (pumpUntil ([&] { return ears.stateChanges == scanned + 1; }));

    // The same choice again, one for a noise that is not there, one that
    // hands back a noise nobody had decided anything for: nothing to save.
    choose (plugin, Kind::breath, Take::breathAt, Choice::kept);
    plugin.processor.setMarkChoice (Kind::click, 123, Choice::removed);
    choose (plugin, Kind::pop, Take::popAt, Choice::automatic);
    pump (200);
    CHECK (ears.stateChanges == scanned + 1);

    // Another choice for the same noise.
    choose (plugin, Kind::breath, Take::breathAt, Choice::removed);
    CHECK (pumpUntil ([&] { return ears.stateChanges == scanned + 2; }));

    // Everything back to automatic: told once; with no choice left, not again.
    plugin.processor.clearMarkChoices();
    CHECK (pumpUntil ([&] { return ears.stateChanges == scanned + 3; }));
    plugin.processor.clearMarkChoices();
    pump (200);
    CHECK (ears.stateChanges == scanned + 3);

    plugin.processor.removeListener (&ears);
}
