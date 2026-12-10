#pragma once

#include "PluginProcessor.h"

#include <catch2/catch_test_macros.hpp>
#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>

/** What the tests of the window share: the message loop run by hand, the
    window opened as a host opens it, a component found by its ID, a click,
    and what the mouse says. */
namespace testing
{
inline constexpr juce::uint32 patienceMs = 20000;

/** Runs the message loop for a fixed time. */
inline void pump (int milliseconds)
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
inline void pump()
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
inline void settle()
{
    for (int hop = 0; hop < 3; ++hop)
    {
        const auto reached = std::make_shared<bool> (false);
        juce::MessageManager::callAsync ([reached] { *reached = true; });
        REQUIRE (pumpUntil ([&reached] { return *reached; }));
    }
}

inline std::unique_ptr<juce::AudioProcessorEditor> openEditor (LaVoixProcessor& processor)
{
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
    REQUIRE (editor != nullptr);
    pump();
    return editor;
}

inline bool visibleWithin (const juce::Component& root, const juce::Component& component)
{
    for (auto* c = &component; c != nullptr && c != &root; c = c->getParentComponent())
        if (! c->isVisible())
            return false;

    return true;
}

inline juce::Component* findByID (juce::Component& node, const juce::String& id)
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

/** What the mouse tells a component: where it is inside it, what is held
    down, and where the button went down. */
inline juce::MouseEvent mouseEvent (juce::Component& target, juce::Point<float> position, juce::ModifierKeys modifiers,
                                    juce::Point<float> downPosition)
{
    const auto now = juce::Time::getCurrentTime();

    return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), position, modifiers,
                             juce::MouseInputSource::defaultPressure,
                             juce::MouseInputSource::defaultOrientation,
                             juce::MouseInputSource::defaultRotation,
                             juce::MouseInputSource::defaultTiltX,
                             juce::MouseInputSource::defaultTiltY,
                             &target, &target, now, downPosition, now, 1, position != downPosition);
}

/** A plain left click at a position inside the given component. */
inline void click (juce::Component& target, juce::Point<float> position)
{
    target.mouseDown (mouseEvent (target, position, juce::ModifierKeys::leftButtonModifier, position));
    target.mouseUp (mouseEvent (target, position, juce::ModifierKeys(), position));
    pump();
}
} // namespace testing
