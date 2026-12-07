#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestHelpers.h"
#include "music/Scales.h"
#include "params/ParamIDs.h"
#include "ui/Controls.h"
#include "ui/MeterBar.h"
#include "ui/ModuleCatalog.h"
#include "ui/ScaleKeyboard.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <set>
#include <vector>

using Catch::Approx;

namespace
{
/** Lets timers and queued updates run, as they would inside a host. */
void pump (int milliseconds = 120)
{
    juce::MessageManager::getInstance()->runDispatchLoopUntil (milliseconds);
}

std::unique_ptr<juce::AudioProcessorEditor> openEditor (LaVoixProcessor& processor)
{
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
    REQUIRE (editor != nullptr);
    pump();
    return editor;
}

bool visibleWithin (const juce::Component& root, const juce::Component& component)
{
    for (auto* c = &component; c != nullptr && c != &root; c = c->getParentComponent())
        if (! c->isVisible())
            return false;

    return true;
}

void collectControls (juce::Component& root, juce::Component& node, std::vector<ParamControl*>& found)
{
    for (auto* child : node.getChildren())
    {
        if (auto* control = dynamic_cast<ParamControl*> (child))
            if (visibleWithin (root, *control))
                found.push_back (control);

        collectControls (root, *child, found);
    }
}

/** Parameter IDs of every control currently shown, with repeats if any. */
std::multiset<juce::String> visibleControlIDs (juce::Component& root)
{
    std::vector<ParamControl*> controls;
    collectControls (root, root, controls);

    std::multiset<juce::String> ids;

    for (auto* control : controls)
        ids.insert (control->getParamID());

    return ids;
}

juce::Component* findByID (juce::Component& node, const juce::String& id)
{
    for (auto* child : node.getChildren())
    {
        if (child->getComponentID() == id)
            return child;

        if (auto* deeper = findByID (*child, id))
            return deeper;
    }

    return nullptr;
}

template <typename ComponentType>
ComponentType& require (juce::Component& root, const juce::String& id)
{
    auto* component = dynamic_cast<ComponentType*> (findByID (root, id));
    INFO ("composant " << id);
    REQUIRE (component != nullptr);
    return *component;
}

/** A plain left click at a position inside the given component. */
void click (juce::Component& target, juce::Point<float> position)
{
    const auto source = juce::Desktop::getInstance().getMainMouseSource();
    const auto now = juce::Time::getCurrentTime();

    const auto event = [&] (juce::ModifierKeys modifiers)
    {
        return juce::MouseEvent (source, position, modifiers,
                                 juce::MouseInputSource::defaultPressure,
                                 juce::MouseInputSource::defaultOrientation,
                                 juce::MouseInputSource::defaultRotation,
                                 juce::MouseInputSource::defaultTiltX,
                                 juce::MouseInputSource::defaultTiltY,
                                 &target, &target, now, position, now, 1, false);
    };

    target.mouseDown (event (juce::ModifierKeys::leftButtonModifier));
    target.mouseUp (event (juce::ModifierKeys()));
    pump();
}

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

std::set<juce::String> allEffectControlIDs()
{
    std::set<juce::String> ids;

    for (const auto& module : effectModules())
        for (const char* id : module.controls)
            ids.insert (id);

    return ids;
}

juce::String utf8 (const char* text)
{
    return juce::String::fromUTF8 (text);
}

constexpr int custom = (int) scales::Type::custom;
constexpr int fa_sharp = 6;
} // namespace

//==============================================================================
TEST_CASE ("le catalogue couvre chaque paramètre exactement une fois", "[catalog]")
{
    std::multiset<juce::String> listed { ParamIDs::inGain, ParamIDs::outGain };

    const auto add = [&listed] (const ModuleDef& module)
    {
        listed.insert (module.onParam);

        for (const char* id : module.controls)
            listed.insert (id);
    };

    add (deEsserModule());
    add (autotuneModule());

    for (const auto& module : effectModules())
        add (module);

    CHECK (listed.size() == ParamIDs::all.size());

    for (const char* id : ParamIDs::all)
    {
        INFO ("paramètre " << id);
        CHECK (listed.count (id) == 1);
    }
}

