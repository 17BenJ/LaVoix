#include "PluginProcessor.h"
#include "music/Scales.h"
#include "params/ParamIDs.h"
#include "presets/Presets.h"
#include "support/Phrases.h"
#include "TestHelpers.h"
#include "ui/ModuleCatalog.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstring>
#include <set>
#include <string>
#include <vector>

using Catch::Approx;
using testing::findParam;
using testing::getParam;
using testing::identical;
using testing::prepare;
using testing::render;
using testing::setParam;

namespace
{
using Cleaner = LaVoixProcessor::Cleaner;

int indexOf (const char* name)
{
    const auto& all = presets::all();

    for (size_t i = 0; i < all.size(); ++i)
        if (std::strcmp (all[i].name, name) == 0)
            return (int) i;

    FAIL ("pas de preset nommé " << name);
    return -1;
}

bool isStyle (const char* id)
{
    for (const char* style : presets::styleParameters())
        if (std::strcmp (style, id) == 0)
            return true;

    return false;
}

float defaultOf (juce::AudioProcessor& processor, const char* id)
{
    auto& parameter = findParam (processor, id);
    return parameter.convertFrom0to1 (parameter.getDefaultValue());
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

/** The saved project of `processor`, rewritten by `change`. */
juce::MemoryBlock savedThen (LaVoixProcessor& processor, const std::function<void (juce::XmlElement&)>& change)
{
    const auto block = saved (processor);
    auto xml = juce::AudioProcessor::getXmlFromBinary (block.getData(), (int) block.getSize());
    REQUIRE (xml != nullptr);
    change (*xml);

    juce::MemoryBlock changed;
    juce::AudioProcessor::copyXmlToBinary (*xml, changed);
    return changed;
}

/** What the plugin tells the host while a preset is chosen. */
struct HostEars final : juce::AudioProcessorListener
{
    void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override { ++valueChanges; }
    void audioProcessorParameterChangeGestureBegin (juce::AudioProcessor*, int) override { ++gesturesBegun; ++gesturesOpen; }

    void audioProcessorParameterChangeGestureEnd (juce::AudioProcessor*, int) override
    {
        ++gesturesEnded;
        --gesturesOpen;
    }

    void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails& details) override
    {
        if (details.nonParameterStateChanged)
            ++stateChanges;
    }

    int valueChanges = 0, gesturesBegun = 0, gesturesEnded = 0, gesturesOpen = 0, stateChanges = 0;
};

/** Everything a preset must leave alone, as text: the scale, the cleaning column, the gains. */
std::string untouchables (LaVoixProcessor& processor)
{
    std::string text;

    for (auto* parameter : processor.getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (parameter))
            if (! isStyle (ranged->getParameterID().toRawUTF8()))
                text += ranged->getParameterID().toStdString() + "=" + std::to_string (ranged->getValue()) + ";";

    text += "notes=" + std::to_string (processor.getCustomNotes()) + ";";

    for (const auto cleaner : { Cleaner::deEsser, Cleaner::antiPop, Cleaner::breaths, Cleaner::mouth })
        text += std::to_string ((int) processor.isCleanerOn (cleaner)) + std::to_string ((int) processor.isCleanerListening (cleaner));

    text += ";sens=" + std::to_string (processor.getBreathSensitivity());
    text += ";effet=" + std::to_string (processor.getSelectedEffect());
    text += ";ligne=" + std::to_string (processor.getSelectedCleaner());
    text += ";largeur=" + std::to_string (processor.getEditorWidth());
    return text;
}
} // namespace

TEST_CASE ("les premiers presets, dans l'ordre", "[presets]")
{
    const std::vector<std::string> expected { "Par défaut", "Naturel", "Pop moderne", "Hard-tune", "Voix doublée",
                                              "Chœur large", "Robot", "Voix grave", "Voix d'hélium" };
    std::vector<std::string> names;

    for (const auto& preset : presets::all())
        names.emplace_back (preset.name);

    CHECK (names == expected);
    CHECK (std::set<std::string> (names.begin(), names.end()).size() == names.size());

    // "Par défaut" asks for nothing: every setting at the value it is born with.
    CHECK (presets::all().front().values.empty());
}

