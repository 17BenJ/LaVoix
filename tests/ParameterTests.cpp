#include "PluginProcessor.h"
#include "TestHelpers.h"
#include "params/ParamIDs.h"
#include "params/ParameterLayout.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <iterator>
#include <set>

using Catch::Approx;

namespace
{
float valueOf (LaVoixProcessor& processor, const char* id)
{
    return processor.getState().getRawParameterValue (id)->load();
}

void setValue (LaVoixProcessor& processor, const char* id, float plainValue)
{
    auto* parameter = processor.getState().getParameter (id);
    REQUIRE (parameter != nullptr);
    parameter->setValueNotifyingHost (parameter->convertTo0to1 (plainValue));
}

juce::MemoryBlock saved (LaVoixProcessor& processor)
{
    juce::MemoryBlock block;
    processor.getStateInformation (block);
    return block;
}

bool everythingAtDefault (LaVoixProcessor& processor)
{
    for (auto* parameter : processor.getParameters())
        if (std::abs (parameter->getValue() - parameter->getDefaultValue()) > 1.0e-6f)
            return false;

    return processor.getCustomNotes() == 0xFFF;
}

/** Wraps an XML document the way a host hands saved state back to a plugin. */
juce::MemoryBlock asStateBlock (const juce::XmlElement& xml)
{
    juce::MemoryBlock block;
    juce::AudioProcessor::copyXmlToBinary (xml, block);
    return block;
}
} // namespace

TEST_CASE ("63 paramètres, 64 au plus", "[params]")
{
    LaVoixProcessor processor;
    CHECK (processor.getParameters().size() == 63);
    CHECK (processor.getParameters().size() <= 64);
    CHECK (ParamIDs::all.size() == 63);
}

TEST_CASE ("les 60 paramètres de l'étape 2 n'ont pas bougé : identifiants, ordre, valeurs par défaut", "[params]")
{
    // Written out by hand: these identifiers and this order are in every
    // project and every automation lane saved so far.
    struct Known { const char* id; float defaultValue; };
    static const Known stage2[] = {
        { "inGain", 0.0f }, { "outGain", 0.0f },
        { "deessOn", 1.0f }, { "deessAmount", 50.0f }, { "deessSoft", 50.0f }, { "deessListen", 0.0f },
        { "tuneOn", 1.0f }, { "tuneSpeed", 50.0f }, { "tuneHuman", 50.0f }, { "tuneAmount", 100.0f },
        { "tuneKey", 0.0f }, { "tuneScale", 0.0f }, { "tuneLock", 0.0f },
        { "harmOn", 0.0f }, { "harm1Int", 5.0f }, { "harm2Int", 7.0f }, { "harm3Int", 0.0f },
        { "harm1Lvl", 60.0f }, { "harm2Lvl", 40.0f }, { "harm3Lvl", 0.0f }, { "harmWidth", 70.0f },
        { "dblOn", 0.0f }, { "dblAmount", 50.0f }, { "dblDetune", 10.0f }, { "dblWidth", 100.0f },
        { "fmtOn", 0.0f }, { "fmtShift", 0.0f },
        { "satOn", 0.0f }, { "satType", 0.0f }, { "satDrive", 30.0f }, { "satTone", 0.0f }, { "satMix", 100.0f },
        { "lofiOn", 0.0f }, { "lofiBand", 60.0f }, { "lofiCrush", 20.0f }, { "lofiMix", 100.0f },
        { "modOn", 0.0f }, { "modType", 0.0f }, { "modRate", 0.8f }, { "modDepth", 50.0f }, { "modMix", 50.0f },
        { "stutOn", 0.0f }, { "stutMode", 0.0f }, { "stutDiv", 3.0f }, { "stutTrig", 0.0f },
        { "revOn", 0.0f }, { "revLen", 1.0f }, { "revMix", 50.0f },
        { "dlyOn", 0.0f }, { "dlyDiv", 2.0f }, { "dlyFb", 40.0f }, { "dlyFilter", 50.0f },
        { "dlyPing", 1.0f }, { "dlyThrow", 1.0f }, { "dlyMix", 30.0f },
        { "rvbOn", 0.0f }, { "rvbSize", 50.0f }, { "rvbDecay", 2.5f }, { "rvbShimmer", 0.0f }, { "rvbMix", 25.0f },
    };

    LaVoixProcessor processor;
    const auto& parameters = processor.getParameters();
    REQUIRE (std::size (stage2) == 60);
    REQUIRE (parameters.size() >= 60);

    for (size_t i = 0; i < std::size (stage2); ++i)
    {
        INFO ("paramètre " << i << " : " << stage2[i].id);
        auto* withID = dynamic_cast<juce::RangedAudioParameter*> (parameters[(int) i]);
        REQUIRE (withID != nullptr);
        CHECK (withID->paramID == juce::String (stage2[i].id));
        CHECK (juce::String (ParamIDs::all[i]) == juce::String (stage2[i].id));
        CHECK (withID->convertFrom0to1 (withID->getDefaultValue()) == Approx (stage2[i].defaultValue).margin (1.0e-4));
    }
}

