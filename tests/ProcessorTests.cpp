#include "PluginProcessor.h"
#include "params/ParamIDs.h"
#include "support/Measure.h"
#include "TestHelpers.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>

using Catch::Approx;
using testing::delayed;
using testing::getParam;
using testing::identical;
using testing::makeLayout;
using testing::makeNoise;
using testing::prepare;
using testing::render;
using testing::setParam;

namespace
{
using Cleaner = LaVoixProcessor::Cleaner;
constexpr Cleaner allCleaners[] = { Cleaner::deEsser, Cleaner::antiPop, Cleaner::breaths, Cleaner::mouth };
constexpr Cleaner newCleaners[] = { Cleaner::antiPop, Cleaner::breaths, Cleaner::mouth };

/** Every cleaner and the autotune off: the plugin must then only delay the sound. */
void switchModulesOff (LaVoixProcessor& processor)
{
    setParam (processor, ParamIDs::deessOn, 0.0f);
    setParam (processor, ParamIDs::tuneOn, 0.0f);

    for (const auto cleaner : newCleaners)
        processor.setCleanerOn (cleaner, false);
}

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

/** A project as stage 2 saved it: version 1, none of the cleaning settings. */
juce::MemoryBlock savedByStage2 (LaVoixProcessor& processor)
{
    const auto block = saved (processor);
    auto xml = juce::AudioProcessor::getXmlFromBinary (block.getData(), (int) block.getSize());
    REQUIRE (xml != nullptr);
    xml->setAttribute ("stateVersion", 1);

    for (const char* property : { "popOn", "breathOn", "mouthOn", "breathSens", "selectedCleaner" })
    {
        REQUIRE (xml->hasAttribute (property));
        xml->removeAttribute (property);
    }

    int removed = 0;

    for (const char* id : { "popAmount", "breathAmount", "mouthSens" })
        if (auto* child = xml->getChildByAttribute ("id", id))
        {
            xml->removeChildElement (child, true);
            ++removed;
        }

    REQUIRE (removed == 3);

    juce::MemoryBlock old;
    juce::AudioProcessor::copyXmlToBinary (*xml, old);
    return old;
}

/** The saved project of `processor`, stamped with another state version. */
juce::MemoryBlock savedAsVersion (LaVoixProcessor& processor, int version)
{
    const auto block = saved (processor);
    auto xml = juce::AudioProcessor::getXmlFromBinary (block.getData(), (int) block.getSize());
    REQUIRE (xml != nullptr);
    xml->setAttribute ("stateVersion", version);

    juce::MemoryBlock stamped;
    juce::AudioProcessor::copyXmlToBinary (*xml, stamped);
    return stamped;
}

/** Counts what the plugin tells the host about its state. */
struct HostEars final : juce::AudioProcessorListener
{
    void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override {}

    void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails& details) override
    {
        if (details.nonParameterStateChanged)
            ++stateChanges;
    }

    int stateChanges = 0;
};
} // namespace

TEST_CASE ("le processeur s'appelle LaVoix", "[processor]")
{
    LaVoixProcessor processor;
    CHECK (processor.getName() == juce::String ("LaVoix"));
}

TEST_CASE ("dispositions de bus acceptées", "[processor]")
{
    LaVoixProcessor processor;
    CHECK (processor.checkBusesLayoutSupported (makeLayout (1, 1)));
    CHECK (processor.checkBusesLayoutSupported (makeLayout (1, 2)));
    CHECK (processor.checkBusesLayoutSupported (makeLayout (2, 2)));
}

TEST_CASE ("dispositions de bus refusées", "[processor]")
{
    LaVoixProcessor processor;
    CHECK_FALSE (processor.checkBusesLayoutSupported (makeLayout (2, 1)));
    CHECK_FALSE (processor.checkBusesLayoutSupported (makeLayout (0, 2)));
    CHECK_FALSE (processor.checkBusesLayoutSupported (makeLayout (2, 0)));
    CHECK_FALSE (processor.checkBusesLayoutSupported (makeLayout (3, 3)));
    CHECK_FALSE (processor.checkBusesLayoutSupported (makeLayout (2, 3)));
}