TEST_CASE ("un preset ne cite que des réglages de style, avec des valeurs permises", "[presets]")
{
    LaVoixProcessor processor;

    for (const auto& preset : presets::all())
    {
        std::set<std::string> cited;

        for (const auto& [id, value] : preset.values)
        {
            INFO (preset.name << " : " << id << " = " << value);
            CHECK (isStyle (id));
            CHECK (cited.insert (id).second); // once each

            // In range, and a value the setting can really take: a whole
            // rank for a choice, 0 or 1 for a switch.
            auto& parameter = findParam (processor, id);
            const auto range = parameter.getNormalisableRange();
            CHECK (value >= range.start);
            CHECK (value <= range.end);
            CHECK (parameter.convertFrom0to1 (parameter.convertTo0to1 (value)) == Approx (value).margin (1.0e-4));
        }
    }
}

TEST_CASE ("les réglages de style sont les dix effets et le caractère de l'autotune", "[presets]")
{
    LaVoixProcessor processor;
    const auto& style = presets::styleParameters();
    std::set<std::string> ids;

    for (const char* id : style)
    {
        ids.insert (id);
        CHECK (processor.getState().getParameter (id) != nullptr);
    }

    CHECK (style.size() == 51);
    CHECK (ids.size() == style.size());

    // The ten effects in full, switches included, and how the autotune behaves.
    for (const auto& effect : effectModules())
    {
        CHECK (ids.count (effect.onParam) == 1);

        for (const char* control : effect.controls)
            CHECK (ids.count (control) == 1);
    }

    for (const char* id : { ParamIDs::tuneOn, ParamIDs::tuneSpeed, ParamIDs::tuneHuman, ParamIDs::tuneAmount })
        CHECK (ids.count (id) == 1);

    // Never the song's scale, the gains, nor anything of the cleaning column.
    for (const char* id : { ParamIDs::inGain, ParamIDs::outGain, ParamIDs::tuneKey, ParamIDs::tuneScale, ParamIDs::tuneLock })
        CHECK (ids.count (id) == 0);

    for (const auto& cleaner : cleaningModules())
    {
        if (cleaner.onParam != nullptr)
            CHECK (ids.count (cleaner.onParam) == 0);

        for (const char* control : cleaner.controls)
            CHECK (ids.count (control) == 0);
    }
}

TEST_CASE ("ce qu'un preset donne à un réglage : sa valeur, ou celle par défaut", "[presets]")
{
    const auto& choir = presets::all()[(size_t) indexOf ("Chœur large")];

    CHECK (presets::valueFor (choir, ParamIDs::harm1Lvl, 60.0f) == Approx (55.0f));
    CHECK (presets::valueFor (choir, ParamIDs::rvbMix, 30.0f) == Approx (30.0f));

    // Looked up by what the identifier says, not by where its text lives.
    const std::string copy = ParamIDs::harm1Lvl;
    CHECK (presets::valueFor (choir, copy.c_str(), 60.0f) == Approx (55.0f));
}

TEST_CASE ("appliquer un preset règle le style", "[presets]")
{
    LaVoixProcessor processor;
    processor.applyPreset (indexOf ("Chœur large"));

    CHECK (processor.getPresetIndex() == indexOf ("Chœur large"));
    CHECK (getParam (processor, ParamIDs::harmOn) == Approx (1.0f));
    CHECK (getParam (processor, ParamIDs::harm1Int) == Approx (5.0f));
    CHECK (getParam (processor, ParamIDs::harm1Lvl) == Approx (55.0f));
    CHECK (getParam (processor, ParamIDs::harm2Int) == Approx (7.0f));
    CHECK (getParam (processor, ParamIDs::harm2Lvl) == Approx (45.0f));
    CHECK (getParam (processor, ParamIDs::harm3Int) == Approx (0.0f));
    CHECK (getParam (processor, ParamIDs::harm3Lvl) == Approx (35.0f));
    CHECK (getParam (processor, ParamIDs::harmWidth) == Approx (100.0f));
    CHECK (getParam (processor, ParamIDs::dblOn) == Approx (1.0f));
    CHECK (getParam (processor, ParamIDs::dblAmount) == Approx (40.0f));
    CHECK (getParam (processor, ParamIDs::dblDetune) == Approx (10.0f));
    CHECK (getParam (processor, ParamIDs::tuneSpeed) == Approx (60.0f));
    CHECK (getParam (processor, ParamIDs::tuneHuman) == Approx (40.0f));

    // What it does not name is as the plugin is born.
    CHECK (getParam (processor, ParamIDs::satOn) == Approx (defaultOf (processor, ParamIDs::satOn)));
    CHECK (getParam (processor, ParamIDs::rvbMix) == Approx (defaultOf (processor, ParamIDs::rvbMix)));
    CHECK (getParam (processor, ParamIDs::fmtOn) == Approx (0.0f));
}

