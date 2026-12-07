// Renders the LaVoix window to a PNG file without a host, so that its look
// can be checked (and shown on the download page) from a plain command line.
//
//   lavoix_snapshot <output.png> [effect index 0-9] [demo]
//
// "demo" switches a few modules on and feeds some sound, for a livelier picture.

#include "BuildInfo.h"
#include "PluginProcessor.h"
#include "params/ParamIDs.h"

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
    set (processor, ParamIDs::dlyOn, 1.0f);
    set (processor, ParamIDs::rvbOn, 1.0f);
    set (processor, ParamIDs::inGain, 3.0f);

    processor.setRateAndBufferSizeDetails (48000.0, 512);
    processor.prepareToPlay (48000.0, 512);

    juce::AudioBuffer<float> buffer (2, 512);
    juce::MidiBuffer midi;

    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < 512; ++i)
            buffer.setSample (ch, i, 0.3f * std::sin (0.05f * (float) i));

    processor.processBlock (buffer, midi);
}
} // namespace

int main (int argc, char* argv[])
{
    if (argc < 2)
    {
        std::cerr << "usage: lavoix_snapshot <output.png> [effect index 0-9] [demo]\n";
        return 1;
    }

    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    LaVoixProcessor processor;

    if (argc >= 3)
        processor.setSelectedEffect (juce::String (argv[2]).getIntValue());

    if (argc >= 4 && juce::String (argv[3]) == "demo")
        applyDemoState (processor);

    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());

    // Give the window's timer a moment to pick up meters and state.
    juce::MessageManager::getInstance()->runDispatchLoopUntil (150);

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