TEST_CASE ("latence déclarée à l'hôte : 200 ms", "[processor]")
{
    for (const double sampleRate : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        LaVoixProcessor processor;
        REQUIRE (prepare (processor, 2, 2, sampleRate, 512));

        INFO ("fréquence " << sampleRate);
        CHECK (processor.getLatencySamples() == (int) std::lround (0.2 * sampleRate));
    }

    LaVoixProcessor processor;
    REQUIRE (prepare (processor, 2, 2, 44100.0, 512));
    CHECK (processor.getLatencySamples() == 8820);
}

TEST_CASE ("modules éteints : l'entrée ressort retardée de la latence, bit pour bit", "[processor]")
{
    for (const double sampleRate : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        for (const int blockSize : { 1, 64, 480, 4096 })
        {
            for (const int channels : { 1, 2 })
            {
                LaVoixProcessor processor;
                REQUIRE (prepare (processor, channels, channels, sampleRate, blockSize));
                switchModulesOff (processor);

                const int latency = processor.getLatencySamples();
                const auto input = makeNoise (channels, latency + 6000, 7u);
                const auto output = render (processor, input, channels, { blockSize });
                const auto expected = delayed (input, latency);

                INFO ("fréquence " << sampleRate << ", bloc " << blockSize << ", canaux " << channels);

                for (int ch = 0; ch < channels; ++ch)
                    CHECK (identical (expected, ch, output, ch));
            }
        }
    }
}

TEST_CASE ("tailles de bloc variables dans une même session", "[processor]")
{
    LaVoixProcessor processor;
    REQUIRE (prepare (processor, 2, 2, 48000.0, 4096));
    switchModulesOff (processor);

    const auto input = makeNoise (2, 20000, 11u);
    const auto output = render (processor, input, 2, { 7, 1, 512, 0, 33, 4096 });
    const auto expected = delayed (input, processor.getLatencySamples());

    CHECK (identical (expected, 0, output, 0));
    CHECK (identical (expected, 1, output, 1));
}

TEST_CASE ("mono vers stéréo : le canal est recopié", "[processor]")
{
    LaVoixProcessor processor;
    REQUIRE (prepare (processor, 1, 2, 48000.0, 256));
    switchModulesOff (processor);

    const auto input = makeNoise (1, 8000, 3u);
    const auto output = render (processor, input, 2, { 256 });
    const auto expected = delayed (input, processor.getLatencySamples());

    CHECK (identical (expected, 0, output, 0));
    CHECK (identical (expected, 0, output, 1));
}

TEST_CASE ("un tampon avec moins de canaux que la disposition est traité sans rien lire au-delà", "[processor]")
{
    LaVoixProcessor processor;
    REQUIRE (prepare (processor, 2, 2, 48000.0, 256));
    switchModulesOff (processor);

    const auto input = makeNoise (1, 8000, 5u);
    juce::AudioBuffer<float> output (1, input.getNumSamples());
    juce::MidiBuffer midi;

    for (int position = 0; position < input.getNumSamples(); position += 256)
    {
        const int count = juce::jmin (256, input.getNumSamples() - position);
        juce::AudioBuffer<float> block (1, count);
        block.copyFrom (0, 0, input, 0, position, count);
        processor.processBlock (block, midi);
        output.copyFrom (0, position, block, 0, 0, count);
    }

    CHECK (identical (delayed (input, processor.getLatencySamples()), 0, output, 0));

    // And a block with no channel at all is simply left alone.
    juce::AudioBuffer<float> nothing (0, 256);
    processor.processBlock (nothing, midi);
}

//==============================================================================
// The cleaning column: four cleaners, of which three keep part of their
// settings outside the automatable parameters.