TEST_CASE ("les trois réglages du nettoyage viennent à la suite", "[params]")
{
    struct Added { const char* id; const char* hostName; const char* label; float defaultValue; };
    static const Added added[] = {
        { "popAmount", "Anti-pop Quantité", "Quantité", 50.0f },
        { "breathAmount", "Respirations Quantité", "Quantité", 40.0f },
        { "mouthSens", "Bouche Sensibilité", "Sensibilité", 50.0f },
    };

    CHECK (juce::String (ParamIDs::popAmount) == "popAmount");
    CHECK (juce::String (ParamIDs::breathAmount) == "breathAmount");
    CHECK (juce::String (ParamIDs::mouthSens) == "mouthSens");

    LaVoixProcessor processor;
    const auto& parameters = processor.getParameters();
    REQUIRE (parameters.size() == 63);

    for (size_t i = 0; i < std::size (added); ++i)
    {
        INFO ("paramètre " << added[i].id);
        auto* parameter = dynamic_cast<juce::RangedAudioParameter*> (parameters[60 + (int) i]);
        REQUIRE (parameter != nullptr);
        CHECK (parameter->paramID == juce::String (added[i].id));
        CHECK (parameter->getName (64) == juce::String::fromUTF8 (added[i].hostName));
        CHECK (parameterLabel (added[i].id) == juce::String::fromUTF8 (added[i].label));
        CHECK (valueOf (processor, added[i].id) == Approx (added[i].defaultValue));
        CHECK (parameter->convertFrom0to1 (0.0f) == Approx (0.0f));
        CHECK (parameter->convertFrom0to1 (1.0f) == Approx (100.0f));
        CHECK (parameter->getText (parameter->convertTo0to1 (37.0f), 64) == juce::String ("37"));
        CHECK (parameter->getLabel() == juce::String ("%"));
        CHECK (parameter->isAutomatable());
    }
}

TEST_CASE ("identifiants uniques et tous présents", "[params]")
{
    LaVoixProcessor processor;
    std::set<juce::String> listed;

    for (const char* id : ParamIDs::all)
    {
        INFO ("paramètre " << id);
        CHECK (processor.getState().getParameter (id) != nullptr);
        CHECK (listed.insert (id).second);
    }

    for (auto* parameter : processor.getParameters())
    {
        auto* withID = dynamic_cast<juce::AudioProcessorParameterWithID*> (parameter);
        REQUIRE (withID != nullptr);
        INFO ("paramètre " << withID->paramID);
        CHECK (listed.count (withID->paramID) == 1);
    }
}

