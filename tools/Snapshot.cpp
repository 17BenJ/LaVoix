// Renders the LaVoix window to a PNG file without a host, so that its look
// can be checked (and shown on the download page) from a plain command line.
//
//   lavoix_snapshot <output.png> [effect index 0-9] [demo] [scan] [line=0-3] [width=720-1440] [preset=0-8]
//
// "demo" switches a few modules on and sings a phrase to the plugin, so that
// the picture shows it at work. "scan" puts the plugin in Scan mode, has it
// scan the demonstration take and plays that take to it again, so that the
// strip shows the take and says it is recognised. "line" chooses the line of
// the cleaning column, "width" the width of the window, "preset" the preset
// in place (its rank in the menu).

#include "BuildInfo.h"
#include "PluginProcessor.h"
#include "params/ParamIDs.h"
#include "support/FakeHost.h"
#include "support/Phrases.h"
#include "support/ScanBench.h"
#include "support/Take.h"
#include "ui/CleaningPanel.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <iostream>

namespace
{
void set (LaVoixProcessor& processor, const char* id, float plainValue)
{
    auto* parameter = processor.getState().getParameter (id);
    parameter->setValueNotifyingHost (parameter->convertTo0to1 (plainValue));
}

void applyDemoState (LaVoixProcessor& processor)
{
    set (processor, ParamIDs::tuneKey, 9.0f);   // La
    set (processor, ParamIDs::tuneScale, 1.0f); // Mineure
    set (processor, ParamIDs::tuneLock, 1.0f);
    set (processor, ParamIDs::harmOn, 1.0f);
    set (processor, ParamIDs::dblOn, 1.0f);
    set (processor, ParamIDs::inGain, 3.0f);
}

void singDemoPhrase (LaVoixProcessor& processor)
{
    processor.setRateAndBufferSizeDetails (48000.0, 512);
    processor.prepareToPlay (48000.0, 512);

    // A phrase stopped in the middle of its last note, just after an "s".
    const auto phrase = testing::demoPhrase();
    const int length = (int) (4.85 * 48000.0);

    juce::AudioBuffer<float> buffer (2, 512);
    juce::MidiBuffer midi;

    for (int position = 0; position + 512 <= length; position += 512)
    {
        for (int ch = 0; ch < 2; ++ch)
            buffer.copyFrom (ch, 0, phrase, 0, position, 512);

        processor.processBlock (buffer, midi);
    }
}

/** A host plays the demonstration take once for the plugin to scan it; the
    whole take is on show in the strip. */
void scanDemoTake (LaVoixProcessor& processor, testing::FakeHost& host, const testing::Take& take)
{
    processor.setRateAndBufferSizeDetails (48000.0, 512);
    processor.prepareToPlay (48000.0, 512);
    processor.setStripSeconds (LaVoixProcessor::defaultStripSeconds);
    testing::scanWithPlugin (processor, host, take.sound, { 0, take.sound.getNumSamples() });
}

/** Two choices made by hand, for the picture to show their sign: the
    breath kept, the last mouth noise removed. */
void chooseByHand (LaVoixProcessor& processor)
{
    const auto scanned = processor.getScanEngine().getScan();
    const scan::Mark* breath = nullptr;
    const scan::Mark* click = nullptr;

    for (const auto& mark : scanned->getMarks())
    {
        if (mark.kind == scan::Kind::breath)
            breath = &mark;
        else if (mark.kind == scan::Kind::click)
            click = &mark;
    }

    if (breath != nullptr)
        processor.setMarkChoice (scan::Kind::breath, breath->start, scan::Choice::kept);

    if (click != nullptr)
        processor.setMarkChoice (scan::Kind::click, click->start, scan::Choice::removed);
}

CleaningPanel* findCleaning (juce::Component& parent)
{
    for (auto* child : parent.getChildren())
    {
        if (auto* panel = dynamic_cast<CleaningPanel*> (child))
            return panel;

        if (auto* panel = findCleaning (*child))
            return panel;
    }

    return nullptr;
}
} // namespace

int main (int argc, char* argv[])
{
    if (argc < 2)
    {
        std::cerr << "usage: lavoix_snapshot <output.png> [effect index 0-9] [demo] [scan] [line=0-3] [width=720-1440] [preset=0-8]\n";
        return 1;
    }

    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    testing::FakeHost host; // outlives the plugin it plays to
    LaVoixProcessor processor;

    if (argc >= 3)
        processor.setSelectedEffect (juce::String (argv[2]).getIntValue());

    bool demo = false, scan = false;
    int preset = -1;

    for (int i = 3; i < argc; ++i)
    {
        const juce::String argument (argv[i]);

        if (argument == "demo")
            demo = true;
        else if (argument == "scan")
            scan = true;
        else if (argument.startsWith ("line="))
            processor.setSelectedCleaner (argument.fromFirstOccurrenceOf ("=", false, false).getIntValue());
        else if (argument.startsWith ("width="))
            processor.setEditorWidth (argument.fromFirstOccurrenceOf ("=", false, false).getIntValue());
        else if (argument.startsWith ("preset="))
            preset = argument.fromFirstOccurrenceOf ("=", false, false).getIntValue();
    }

    // The demo's own settings first: a preset chosen after them is shown as it is, not as modified.
    if (demo)
        applyDemoState (processor);

    if (preset >= 0)
        processor.applyPreset (preset);

    if (demo)
        singDemoPhrase (processor);

    const auto take = testing::makeTake();

    if (scan)
    {
        scanDemoTake (processor, host, take);
        chooseByHand (processor);
    }

    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());

    // Give the window's timer a moment to pick up meters and state: in the
    // demo, until the de-esser's line shows what it has just done. With a
    // scan, the host goes on playing the take meanwhile: two seconds of it,
    // for the plugin to say it knows it.
    const auto* cleaning = findCleaning (*editor);
    std::int64_t played = 0;

    for (int waited = 0; waited < 1000; waited += 10)
    {
        if (scan && played < 2 * 48000)
        {
            testing::play (processor, host, take.sound, { played, played + 4800 });
            played += 4800;
        }

        juce::MessageManager::getInstance()->runDispatchLoopUntil (10);

        if (scan ? played >= 2 * 48000 && waited >= 140
                 : demo && cleaning != nullptr ? cleaning->getShownReductionDb (LaVoixProcessor::Cleaner::deEsser) > 0.0f
                                               : waited >= 140)
            break;
    }

    const auto image = editor->createComponentSnapshot (editor->getLocalBounds(), true, 2.0f);
    const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (argv[1]);
    file.deleteFile();

    juce::FileOutputStream stream (file);

    if (! stream.openedOk() || ! juce::PNGImageFormat().writeImageToStream (image, stream))
    {
        std::cerr << "could not write " << file.getFullPathName() << "\n";
        return 1;
    }

    std::cout << file.getFullPathName() << " (" << image.getWidth() << " x " << image.getHeight() << ")\n"
              << "fabrication " << buildInfo::id() << "\n";
    return 0;
}
