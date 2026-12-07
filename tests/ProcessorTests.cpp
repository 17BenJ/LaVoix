#include "PluginProcessor.h"
#include "params/ParamIDs.h"
#include "support/Measure.h"
#include "TestHelpers.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>

using testing::delayed;
using testing::identical;
using testing::makeLayout;
using testing::makeNoise;
using testing::prepare;
using testing::render;
using testing::setParam;

namespace
{
/** De-esser and autotune off: the plugin must then only delay the sound. */
void switchModulesOff (LaVoixProcessor& processor)
{
    setParam (processor, ParamIDs::deessOn, 0.0f);
    setParam (processor, ParamIDs::tuneOn, 0.0f);
}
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

TEST_CASE ("latence déclarée à l'hôte : 45 ms", "[processor]")
{
    for (const double sampleRate : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        LaVoixProcessor processor;
        REQUIRE (prepare (processor, 2, 2, sampleRate, 512));

        INFO ("fréquence " << sampleRate);
        CHECK (processor.getLatencySamples() == (int) std::lround (0.045 * sampleRate));
    }

    // 44.1 kHz does not fall on a whole number of samples: rounded up.
    LaVoixProcessor processor;
    REQUIRE (prepare (processor, 2, 2, 44100.0, 512));
    CHECK (processor.getLatencySamples() == 1985);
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