TEST_CASE ("dix effets, dans l'ordre du document de conception", "[catalog]")
{
    const char* const names[] = { "Harmonies", "Doubleur", "Formant", "Saturation", "Lo-fi",
                                  "Modulation", "Stutter", "Reverse", "Delay", "Reverb" };
    const char* const switches[] = { ParamIDs::harmOn, ParamIDs::dblOn, ParamIDs::fmtOn, ParamIDs::satOn,
                                     ParamIDs::lofiOn, ParamIDs::modOn, ParamIDs::stutOn, ParamIDs::revOn,
                                     ParamIDs::dlyOn, ParamIDs::rvbOn };

    REQUIRE (effectModules().size() == 10);

    for (size_t i = 0; i < 10; ++i)
    {
        CHECK (juce::String (effectModules()[i].name) == juce::String (names[i]));
        CHECK (juce::String (effectModules()[i].onParam) == juce::String (switches[i]));
        CHECK_FALSE (effectModules()[i].controls.empty());
    }

    CHECK (juce::String (deEsserModule().onParam) == juce::String (ParamIDs::deessOn));
    CHECK (juce::String (autotuneModule().onParam) == juce::String (ParamIDs::tuneOn));
}

//==============================================================================
TEST_CASE ("la fenêtre fait 960 × 600 à l'ouverture", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    CHECK (editor->getWidth() == 960);
    CHECK (editor->getHeight() == 600);
}

TEST_CASE ("la fenêtre se redimensionne de 720 × 450 à 1440 × 900 en 16:10", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);

    CHECK (editor->isResizable());
    auto* limits = editor->getConstrainer();
    REQUIRE (limits != nullptr);
    CHECK (limits->getMinimumWidth() == 720);
    CHECK (limits->getMinimumHeight() == 450);
    CHECK (limits->getMaximumWidth() == 1440);
    CHECK (limits->getMaximumHeight() == 900);
    CHECK (limits->getFixedAspectRatio() == Approx (1.6));
}

TEST_CASE ("le contenu suit la taille de la fenêtre", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    auto& keyboard = require<ScaleKeyboard> (*editor, "scaleKeyboard");

    const auto before = editor->getLocalArea (&keyboard, keyboard.getLocalBounds()).toFloat();
    editor->setSize (1440, 900);
    pump();
    const auto after = editor->getLocalArea (&keyboard, keyboard.getLocalBounds()).toFloat();

    CHECK (after.getX() == Approx (before.getX() * 1.5f).margin (2.0));
    CHECK (after.getY() == Approx (before.getY() * 1.5f).margin (2.0));
    CHECK (after.getWidth() == Approx (before.getWidth() * 1.5f).margin (2.0));
    CHECK (after.getHeight() == Approx (before.getHeight() * 1.5f).margin (2.0));
}

TEST_CASE ("ouvrir et fermer la fenêtre vingt fois", "[editor]")
{
    LaVoixProcessor processor;

    for (int i = 0; i < 20; ++i)
    {
        auto editor = openEditor (processor);
        CHECK (editor->getWidth() == 960);
        editor.reset();
        pump (20);
    }

    SUCCEED ("aucun plantage");
}

TEST_CASE ("deux instances avec leur fenêtre en même temps", "[editor]")
{
    LaVoixProcessor first, second;
    auto firstEditor = openEditor (first);
    auto secondEditor = openEditor (second);

    // Each window follows its own plugin, not the other one.
    first.setSelectedEffect (8);
    pump();
    CHECK (visibleControlIDs (*firstEditor).count (ParamIDs::dlyThrow) == 1);
    CHECK (visibleControlIDs (*secondEditor).count (ParamIDs::dlyThrow) == 0);
}

TEST_CASE ("une fenêtre ouverte pendant que le son tourne", "[editor]")
{
    LaVoixProcessor processor;
    REQUIRE (testing::prepare (processor, 2, 2, 48000.0, 256));
    auto editor = openEditor (processor);

    const auto input = testing::makeNoise (2, 48000, 5u);
    testing::render (processor, input, 2, { 256 }, [] (int blockIndex)
    {
        if (blockIndex % 40 == 0)
            pump (5);
    });

    SUCCEED ("aucun plantage");
}