TEST_CASE ("le contenu des premiers presets", "[presets]")
{
    struct Expected { const char* preset; const char* id; float value; };

    static const Expected table[] = {
        { "Naturel", ParamIDs::tuneSpeed, 25.0f },      { "Naturel", ParamIDs::tuneHuman, 85.0f },
        { "Pop moderne", ParamIDs::tuneSpeed, 70.0f },  { "Pop moderne", ParamIDs::tuneHuman, 35.0f },
        { "Pop moderne", ParamIDs::dblOn, 1.0f },       { "Pop moderne", ParamIDs::dblAmount, 35.0f },
        { "Pop moderne", ParamIDs::dblDetune, 8.0f },   { "Pop moderne", ParamIDs::dblWidth, 100.0f },
        { "Hard-tune", ParamIDs::tuneSpeed, 100.0f },   { "Hard-tune", ParamIDs::tuneHuman, 0.0f },
        { "Voix doublée", ParamIDs::dblOn, 1.0f },      { "Voix doublée", ParamIDs::dblAmount, 65.0f },
        { "Voix doublée", ParamIDs::dblDetune, 12.0f }, { "Voix doublée", ParamIDs::tuneSpeed, 50.0f },
        { "Robot", ParamIDs::tuneSpeed, 100.0f },       { "Robot", ParamIDs::tuneHuman, 0.0f },
        { "Robot", ParamIDs::harmOn, 1.0f },            { "Robot", ParamIDs::harm1Int, 0.0f },
        { "Robot", ParamIDs::harm1Lvl, 70.0f },         { "Robot", ParamIDs::harm2Lvl, 0.0f },
        { "Robot", ParamIDs::harm3Lvl, 0.0f },          { "Robot", ParamIDs::harmWidth, 0.0f },
        { "Robot", ParamIDs::fmtOn, 1.0f },             { "Robot", ParamIDs::fmtShift, -2.0f },
        { "Voix grave", ParamIDs::fmtOn, 1.0f },        { "Voix grave", ParamIDs::fmtShift, -5.0f },
        { "Voix d'hélium", ParamIDs::fmtOn, 1.0f },     { "Voix d'hélium", ParamIDs::fmtShift, 6.0f },
    };

    for (const auto& line : table)
    {
        LaVoixProcessor processor;
        processor.applyPreset (indexOf (line.preset));
        INFO (line.preset << " : " << line.id);
        CHECK (getParam (processor, line.id) == Approx (line.value).margin (0.01));
    }

    // Every preset leaves the autotune on, at its full amount.
    for (int index = 0; index < (int) presets::all().size(); ++index)
    {
        LaVoixProcessor processor;
        setParam (processor, ParamIDs::tuneOn, 0.0f);
        setParam (processor, ParamIDs::tuneAmount, 20.0f);
        processor.applyPreset (index);
        CHECK (getParam (processor, ParamIDs::tuneOn) == Approx (1.0f));
        CHECK (getParam (processor, ParamIDs::tuneAmount) == Approx (100.0f));
    }
}

TEST_CASE ("un preset ne touche ni la gamme, ni le nettoyage, ni les gains", "[presets]")
{
    LaVoixProcessor processor;
    setParam (processor, ParamIDs::inGain, 7.0f);
    setParam (processor, ParamIDs::outGain, -7.0f);
    setParam (processor, ParamIDs::tuneKey, 9.0f);
    setParam (processor, ParamIDs::tuneScale, (float) (int) scales::Type::minor);
    setParam (processor, ParamIDs::tuneLock, 1.0f);
    processor.setCustomNotes (0x5AD);
    setParam (processor, ParamIDs::deessOn, 0.0f);
    setParam (processor, ParamIDs::deessAmount, 80.0f);
    setParam (processor, ParamIDs::deessSoft, 30.0f);
    setParam (processor, ParamIDs::popAmount, 70.0f);
    setParam (processor, ParamIDs::breathAmount, 20.0f);
    setParam (processor, ParamIDs::mouthSens, 90.0f);
    processor.setCleanerOn (Cleaner::antiPop, false);
    processor.setCleanerOn (Cleaner::mouth, false);
    processor.setCleanerListening (Cleaner::breaths, true);
    processor.setBreathSensitivity (75.0f);
    processor.setSelectedEffect (4);
    processor.setSelectedCleaner (2);

    const auto before = untouchables (processor);
    REQUIRE (before.find ("inGain=") != std::string::npos);
    REQUIRE (before.find ("tuneKey=") != std::string::npos);
    REQUIRE (before.find ("popAmount=") != std::string::npos);

    for (int index = 0; index < (int) presets::all().size(); ++index)
    {
        INFO (presets::all()[(size_t) index].name);
        processor.applyPreset (index);
        CHECK (untouchables (processor) == before);
    }

    CHECK (processor.getCustomNotes() == 0x5AD);
    CHECK (getParam (processor, ParamIDs::tuneKey) == Approx (9.0f));
    CHECK (getParam (processor, ParamIDs::inGain) == Approx (7.0f));
}