TEST_CASE ("les trois réglages ajoutés à l'étape 3 viennent après les 60 premiers pour tous les hôtes", "[params]")
{
    // An Audio Unit lists its parameters by version hint first, then by a
    // hash of their identifiers: a parameter added later needs a higher hint
    // than every earlier one, or it lands among them and the automation
    // saved by an earlier version points at other parameters.
    LaVoixProcessor processor;
    const std::set<juce::String> added { ParamIDs::popAmount, ParamIDs::breathAmount, ParamIDs::mouthSens };
    int highestBefore = 0, lowestAdded = 1000, found = 0;

    for (auto* parameter : processor.getParameters())
    {
        auto* withID = dynamic_cast<juce::AudioProcessorParameterWithID*> (parameter);
        REQUIRE (withID != nullptr);
        INFO ("paramètre " << withID->paramID);

        if (added.count (withID->paramID) > 0)
        {
            lowestAdded = juce::jmin (lowestAdded, parameter->getVersionHint());
            ++found;
        }
        else
        {
            // What stage 2 published stays what it was.
            CHECK (parameter->getVersionHint() == 1);
            highestBefore = juce::jmax (highestBefore, parameter->getVersionHint());
        }
    }

    CHECK (found == 3);
    CHECK (lowestAdded > highestBefore);
}

TEST_CASE ("l'ordre des paramètres suit ParamIDs::all", "[params]")
{
    LaVoixProcessor processor;
    const auto& parameters = processor.getParameters();
    REQUIRE (parameters.size() == (int) ParamIDs::all.size());

    for (int i = 0; i < parameters.size(); ++i)
    {
        auto* withID = dynamic_cast<juce::AudioProcessorParameterWithID*> (parameters[i]);
        REQUIRE (withID != nullptr);
        CHECK (withID->paramID == juce::String (ParamIDs::all[(size_t) i]));
    }
}

TEST_CASE ("noms visibles par l'hôte tous différents", "[params]")
{
    LaVoixProcessor processor;
    std::set<juce::String> names;

    for (auto* parameter : processor.getParameters())
    {
        const auto name = parameter->getName (64);
        INFO ("nom " << name);
        CHECK (name.isNotEmpty());
        CHECK (names.insert (name).second);
    }
}

TEST_CASE ("valeurs par défaut du tableau", "[params]")
{
    LaVoixProcessor processor;
    CHECK (valueOf (processor, ParamIDs::inGain) == Approx (0.0f));
    CHECK (valueOf (processor, ParamIDs::outGain) == Approx (0.0f));
    CHECK (valueOf (processor, ParamIDs::deessOn) == Approx (1.0f));
    CHECK (valueOf (processor, ParamIDs::tuneOn) == Approx (1.0f));
    CHECK (valueOf (processor, ParamIDs::tuneAmount) == Approx (100.0f));
    CHECK (valueOf (processor, ParamIDs::tuneKey) == Approx (0.0f));
    CHECK (valueOf (processor, ParamIDs::tuneScale) == Approx (0.0f));
    CHECK (valueOf (processor, ParamIDs::tuneLock) == Approx (0.0f));
    CHECK (valueOf (processor, ParamIDs::harm1Int) == Approx (5.0f));
    CHECK (valueOf (processor, ParamIDs::harm2Int) == Approx (7.0f));
    CHECK (valueOf (processor, ParamIDs::harm3Int) == Approx (0.0f));
    CHECK (valueOf (processor, ParamIDs::harm1Lvl) == Approx (60.0f));
    CHECK (valueOf (processor, ParamIDs::harm2Lvl) == Approx (40.0f));
    CHECK (valueOf (processor, ParamIDs::harm3Lvl) == Approx (0.0f));
    CHECK (valueOf (processor, ParamIDs::dblDetune) == Approx (10.0f));
    CHECK (valueOf (processor, ParamIDs::modRate) == Approx (0.8f));
    CHECK (valueOf (processor, ParamIDs::stutDiv) == Approx (3.0f));
    CHECK (valueOf (processor, ParamIDs::revLen) == Approx (1.0f));
    CHECK (valueOf (processor, ParamIDs::dlyDiv) == Approx (2.0f));
    CHECK (valueOf (processor, ParamIDs::dlyPing) == Approx (1.0f));
    CHECK (valueOf (processor, ParamIDs::dlyThrow) == Approx (1.0f));
    CHECK (valueOf (processor, ParamIDs::rvbDecay) == Approx (2.5f));
    CHECK (valueOf (processor, ParamIDs::rvbMix) == Approx (25.0f));
    CHECK (processor.getCustomNotes() == 0xFFF);
}