TEST_CASE ("plugin neuf : les quatre nettoyages allumés, aucune Écoute", "[processor]")
{
    LaVoixProcessor processor;

    for (const auto cleaner : allCleaners)
    {
        INFO ("nettoyage " << (int) cleaner);
        CHECK (processor.isCleanerOn (cleaner));
        CHECK_FALSE (processor.isCleanerListening (cleaner));
    }

    CHECK (processor.getBreathSensitivity() == Approx (50.0f));
    CHECK (processor.getSelectedCleaner() == 0);
    CHECK (LaVoixProcessor::numCleaners == 4);
}

TEST_CASE ("les réglages du nettoyage sont sauvegardés avec le projet", "[processor]")
{
    struct Case { bool pop, breaths, mouth; float sensitivity; int line; };

    for (const auto& wanted : { Case { false, true, false, 73.0f, 2 }, Case { true, false, true, 8.0f, 3 } })
    {
        INFO ("pop " << wanted.pop << ", respirations " << wanted.breaths << ", bouche " << wanted.mouth);
        LaVoixProcessor source;
        source.setCleanerOn (Cleaner::antiPop, wanted.pop);
        source.setCleanerOn (Cleaner::breaths, wanted.breaths);
        source.setCleanerOn (Cleaner::mouth, wanted.mouth);
        source.setBreathSensitivity (wanted.sensitivity);
        source.setSelectedCleaner (wanted.line);
        source.setCleanerListening (Cleaner::breaths, true);
        setParam (source, ParamIDs::popAmount, 81.0f);
        setParam (source, ParamIDs::breathAmount, 12.0f);
        setParam (source, ParamIDs::mouthSens, 64.0f);

        LaVoixProcessor restored;
        restored.setCleanerListening (Cleaner::mouth, true);
        load (restored, saved (source));

        CHECK (restored.isCleanerOn (Cleaner::antiPop) == wanted.pop);
        CHECK (restored.isCleanerOn (Cleaner::breaths) == wanted.breaths);
        CHECK (restored.isCleanerOn (Cleaner::mouth) == wanted.mouth);
        CHECK (restored.isCleanerOn (Cleaner::deEsser));
        CHECK (restored.getBreathSensitivity() == Approx (wanted.sensitivity));
        CHECK (restored.getSelectedCleaner() == wanted.line);
        CHECK (getParam (restored, ParamIDs::popAmount) == Approx (81.0f).margin (0.01));
        CHECK (getParam (restored, ParamIDs::breathAmount) == Approx (12.0f).margin (0.01));
        CHECK (getParam (restored, ParamIDs::mouthSens) == Approx (64.0f).margin (0.01));

        // A project never reopens in Écoute: one would hear only noises.
        for (const auto cleaner : newCleaners)
            CHECK_FALSE (restored.isCleanerListening (cleaner));
    }
}