TEST_CASE ("Par défaut remet le style d'origine", "[presets]")
{
    LaVoixProcessor processor;
    processor.applyPreset (indexOf ("Chœur large"));
    setParam (processor, ParamIDs::rvbOn, 1.0f);
    setParam (processor, ParamIDs::dlyMix, 77.0f);
    processor.applyPreset (0);

    CHECK (processor.getPresetIndex() == 0);
    CHECK_FALSE (processor.isPresetModified());

    for (const char* id : presets::styleParameters())
    {
        INFO (id);
        CHECK (getParam (processor, id) == Approx (defaultOf (processor, id)).margin (1.0e-4));
    }
}

TEST_CASE ("(modifié) dès qu'un réglage de style bouge, et seulement alors", "[presets]")
{
    LaVoixProcessor processor;
    CHECK (processor.getPresetIndex() == 0);
    CHECK_FALSE (processor.isPresetModified());

    processor.applyPreset (indexOf ("Hard-tune"));
    CHECK_FALSE (processor.isPresetModified());

    setParam (processor, ParamIDs::tuneSpeed, 90.0f);
    CHECK (processor.isPresetModified());
    CHECK (processor.getPresetIndex() == indexOf ("Hard-tune")); // still that one, with its mark

    setParam (processor, ParamIDs::tuneSpeed, 100.0f);
    CHECK_FALSE (processor.isPresetModified());

    // What a preset does not set never marks it.
    setParam (processor, ParamIDs::inGain, 3.0f);
    setParam (processor, ParamIDs::tuneKey, 4.0f);
    setParam (processor, ParamIDs::deessAmount, 12.0f);
    setParam (processor, ParamIDs::popAmount, 12.0f);
    processor.setCustomNotes (0x091);
    processor.setCleanerOn (Cleaner::breaths, false);
    CHECK_FALSE (processor.isPresetModified());

    // An effect the preset leaves off, switched on: it is no longer that preset's sound.
    setParam (processor, ParamIDs::rvbOn, 1.0f);
    CHECK (processor.isPresetModified());
    setParam (processor, ParamIDs::rvbOn, 0.0f);
    CHECK_FALSE (processor.isPresetModified());

    // Chosen again, the same preset puts everything back.
    setParam (processor, ParamIDs::fmtShift, 3.0f);
    CHECK (processor.isPresetModified());
    processor.applyPreset (indexOf ("Hard-tune"));
    CHECK_FALSE (processor.isPresetModified());
    CHECK (getParam (processor, ParamIDs::fmtShift) == Approx (0.0f));
}

TEST_CASE ("le nom du preset est retenu avec le projet", "[presets]")
{
    LaVoixProcessor source;
    source.applyPreset (indexOf ("Voix grave"));

    LaVoixProcessor reopened;
    load (reopened, saved (source));
    CHECK (reopened.getPresetIndex() == indexOf ("Voix grave"));
    CHECK_FALSE (reopened.isPresetModified());
    CHECK (getParam (reopened, ParamIDs::fmtShift) == Approx (-5.0f));

    // Its mark comes back too: it is worked out, not saved.
    setParam (source, ParamIDs::fmtShift, -8.0f);
    LaVoixProcessor changed;
    load (changed, saved (source));
    CHECK (changed.getPresetIndex() == indexOf ("Voix grave"));
    CHECK (changed.isPresetModified());

    // Saved by name: a list reordered by a later version still finds it.
    const auto block = saved (source);
    const auto xml = juce::AudioProcessor::getXmlFromBinary (block.getData(), (int) block.getSize());
    REQUIRE (xml != nullptr);
    CHECK (xml->getStringAttribute ("preset") == juce::String::fromUTF8 ("Voix grave"));
}

