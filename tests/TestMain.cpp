#include <catch2/catch_session.hpp>
#include <juce_events/juce_events.h>

int main (int argc, char* argv[])
{
    // JUCE objects (parameters, timers, windows) need its message system alive.
    juce::ScopedJuceInitialiser_GUI juceInitialiser;

    // macOS slows down the timers of a program that shows no window
    // ("App Nap"); the window tests wait on the window's refresh timer.
    const juce::ScopedLowPowerModeDisabler keepTimersOnTime;

    return Catch::Session().run (argc, argv);
}