TEST_CASE ("plages du tableau", "[params]")
{
    LaVoixProcessor processor;

    const auto range = [&processor] (const char* id)
    {
        return processor.getState().getParameterRange (id);
    };

    CHECK (range (ParamIDs::inGain).start == Approx (-24.0f));
    CHECK (range (ParamIDs::inGain).end == Approx (24.0f));
    CHECK (range (ParamIDs::dlyFb).end == Approx (95.0f));
    CHECK (range (ParamIDs::dblDetune).end == Approx (30.0f));
    CHECK (range (ParamIDs::fmtShift).start == Approx (-12.0f));
    CHECK (range (ParamIDs::satTone).start == Approx (-100.0f));
    CHECK (range (ParamIDs::modRate).start == Approx (0.05f));
    CHECK (range (ParamIDs::modRate).end == Approx (10.0f));
    CHECK (range (ParamIDs::rvbDecay).start == Approx (0.3f));
    CHECK (range (ParamIDs::rvbDecay).end == Approx (12.0f));

    // Logarithmic feel: the middle of the knob sits on the stated centre.
    CHECK (range (ParamIDs::modRate).convertFrom0to1 (0.5f) == Approx (1.0f).margin (0.001));
    CHECK (range (ParamIDs::rvbDecay).convertFrom0to1 (0.5f) == Approx (2.5f).margin (0.001));
}

TEST_CASE ("nombre de choix par liste", "[params]")
{
    LaVoixProcessor processor;

    const auto choices = [&processor] (const char* id)
    {
        auto* choice = dynamic_cast<juce::AudioParameterChoice*> (processor.getState().getParameter (id));
        REQUIRE (choice != nullptr);
        return choice->choices;
    };

    CHECK (choices (ParamIDs::tuneKey).size() == 12);
    CHECK (choices (ParamIDs::tuneScale).size() == 10);
    CHECK (choices (ParamIDs::harm1Int).size() == 10);
    CHECK (choices (ParamIDs::satType).size() == 3);
    CHECK (choices (ParamIDs::modType).size() == 3);
    CHECK (choices (ParamIDs::stutMode).size() == 3);
    CHECK (choices (ParamIDs::stutDiv).size() == 7);
    CHECK (choices (ParamIDs::revLen).size() == 3);
    CHECK (choices (ParamIDs::dlyDiv).size() == 8);

    CHECK (choices (ParamIDs::tuneKey)[9] == juce::String ("La"));
    CHECK (choices (ParamIDs::tuneScale)[9] == juce::String::fromUTF8 ("Personnalisée"));
    CHECK (choices (ParamIDs::harm2Int)[7] == juce::String::fromUTF8 ("Quinte ↑"));
    CHECK (choices (ParamIDs::stutDiv)[3] == juce::String ("1/16"));
}