TEST_CASE ("un projet de l'étape 2 se rouvre comme il sonnait : les trois nouveaux nettoyages éteints", "[processor]")
{
    LaVoixProcessor stage2;
    setParam (stage2, ParamIDs::tuneSpeed, 12.0f);
    setParam (stage2, ParamIDs::deessAmount, 77.0f);
    const auto project = savedByStage2 (stage2);

    // Into a plugin whose cleaning settings have all been moved.
    LaVoixProcessor processor;
    setParam (processor, ParamIDs::popAmount, 80.0f);
    setParam (processor, ParamIDs::breathAmount, 90.0f);
    setParam (processor, ParamIDs::mouthSens, 10.0f);
    processor.setBreathSensitivity (20.0f);
    processor.setSelectedCleaner (3);
    load (processor, project);

    for (const auto cleaner : newCleaners)
    {
        INFO ("nettoyage " << (int) cleaner);
        CHECK_FALSE (processor.isCleanerOn (cleaner));
        CHECK_FALSE (processor.isCleanerListening (cleaner));
    }

    CHECK (processor.isCleanerOn (Cleaner::deEsser));
    CHECK (getParam (processor, ParamIDs::tuneSpeed) == Approx (12.0f).margin (0.01));
    CHECK (getParam (processor, ParamIDs::deessAmount) == Approx (77.0f).margin (0.01));
    CHECK (getParam (processor, ParamIDs::popAmount) == Approx (50.0f));
    CHECK (getParam (processor, ParamIDs::breathAmount) == Approx (40.0f));
    CHECK (getParam (processor, ParamIDs::mouthSens) == Approx (50.0f));
    CHECK (processor.getBreathSensitivity() == Approx (50.0f));
    CHECK (processor.getSelectedCleaner() == 0);

    // Saved again, it is a project of today: what is switched on then stays on.
    processor.setCleanerOn (Cleaner::breaths, true);
    LaVoixProcessor again;
    load (again, saved (processor));
    CHECK (again.isCleanerOn (Cleaner::breaths));
    CHECK_FALSE (again.isCleanerOn (Cleaner::antiPop));
    CHECK_FALSE (again.isCleanerOn (Cleaner::mouth));
}

TEST_CASE ("une seule Écoute à la fois dans le nettoyage", "[processor]")
{
    LaVoixProcessor processor;

    const auto listening = [&processor]
    {
        int mask = 0;

        for (const auto cleaner : allCleaners)
            mask |= processor.isCleanerListening (cleaner) ? 1 << (int) cleaner : 0;

        return mask;
    };

    processor.setCleanerListening (Cleaner::antiPop, true);
    CHECK (listening() == 1 << (int) Cleaner::antiPop);

    // The de-esser's is its parameter, as before.
    processor.setCleanerListening (Cleaner::deEsser, true);
    CHECK (listening() == 1 << (int) Cleaner::deEsser);
    CHECK (getParam (processor, ParamIDs::deessListen) == Approx (1.0f));

    processor.setCleanerListening (Cleaner::mouth, true);
    CHECK (listening() == 1 << (int) Cleaner::mouth);
    CHECK (getParam (processor, ParamIDs::deessListen) == Approx (0.0f));

    processor.setCleanerListening (Cleaner::breaths, true);
    CHECK (listening() == 1 << (int) Cleaner::breaths);

    // Switching one off switches nothing else on.
    processor.setCleanerListening (Cleaner::breaths, false);
    CHECK (listening() == 0);

    // Switching off one that is not listening leaves the one that is.
    processor.setCleanerListening (Cleaner::antiPop, true);
    processor.setCleanerListening (Cleaner::mouth, false);
    CHECK (listening() == 1 << (int) Cleaner::antiPop);

    // The host can set the de-esser's by itself (automation): it is read as it is.
    setParam (processor, ParamIDs::deessListen, 1.0f);
    CHECK (processor.isCleanerListening (Cleaner::deEsser));
}

TEST_CASE ("l'interrupteur du de-esser reste son paramètre", "[processor]")
{
    LaVoixProcessor processor;
    processor.setCleanerOn (Cleaner::deEsser, false);
    CHECK (getParam (processor, ParamIDs::deessOn) == Approx (0.0f));
    CHECK_FALSE (processor.isCleanerOn (Cleaner::deEsser));

    setParam (processor, ParamIDs::deessOn, 1.0f);
    CHECK (processor.isCleanerOn (Cleaner::deEsser));

    // The three others are not touched by it.
    for (const auto cleaner : newCleaners)
        CHECK (processor.isCleanerOn (cleaner));
}