//==============================================================================
TEST_CASE ("à l'ouverture, chaque réglage affiché l'est une seule fois", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    const auto shown = visibleControlIDs (*editor);

    std::set<juce::String> expected { ParamIDs::inGain, ParamIDs::outGain,
                                      deEsserModule().onParam, autotuneModule().onParam };

    for (const char* id : deEsserModule().controls)
        expected.insert (id);

    for (const char* id : autotuneModule().controls)
        expected.insert (id);

    for (const auto& module : effectModules())
        expected.insert (module.onParam);

    for (const char* id : effectModules()[0].controls)
        expected.insert (id);

    for (const auto& id : expected)
    {
        INFO ("réglage " << id);
        CHECK (shown.count (id) == 1);
    }

    CHECK (shown.size() == expected.size());
}

TEST_CASE ("sélectionner chaque effet affiche ses réglages", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    const auto effectControls = allEffectControlIDs();

    for (int index = 0; index < 10; ++index)
    {
        processor.setSelectedEffect (index);
        pump();

        std::multiset<juce::String> shownForEffects;

        for (const auto& id : visibleControlIDs (*editor))
            if (effectControls.count (id) == 1)
                shownForEffects.insert (id);

        const auto& module = effectModules()[(size_t) index];
        INFO ("effet " << module.name);
        CHECK (shownForEffects.size() == module.controls.size());

        for (const char* id : module.controls)
            CHECK (shownForEffects.count (id) == 1);
    }
}

TEST_CASE ("clic sur une tuile : l'effet est sélectionné", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);

    auto& tile = require<juce::Component> (*editor, juce::String ("tile-") + ParamIDs::dlyOn);
    click (tile, { 12.0f, tile.getHeight() * 0.5f });

    CHECK (processor.getSelectedEffect() == 8);
    CHECK (visibleControlIDs (*editor).count (ParamIDs::dlyFb) == 1);
    CHECK (valueOf (processor, ParamIDs::dlyOn) == Approx (0.0f));
}

TEST_CASE ("clic sur l'interrupteur d'une tuile : l'effet s'allume sans changer la sélection", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    REQUIRE (processor.getSelectedEffect() == 0);

    auto& power = require<ParamControl> (*editor, ParamIDs::rvbOn);
    power.setValueFromUser (1.0f);
    pump();

    CHECK (valueOf (processor, ParamIDs::rvbOn) == Approx (1.0f));
    CHECK (processor.getSelectedEffect() == 0);
}

TEST_CASE ("la sélection d'effet survit à la sauvegarde", "[editor]")
{
    juce::MemoryBlock block;

    {
        LaVoixProcessor source;
        source.setSelectedEffect (7);
        source.getStateInformation (block);
    }

    LaVoixProcessor restored;
    CHECK (restored.getSelectedEffect() == 0);
    restored.setStateInformation (block.getData(), (int) block.getSize());
    CHECK (restored.getSelectedEffect() == 7);

    SECTION ("un index hors limites est ramené dans les dix effets")
    {
        restored.setSelectedEffect (42);
        CHECK (restored.getSelectedEffect() == 9);
        restored.setSelectedEffect (-3);
        CHECK (restored.getSelectedEffect() == 0);
    }
}

//==============================================================================
TEST_CASE ("clic sur une touche du mini-clavier", "[editor]")
{
    LaVoixProcessor processor;
    setValue (processor, ParamIDs::tuneLock, 1.0f); // verrouillé sur Do majeure
    auto editor = openEditor (processor);
    auto& keyboard = require<ScaleKeyboard> (*editor, "scaleKeyboard");

    click (keyboard, keyboard.getKeyBounds (fa_sharp).getCentre());

    const int doMajeure = scales::maskFor (0, scales::Type::major, 0);
    CHECK ((int) valueOf (processor, ParamIDs::tuneScale) == custom);
    CHECK (processor.getCustomNotes() == (doMajeure | (1 << fa_sharp)));
    CHECK (valueOf (processor, ParamIDs::tuneLock) == Approx (1.0f));

    SECTION ("un second clic retire la note")
    {
        click (keyboard, keyboard.getKeyBounds (fa_sharp).getCentre());
        CHECK (processor.getCustomNotes() == doMajeure);
    }
}

TEST_CASE ("le mini-clavier ne vide jamais la gamme", "[editor]")
{
    LaVoixProcessor processor;
    setValue (processor, ParamIDs::tuneLock, 1.0f);
    setValue (processor, ParamIDs::tuneScale, (float) custom);
    processor.setCustomNotes (0b1);
    auto editor = openEditor (processor);
    auto& keyboard = require<ScaleKeyboard> (*editor, "scaleKeyboard");

    click (keyboard, keyboard.getKeyBounds (0).getCentre());

    CHECK (processor.getCustomNotes() == 0b1);
}