TEST_CASE ("valeurs affichées avec leur unité", "[params]")
{
    LaVoixProcessor processor;

    const auto text = [&processor] (const char* id)
    {
        auto* parameter = processor.getState().getParameter (id);
        return parameter->getText (parameter->getValue(), 64);
    };

    const auto unit = [&processor] (const char* id)
    {
        return processor.getState().getParameter (id)->getLabel();
    };

    CHECK (text (ParamIDs::tuneSpeed) == juce::String ("50"));
    CHECK (unit (ParamIDs::tuneSpeed) == juce::String ("%"));
    CHECK (text (ParamIDs::rvbDecay) == juce::String ("2,5"));
    CHECK (unit (ParamIDs::rvbDecay) == juce::String ("s"));
    CHECK (text (ParamIDs::inGain) == juce::String ("0"));
    CHECK (unit (ParamIDs::inGain) == juce::String ("dB"));
    CHECK (unit (ParamIDs::modRate) == juce::String ("Hz"));
    CHECK (unit (ParamIDs::dblDetune) == juce::String ("cents"));
    CHECK (unit (ParamIDs::fmtShift) == juce::String ("dt"));

    setValue (processor, ParamIDs::inGain, -3.5f);
    CHECK (text (ParamIDs::inGain) == juce::String ("-3,5"));

    // Typing a value back in works with a comma or a dot.
    auto* decay = processor.getState().getParameter (ParamIDs::rvbDecay);
    CHECK (decay->convertFrom0to1 (decay->getValueForText ("4,5")) == Approx (4.5f).margin (0.01));
    CHECK (decay->convertFrom0to1 (decay->getValueForText ("4.5 s")) == Approx (4.5f).margin (0.01));
}

TEST_CASE ("valeurs à virgule : une décimale au plus, aucune pour les pourcentages", "[params]")
{
    LaVoixProcessor processor;

    const auto textAt = [&processor] (const char* id, float plainValue)
    {
        setValue (processor, id, plainValue);
        auto* parameter = processor.getState().getParameter (id);
        return parameter->getText (parameter->getValue(), 64);
    };

    SECTION ("pourcentages : nombres entiers")
    {
        CHECK (textAt (ParamIDs::tuneSpeed, 37.4823f) == juce::String ("37"));
        CHECK (textAt (ParamIDs::tuneSpeed, 99.7f) == juce::String ("100"));
        CHECK (textAt (ParamIDs::dlyFb, 12.3f) == juce::String ("12"));
        CHECK (textAt (ParamIDs::satTone, -12.6f) == juce::String ("-13"));
        CHECK (textAt (ParamIDs::satTone, 0.0000152588f) == juce::String ("0"));
        CHECK (textAt (ParamIDs::satTone, -0.4f) == juce::String ("0"));
    }

    SECTION ("décibels, secondes, cents, demi-tons : une décimale")
    {
        CHECK (textAt (ParamIDs::inGain, 3.14159f) == juce::String ("3,1"));
        CHECK (textAt (ParamIDs::inGain, -0.04f) == juce::String ("0"));
        CHECK (textAt (ParamIDs::rvbDecay, 2.4567f) == juce::String ("2,5"));
        CHECK (textAt (ParamIDs::dblDetune, 9.96f) == juce::String ("10"));
        CHECK (textAt (ParamIDs::fmtShift, -2.32f) == juce::String ("-2,3"));
        CHECK (textAt (ParamIDs::fmtShift, 7.04f) == juce::String ("7"));
    }

    SECTION ("hertz : deux décimales en dessous de 1 Hz, une au-dessus")
    {
        CHECK (textAt (ParamIDs::modRate, 0.123f) == juce::String ("0,12"));
        CHECK (textAt (ParamIDs::modRate, 0.05f) == juce::String ("0,05"));
        CHECK (textAt (ParamIDs::modRate, 0.8f) == juce::String ("0,8"));
        CHECK (textAt (ParamIDs::modRate, 5.56f) == juce::String ("5,6"));
    }

    SECTION ("aucun réglage n'affiche plus de deux décimales, où que soit le curseur")
    {
        for (const char* id : ParamIDs::all)
        {
            auto* parameter = processor.getState().getParameter (id);

            if (dynamic_cast<juce::AudioParameterFloat*> (parameter) == nullptr)
                continue; // switches and lists show words, not numbers

            for (float position : { 0.0f, 0.1234567f, 0.3333333f, 0.5f, 0.7071068f, 0.9876543f, 1.0f })
            {
                const auto text = parameter->getText (position, 64);
                INFO ("paramètre " << id << ", position " << position << ", texte : " << text);
                CHECK_FALSE (text.containsChar ('e'));
                CHECK_FALSE (text.containsChar ('.'));
                CHECK (text.fromFirstOccurrenceOf (",", false, false).length() <= 2);
            }
        }
    }
}