TEST_CASE ("changer un réglage du nettoyage prévient l'hôte que le projet a changé", "[processor]")
{
    LaVoixProcessor processor;
    HostEars ears;
    processor.addListener (&ears);

    int expected = 0;

    for (const auto cleaner : newCleaners)
    {
        INFO ("nettoyage " << (int) cleaner);
        processor.setCleanerOn (cleaner, false);
        CHECK (ears.stateChanges == ++expected);

        // Nothing changed: nothing to tell.
        processor.setCleanerOn (cleaner, false);
        CHECK (ears.stateChanges == expected);

        processor.setCleanerOn (cleaner, true);
        CHECK (ears.stateChanges == ++expected);
    }

    processor.setBreathSensitivity (30.0f);
    CHECK (ears.stateChanges == ++expected);
    processor.setBreathSensitivity (30.0f);
    CHECK (ears.stateChanges == expected);

    processor.removeListener (&ears);
}

TEST_CASE ("réglages du nettoyage hors limites : ramenés dans leurs limites", "[processor]")
{
    LaVoixProcessor processor;

    processor.setBreathSensitivity (-5.0f);
    CHECK (processor.getBreathSensitivity() == Approx (0.0f));
    processor.setBreathSensitivity (250.0f);
    CHECK (processor.getBreathSensitivity() == Approx (100.0f));
    processor.setBreathSensitivity (42.0f);
    processor.setBreathSensitivity (std::numeric_limits<float>::quiet_NaN());
    CHECK (processor.getBreathSensitivity() == Approx (42.0f));

    processor.setSelectedCleaner (-3);
    CHECK (processor.getSelectedCleaner() == 0);
    processor.setSelectedCleaner (12);
    CHECK (processor.getSelectedCleaner() == 3);

    // The same from a project edited by hand.
    const auto block = saved (processor);
    auto xml = juce::AudioProcessor::getXmlFromBinary (block.getData(), (int) block.getSize());
    REQUIRE (xml != nullptr);
    xml->setAttribute ("breathSens", 900);
    xml->setAttribute ("selectedCleaner", 77);
    juce::MemoryBlock edited;
    juce::AudioProcessor::copyXmlToBinary (*xml, edited);

    LaVoixProcessor fromEdited;
    load (fromEdited, edited);
    CHECK (fromEdited.getBreathSensitivity() == Approx (100.0f));
    CHECK (fromEdited.getSelectedCleaner() == 3);

    xml->setAttribute ("breathSens", "beaucoup");
    xml->setAttribute ("selectedCleaner", "la bouche");
    juce::MemoryBlock unreadable;
    juce::AudioProcessor::copyXmlToBinary (*xml, unreadable);

    LaVoixProcessor fromUnreadable;
    load (fromUnreadable, unreadable);
    CHECK (fromUnreadable.getBreathSensitivity() == Approx (50.0f));
    CHECK (fromUnreadable.getSelectedCleaner() == 0);
}

TEST_CASE ("un projet d'avant l'étape 4 s'ouvre avec Harmonies, Doubleur et Formant éteints", "[processor]")
{
    // Their three switches were already there, and did nothing: a project
    // where one had been clicked must sound as it did.
    LaVoixProcessor source;

    for (const char* id : { ParamIDs::harmOn, ParamIDs::dblOn, ParamIDs::fmtOn })
        setParam (source, id, 1.0f);

    setParam (source, ParamIDs::fmtShift, 7.0f);
    setParam (source, ParamIDs::harm1Lvl, 85.0f);

    for (const int version : { 1, 2 })
    {
        INFO ("état de version " << version);
        LaVoixProcessor old;
        load (old, savedAsVersion (source, version));

        for (const char* id : { ParamIDs::harmOn, ParamIDs::dblOn, ParamIDs::fmtOn })
            CHECK (getParam (old, id) < 0.5f);

        // Their settings stay what they were.
        CHECK (getParam (old, ParamIDs::fmtShift) == Approx (7.0f).margin (0.01));
        CHECK (getParam (old, ParamIDs::harm1Lvl) == Approx (85.0f).margin (0.01));
    }

    // A project saved since keeps them, and so does one from a later version.
    for (const int version : { 3, 99 })
    {
        INFO ("état de version " << version);
        LaVoixProcessor recent;
        load (recent, savedAsVersion (source, version));

        for (const char* id : { ParamIDs::harmOn, ParamIDs::dblOn, ParamIDs::fmtOn })
            CHECK (getParam (recent, id) > 0.5f);
    }

    // A state with no version at all is an old one too.
    {
        const auto block = saved (source);
        auto xml = juce::AudioProcessor::getXmlFromBinary (block.getData(), (int) block.getSize());
        REQUIRE (xml != nullptr);
        xml->removeAttribute ("stateVersion");
        juce::MemoryBlock unstamped;
        juce::AudioProcessor::copyXmlToBinary (*xml, unstamped);

        LaVoixProcessor unknown;
        load (unknown, unstamped);
        CHECK (getParam (unknown, ParamIDs::harmOn) < 0.5f);
    }
}