TEST_CASE ("chaque touche du mini-clavier répond à sa note", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    auto& keyboard = require<ScaleKeyboard> (*editor, "scaleKeyboard");

    for (int note = 0; note < 12; ++note)
    {
        INFO ("note " << note);
        CHECK (keyboard.noteAt (keyboard.getKeyBounds (note).getCentre()) == note);
    }

    CHECK (keyboard.noteAt ({ -5.0f, -5.0f }) == -1);
}

TEST_CASE ("en Écoute, toucher au clavier verrouille la gamme", "[editor]")
{
    LaVoixProcessor processor;
    REQUIRE (valueOf (processor, ParamIDs::tuneLock) == Approx (0.0f));
    auto editor = openEditor (processor);
    auto& keyboard = require<ScaleKeyboard> (*editor, "scaleKeyboard");

    // Nothing has been detected yet: the twelve notes are lit.
    CHECK (keyboard.getMask() == scales::allNotes);

    click (keyboard, keyboard.getKeyBounds (fa_sharp).getCentre());

    CHECK (valueOf (processor, ParamIDs::tuneLock) == Approx (1.0f));
    CHECK ((int) valueOf (processor, ParamIDs::tuneScale) == custom);
    CHECK (processor.getCustomNotes() == (scales::allNotes & ~(1 << fa_sharp)));
}

TEST_CASE ("en Écoute, choisir une tonique verrouille la gamme", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    auto& tonic = require<ChoiceControl> (*editor, ParamIDs::tuneKey);

    tonic.setValueFromUser (9.0f); // La
    pump();

    CHECK (valueOf (processor, ParamIDs::tuneKey) == Approx (9.0f));
    CHECK (valueOf (processor, ParamIDs::tuneLock) == Approx (1.0f));
}

TEST_CASE ("le clavier et le libellé suivent la gamme verrouillée", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    auto& keyboard = require<ScaleKeyboard> (*editor, "scaleKeyboard");
    auto& label = require<juce::Label> (*editor, "scaleLabel");

    CHECK (label.getText() == utf8 ("Écoute… verrouille avant d'exporter"));

    setValue (processor, ParamIDs::tuneKey, 9.0f);
    setValue (processor, ParamIDs::tuneScale, (float) (int) scales::Type::minor);
    setValue (processor, ParamIDs::tuneLock, 1.0f);
    pump();

    CHECK (label.getText() == juce::String ("Gamme : La mineure"));
    CHECK (keyboard.getMask() == scales::maskFor (9, scales::Type::minor, 0));

    setValue (processor, ParamIDs::tuneLock, 0.0f);
    pump();

    CHECK (label.getText() == utf8 ("Écoute… verrouille avant d'exporter"));
    CHECK (keyboard.getMask() == scales::allNotes);
}

TEST_CASE ("le bouton Écoute / Verrou pilote tuneLock", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    auto& lock = require<ParamControl> (*editor, ParamIDs::tuneLock);
    const auto bounds = lock.getLocalBounds().toFloat();

    click (lock, { bounds.getWidth() * 0.75f, bounds.getCentreY() }); // moitié droite : Verrou
    CHECK (valueOf (processor, ParamIDs::tuneLock) == Approx (1.0f));

    click (lock, { bounds.getWidth() * 0.25f, bounds.getCentreY() }); // moitié gauche : Écoute
    CHECK (valueOf (processor, ParamIDs::tuneLock) == Approx (0.0f));
}

//==============================================================================
TEST_CASE ("un module éteint garde ses réglages, atténués", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);

    SECTION ("de-esser")
    {
        auto& amount = require<ParamControl> (*editor, ParamIDs::deessAmount);
        CHECK (amount.getAlpha() == Approx (1.0f));

        setValue (processor, ParamIDs::deessOn, 0.0f);
        pump();
        CHECK (amount.isVisible());
        CHECK (amount.getAlpha() == Approx (0.45f).margin (0.01));

        setValue (processor, ParamIDs::deessOn, 1.0f);
        pump();
        CHECK (amount.getAlpha() == Approx (1.0f));
    }

    SECTION ("effet sélectionné")
    {
        // Harmonies is selected and off by default.
        auto& width = require<ParamControl> (*editor, ParamIDs::harmWidth);
        CHECK (width.getAlpha() == Approx (0.45f).margin (0.01));

        setValue (processor, ParamIDs::harmOn, 1.0f);
        pump();
        CHECK (require<ParamControl> (*editor, ParamIDs::harmWidth).getAlpha() == Approx (1.0f));
    }
}