TEST_CASE ("libellés courts de l'interface", "[params]")
{
    CHECK (parameterLabel (ParamIDs::deessAmount) == juce::String::fromUTF8 ("Quantité"));
    CHECK (parameterLabel (ParamIDs::tuneSpeed) == juce::String ("Vitesse"));
    CHECK (parameterLabel (ParamIDs::dlyThrow) == juce::String ("Throw"));
    CHECK (parameterLabel (ParamIDs::fmtShift) == juce::String ("Formant"));

    for (const char* id : ParamIDs::all)
    {
        INFO ("paramètre " << id);
        CHECK (parameterLabel (id).isNotEmpty());
    }
}

TEST_CASE ("l'état fait l'aller-retour", "[params]")
{
    juce::MemoryBlock block;

    {
        LaVoixProcessor source;
        setValue (source, ParamIDs::tuneSpeed, 73.0f);
        setValue (source, ParamIDs::satType, 2.0f);
        setValue (source, ParamIDs::dlyPing, 0.0f);
        source.setCustomNotes (0x0AB5);
        block = saved (source);
    }

    REQUIRE (block.getSize() > 0);

    LaVoixProcessor restored;
    restored.setStateInformation (block.getData(), (int) block.getSize());

    CHECK (valueOf (restored, ParamIDs::tuneSpeed) == Approx (73.0f).margin (0.01));
    CHECK (valueOf (restored, ParamIDs::satType) == Approx (2.0f));
    CHECK (valueOf (restored, ParamIDs::dlyPing) == Approx (0.0f));
    CHECK (restored.getCustomNotes() == 0x0AB5);
}

TEST_CASE ("état illisible : valeurs par défaut, pas de plantage", "[params]")
{
    SECTION ("bloc vide")
    {
        LaVoixProcessor processor;
        processor.setStateInformation (nullptr, 0);
        CHECK (everythingAtDefault (processor));
    }

    SECTION ("trois octets quelconques")
    {
        LaVoixProcessor processor;
        const unsigned char junk[] = { 0x17, 0xfe, 0x42 };
        processor.setStateInformation (junk, 3);
        CHECK (everythingAtDefault (processor));
    }

    SECTION ("état tronqué à la moitié")
    {
        LaVoixProcessor source;
        setValue (source, ParamIDs::tuneSpeed, 73.0f);
        const auto block = saved (source);

        LaVoixProcessor processor;
        processor.setStateInformation (block.getData(), (int) block.getSize() / 2);
        CHECK (everythingAtDefault (processor));
    }

    SECTION ("état d'un autre plugin")
    {
        juce::XmlElement foreign ("AUTRE");
        auto* child = foreign.createNewChildElement ("PARAM");
        child->setAttribute ("id", ParamIDs::tuneSpeed);
        child->setAttribute ("value", 12.0);
        const auto block = asStateBlock (foreign);

        LaVoixProcessor processor;
        processor.setStateInformation (block.getData(), (int) block.getSize());
        CHECK (everythingAtDefault (processor));
    }
}

TEST_CASE ("état d'une version future : paramètres inconnus ignorés, connus chargés", "[params]")
{
    LaVoixProcessor source;
    setValue (source, ParamIDs::tuneSpeed, 12.0f);
    const auto block = saved (source);

    auto xml = juce::AudioProcessor::getXmlFromBinary (block.getData(), (int) block.getSize());
    REQUIRE (xml != nullptr);
    xml->setAttribute ("stateVersion", 99);
    xml->setAttribute ("somethingNew", "abc");
    auto* unknown = xml->createNewChildElement ("PARAM");
    unknown->setAttribute ("id", "parameterFromTheFuture");
    unknown->setAttribute ("value", 0.3);
    const auto future = asStateBlock (*xml);

    LaVoixProcessor processor;
    processor.setStateInformation (future.getData(), (int) future.getSize());

    CHECK (valueOf (processor, ParamIDs::tuneSpeed) == Approx (12.0f).margin (0.01));
    CHECK (processor.getParameters().size() == 63);
}