// --- The mode: Live or Scan --------------------------------------------------

using Mode = LaVoixProcessor::Mode;

TEST_CASE ("plugin neuf : mode Live", "[processor]")
{
    LaVoixProcessor processor;
    CHECK (processor.getMode() == Mode::live);
}

TEST_CASE ("le mode est enregistré avec le projet", "[processor]")
{
    LaVoixProcessor source;
    source.setMode (Mode::scan);
    const auto project = saved (source);

    LaVoixProcessor reopened;
    load (reopened, project);
    CHECK (reopened.getMode() == Mode::scan);

    // And back: a project saved in Live reopens a plugin left in Scan in Live.
    source.setMode (Mode::live);
    load (reopened, saved (source));
    CHECK (reopened.getMode() == Mode::live);
}

TEST_CASE ("un projet sans mode, ou avec un mode inconnu, s'ouvre en Live", "[processor]")
{
    const auto withMode = [] (const char* mode)
    {
        LaVoixProcessor source;
        source.setMode (Mode::scan);
        const auto block = saved (source);
        auto xml = juce::AudioProcessor::getXmlFromBinary (block.getData(), (int) block.getSize());
        REQUIRE (xml != nullptr);
        REQUIRE (xml->hasAttribute ("mode"));
        REQUIRE (xml->getStringAttribute ("mode") == "scan");

        if (mode == nullptr)
            xml->removeAttribute ("mode");
        else
            xml->setAttribute ("mode", mode);

        juce::MemoryBlock changed;
        juce::AudioProcessor::copyXmlToBinary (*xml, changed);
        return changed;
    };

    SECTION ("un projet de l'étape 4 : pas de mode")
    {
        LaVoixProcessor processor;
        processor.setMode (Mode::scan);
        load (processor, withMode (nullptr));
        CHECK (processor.getMode() == Mode::live);
    }

    SECTION ("un mode inconnu")
    {
        LaVoixProcessor processor;
        processor.setMode (Mode::scan);
        load (processor, withMode ("autre"));
        CHECK (processor.getMode() == Mode::live);
    }

    SECTION ("un nombre à la place du mot")
    {
        LaVoixProcessor processor;
        processor.setMode (Mode::scan);
        load (processor, withMode ("1"));
        CHECK (processor.getMode() == Mode::live);
    }
}

TEST_CASE ("changer de mode prévient l'hôte que le projet a changé", "[processor]")
{
    LaVoixProcessor processor;
    HostEars ears;
    processor.addListener (&ears);

    processor.setMode (Mode::scan);
    CHECK (ears.stateChanges == 1);

    // Nothing changed: nothing to tell.
    processor.setMode (Mode::scan);
    CHECK (ears.stateChanges == 1);

    processor.setMode (Mode::live);
    CHECK (ears.stateChanges == 2);

    processor.removeListener (&ears);
}

TEST_CASE ("le mode n'est pas un réglage : toujours 63", "[processor]")
{
    LaVoixProcessor processor;
    processor.setMode (Mode::scan);
    CHECK (processor.getParameters().size() == 63);
}