TEST_CASE ("un contrôle suit son paramètre, et l'inverse", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    auto& speed = require<ParamControl> (*editor, ParamIDs::tuneSpeed);

    setValue (processor, ParamIDs::tuneSpeed, 80.0f); // automation venue de l'hôte
    pump();
    CHECK (speed.getValueText() == juce::String ("80 %"));

    speed.setValueFromUser (25.0f);                   // geste de l'utilisateur
    pump();
    CHECK (valueOf (processor, ParamIDs::tuneSpeed) == Approx (25.0f).margin (0.01));
    CHECK (speed.getValueText() == juce::String ("25 %"));
}

TEST_CASE ("les vumètres montent avec le son puis retombent", "[editor]")
{
    LaVoixProcessor processor;
    REQUIRE (testing::prepare (processor, 2, 2, 48000.0, 512));
    auto editor = openEditor (processor);
    auto& input = require<MeterBar> (*editor, "meterIn");
    auto& output = require<MeterBar> (*editor, "meterOut");

    CHECK (input.getLevelDb() <= -60.0f);

    juce::AudioBuffer<float> loud (2, 512);

    for (int ch = 0; ch < 2; ++ch)
        juce::FloatVectorOperations::fill (loud.getWritePointer (ch), 0.5f, 512);

    testing::render (processor, loud, 2, { 512 });
    pump (100);

    // 0.5 is -6 dB; the bar may already have started to fall back.
    CHECK (input.getLevelDb() > -12.0f);
    CHECK (input.getLevelDb() <= -6.0f + 0.1f);
    CHECK (output.getLevelDb() > -12.0f);

    const float held = input.getLevelDb();
    pump (500);
    CHECK (input.getLevelDb() < held - 6.0f);
}

namespace
{
/** UTF-8 bytes read as if each were one character leave a recognisable
    trace: "É" turns into "Ã" followed by a control character, "…" into
    "â" followed by two more. None of those belongs in the window's texts. */
bool looksMisdecoded (const juce::String& text)
{
    for (auto pointer = text.getCharPointer(); ! pointer.isEmpty();)
    {
        const auto character = pointer.getAndAdvance();

        if (character == 0x00C2 || character == 0x00C3)
            return true;

        if (character >= 0x0080 && character <= 0x009F)
            return true;
    }

    return false;
}

void collectTexts (juce::Component& node, juce::StringArray& texts)
{
    texts.add (node.getTitle());
    texts.add (node.getDescription());
    texts.add (node.getHelpText());

    if (auto* tooltip = dynamic_cast<juce::TooltipClient*> (&node))
        texts.add (tooltip->getTooltip());

    if (auto* label = dynamic_cast<juce::Label*> (&node))
        texts.add (label->getText());

    if (auto* button = dynamic_cast<juce::Button*> (&node))
        texts.add (button->getButtonText());

    if (auto* combo = dynamic_cast<juce::ComboBox*> (&node))
        for (int i = 0; i < combo->getNumItems(); ++i)
            texts.add (combo->getItemText (i));

    for (auto* child : node.getChildren())
        collectTexts (*child, texts);
}
} // namespace

TEST_CASE ("le bouton Écoute / Verrou porte un nom lisible", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);

    CHECK (require<ParamControl> (*editor, ParamIDs::tuneLock).getTitle() == utf8 ("Écoute ou Verrou"));
}

TEST_CASE ("aucun texte de la fenêtre n'est mal décodé", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);

    for (int effect = 0; effect < numEffects; ++effect)
    {
        processor.setSelectedEffect (effect);
        pump();

        juce::StringArray texts;
        collectTexts (*editor, texts);
        REQUIRE (texts.size() > 60);

        for (const auto& text : texts)
        {
            INFO ("effet " << effect << ", texte : " << text);
            CHECK_FALSE (looksMisdecoded (text));
        }
    }
}