TEST_CASE ("customNotes ne peut pas être nul", "[params]")
{
    LaVoixProcessor processor;
    processor.setCustomNotes (0x0AB5);
    processor.setCustomNotes (0);
    CHECK (processor.getCustomNotes() == 0x0AB5);

    processor.setCustomNotes (0x1FFF);
    CHECK (processor.getCustomNotes() == 0xFFF);

    SECTION ("un état sauvegardé avec une gamme vide revient à douze notes")
    {
        const auto block = saved (processor);
        auto xml = juce::AudioProcessor::getXmlFromBinary (block.getData(), (int) block.getSize());
        REQUIRE (xml != nullptr);
        xml->setAttribute ("customNotes", 0);
        const auto broken = asStateBlock (*xml);

        LaVoixProcessor restored;
        restored.setCustomNotes (0x003);
        restored.setStateInformation (broken.getData(), (int) broken.getSize());
        CHECK (restored.getCustomNotes() == 0xFFF);
    }
}

TEST_CASE ("inGain +6 dB double presque l'amplitude", "[params]")
{
    LaVoixProcessor processor;
    REQUIRE (testing::prepare (processor, 2, 2, 48000.0, 512));
    setValue (processor, ParamIDs::inGain, 6.0f);

    juce::AudioBuffer<float> input (2, 24000);

    for (int ch = 0; ch < 2; ++ch)
        juce::FloatVectorOperations::fill (input.getWritePointer (ch), 0.25f, input.getNumSamples());

    const auto output = testing::render (processor, input, 2, { 512 });

    // The sound that came in 200 ms in, once the gain had settled.
    const int heardAt = 9600 + processor.getLatencySamples();
    REQUIRE (heardAt < output.getNumSamples());

    for (int ch = 0; ch < 2; ++ch)
        CHECK (output.getSample (ch, heardAt) / 0.25f == Approx (1.995f).margin (0.005));
}

TEST_CASE ("saut de gain sans clic", "[params]")
{
    for (const char* id : { ParamIDs::inGain, ParamIDs::outGain })
    {
        LaVoixProcessor processor;
        REQUIRE (testing::prepare (processor, 2, 2, 48000.0, 64));

        juce::AudioBuffer<float> input (2, 48000);

        for (int ch = 0; ch < 2; ++ch)
            juce::FloatVectorOperations::fill (input.getWritePointer (ch), 0.25f, input.getNumSamples());

        const auto output = testing::render (processor, input, 2, { 64 }, [&] (int blockIndex)
        {
            setValue (processor, id, blockIndex % 2 == 0 ? -24.0f : 24.0f);
        });

        INFO ("paramètre " << id);
        float largestStep = 0.0f;
        bool allFinite = true;

        // The sound starts all at once and comes out one latency later:
        // that step is its own, not a click of the gain.
        const int soundStart = processor.getLatencySamples();
        REQUIRE (soundStart > 0);

        for (int ch = 0; ch < 2; ++ch)
        {
            const float* samples = output.getReadPointer (ch);

            for (int i = 0; i < output.getNumSamples(); ++i)
            {
                allFinite = allFinite && std::isfinite (samples[i]);

                if (i > soundStart)
                    largestStep = juce::jmax (largestStep, std::abs (samples[i] - samples[i - 1]));
            }
        }

        CHECK (allFinite);
        CHECK (largestStep < 0.02f);
        // The automation really did move the level.
        CHECK (output.getMagnitude (0, 0, output.getNumSamples()) > 0.3f);
    }
}
