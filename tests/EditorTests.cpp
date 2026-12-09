#include "BuildInfo.h"
#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestHelpers.h"
#include "music/KeyDetector.h"
#include "music/Scales.h"
#include "params/ParamIDs.h"
#include "presets/Presets.h"
#include "support/Phrases.h"
#include "support/Take.h"
#include "ui/AutotunePanel.h"
#include "ui/CleaningPanel.h"
#include "ui/Controls.h"
#include "ui/MeterBar.h"
#include "ui/ModeSwitch.h"
#include "ui/ModuleCatalog.h"
#include "ui/PitchTrace.h"
#include "ui/PresetMenu.h"
#include "ui/ScaleKeyboard.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <set>
#include <utility>
#include <vector>

using Catch::Approx;

namespace
{
constexpr juce::uint32 patienceMs = 20000;

/** Runs the message loop for a fixed time. */
void pump (int milliseconds)
{
    juce::MessageManager::getInstance()->runDispatchLoopUntil (milliseconds);
}

/** Runs the message loop until the condition holds. False if it never did. */
template <typename Condition>
bool pumpUntil (Condition&& condition)
{
    const auto giveUp = juce::Time::getMillisecondCounter() + patienceMs;

    while (! condition())
    {
        if (juce::Time::getMillisecondCounter() > giveUp)
            return false;

        pump (5);
    }

    return true;
}

/** Lets the window refresh itself, as it does inside a host, however slow or
    busy the machine: a timer slower than the window's own 30 Hz one must
    have fired twice, so the window's has fired at least once in between. */
void pump()
{
    struct Ticks final : juce::Timer
    {
        void timerCallback() override { ++count; }
        int count = 0;
    };

    Ticks ticks;
    ticks.startTimer (40);
    REQUIRE (pumpUntil ([&ticks] { return ticks.count >= 2; }));
}

/** Lets every message already queued be handled, and those they queue in
    turn. Takes no fixed time: it follows the queue, not the clock. */
void settle()
{
    for (int hop = 0; hop < 3; ++hop)
    {
        const auto reached = std::make_shared<bool> (false);
        juce::MessageManager::callAsync ([reached] { *reached = true; });
        REQUIRE (pumpUntil ([&reached] { return *reached; }));
    }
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

/** The real widget (knob, button or list) the user touches inside a control. */
template <typename WidgetType>
WidgetType* widgetIn (juce::Component& control)
{
    for (auto* child : control.getChildren())
        if (auto* widget = dynamic_cast<WidgetType*> (child))
            return widget;

    return nullptr;
}

template <typename WidgetType>
WidgetType& requireWidget (juce::Component& root, const char* paramID)
{
    auto* widget = widgetIn<WidgetType> (require<ParamControl> (root, paramID));
    INFO ("réglage " << paramID);
    REQUIRE (widget != nullptr);
    return *widget;
}

std::vector<float> allValues (LaVoixProcessor& processor)
{
    std::vector<float> values;

    for (const char* id : ParamIDs::all)
        values.push_back (valueOf (processor, id));

    return values;
}

constexpr int custom = (int) scales::Type::custom;
constexpr int fa_sharp = 6;

using Cleaner = LaVoixProcessor::Cleaner;

/** One line of the cleaning column, as the window must show it. */
struct CleaningLine
{
    Cleaner cleaner;
    const char* name;
    const char* onID;
    const char* listenID;
    std::vector<const char*> knobs;
};

const std::vector<CleaningLine>& cleaningLines()
{
    static const std::vector<CleaningLine> lines {
        { Cleaner::deEsser, "De-esser", "deessOn", "deessListen", { "deessAmount", "deessSoft" } },
        { Cleaner::antiPop, "Anti-pop", "popOn", "popListen", { "popAmount" } },
        { Cleaner::breaths, "Respirations", "breathOn", "breathListen", { "breathAmount", "breathSens" } },
        { Cleaner::mouth, "Bouche", "mouthOn", "mouthListen", { "mouthSens" } },
    };

    return lines;
}

juce::String rowID (const CleaningLine& line)
{
    return "cleaner-" + juce::String ((int) line.cleaner);
}

/** True when a component with this ID is on show in the window. */
bool shown (juce::Component& root, const juce::String& id)
{
    auto* component = findByID (root, id);
    return component != nullptr && visibleWithin (root, *component);
}

/** The button the user clicks inside a switch, whatever the switch sets. */
juce::Button& buttonOf (juce::Component& root, const juce::String& id)
{
    auto* button = widgetIn<juce::Button> (require<juce::Component> (root, id));
    INFO ("interrupteur " << id);
    REQUIRE (button != nullptr);
    return *button;
}

void collectSliders (juce::Component& root, juce::Component& node, std::vector<juce::Slider*>& found)
{
    for (auto* child : node.getChildren())
    {
        if (auto* slider = dynamic_cast<juce::Slider*> (child))
            if (visibleWithin (root, *slider))
                found.push_back (slider);

        collectSliders (root, *child, found);
    }
}

/** A double click in the middle of a component. */
void doubleClick (juce::Component& target)
{
    const auto source = juce::Desktop::getInstance().getMainMouseSource();
    const auto now = juce::Time::getCurrentTime();
    const auto position = target.getLocalBounds().toFloat().getCentre();

    target.mouseDoubleClick (juce::MouseEvent (source, position, juce::ModifierKeys::leftButtonModifier,
                                               juce::MouseInputSource::defaultPressure,
                                               juce::MouseInputSource::defaultOrientation,
                                               juce::MouseInputSource::defaultRotation,
                                               juce::MouseInputSource::defaultTiltX,
                                               juce::MouseInputSource::defaultTiltY,
                                               &target, &target, now, position, now, 2, false));
}
} // namespace

//==============================================================================
TEST_CASE ("le catalogue couvre chaque paramètre exactement une fois", "[catalog]")
{
    std::multiset<juce::String> listed { ParamIDs::inGain, ParamIDs::outGain };

    const auto add = [&listed] (const ModuleDef& module)
    {
        // The switch of a cleaner other than the de-esser is not a parameter.
        if (module.onParam != nullptr)
            listed.insert (module.onParam);

        for (const char* id : module.controls)
            listed.insert (id);
    };

    for (const auto& module : cleaningModules())
        add (module);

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

TEST_CASE ("quatre nettoyages, dans l'ordre de la chaîne", "[catalog]")
{
    REQUIRE (cleaningModules().size() == (size_t) LaVoixProcessor::numCleaners);

    for (const auto& line : cleaningLines())
    {
        const auto& module = cleaningModules()[(size_t) line.cleaner];
        INFO ("ligne " << line.name);
        CHECK (juce::String (module.name) == juce::String (line.name));
        CHECK_FALSE (module.controls.empty());

        // Only the de-esser's switch is a parameter.
        if (line.cleaner == Cleaner::deEsser)
            CHECK (juce::String (module.onParam) == juce::String (ParamIDs::deessOn));
        else
            CHECK (module.onParam == nullptr);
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

TEST_CASE ("la fenêtre retrouve sa taille à la réouverture", "[editor]")
{
    LaVoixProcessor processor;

    {
        auto editor = openEditor (processor);
        editor->setSize (1200, 750);
        pump();
    }

    auto reopened = openEditor (processor);
    CHECK (reopened->getWidth() == 1200);
    CHECK (reopened->getHeight() == 750);
}

TEST_CASE ("la taille de la fenêtre est enregistrée avec le projet", "[editor]")
{
    LaVoixProcessor saved;

    {
        auto editor = openEditor (saved);
        editor->setSize (1120, 700);
        pump();
    }

    juce::MemoryBlock block;
    saved.getStateInformation (block);

    LaVoixProcessor restored;
    restored.setStateInformation (block.getData(), (int) block.getSize());

    auto editor = openEditor (restored);
    CHECK (editor->getWidth() == 1120);
    CHECK (editor->getHeight() == 700);
}

TEST_CASE ("une taille de fenêtre aberrante est ramenée dans les limites", "[editor]")
{
    LaVoixProcessor processor;

    SECTION ("trop grande")
    {
        processor.setEditorWidth (50000);
        auto editor = openEditor (processor);
        CHECK (editor->getWidth() == 1440);
        CHECK (editor->getHeight() == 900);
    }

    SECTION ("trop petite, voire négative")
    {
        processor.setEditorWidth (-3);
        auto editor = openEditor (processor);
        CHECK (editor->getWidth() == 720);
        CHECK (editor->getHeight() == 450);
    }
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
                                      cleaningModules()[0].onParam, autotuneModule().onParam };

    // The de-esser's line is the one chosen in a new plugin.
    for (const char* id : cleaningModules()[0].controls)
        expected.insert (id);

    for (const char* id : autotuneModule().controls)
        expected.insert (id);

    // An effect that is not built yet has no switch on its tile.
    for (const auto& module : effectModules())
        if (module.ready)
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

    auto& tile = require<juce::Component> (*editor, juce::String ("tile-") + ParamIDs::dblOn);
    auto& power = require<ParamControl> (*editor, ParamIDs::dblOn);
    REQUIRE (tile.isParentOf (&power));

    auto* button = widgetIn<juce::Button> (power);
    REQUIRE (button != nullptr);

    button->triggerClick();
    pump();

    CHECK (valueOf (processor, ParamIDs::dblOn) == Approx (1.0f));
    CHECK (button->getToggleState());
    CHECK (processor.getSelectedEffect() == 0);

    button->triggerClick();
    pump();

    CHECK (valueOf (processor, ParamIDs::dblOn) == Approx (0.0f));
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
    auto& tonic = requireWidget<juce::ComboBox> (*editor, ParamIDs::tuneKey);
    REQUIRE (valueOf (processor, ParamIDs::tuneLock) == Approx (0.0f));

    tonic.setSelectedItemIndex (9, juce::sendNotificationSync); // La
    pump();

    CHECK (valueOf (processor, ParamIDs::tuneKey) == Approx (9.0f));
    CHECK (valueOf (processor, ParamIDs::tuneLock) == Approx (1.0f));
}

TEST_CASE ("en Écoute, choisir une gamme verrouille la gamme", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    auto& scale = requireWidget<juce::ComboBox> (*editor, ParamIDs::tuneScale);

    scale.setSelectedItemIndex (5, juce::sendNotificationSync); // Blues
    pump();

    CHECK (valueOf (processor, ParamIDs::tuneScale) == Approx (5.0f));
    CHECK (valueOf (processor, ParamIDs::tuneLock) == Approx (1.0f));
}

TEST_CASE ("une automation de la tonique ne verrouille pas la gamme", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    auto& tonic = requireWidget<juce::ComboBox> (*editor, ParamIDs::tuneKey);

    setValue (processor, ParamIDs::tuneKey, 4.0f); // l'hôte, pas l'utilisateur
    pump();

    CHECK (tonic.getSelectedItemIndex() == 4);
    CHECK (valueOf (processor, ParamIDs::tuneLock) == Approx (0.0f));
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

    CHECK (label.getText() == juce::String ("Gamme : La mineur"));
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
    auto& knob = requireWidget<juce::Slider> (*editor, ParamIDs::tuneSpeed);

    setValue (processor, ParamIDs::tuneSpeed, 80.0f); // automation venue de l'hôte
    pump();
    CHECK (knob.getValue() == Approx (80.0).margin (0.01));
    CHECK (speed.getValueText() == juce::String ("80 %"));

    knob.setValue (25.0, juce::sendNotificationSync); // geste de l'utilisateur
    pump();
    CHECK (valueOf (processor, ParamIDs::tuneSpeed) == Approx (25.0f).margin (0.01));
    CHECK (speed.getValueText() == juce::String ("25 %"));
}

TEST_CASE ("chaque réglage affiché pilote son propre paramètre, et le suit", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);

    std::set<juce::String> checked;
    int withoutStandardWidget = 0;

    // Every effect in turn, then every line of the cleaning column.
    for (int view = 0; view < numEffects + LaVoixProcessor::numCleaners - 1; ++view)
    {
        const int effect = juce::jmin (view, numEffects - 1);
        const int line = juce::jmax (0, view - (numEffects - 1));
        processor.setSelectedEffect (effect);
        processor.setSelectedCleaner (line);
        const juce::String firstSetting (effectModules()[(size_t) effect].controls.front());
        const juce::String firstCleaning (cleaningModules()[(size_t) line].controls.front());
        INFO ("effet " << effect << ", ligne " << line << " : leurs réglages doivent s'afficher");
        REQUIRE (pumpUntil ([&]
        {
            const auto ids = visibleControlIDs (*editor);
            return ids.count (firstSetting) == 1 && ids.count (firstCleaning) == 1;
        }));

        std::vector<ParamControl*> controls;
        collectControls (*editor, *editor, controls);

        for (auto* control : controls)
        {
            const auto id = control->getParamID();

            if (! checked.insert (id).second)
                continue;

            INFO ("réglage " << id);
            auto* parameter = processor.getState().getParameter (id);
            REQUIRE (parameter != nullptr);
            const auto index = (size_t) std::distance (ParamIDs::all.begin(),
                                                       std::find_if (ParamIDs::all.begin(), ParamIDs::all.end(),
                                                                     [&id] (const char* other) { return id == other; }));
            REQUIRE (index < ParamIDs::all.size());

            // Choosing a tonic or a scale by hand also locks the scale: expected.
            const auto mayAlsoChange = [&id] (const char* other)
            {
                return juce::String (other) == ParamIDs::tuneLock
                       && (id == ParamIDs::tuneKey || id == ParamIDs::tuneScale);
            };

            const auto before = allValues (processor);
            float expected = 0.0f;

            if (auto* slider = widgetIn<juce::Slider> (*control))
            {
                // The user turns the knob...
                const auto range = parameter->getNormalisableRange();
                expected = range.convertFrom0to1 (before[index] > range.convertFrom0to1 (0.5f) ? 0.2f : 0.8f);
                slider->setValue ((double) expected, juce::sendNotificationSync);
                settle();
                CHECK (valueOf (processor, ParamIDs::all[index]) == Approx (expected).margin (0.01));

                // ...then the host moves the parameter.
                const float fromHost = range.convertFrom0to1 (0.5f);
                setValue (processor, ParamIDs::all[index], fromHost);
                settle();
                CHECK (slider->getValue() == Approx ((double) fromHost).margin (0.01));
                expected = fromHost;
            }
            else if (auto* button = widgetIn<juce::Button> (*control))
            {
                expected = before[index] > 0.5f ? 0.0f : 1.0f;
                button->triggerClick();
                settle();
                CHECK (valueOf (processor, ParamIDs::all[index]) == Approx (expected));

                setValue (processor, ParamIDs::all[index], 1.0f - expected);
                settle();
                CHECK (button->getToggleState() == (expected < 0.5f));
                expected = 1.0f - expected;
            }
            else if (auto* combo = widgetIn<juce::ComboBox> (*control))
            {
                REQUIRE (combo->getNumItems() >= 2);
                const int last = combo->getNumItems() - 1;
                const int chosen = juce::roundToInt (before[index]) == last ? 0 : last;
                combo->setSelectedItemIndex (chosen, juce::sendNotificationSync);
                settle();
                CHECK (valueOf (processor, ParamIDs::all[index]) == Approx ((float) chosen));

                setValue (processor, ParamIDs::all[index], 1.0f);
                settle();
                CHECK (combo->getSelectedItemIndex() == 1);
                expected = 1.0f;
            }
            else
            {
                ++withoutStandardWidget;
                continue;
            }

            // Nothing else moved: no control is wired to a neighbour's parameter.
            const auto after = allValues (processor);

            for (size_t other = 0; other < after.size(); ++other)
            {
                if (other == index || mayAlsoChange (ParamIDs::all[other]))
                    continue;

                INFO ("autre paramètre : " << ParamIDs::all[other]);
                CHECK (after[other] == Approx (before[other]).margin (1.0e-6));
            }

            CHECK (after[index] == Approx (expected).margin (0.01));
        }
    }

    // Every parameter has a control, but the switches of the effects that
    // are not built yet; only the Écoute / Verrou switch is hand-drawn, and
    // it has its own click test.
    std::set<juce::String> notShownYet;

    for (const auto& module : effectModules())
        if (! module.ready)
            notShownYet.insert (module.onParam);

    juce::StringArray neverShown;

    for (const char* id : ParamIDs::all)
        if (checked.count (id) == 0 && notShownYet.count (id) == 0)
            neverShown.add (id);

    INFO ("réglages jamais affichés : " << neverShown.joinIntoString (", "));
    CHECK (neverShown.isEmpty());
    CHECK (checked.size() + notShownYet.size() == ParamIDs::all.size());
    CHECK (notShownYet.size() == 7);
    CHECK (withoutStandardWidget == 1);
}

TEST_CASE ("les vumètres montent avec le son puis retombent", "[editor]")
{
    LaVoixProcessor processor;
    REQUIRE (testing::prepare (processor, 2, 2, 48000.0, 512));
    auto editor = openEditor (processor);
    auto& input = require<MeterBar> (*editor, "meterIn");
    auto& output = require<MeterBar> (*editor, "meterOut");

    CHECK (input.getLevelDb() <= MeterBar::floorDb);
    CHECK (output.getLevelDb() <= MeterBar::floorDb);

    // Three tenths of a second: the sound takes the latency to come out,
    // and the input bar waits for it.
    juce::AudioBuffer<float> loud (2, 14400);

    for (int ch = 0; ch < 2; ++ch)
        juce::FloatVectorOperations::fill (loud.getWritePointer (ch), 0.5f, loud.getNumSamples());

    // Sound arrives: both bars show it. 0.5 is -6 dB, never more.
    testing::render (processor, loud, 2, { 512 });
    REQUIRE (pumpUntil ([&] { return input.getLevelDb() > MeterBar::floorDb
                                     && output.getLevelDb() > MeterBar::floorDb; }));
    CHECK (input.getLevelDb() <= -6.0f + 0.1f);
    CHECK (output.getLevelDb() <= -6.0f + 0.1f);

    // Silence follows: the bars come back down on their own.
    const float held = input.getLevelDb();
    CHECK (pumpUntil ([&] { return input.getLevelDb() < held - 6.0f; }));
    CHECK (pumpUntil ([&] { return output.getLevelDb() < held - 6.0f; }));
}

TEST_CASE ("une barre de niveau monte d'un coup et retombe de 24 dB par seconde", "[meterbar]")
{
    MeterBar bar;
    CHECK (bar.getLevelDb() < MeterBar::floorDb); // vide au départ

    bar.push (0.5f, 0.0f);
    CHECK (bar.getLevelDb() == Approx (-6.02f).margin (0.01));

    SECTION ("un quart de seconde de silence : 6 dB de moins")
    {
        bar.push (0.0f, 0.25f);
        CHECK (bar.getLevelDb() == Approx (-12.02f).margin (0.01));
    }

    SECTION ("un son plus faible que le niveau affiché ne le fait pas remonter")
    {
        bar.push (0.1f, 0.0f); // -20 dB
        CHECK (bar.getLevelDb() == Approx (-6.02f).margin (0.01));
    }

    SECTION ("un son plus fort le fait monter aussitôt")
    {
        bar.push (0.0f, 0.5f);
        bar.push (1.0f, 0.0f);
        CHECK (bar.getLevelDb() == Approx (0.0f).margin (0.01));
    }

    SECTION ("un long silence la vide, sans valeur aberrante")
    {
        bar.push (0.0f, 60.0f);
        CHECK (bar.getLevelDb() < MeterBar::floorDb);
        CHECK (std::isfinite (bar.getLevelDb()));
    }

    SECTION ("un temps écoulé négatif ne la fait pas remonter")
    {
        bar.push (0.0f, -1.0f);
        CHECK (bar.getLevelDb() == Approx (-6.02f).margin (0.01));
    }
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

TEST_CASE ("l'en-tête affiche le code de fabrication", "[editor]")
{
    const juce::String code (buildInfo::id());
    REQUIRE (code.isNotEmpty());

    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    auto& label = require<juce::Label> (*editor, "buildId");

    // The code alone: the word made way for the mode switch.
    CHECK (label.getText() == code);
    CHECK (visibleWithin (*editor, label));

    // Fully shown, and clear of the input gain to its right.
    CHECK (label.getWidth() >= juce::GlyphArrangement::getStringWidthInt (label.getFont(), label.getText()));
    CHECK (label.getRight() <= require<ParamControl> (*editor, ParamIDs::inGain).getX());
}

//==============================================================================
// Stage 2: the window shows what the processing is doing.

namespace
{
constexpr float minorScale = (float) (int) scales::Type::minor;
constexpr float chromaticScale = (float) (int) scales::Type::chromatic;

/** A window on a plugin that is playing: mono, 48 kHz. */
struct Live
{
    Live()
    {
        REQUIRE (testing::prepare (processor, 1, 1, 48000.0, 480));
        editor = openEditor (processor);
    }

    /** Plays a sound through the plugin, then lets the window catch up. */
    void play (const juce::AudioBuffer<float>& sound)
    {
        testing::render (processor, sound, 1, { 480 });
        pump();
    }

    KeyDetector::Estimate heard() { return processor.getSignalPath().getKeyEstimate(); }

    template <typename ComponentType>
    ComponentType& find (const juce::String& id) { return require<ComponentType> (*editor, id); }

    /** A click on one half of the Écoute / Verrou switch. */
    void clickLock (bool verrou)
    {
        auto& lock = find<ParamControl> (ParamIDs::tuneLock);
        const auto bounds = lock.getLocalBounds().toFloat();
        click (lock, { bounds.getWidth() * (verrou ? 0.75f : 0.25f), bounds.getCentreY() });
    }

    LaVoixProcessor processor;
    std::unique_ptr<juce::AudioProcessorEditor> editor;
};

juce::AudioBuffer<float> firstSeconds (const juce::AudioBuffer<float>& sound, double seconds)
{
    return { const_cast<float* const*> (sound.getArrayOfReadPointers()), 1, 0, (int) (seconds * 48000.0) };
}

juce::AudioBuffer<float> silence (double seconds)
{
    juce::AudioBuffer<float> buffer (1, (int) (seconds * 48000.0));
    buffer.clear();
    return buffer;
}

juce::String listening (const juce::String& found)
{
    return utf8 ("Écoute… ") + found + utf8 ("verrouille avant d'exporter");
}

/** How many pixels of a component (or of one area of it) are drawn in
    (nearly) this colour. */
int pixelsOf (juce::Component& component, juce::Colour colour, juce::Rectangle<int> area = {})
{
    const auto image = component.createComponentSnapshot (area.isEmpty() ? component.getLocalBounds() : area, true, 1.0f);
    int count = 0;

    for (int y = 0; y < image.getHeight(); ++y)
    {
        for (int x = 0; x < image.getWidth(); ++x)
        {
            const auto pixel = image.getPixelAt (x, y);

            if (std::abs (pixel.getRed() - colour.getRed()) + std::abs (pixel.getGreen() - colour.getGreen())
                    + std::abs (pixel.getBlue() - colour.getBlue()) < 24)
                ++count;
        }
    }

    return count;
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

TEST_CASE ("la barre du de-esser monte avec les sifflantes puis retombe", "[editor]")
{
    Live live;
    auto& panel = live.find<CleaningPanel> ("cleaningPanel");
    const auto bar = [&panel] { return panel.getShownReductionDb (Cleaner::deEsser); };
    CHECK (juce::exactlyEqual (bar(), 0.0f));

    // 0.5 s of "a", then an "s" still going when the sound stops. The bar is
    // caught as it comes up: it starts back down at once, and how far it has
    // gone a moment later depends on the machine.
    testing::render (live.processor, firstSeconds (testing::phraseWithSibilant(), 0.68), 1, { 480 });
    CHECK (pumpUntil ([&bar] { return bar() > 3.0f; }));
    CHECK (bar() <= CleaningPanel::fullScaleDb);

    // Nothing here for the three other lines.
    for (const auto other : { Cleaner::antiPop, Cleaner::breaths, Cleaner::mouth })
        CHECK (juce::exactlyEqual (panel.getShownReductionDb (other), 0.0f));

    // The sound stops: the bar comes back down by itself.
    CHECK (pumpUntil ([&bar] { return bar() <= 0.0f; }));
}

TEST_CASE ("de-esser éteint : la barre reste vide", "[editor]")
{
    Live live;
    setValue (live.processor, ParamIDs::deessOn, 0.0f);

    live.play (firstSeconds (testing::phraseWithSibilant(), 0.68));

    CHECK (juce::exactlyEqual (live.find<CleaningPanel> ("cleaningPanel").getShownReductionDb (Cleaner::deEsser), 0.0f));
}

TEST_CASE ("une barre de réduction monte d'un coup et retombe de 36 dB par seconde", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    auto& panel = require<CleaningPanel> (*editor, "cleaningPanel");

    for (const auto cleaner : { Cleaner::deEsser, Cleaner::antiPop, Cleaner::breaths })
    {
        INFO ("ligne " << (int) cleaner);
        const auto bar = [&panel, cleaner] { return panel.getShownReductionDb (cleaner); };

        panel.showReduction (cleaner, 12.0f, 0.0f);
        CHECK (bar() == Approx (12.0f));

        // Each line has its own bar.
        for (const auto other : { Cleaner::deEsser, Cleaner::antiPop, Cleaner::breaths, Cleaner::mouth })
            if (other != cleaner)
                CHECK (juce::exactlyEqual (panel.getShownReductionDb (other), 0.0f));

        panel.showReduction (cleaner, 0.0f, 0.25f);
        CHECK (bar() == Approx (3.0f));

        panel.showReduction (cleaner, 5.0f, 0.01f); // something new to remove: up at once
        CHECK (bar() == Approx (5.0f));

        panel.showReduction (cleaner, 0.0f, -1.0f); // a clock that went backwards: no rise
        CHECK (bar() == Approx (5.0f));

        panel.showReduction (cleaner, 0.0f, 10.0f);
        CHECK (juce::exactlyEqual (bar(), 0.0f));

        // Never beyond the scale, whatever comes in.
        panel.showReduction (cleaner, 40.0f, 0.0f);
        CHECK (bar() == Approx (CleaningPanel::fullScaleDb));
        panel.showReduction (cleaner, std::numeric_limits<float>::quiet_NaN(), 1.0f);
        CHECK (juce::exactlyEqual (bar(), 0.0f));
        panel.showReduction (cleaner, -3.0f, 0.0f);
        CHECK (juce::exactlyEqual (bar(), 0.0f));
    }
}

TEST_CASE ("le point de la bouche s'allume sur un clic effacé et s'éteint 150 ms après", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    auto& panel = require<CleaningPanel> (*editor, "cleaningPanel");
    const auto lit = [&panel] { return panel.getShownReductionDb (Cleaner::mouth) > 0.0f; };

    CHECK_FALSE (lit());

    panel.showReduction (Cleaner::mouth, 1.0f, 0.0f);
    CHECK (panel.getShownReductionDb (Cleaner::mouth) == Approx (CleaningPanel::fullScaleDb));

    panel.showReduction (Cleaner::mouth, 0.0f, 0.10f);
    CHECK (lit());
    panel.showReduction (Cleaner::mouth, 0.0f, 0.04f);
    CHECK (lit());
    panel.showReduction (Cleaner::mouth, 0.0f, 0.02f); // 160 ms after the click
    CHECK_FALSE (lit());

    // A second click while the dot is lit starts the 150 ms again.
    panel.showReduction (Cleaner::mouth, 1.0f, 0.0f);
    panel.showReduction (Cleaner::mouth, 1.0f, 0.10f);
    panel.showReduction (Cleaner::mouth, 0.0f, 0.10f);
    CHECK (lit());
    panel.showReduction (Cleaner::mouth, 0.0f, 0.06f);
    CHECK_FALSE (lit());

    // Nothing odd lights it or keeps it lit.
    panel.showReduction (Cleaner::mouth, std::numeric_limits<float>::quiet_NaN(), 0.0f);
    CHECK_FALSE (lit());
    panel.showReduction (Cleaner::mouth, 1.0f, 0.0f);
    panel.showReduction (Cleaner::mouth, 0.0f, -5.0f); // a clock that went backwards
    CHECK (lit());
    panel.showReduction (Cleaner::mouth, 0.0f, std::numeric_limits<float>::quiet_NaN());
    CHECK (lit());
    panel.showReduction (Cleaner::mouth, 0.0f, 1.0f);
    CHECK_FALSE (lit());

    // The three bars are not the dot's business.
    for (const auto other : { Cleaner::deEsser, Cleaner::antiPop, Cleaner::breaths })
        CHECK (juce::exactlyEqual (panel.getShownReductionDb (other), 0.0f));
}

TEST_CASE ("le clavier montre la note chantée et la note visée", "[editor]")
{
    Live live;
    auto& keyboard = live.find<ScaleKeyboard> ("scaleKeyboard");
    auto& trace = live.find<PitchTrace> ("pitchTrace");

    CHECK (keyboard.getSungKey() == -1);
    CHECK (keyboard.getTargetKey() == -1);
    CHECK (trace.getNumPoints() == 0);

    SECTION ("un La chanté 30 cents trop bas, toutes les notes permises")
    {
        setValue (live.processor, ParamIDs::tuneScale, chromaticScale);
        setValue (live.processor, ParamIDs::tuneLock, 1.0f);

        live.play (testing::heldNote (57.0 - 0.3, 0.6));

        CHECK (keyboard.getSungKey() == 9);
        CHECK (keyboard.getTargetKey() == 9);
        CHECK (trace.getNumPoints() > 20);

        // The voice stops: no key is shown any more.
        live.play (silence (0.3));
        CHECK (keyboard.getSungKey() == -1);
        CHECK (keyboard.getTargetKey() == -1);
    }

    SECTION ("une note hors de la gamme : la touche visée n'est pas la touche chantée")
    {
        setValue (live.processor, ParamIDs::tuneKey, 9.0f);
        setValue (live.processor, ParamIDs::tuneScale, minorScale);
        setValue (live.processor, ParamIDs::tuneLock, 1.0f);

        live.play (testing::heldNote (58.4, 0.6)); // a high La♯; La mineur has La and Si

        CHECK (keyboard.getSungKey() == 10);
        CHECK (keyboard.getTargetKey() == 11);
    }

    SECTION ("autotune éteint : la note chantée reste montrée, sans note visée")
    {
        setValue (live.processor, ParamIDs::tuneOn, 0.0f);

        live.play (testing::heldNote (57.0, 0.6));

        CHECK (keyboard.getSungKey() == 9);
        CHECK (keyboard.getTargetKey() == -1);
    }
}

TEST_CASE ("une touche du clavier pour chaque note, à toutes les octaves", "[editor]")
{
    ScaleKeyboard keyboard;

    keyboard.setLiveNotes (56.7f, 57.0f);
    CHECK (keyboard.getSungKey() == 9);
    CHECK (keyboard.getTargetKey() == 9);

    keyboard.setLiveNotes (59.6f, 72.0f); // a Si sung so high that it is nearer to Do
    CHECK (keyboard.getSungKey() == 0);
    CHECK (keyboard.getTargetKey() == 0);

    keyboard.setLiveNotes (35.4f, -1.0f);
    CHECK (keyboard.getSungKey() == 11);
    CHECK (keyboard.getTargetKey() == -1);

    keyboard.setLiveNotes (std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity());
    CHECK (keyboard.getSungKey() == -1);
    CHECK (keyboard.getTargetKey() == -1);
}

TEST_CASE ("les courbes gardent quatre secondes de notes", "[editor]")
{
    PitchTrace trace;
    CHECK (trace.getNumPoints() == 0);

    const std::vector<PitchPoint> points (150, PitchPoint { 57.0f, 57.0f });
    trace.addPoints (points.data(), (int) points.size());
    CHECK (trace.getNumPoints() == 150);

    for (int i = 0; i < 3; ++i)
        trace.addPoints (points.data(), (int) points.size());

    CHECK (trace.getNumPoints() == 400);

    trace.addPoints (points.data(), 0);
    CHECK (trace.getNumPoints() == 400);

    trace.clear();
    CHECK (trace.getNumPoints() == 0);
}

TEST_CASE ("les courbes se dessinent : chantée en terne, corrigée en couleur", "[editor]")
{
    PitchTrace trace;
    trace.setSize (340, 130);

    // Nothing sung yet: no curve.
    CHECK (pixelsOf (trace, theme::autotune) == 0);

    // A note sung 40 cents flat and brought back onto La.
    const std::vector<PitchPoint> points (200, PitchPoint { 56.6f, 57.0f });
    trace.addPoints (points.data(), (int) points.size());
    CHECK (pixelsOf (trace, theme::autotune) > 100);

    // Notes far outside the picture, or absurd ones, are simply not drawn.
    const std::vector<PitchPoint> wild { { 57.0f, 300.0f }, { -1.0f, -1.0f },
                                         { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity() },
                                         { 1.0e30f, -1.0e30f }, { 57.0f, 57.0f } };
    trace.addPoints (wild.data(), (int) wild.size());
    CHECK (pixelsOf (trace, theme::autotune) > 100);

    trace.clear();
    CHECK (pixelsOf (trace, theme::autotune) == 0);
}

TEST_CASE ("l'image des courbes suit la voix, et seulement la voix", "[editor]")
{
    PitchTrace trace;
    trace.setSize (340, 130);
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const auto newestQuarter = trace.getLocalBounds().removeFromRight ((340 - PitchTrace::namesWidth) / 4);

    // Silence, then nonsense: nothing to centre the picture on yet.
    const std::vector<PitchPoint> nothing { { -1.0f, -1.0f }, { nan, nan }, { 1.0e30f, 1.0e30f }, { 300.0f, 300.0f },
                                            { -1.0e30f, 57.0f } };
    trace.addPoints (nothing.data(), (int) nothing.size());

    // The first note sung sits at mid-height.
    const std::vector<PitchPoint> la (100, PitchPoint { 57.2f, 57.0f });
    trace.addPoints (la.data(), (int) la.size());
    CHECK (trace.getCentreNote() == Approx (57.0f));
    CHECK (pixelsOf (trace, theme::autotune, newestQuarter) > 50);

    // A little higher: the picture stays put, lines that moved with every note could not be read.
    const std::vector<PitchPoint> si (100, PitchPoint { 59.0f, 59.0f });
    trace.addPoints (si.data(), (int) si.size());
    CHECK (trace.getCentreNote() == Approx (57.0f));

    // Nonsense in the middle of the singing does not move it either.
    trace.addPoints (nothing.data(), (int) nothing.size());
    CHECK (trace.getCentreNote() == Approx (57.0f));

    // An octave higher: out of the picture, which follows just enough to show it.
    const std::vector<PitchPoint> high (100, PitchPoint { 69.0f, 69.0f });
    trace.addPoints (high.data(), (int) high.size());
    CHECK (trace.getCentreNote() > 63.0f);
    CHECK (trace.getCentreNote() < 69.0f);
    CHECK (pixelsOf (trace, theme::autotune, newestQuarter) > 50);

    // And back down.
    trace.addPoints (la.data(), (int) la.size());
    CHECK (trace.getCentreNote() > 57.0f);
    CHECK (trace.getCentreNote() < 63.0f);
    CHECK (pixelsOf (trace, theme::autotune, newestQuarter) > 50);
}

TEST_CASE ("sous les courbes, une ligne par note de la gamme", "[editor]")
{
    PitchTrace trace;
    trace.setSize (340, 130);

    // A note right on La: La at mid-height, six semitones above and below.
    const std::vector<PitchPoint> points (10, PitchPoint { 57.0f, -1.0f });
    trace.addPoints (points.data(), (int) points.size());

    // How many rows of the picture carry a guide line, right of the short curve's left end.
    const auto lines = [&trace]
    {
        const auto image = trace.createComponentSnapshot (trace.getLocalBounds(), true, 1.0f);
        const int x = PitchTrace::namesWidth + 20;
        const auto empty = image.getPixelAt (x, 3);
        int count = 0;
        bool onLine = false;

        for (int y = 3; y < image.getHeight() - 3; ++y)
        {
            const bool differs = image.getPixelAt (x, y) != empty;
            count += differs && ! onLine ? 1 : 0;
            onLine = differs;
        }

        return count;
    };

    trace.setMask (scales::allNotes);
    const int all = lines();
    CHECK (all >= 12);

    trace.setMask (scales::maskFor (9, scales::Type::minor, 0));
    const int minor = lines();
    CHECK (minor >= 7);
    CHECK (minor < all);

    trace.setMask ((scales::Mask) (1 << 9)); // La alone
    CHECK (lines() == 1);
    CHECK (trace.getMask() == (scales::Mask) (1 << 9));
}

TEST_CASE ("les courbes ne passent pas sur le nom des notes", "[editor]")
{
    PitchTrace trace;
    trace.setSize (340, 130);

    // Four full seconds on one note: the curve is as long as it gets.
    const std::vector<PitchPoint> points ((size_t) PitchTrace::maxPoints, PitchPoint { 57.0f, 57.0f });
    trace.addPoints (points.data(), (int) points.size());

    const auto names = trace.getLocalBounds().removeFromLeft (PitchTrace::namesWidth);
    CHECK (pixelsOf (trace, theme::autotune, names) == 0);
    CHECK (pixelsOf (trace, theme::autotune, trace.getLocalBounds().withTrimmedLeft (PitchTrace::namesWidth)) > 300);
}

TEST_CASE ("le libellé dit ce que l'écoute a trouvé", "[editor]")
{
    Live live;
    auto& label = live.find<juce::Label> ("scaleLabel");
    auto& keyboard = live.find<ScaleKeyboard> ("scaleKeyboard");
    auto& trace = live.find<PitchTrace> ("pitchTrace");
    const auto& tune = testing::tuneInAMinor();

    // Nothing heard yet. While listening, the label is a warning.
    CHECK (label.getText() == listening ({}));
    CHECK (label.findColour (juce::Label::textColourId) == theme::warning);
    CHECK (keyboard.getMask() == scales::allNotes);
    CHECK (trace.getMask() == scales::allNotes);

    // Three seconds of the tune: a first guess, shown as a question, imposed on nothing.
    live.play (firstSeconds (tune, 3.0));
    const auto guess = live.heard();
    REQUIRE (guess.confidence == KeyDetector::Confidence::probable);
    const auto guessName = scales::displayName (guess.tonic, guess.minor ? scales::Type::minor : scales::Type::major);
    CHECK (label.getText() == listening (guessName + " ? " + utf8 ("· ")));
    CHECK (keyboard.getMask() == scales::allNotes);

    // The whole tune: the scale is known, and the keyboard shows it.
    live.play (tune);
    REQUIRE (live.heard().confidence == KeyDetector::Confidence::sure);
    CHECK (label.getText() == listening (utf8 ("La mineur · ")));
    CHECK (label.findColour (juce::Label::textColourId) == theme::warning);
    CHECK (keyboard.getMask() == scales::maskFor (9, scales::Type::minor, 0));
    CHECK (trace.getMask() == keyboard.getMask()); // the guide lines under the curves follow

    // A click on "Verrou" keeps that scale.
    live.clickLock (true);
    CHECK (label.getText() == juce::String ("Gamme : La mineur"));
    CHECK (label.findColour (juce::Label::textColourId) == theme::text); // fixed: no more warning
    CHECK (valueOf (live.processor, ParamIDs::tuneLock) == Approx (1.0f));
    CHECK (valueOf (live.processor, ParamIDs::tuneKey) == Approx (9.0f));
    CHECK (valueOf (live.processor, ParamIDs::tuneScale) == Approx (minorScale));
    CHECK (keyboard.getMask() == scales::maskFor (9, scales::Type::minor, 0));
}

TEST_CASE ("un clic sur Écoute, déjà en Écoute, repart de zéro", "[editor]")
{
    Live live;
    live.play (testing::tuneInAMinor());
    REQUIRE (live.heard().confidence == KeyDetector::Confidence::sure);

    live.clickLock (false);

    CHECK (valueOf (live.processor, ParamIDs::tuneLock) == Approx (0.0f));
    CHECK (live.heard().confidence == KeyDetector::Confidence::none);
    CHECK (live.find<juce::Label> ("scaleLabel").getText() == listening ({}));
    CHECK (live.find<ScaleKeyboard> ("scaleKeyboard").getMask() == scales::allNotes);
}

TEST_CASE ("revenir de Verrou à Écoute ne touche pas aux réglages de gamme", "[editor]")
{
    Live live;
    setValue (live.processor, ParamIDs::tuneKey, 4.0f);
    setValue (live.processor, ParamIDs::tuneScale, 5.0f);
    setValue (live.processor, ParamIDs::tuneLock, 1.0f);
    pump();

    live.clickLock (false);

    CHECK (valueOf (live.processor, ParamIDs::tuneLock) == Approx (0.0f));
    CHECK (valueOf (live.processor, ParamIDs::tuneKey) == Approx (4.0f));
    CHECK (valueOf (live.processor, ParamIDs::tuneScale) == Approx (5.0f));
}

TEST_CASE ("une tonique choisie à la main n'est pas remplacée par la gamme entendue", "[editor]")
{
    Live live;
    live.play (testing::tuneInAMinor());
    REQUIRE (live.heard().confidence == KeyDetector::Confidence::sure);
    auto& tonic = requireWidget<juce::ComboBox> (*live.editor, ParamIDs::tuneKey);

    tonic.setSelectedItemIndex (2, juce::sendNotificationSync); // Ré
    pump();
    pump();

    CHECK (valueOf (live.processor, ParamIDs::tuneKey) == Approx (2.0f));
    CHECK (valueOf (live.processor, ParamIDs::tuneLock) == Approx (1.0f));
}

TEST_CASE ("en Écoute, une touche cliquée part de la gamme entendue", "[editor]")
{
    Live live;
    live.play (testing::tuneInAMinor());
    REQUIRE (live.heard().confidence == KeyDetector::Confidence::sure);
    auto& keyboard = live.find<ScaleKeyboard> ("scaleKeyboard");

    click (keyboard, keyboard.getKeyBounds (fa_sharp).getCentre());

    const int laMineur = scales::maskFor (9, scales::Type::minor, 0);
    CHECK (valueOf (live.processor, ParamIDs::tuneLock) == Approx (1.0f));
    CHECK ((int) valueOf (live.processor, ParamIDs::tuneScale) == custom);
    CHECK (live.processor.getCustomNotes() == (laMineur | (1 << fa_sharp)));
    CHECK (keyboard.getMask() == (laMineur | (1 << fa_sharp)));
}

TEST_CASE ("le libellé de gamme tient toujours dans sa place", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    auto& label = require<juce::Label> (*editor, "scaleLabel");
    const auto fits = [&label] (const juce::String& text)
    {
        INFO ("texte : " << text);
        CHECK (juce::GlyphArrangement::getStringWidthInt (label.getFont(), text) <= label.getWidth());
    };

    for (int key = 0; key < 12; ++key)
    {
        for (int type = 0; type <= (int) scales::Type::custom; ++type)
            fits (AutotunePanel::scaleText (true, key, (scales::Type) type, {}));

        for (const bool minor : { false, true })
        {
            for (const auto confidence : { KeyDetector::Confidence::probable, KeyDetector::Confidence::sure })
            {
                KeyDetector::Estimate heard;
                heard.confidence = confidence;
                heard.tonic = key;
                heard.minor = minor;
                fits (AutotunePanel::scaleText (false, 0, scales::Type::major, heard));
            }
        }
    }
}

TEST_CASE ("la notice dit l'étape", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    auto& notice = require<juce::Label> (*editor, "stageNotice");

    // The first two numbers of the version, then where the plugin stands.
    CHECK (juce::String (buildInfo::version()) == "0.4.0");
    CHECK (notice.getText() == utf8 ("v0.4 · étape 4 sur 7"));

    // Fully shown, and clear of the build code to its right.
    CHECK (visibleWithin (*editor, notice));
    CHECK (notice.getWidth() >= juce::GlyphArrangement::getStringWidthInt (notice.getFont(), notice.getText()));
    CHECK (notice.getRight() <= require<juce::Label> (*editor, "buildId").getX());
}

TEST_CASE ("la fenêtre se dessine pendant que la voix passe", "[editor]")
{
    Live live;
    setValue (live.processor, ParamIDs::tuneKey, 9.0f);
    setValue (live.processor, ParamIDs::tuneScale, minorScale);
    setValue (live.processor, ParamIDs::tuneLock, 1.0f);
    live.play (firstSeconds (testing::phraseWithSibilant(), 0.68));

    CHECK (live.editor->isOpaque());

    const auto image = live.editor->createComponentSnapshot (live.editor->getLocalBounds(), true, 1.0f);
    CHECK (image.getWidth() == live.editor->getWidth());
    CHECK (image.getHeight() == live.editor->getHeight());

    // The corrected note is on the picture.
    CHECK (pixelsOf (live.find<PitchTrace> ("pitchTrace"), theme::autotune) > 30);
}

TEST_CASE ("modifier les notes personnalisées prévient l'hôte que le projet a changé", "[editor]")
{
    LaVoixProcessor processor;
    HostEars host;
    processor.addListener (&host);

    processor.setCustomNotes (0b101010110101);
    CHECK (host.stateChanges == 1);

    // The same notes again: nothing has changed.
    processor.setCustomNotes (0b101010110101);
    CHECK (host.stateChanges == 1);

    // A project being loaded is the host's own doing: nothing to tell it.
    juce::MemoryBlock saved;
    processor.getStateInformation (saved);
    processor.setCustomNotes (0b1);
    const int before = host.stateChanges;
    processor.setStateInformation (saved.getData(), (int) saved.getSize());
    CHECK (processor.getCustomNotes() == 0b101010110101);
    CHECK (host.stateChanges == before);

    processor.removeListener (&host);
}

//==============================================================================
// Stage 3: the cleaning column.

TEST_CASE ("la colonne Nettoyage : quatre lignes dans l'ordre, chacune avec son interrupteur", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    auto& panel = require<CleaningPanel> (*editor, "cleaningPanel");

    CHECK (panel.getTitle() == utf8 ("Nettoyage"));
    CHECK (findByID (*editor, "deEsserPanel") == nullptr);

    int lastBottom = 0;

    for (const auto& line : cleaningLines())
    {
        INFO ("ligne " << line.name);
        auto& row = require<juce::Component> (panel, rowID (line));

        CHECK (row.getTitle() == utf8 (line.name));
        CHECK (visibleWithin (*editor, row));
        CHECK (row.getParentComponent() == &panel);
        CHECK (panel.getLocalBounds().contains (row.getBounds()));
        CHECK (row.getY() >= lastBottom);
        lastBottom = row.getBottom();

        // Its switch sits on the line, and shows the cleaner as it is: on.
        auto& power = require<juce::Component> (row, line.onID);
        CHECK (visibleWithin (*editor, power));
        CHECK (row.getLocalBounds().contains (power.getBounds()));
        CHECK (buttonOf (row, line.onID).getToggleState());
    }
}

TEST_CASE ("un clic sur une ligne du nettoyage affiche ses réglages et son Écoute, rien de plus", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    auto& panel = require<CleaningPanel> (*editor, "cleaningPanel");

    // The last line first: the first one is already chosen in a new plugin.
    for (const int index : { 3, 1, 2, 0, 2 })
    {
        const auto& chosen = cleaningLines()[(size_t) index];
        INFO ("ligne " << chosen.name);

        auto& row = require<juce::Component> (panel, rowID (chosen));
        click (row, { 12.0f, row.getHeight() * 0.5f });
        CHECK (processor.getSelectedCleaner() == index);

        for (const auto& line : cleaningLines())
        {
            const bool expected = line.cleaner == chosen.cleaner;

            for (const char* knob : line.knobs)
            {
                INFO ("bouton " << knob);
                CHECK (shown (panel, knob) == expected);
            }

            INFO ("Écoute " << line.listenID);
            CHECK (shown (panel, line.listenID) == expected);

            // The four switches stay on show, whatever the line.
            CHECK (shown (panel, line.onID));
        }

        // Never more than two knobs in the column.
        std::vector<juce::Slider*> knobs;
        collectSliders (*editor, panel, knobs);
        CHECK (knobs.size() == chosen.knobs.size());
        CHECK (knobs.size() <= 2);

        // All of it inside the column, and no two settings on top of each other.
        std::vector<juce::Rectangle<int>> places;

        for (const char* knob : chosen.knobs)
            places.push_back (panel.getLocalArea (&require<juce::Component> (panel, knob),
                                                  require<juce::Component> (panel, knob).getLocalBounds()));

        places.push_back (panel.getLocalArea (&require<juce::Component> (panel, chosen.listenID),
                                              require<juce::Component> (panel, chosen.listenID).getLocalBounds()));

        for (size_t i = 0; i < places.size(); ++i)
        {
            CHECK_FALSE (places[i].isEmpty());
            CHECK (panel.getLocalBounds().contains (places[i]));
            CHECK (places[i].getY() >= require<juce::Component> (panel, rowID (cleaningLines()[3])).getBottom());

            for (size_t j = i + 1; j < places.size(); ++j)
                CHECK_FALSE (places[i].intersects (places[j]));
        }
    }
}

TEST_CASE ("la ligne choisie du nettoyage est retenue, et une fenêtre rouverte la retrouve", "[editor]")
{
    LaVoixProcessor processor;

    {
        auto editor = openEditor (processor);
        auto& row = require<juce::Component> (*editor, "cleaner-2");
        click (row, { 12.0f, row.getHeight() * 0.5f });
        CHECK (processor.getSelectedCleaner() == 2);
    }

    auto editor = openEditor (processor);
    CHECK (shown (*editor, "breathSens"));
    CHECK_FALSE (shown (*editor, ParamIDs::deessAmount));

    // A project loaded while the window is open: the window follows.
    processor.setSelectedCleaner (3);
    pump();
    CHECK (shown (*editor, ParamIDs::mouthSens));
    CHECK_FALSE (shown (*editor, "breathSens"));
}

TEST_CASE ("les interrupteurs du nettoyage commandent et suivent leurs modules", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    auto& panel = require<CleaningPanel> (*editor, "cleaningPanel");

    for (const auto& line : cleaningLines())
    {
        INFO ("ligne " << line.name);
        auto& button = buttonOf (panel, line.onID);
        REQUIRE (processor.isCleanerOn (line.cleaner));
        REQUIRE (button.getToggleState());

        // The user switches it off: a click on the switch is not a click on the line.
        const int lineBefore = processor.getSelectedCleaner();
        button.triggerClick();
        pump();
        CHECK_FALSE (processor.isCleanerOn (line.cleaner));
        CHECK_FALSE (button.getToggleState());
        CHECK (processor.getSelectedCleaner() == lineBefore);

        // The other three have not moved.
        for (const auto& other : cleaningLines())
            if (other.cleaner != line.cleaner)
                CHECK (processor.isCleanerOn (other.cleaner));

        // Switched back on from elsewhere (a project being loaded): the switch follows.
        processor.setCleanerOn (line.cleaner, true);
        pump();
        CHECK (button.getToggleState());
    }
}

TEST_CASE ("une ligne de nettoyage éteinte garde ses réglages, atténués", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    auto& panel = require<CleaningPanel> (*editor, "cleaningPanel");

    for (const auto& line : cleaningLines())
    {
        INFO ("ligne " << line.name);
        processor.setSelectedCleaner ((int) line.cleaner);
        pump();

        std::vector<juce::Component*> settings { &require<juce::Component> (panel, line.listenID) };

        for (const char* knob : line.knobs)
            settings.push_back (&require<juce::Component> (panel, knob));

        for (auto* setting : settings)
            CHECK (setting->getAlpha() == Approx (1.0f));

        processor.setCleanerOn (line.cleaner, false);
        pump();

        for (auto* setting : settings)
        {
            CHECK (visibleWithin (*editor, *setting));
            CHECK (setting->getAlpha() == Approx (theme::offAlpha).margin (0.01));
        }

        // Another line, switched on, is shown plainly; back on this one, faint again.
        const auto& next = cleaningLines()[((size_t) line.cleaner + 1) % cleaningLines().size()];
        processor.setSelectedCleaner ((int) next.cleaner);
        pump();
        CHECK (require<juce::Component> (panel, next.listenID).getAlpha() == Approx (1.0f));

        processor.setSelectedCleaner ((int) line.cleaner);
        pump();
        CHECK (settings.front()->getAlpha() == Approx (theme::offAlpha).margin (0.01));

        processor.setCleanerOn (line.cleaner, true);
        pump();

        for (auto* setting : settings)
            CHECK (setting->getAlpha() == Approx (1.0f));
    }
}

TEST_CASE ("la Sensibilité des respirations se règle dans la fenêtre", "[editor]")
{
    LaVoixProcessor processor;
    processor.setSelectedCleaner ((int) Cleaner::breaths);
    auto editor = openEditor (processor);

    auto& knob = require<LocalKnob> (*editor, "breathSens");
    auto* slider = widgetIn<juce::Slider> (knob);
    REQUIRE (slider != nullptr);

    CHECK (knob.getTitle() == utf8 ("Sensibilité"));
    CHECK (slider->getMinimum() == Approx (0.0));
    CHECK (slider->getMaximum() == Approx (100.0));
    CHECK (slider->getValue() == Approx (50.0));
    CHECK (knob.getValueText() == juce::String ("50 %"));

    HostEars host;
    processor.addListener (&host);

    // The user turns the knob.
    slider->setValue (73.0, juce::sendNotificationSync);
    CHECK (processor.getBreathSensitivity() == Approx (73.0f));
    CHECK (knob.getValueText() == juce::String ("73 %"));
    CHECK (host.stateChanges == 1);

    // Pointed at, the knob shows its value in place of its name.
    const auto named = knob.createComponentSnapshot (knob.getLocalBounds(), true, 1.0f);
    const auto source = juce::Desktop::getInstance().getMainMouseSource();
    const auto now = juce::Time::getCurrentTime();
    const juce::MouseEvent over (source, { 4.0f, 4.0f }, juce::ModifierKeys(), 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                 &knob, &knob, now, { 4.0f, 4.0f }, now, 0, false);
    knob.mouseEnter (over);
    const auto valued = knob.createComponentSnapshot (knob.getLocalBounds(), true, 1.0f);
    knob.mouseExit (over);
    const auto namedAgain = knob.createComponentSnapshot (knob.getLocalBounds(), true, 1.0f);

    const auto same = [] (const juce::Image& a, const juce::Image& b)
    {
        for (int y = 0; y < a.getHeight(); ++y)
            for (int x = 0; x < a.getWidth(); ++x)
                if (a.getPixelAt (x, y) != b.getPixelAt (x, y))
                    return false;

        return true;
    };

    CHECK_FALSE (same (named, valued));
    CHECK (same (named, namedAgain));

    // Changed elsewhere (a project being loaded): the knob follows, and tells nobody.
    processor.setBreathSensitivity (20.0f);
    const int toldBefore = host.stateChanges;
    pump();
    CHECK (slider->getValue() == Approx (20.0));
    CHECK (knob.getValueText() == juce::String ("20 %"));
    CHECK (processor.getBreathSensitivity() == Approx (20.0f));
    CHECK (host.stateChanges == toldBefore);

    // A double click: back to 50.
    doubleClick (*slider);
    CHECK (processor.getBreathSensitivity() == Approx (50.0f));
    CHECK (slider->getValue() == Approx (50.0));

    knob.setValueFromUser (88.0f);
    CHECK (processor.getBreathSensitivity() == Approx (88.0f));
    CHECK (slider->getValue() == Approx (88.0));

    // Whole percents, as the other knobs show them.
    knob.setValueFromUser (12.6f);
    CHECK (knob.getValueText() == juce::String ("13 %"));

    processor.removeListener (&host);
}

TEST_CASE ("Écoute dans le nettoyage : en allumer une éteint les autres", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    auto& panel = require<CleaningPanel> (*editor, "cleaningPanel");

    const auto listening = [&processor]
    {
        int mask = 0;

        for (const auto& line : cleaningLines())
            mask |= processor.isCleanerListening (line.cleaner) ? 1 << (int) line.cleaner : 0;

        return mask;
    };

    REQUIRE (listening() == 0);

    // The de-esser's last: it is a parameter, the three others are not.
    for (const int index : { 1, 2, 3, 0, 2, 0 })
    {
        const auto& line = cleaningLines()[(size_t) index];
        INFO ("ligne " << line.name);

        auto& row = require<juce::Component> (panel, rowID (line));
        click (row, { 12.0f, row.getHeight() * 0.5f });

        // Choosing a line leaves Écoute as it was.
        const int before = listening();
        CHECK (before != 1 << index);

        auto& button = buttonOf (panel, line.listenID);
        CHECK_FALSE (button.getToggleState());
        button.triggerClick();
        pump();

        CHECK (listening() == 1 << index);
        CHECK (button.getToggleState());
        CHECK (valueOf (processor, ParamIDs::deessListen) == Approx (index == 0 ? 1.0f : 0.0f));
    }

    // Switched off by hand: nothing listens any more, and nothing else comes on.
    auto& deEsserListen = buttonOf (panel, "deessListen");
    deEsserListen.triggerClick();
    pump();
    CHECK (listening() == 0);

    // Another Écoute switched on from elsewhere: the switches follow.
    processor.setCleanerListening (Cleaner::antiPop, true);
    processor.setSelectedCleaner ((int) Cleaner::antiPop);
    pump();
    CHECK (buttonOf (panel, "popListen").getToggleState());
    CHECK_FALSE (deEsserListen.getToggleState());

    // The host's automation of the de-esser's Écoute stays what it was at
    // stage 2: it switches nothing else.
    setValue (processor, ParamIDs::deessListen, 1.0f);
    pump();
    CHECK (processor.isCleanerListening (Cleaner::antiPop));
    CHECK (processor.isCleanerListening (Cleaner::deEsser));
}

TEST_CASE ("une ligne en Écoute se voit, même quand une autre ligne est choisie", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    auto& row = require<juce::Component> (*editor, "cleaner-3");
    REQUIRE (processor.getSelectedCleaner() == 0);

    CHECK (pixelsOf (row, theme::warning) == 0);

    processor.setCleanerListening (Cleaner::mouth, true);
    pump();
    CHECK (pixelsOf (row, theme::warning) > 20);

    processor.setCleanerListening (Cleaner::mouth, false);
    pump();
    CHECK (pixelsOf (row, theme::warning) == 0);
}

TEST_CASE ("le nom d'une ligne éteinte du nettoyage est écrit plus terne", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    auto& row = require<juce::Component> (*editor, "cleaner-2");
    const auto name = row.getLocalBounds().withWidth (row.getWidth() / 2);

    REQUIRE (processor.isCleanerOn (Cleaner::breaths));
    CHECK (pixelsOf (row, theme::text, name) > 10);

    processor.setCleanerOn (Cleaner::breaths, false);
    pump();
    CHECK (pixelsOf (row, theme::text, name) == 0);
    CHECK (pixelsOf (row, theme::textDim, name) > 10);

    processor.setCleanerOn (Cleaner::breaths, true);
    pump();
    CHECK (pixelsOf (row, theme::text, name) > 10);
}

TEST_CASE ("relâcher la souris hors d'une ligne du nettoyage ne la choisit pas", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    auto& row = require<juce::Component> (*editor, "cleaner-2");
    REQUIRE (processor.getSelectedCleaner() == 0);

    // Pressed on the line, dragged away, released next to it: a change of mind.
    const auto source = juce::Desktop::getInstance().getMainMouseSource();
    const auto now = juce::Time::getCurrentTime();
    const juce::Point<float> inside { 12.0f, row.getHeight() * 0.5f }, outside { 12.0f, row.getHeight() + 30.0f };

    const auto event = [&] (juce::Point<float> position, juce::ModifierKeys modifiers)
    {
        return juce::MouseEvent (source, position, modifiers,
                                 juce::MouseInputSource::defaultPressure,
                                 juce::MouseInputSource::defaultOrientation,
                                 juce::MouseInputSource::defaultRotation,
                                 juce::MouseInputSource::defaultTiltX,
                                 juce::MouseInputSource::defaultTiltY,
                                 &row, &row, now, inside, now, 1, true);
    };

    row.mouseDown (event (inside, juce::ModifierKeys::leftButtonModifier));
    row.mouseUp (event (outside, juce::ModifierKeys()));
    pump();
    CHECK (processor.getSelectedCleaner() == 0);

    // Released on the line, it is chosen.
    row.mouseDown (event (inside, juce::ModifierKeys::leftButtonModifier));
    row.mouseUp (event (inside, juce::ModifierKeys()));
    pump();
    CHECK (processor.getSelectedCleaner() == 2);
}

TEST_CASE ("la ligne choisie du nettoyage se voit : son contour prend la couleur de la colonne", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    auto& first = require<juce::Component> (*editor, "cleaner-0");
    auto& third = require<juce::Component> (*editor, "cleaner-2");

    // The left third of a line: its name and its border, neither its bar nor its switch.
    const auto left = [] (juce::Component& row) { return row.getLocalBounds().withWidth (row.getWidth() / 3); };

    REQUIRE (processor.getSelectedCleaner() == 0);
    CHECK (pixelsOf (first, theme::cleaning, left (first)) > 20);
    CHECK (pixelsOf (third, theme::cleaning, left (third)) == 0);

    click (third, { 12.0f, third.getHeight() * 0.5f });
    CHECK (pixelsOf (first, theme::cleaning, left (first)) == 0);
    CHECK (pixelsOf (third, theme::cleaning, left (third)) > 20);
}

TEST_CASE ("un bouton seul sur sa ligne du nettoyage ne s'étire pas sur toute la largeur", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    auto& panel = require<CleaningPanel> (*editor, "cleaningPanel");

    // The anti-pop and the mouth have one knob each: it keeps the size of a knob.
    const std::pair<int, const char*> alone[] = { { 1, ParamIDs::popAmount }, { 3, ParamIDs::mouthSens } };

    for (const auto& [line, knob] : alone)
    {
        INFO ("bouton " << knob);
        auto& row = require<juce::Component> (panel, "cleaner-" + juce::String (line));
        click (row, { 12.0f, row.getHeight() * 0.5f });

        auto& control = require<juce::Component> (panel, knob);
        REQUIRE (control.isVisible());
        CHECK (control.getWidth() <= 100);
        CHECK (control.getWidth() >= 60);
        CHECK (control.getBounds().getCentreX() == Approx (panel.getWidth() / 2).margin (2));
    }
}

TEST_CASE ("les témoins du nettoyage suivent ce que les modules retirent", "[editor]")
{
    Live live;
    setValue (live.processor, ParamIDs::popAmount, 100.0f);
    setValue (live.processor, ParamIDs::breathAmount, 100.0f);

    auto& panel = live.find<CleaningPanel> ("cleaningPanel");
    const auto take = testing::makeTake();
    int played = 0;

    // Plays the take up to this instant, without leaving the window the time to move.
    const auto playUntil = [&] (double seconds)
    {
        const int end = (int) (seconds * 48000.0) / 480 * 480;
        juce::AudioBuffer<float> part (const_cast<float* const*> (take.sound.getArrayOfReadPointers()), 1, played, end - played);
        testing::render (live.processor, part, 1, { 480 });
        played = end;
    };

    const auto shownFor = [&panel] (Cleaner cleaner) { return panel.getShownReductionDb (cleaner); };

    // The pop, before the first note: the anti-pop's bar, and no other but the de-esser's.
    playUntil (testing::Take::popAt + 0.25);
    CHECK (pumpUntil ([&] { return shownFor (Cleaner::antiPop) > 3.0f; }));
    CHECK (juce::exactlyEqual (shownFor (Cleaner::breaths), 0.0f));
    CHECK (juce::exactlyEqual (shownFor (Cleaner::mouth), 0.0f));
    CHECK (pumpUntil ([&] { return shownFor (Cleaner::antiPop) <= 0.0f; }));

    // The phrase: no breath in it, no click.
    playUntil (testing::Take::breathAt);
    pump();
    CHECK (juce::exactlyEqual (shownFor (Cleaner::breaths), 0.0f));
    CHECK (juce::exactlyEqual (shownFor (Cleaner::mouth), 0.0f));

    // The breath.
    playUntil (testing::Take::breathAt + testing::Take::breathLength + 0.1);
    CHECK (pumpUntil ([&] { return shownFor (Cleaner::breaths) > 3.0f; }));
    CHECK (juce::exactlyEqual (shownFor (Cleaner::mouth), 0.0f));
    CHECK (pumpUntil ([&] { return shownFor (Cleaner::breaths) <= 0.0f; }));

    // The click on the held note: the dot lights, then goes out.
    playUntil (testing::Take::clickOnNoteAt + 0.25);
    CHECK (pumpUntil ([&] { return shownFor (Cleaner::mouth) > 0.0f; }));
    CHECK (pumpUntil ([&] { return shownFor (Cleaner::mouth) <= 0.0f; }));
}

TEST_CASE ("nettoyages éteints : leurs témoins restent vides", "[editor]")
{
    Live live;

    for (const auto cleaner : { Cleaner::antiPop, Cleaner::breaths, Cleaner::mouth })
        live.processor.setCleanerOn (cleaner, false);

    live.play (testing::makeTake().sound);

    auto& panel = live.find<CleaningPanel> ("cleaningPanel");

    for (const auto cleaner : { Cleaner::antiPop, Cleaner::breaths, Cleaner::mouth })
        CHECK (juce::exactlyEqual (panel.getShownReductionDb (cleaner), 0.0f));
}

TEST_CASE ("la colonne Nettoyage se dessine, à toutes les tailles de fenêtre", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    auto& panel = require<CleaningPanel> (*editor, "cleaningPanel");

    for (const int width : { 720, 960, 1440 })
    {
        editor->setSize (width, width * 600 / 960);
        pump();

        for (const auto& line : cleaningLines())
        {
            INFO ("largeur " << width << ", ligne " << line.name);
            processor.setSelectedCleaner ((int) line.cleaner);
            pump();

            // The column keeps its place: left of the autotune, above the effects.
            const auto place = editor->getLocalArea (&panel, panel.getLocalBounds());
            CHECK (place.getX() >= 0);
            CHECK (place.getRight() <= editor->getLocalArea (&require<juce::Component> (*editor, "pitchTrace"), juce::Rectangle<int>()).getX());
            CHECK (place.getBottom() <= editor->getHeight() * 6 / 10);

            // Something of the accent colour is drawn: the title's mark and the switches.
            CHECK (pixelsOf (panel, theme::cleaning) > 50);
        }
    }
}

//==============================================================================
// Stage 4: the presets in the top strip, and the effects still to come.
namespace
{
int presetNamed (const char* name)
{
    const int index = presets::indexOf (name);
    INFO ("preset " << name);
    REQUIRE (index >= 0);
    return index;
}

const char* const builtEffects[] = { ParamIDs::harmOn, ParamIDs::dblOn, ParamIDs::fmtOn };
const char* const effectsToCome[] = { ParamIDs::satOn, ParamIDs::lofiOn, ParamIDs::modOn, ParamIDs::stutOn,
                                      ParamIDs::revOn, ParamIDs::dlyOn, ParamIDs::rvbOn };
} // namespace

TEST_CASE ("le bandeau montre le preset en cours", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    auto& menu = require<PresetMenu> (*editor, "presetMenu");

    CHECK (visibleWithin (*editor, menu));
    CHECK (menu.getShownText() == utf8 ("Par défaut"));
    CHECK (menu.getTitle().isNotEmpty());
}

TEST_CASE ("choisir un preset dans le menu l'applique et l'affiche", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    auto& menu = require<PresetMenu> (*editor, "presetMenu");

    menu.choose (presetNamed ("Hard-tune"));

    CHECK (processor.getPresetIndex() == presetNamed ("Hard-tune"));
    CHECK (valueOf (processor, ParamIDs::tuneSpeed) == Approx (100.0f));
    CHECK (valueOf (processor, ParamIDs::tuneHuman) == Approx (0.0f));
    CHECK (menu.getShownText() == "Hard-tune");

    // The knobs of the window followed.
    pump();
    CHECK (require<ParamControl> (*editor, ParamIDs::tuneSpeed).getValueText() == "100 %");

    // A line that does not exist changes nothing.
    menu.choose (-1);
    menu.choose (99);
    CHECK (menu.getShownText() == "Hard-tune");
}

TEST_CASE ("un réglage de style changé à la main ajoute (modifié)", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    auto& menu = require<PresetMenu> (*editor, "presetMenu");
    menu.choose (presetNamed ("Hard-tune"));

    // The input gain belongs to the take, not to the style.
    require<ParamControl> (*editor, ParamIDs::inGain).setValueFromUser (3.0f);
    pump();
    CHECK (menu.getShownText() == "Hard-tune");

    require<ParamControl> (*editor, ParamIDs::tuneSpeed).setValueFromUser (80.0f);
    pump();
    CHECK (menu.getShownText() == utf8 ("Hard-tune (modifié)"));
    CHECK (menu.getTickedItem() == presetNamed ("Hard-tune"));

    // Put back by hand: it is the preset again.
    require<ParamControl> (*editor, ParamIDs::tuneSpeed).setValueFromUser (100.0f);
    pump();
    CHECK (menu.getShownText() == "Hard-tune");

    // An automation that moves a style setting shows as well.
    setValue (processor, ParamIDs::fmtOn, 1.0f);
    pump();
    CHECK (menu.getShownText() == utf8 ("Hard-tune (modifié)"));
}

TEST_CASE ("le menu liste tous les presets, celui en cours coché", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    auto& menu = require<PresetMenu> (*editor, "presetMenu");

    const auto lines = menu.getItemTexts();
    REQUIRE (lines.size() == (int) presets::all().size());
    CHECK (lines.size() == 9);

    for (int i = 0; i < lines.size(); ++i)
        CHECK (lines[i] == utf8 (presets::all()[(size_t) i].name));

    CHECK (menu.getTickedItem() == 0);

    menu.choose (presetNamed ("Robot"));
    CHECK (menu.getTickedItem() == presetNamed ("Robot"));

    // The list never carries the mark: it names presets, not the state of the knobs.
    setValue (processor, ParamIDs::tuneSpeed, 12.0f);
    pump();

    for (const auto& line : menu.getItemTexts())
        CHECK_FALSE (line.contains (utf8 ("modifié")));
}

TEST_CASE ("le menu suit un preset venu d'ailleurs", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    auto& menu = require<PresetMenu> (*editor, "presetMenu");

    processor.applyPreset (presetNamed ("Voix grave"));
    pump();
    CHECK (menu.getShownText() == "Voix grave");
    CHECK (menu.getTickedItem() == presetNamed ("Voix grave"));

    // A project loaded while the window is open.
    LaVoixProcessor other;
    other.applyPreset (presetNamed ("Chœur large"));
    setValue (other, ParamIDs::harmWidth, 20.0f);
    juce::MemoryBlock project;
    other.getStateInformation (project);
    processor.setStateInformation (project.getData(), (int) project.getSize());
    pump();
    CHECK (menu.getShownText() == utf8 ("Chœur large (modifié)"));
}

TEST_CASE ("le texte le plus long du menu tient dans sa case", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    auto& menu = require<PresetMenu> (*editor, "presetMenu");

    for (int index = 0; index < (int) presets::all().size(); ++index)
    {
        menu.choose (index);
        setValue (processor, ParamIDs::rvbMix, 99.0f); // modified, whatever the preset
        pump();

        INFO (menu.getShownText());
        CHECK (menu.getShownText().endsWith (utf8 ("(modifié)")));
        CHECK (menu.getTextBounds().getWidth() >= juce::GlyphArrangement::getStringWidthInt (theme::labelFont(), menu.getShownText()));
        CHECK (menu.getLocalBounds().contains (menu.getTextBounds()));
    }
}

TEST_CASE ("les effets pas encore construits sont marqués bientôt", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);

    for (const char* id : effectsToCome)
    {
        INFO ("effet " << id);
        auto& tile = require<juce::Component> (*editor, juce::String ("tile-") + id);
        auto& mention = require<juce::Label> (*editor, juce::String ("soon-") + id);

        CHECK (tile.isParentOf (&mention));
        CHECK (visibleWithin (*editor, mention));
        CHECK (mention.getText() == utf8 ("bientôt"));
        CHECK (tile.getLocalBounds().contains (mention.getBounds()));
        CHECK_FALSE (shown (*editor, id)); // no switch to click
    }

    for (const char* id : builtEffects)
    {
        INFO ("effet " << id);
        auto& tile = require<juce::Component> (*editor, juce::String ("tile-") + id);
        auto& power = require<ParamControl> (*editor, id);

        CHECK (tile.isParentOf (&power));
        CHECK (visibleWithin (*editor, power));
        CHECK_FALSE (shown (*editor, juce::String ("soon-") + id));
    }

    // The catalogue says which is which.
    for (const auto& module : effectModules())
    {
        const bool built = std::find_if (std::begin (builtEffects), std::end (builtEffects), [&module] (const char* id)
                                         { return juce::String (id) == module.onParam; }) != std::end (builtEffects);
        INFO (module.name);
        CHECK (module.ready == built);
    }

    for (const auto& module : cleaningModules())
        CHECK (module.ready);

    CHECK (autotuneModule().ready);
}

TEST_CASE ("un effet à venir se choisit quand même, ses réglages estompés", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);

    auto& tile = require<juce::Component> (*editor, juce::String ("tile-") + ParamIDs::rvbOn);
    click (tile, { 12.0f, tile.getHeight() * 0.5f });
    CHECK (processor.getSelectedEffect() == 9);

    // Anywhere on the tile: there is no switch on it to take the click.
    processor.setSelectedEffect (0);
    pump();
    click (tile, { tile.getWidth() - 12.0f, tile.getHeight() * 0.5f });
    CHECK (processor.getSelectedEffect() == 9);
    CHECK (valueOf (processor, ParamIDs::rvbOn) == Approx (0.0f));

    auto& mix = require<ParamControl> (*editor, ParamIDs::rvbMix);
    CHECK (visibleWithin (*editor, mix));
    CHECK (mix.getAlpha() == Approx (theme::offAlpha).margin (0.01));

    // Its switch left on by an older project or an automation: it does
    // nothing yet, and the settings stay faint.
    setValue (processor, ParamIDs::rvbOn, 1.0f);
    pump();
    CHECK (require<ParamControl> (*editor, ParamIDs::rvbMix).getAlpha() == Approx (theme::offAlpha).margin (0.01));

    // The settings can still be prepared.
    mix.setValueFromUser (42.0f);
    CHECK (valueOf (processor, ParamIDs::rvbMix) == Approx (42.0f));
}

TEST_CASE ("les réglages des Harmonies sont rangés voix par voix", "[editor]")
{
    const char* const order[] = { ParamIDs::harm1Int, ParamIDs::harm1Lvl, ParamIDs::harm2Int, ParamIDs::harm2Lvl,
                                  ParamIDs::harm3Int, ParamIDs::harm3Lvl, ParamIDs::harmWidth };

    const auto& listed = effectModules()[0].controls;
    REQUIRE (listed.size() == std::size (order));

    for (size_t i = 0; i < std::size (order); ++i)
        CHECK (juce::String (listed[i]) == juce::String (order[i]));

    LaVoixProcessor processor;
    REQUIRE (processor.getSelectedEffect() == 0);
    auto editor = openEditor (processor);

    for (const int width : { 720, 960, 1440 })
    {
        editor->setSize (width, width * 600 / 960);
        pump();
        INFO ("fenêtre de " << width << " px");

        int previousRight = std::numeric_limits<int>::min();

        for (const char* id : order)
        {
            auto& control = require<ParamControl> (*editor, id);
            auto* rack = control.getParentComponent();
            REQUIRE (rack != nullptr);
            INFO ("réglage " << id);

            // From left to right, on one line, none over its neighbour, all inside the panel.
            CHECK (control.getX() >= previousRight);
            CHECK (rack->getLocalBounds().contains (control.getBounds()));
            CHECK (control.getWidth() >= 80);
            CHECK (control.getY() == require<ParamControl> (*editor, order[0]).getY());
            previousRight = control.getRight();
        }
    }
}

TEST_CASE ("le bouton de mode suit le plugin et le commande", "[editor]")
{
    using Mode = LaVoixProcessor::Mode;

    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    auto& button = require<ModeSwitch> (*editor, "modeSwitch");

    CHECK (visibleWithin (*editor, button));
    CHECK (button.getShownMode() == Mode::live);

    // A click on the right half.
    button.choose (Mode::scan);
    CHECK (processor.getMode() == Mode::scan);
    CHECK (button.getShownMode() == Mode::scan);

    // The mode changed from elsewhere (a project reopened): the button follows.
    processor.setMode (Mode::live);
    pump();
    CHECK (button.getShownMode() == Mode::live);

    // The mouse: the half clicked is the one chosen.
    click (button, { (float) button.getWidth() * 0.75f, (float) button.getHeight() * 0.5f });
    CHECK (processor.getMode() == Mode::scan);
    click (button, { (float) button.getWidth() * 0.25f, (float) button.getHeight() * 0.5f });
    CHECK (processor.getMode() == Mode::live);

    // An editor opened on a plugin already in Scan shows Scan at once.
    processor.setMode (Mode::scan);
    auto second = openEditor (processor);
    CHECK (require<ModeSwitch> (*second, "modeSwitch").getShownMode() == Mode::scan);
}

TEST_CASE ("rien ne se chevauche dans le bandeau", "[editor]")
{
    LaVoixProcessor processor;
    processor.applyPreset (presetNamed ("Voix d'hélium"));
    setValue (processor, ParamIDs::rvbMix, 99.0f); // the longest text the menu can show
    auto editor = openEditor (processor);

    const char* const parts[] = { "pluginName", "stageNotice", "buildId", "modeSwitch", "presetMenu",
                                  ParamIDs::inGain, "meterIn", ParamIDs::outGain, "meterOut" };

    for (const int width : { 720, 960, 1440 })
    {
        editor->setSize (width, width * 600 / 960);
        pump();
        INFO ("fenêtre de " << width << " px");

        auto& header = require<juce::Component> (*editor, "header");
        std::vector<juce::Rectangle<int>> boxes;

        for (const char* id : parts)
        {
            auto& part = require<juce::Component> (*editor, id);
            INFO ("élément " << id);
            CHECK (visibleWithin (*editor, part));
            REQUIRE (header.isParentOf (&part));

            const auto box = header.getLocalArea (&part, part.getLocalBounds());
            CHECK_FALSE (box.isEmpty());
            CHECK (header.getLocalBounds().contains (box));
            boxes.push_back (box);
        }

        for (size_t a = 0; a < boxes.size(); ++a)
            for (size_t b = a + 1; b < boxes.size(); ++b)
            {
                INFO (parts[a] << " et " << parts[b]);
                CHECK_FALSE (boxes[a].intersects (boxes[b]));
            }

        // From left to right: the name, the notice, the build code, the presets, the gains.
        for (size_t i = 0; i + 1 < boxes.size(); ++i)
            CHECK (boxes[i].getRight() <= boxes[i + 1].getX());
    }

    // The name is written in full.
    auto& name = require<juce::Label> (*editor, "pluginName");
    CHECK (name.getText() == "LAVOIX");
    CHECK (name.getWidth() >= juce::GlyphArrangement::getStringWidthInt (name.getFont(), name.getText()));
}