TEST_CASE ("un projet sans preset, ou au nom inconnu, s'ouvre sur Par défaut", "[presets]")
{
    LaVoixProcessor source;
    source.applyPreset (indexOf ("Hard-tune"));

    const auto opened = [&source] (const std::function<void (juce::XmlElement&)>& change)
    {
        LaVoixProcessor processor;
        processor.applyPreset (indexOf ("Robot")); // whatever was there before the project
        load (processor, savedThen (source, change));
        return processor.getPresetIndex();
    };

    // A project of stage 3: version 2, no preset in it.
    const auto asStage3 = [] (juce::XmlElement& xml)
    {
        xml.setAttribute ("stateVersion", 2);
        REQUIRE (xml.hasAttribute ("preset"));
        xml.removeAttribute ("preset");
    };

    CHECK (opened (asStage3) == 0);

    CHECK (opened ([] (juce::XmlElement& xml) { xml.setAttribute ("preset", "Inconnu"); }) == 0);
    CHECK (opened ([] (juce::XmlElement& xml) { xml.setAttribute ("preset", ""); }) == 0);
    CHECK (opened ([] (juce::XmlElement& xml) { xml.setAttribute ("preset", 3); }) == 0); // a rank is not a name
    CHECK (opened ([] (juce::XmlElement&) {}) == indexOf ("Hard-tune"));
}

TEST_CASE ("choisir un preset prévient l'hôte que le projet a changé", "[presets]")
{
    LaVoixProcessor processor;
    HostEars ears;
    processor.addListener (&ears);

    processor.applyPreset (indexOf ("Robot"));
    CHECK (ears.stateChanges >= 1);

    // Each setting moved as a gesture of the user, begun and ended: the
    // host can record it, and undo it.
    CHECK (ears.gesturesBegun >= 5);
    CHECK (ears.gesturesBegun == ears.gesturesEnded);
    CHECK (ears.gesturesOpen == 0);
    CHECK (ears.valueChanges >= ears.gesturesBegun);

    // The same again: nothing moves, nothing to tell.
    const HostEars quiet = ears;
    processor.applyPreset (indexOf ("Robot"));
    CHECK (ears.gesturesBegun == quiet.gesturesBegun);
    CHECK (ears.stateChanges == quiet.stateChanges);

    processor.removeListener (&ears);
}

TEST_CASE ("chaque preset donne un son fini, et un son à lui", "[presets]")
{
    const auto phrase = testing::demoPhrase();
    std::vector<juce::AudioBuffer<float>> outputs;

    for (int index = 0; index < (int) presets::all().size(); ++index)
    {
        INFO (presets::all()[(size_t) index].name);
        LaVoixProcessor processor;
        processor.applyPreset (index);
        REQUIRE (prepare (processor, 1, 2, 48000.0, 480));
        outputs.push_back (render (processor, phrase, 2, { 480 }));

        bool finite = true;
        float peak = 0.0f;

        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < outputs.back().getNumSamples(); ++i)
            {
                finite = finite && std::isfinite (outputs.back().getSample (ch, i));
                peak = juce::jmax (peak, std::abs (outputs.back().getSample (ch, i)));
            }

        CHECK (finite);
        CHECK (peak > 0.05f);
        CHECK (peak < 4.0f);
        CHECK (processor.getSignalPath().getLateGrainCount() == 0);
    }

    for (size_t a = 0; a < outputs.size(); ++a)
        for (size_t b = a + 1; b < outputs.size(); ++b)
        {
            INFO (presets::all()[a].name << " et " << presets::all()[b].name);
            CHECK_FALSE ((identical (outputs[a], 0, outputs[b], 0) && identical (outputs[a], 1, outputs[b], 1)));
        }
}

TEST_CASE ("un indice hors liste ne fait rien", "[presets]")
{
    LaVoixProcessor processor;
    processor.applyPreset (indexOf ("Voix d'hélium"));
    setParam (processor, ParamIDs::fmtShift, 9.0f);

    HostEars ears;
    processor.addListener (&ears);

    for (const int index : { -1, 99, (int) presets::all().size() })
    {
        processor.applyPreset (index);
        CHECK (processor.getPresetIndex() == indexOf ("Voix d'hélium"));
        CHECK (getParam (processor, ParamIDs::fmtShift) == Approx (9.0f));
        CHECK (processor.isPresetModified());
    }

    CHECK (ears.gesturesBegun == 0);
    CHECK (ears.stateChanges == 0);
    processor.removeListener (&ears);
}
