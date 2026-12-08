#include "BuildInfo.h"
#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestHelpers.h"
#include "music/KeyDetector.h"
#include "music/Scales.h"
#include "params/ParamIDs.h"
#include "support/Phrases.h"
#include "ui/AutotunePanel.h"
#include "ui/Controls.h"
#include "ui/DeEsserPanel.h"
#include "ui/MeterBar.h"
#include "ui/ModuleCatalog.h"
#include "ui/PitchTrace.h"
#include "ui/ScaleKeyboard.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <set>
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

// The three cleaners work, and their settings are the host's to move; the
// window does not show them yet.
const std::set<juce::String> notInTheWindowYet { ParamIDs::popAmount, ParamIDs::breathAmount, ParamIDs::mouthSens };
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

    CHECK (listed.size() + notInTheWindowYet.size() == ParamIDs::all.size());

    for (const char* id : ParamIDs::all)
    {
        INFO ("paramètre " << id);
        CHECK (listed.count (id) == (notInTheWindowYet.count (id) == 0 ? 1u : 0u));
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

    auto& tile = require<juce::Component> (*editor, juce::String ("tile-") + ParamIDs::rvbOn);
    auto& power = require<ParamControl> (*editor, ParamIDs::rvbOn);
    REQUIRE (tile.isParentOf (&power));

    auto* button = widgetIn<juce::Button> (power);
    REQUIRE (button != nullptr);

    button->triggerClick();
    pump();

    CHECK (valueOf (processor, ParamIDs::rvbOn) == Approx (1.0f));
    CHECK (button->getToggleState());
    CHECK (processor.getSelectedEffect() == 0);

    button->triggerClick();
    pump();

    CHECK (valueOf (processor, ParamIDs::rvbOn) == Approx (0.0f));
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

    for (int effect = 0; effect < numEffects; ++effect)
    {
        processor.setSelectedEffect (effect);
        const juce::String firstSetting (effectModules()[(size_t) effect].controls.front());
        INFO ("effet " << effect << " : ses réglages doivent s'afficher");
        REQUIRE (pumpUntil ([&] { return visibleControlIDs (*editor).count (firstSetting) == 1; }));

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

    // Every parameter has a control; only the Écoute / Verrou switch is
    // hand-drawn, and it has its own click test.
    juce::StringArray neverShown;

    for (const char* id : ParamIDs::all)
        if (checked.count (id) == 0 && notInTheWindowYet.count (id) == 0)
            neverShown.add (id);

    INFO ("réglages jamais affichés : " << neverShown.joinIntoString (", "));
    CHECK (neverShown.isEmpty());
    CHECK (checked.size() + notInTheWindowYet.size() == ParamIDs::all.size());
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

    CHECK (label.getText() == "fabrication " + code);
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
    auto& panel = live.find<DeEsserPanel> ("deEsserPanel");
    CHECK (juce::exactlyEqual (panel.getShownReductionDb(), 0.0f));

    // 0.5 s of "a", then an "s" still going when the sound stops. The bar is
    // caught as it comes up: it starts back down at once, and how far it has
    // gone a moment later depends on the machine.
    testing::render (live.processor, firstSeconds (testing::phraseWithSibilant(), 0.68), 1, { 480 });
    CHECK (pumpUntil ([&panel] { return panel.getShownReductionDb() > 3.0f; }));
    CHECK (panel.getShownReductionDb() <= DeEsserPanel::fullScaleDb);

    // The sound stops: the bar comes back down by itself.
    CHECK (pumpUntil ([&panel] { return panel.getShownReductionDb() <= 0.0f; }));
}

TEST_CASE ("de-esser éteint : la barre reste vide", "[editor]")
{
    Live live;
    setValue (live.processor, ParamIDs::deessOn, 0.0f);

    live.play (firstSeconds (testing::phraseWithSibilant(), 0.68));

    CHECK (juce::exactlyEqual (live.find<DeEsserPanel> ("deEsserPanel").getShownReductionDb(), 0.0f));
}

TEST_CASE ("la barre de réduction monte d'un coup et retombe de 36 dB par seconde", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    auto& panel = require<DeEsserPanel> (*editor, "deEsserPanel");

    panel.showReduction (12.0f, 0.0f);
    CHECK (panel.getShownReductionDb() == Approx (12.0f));

    panel.showReduction (0.0f, 0.25f);
    CHECK (panel.getShownReductionDb() == Approx (3.0f));

    panel.showReduction (5.0f, 0.01f); // a new sibilant: up at once
    CHECK (panel.getShownReductionDb() == Approx (5.0f));

    panel.showReduction (0.0f, -1.0f); // a clock that went backwards: no rise
    CHECK (panel.getShownReductionDb() == Approx (5.0f));

    panel.showReduction (0.0f, 10.0f);
    CHECK (juce::exactlyEqual (panel.getShownReductionDb(), 0.0f));

    // Never beyond the scale, whatever comes in.
    panel.showReduction (40.0f, 0.0f);
    CHECK (panel.getShownReductionDb() == Approx (DeEsserPanel::fullScaleDb));
    panel.showReduction (std::numeric_limits<float>::quiet_NaN(), 1.0f);
    CHECK (juce::exactlyEqual (panel.getShownReductionDb(), 0.0f));
    panel.showReduction (-3.0f, 0.0f);
    CHECK (juce::exactlyEqual (panel.getShownReductionDb(), 0.0f));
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

TEST_CASE ("le bandeau annonce l'étape 2", "[editor]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    auto& notice = require<juce::Label> (*editor, "stageNotice");

    CHECK (juce::String (buildInfo::version()) == "0.2.0");
    CHECK (notice.getText() == utf8 ("v0.2 · étape 2 : de-esser et autotune actifs, effets créatifs à venir"));
    CHECK_FALSE (notice.getText().contains (utf8 ("pas encore traité")));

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
