#include "PluginProcessor.h"
#include "TestHelpers.h"

#include <catch2/catch_test_macros.hpp>

using testing::identical;
using testing::makeLayout;
using testing::makeNoise;
using testing::prepare;
using testing::render;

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

TEST_CASE ("latence déclarée nulle à l'étape 1", "[processor]")
{
    LaVoixProcessor processor;
    REQUIRE (prepare (processor, 2, 2, 48000.0, 512));
    CHECK (processor.getLatencySamples() == 0);
}

TEST_CASE ("signal intact, toutes fréquences et tailles", "[processor]")
{
    for (double sampleRate : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        for (int blockSize : { 1, 64, 480, 4096 })
        {
            for (int channels : { 1, 2 })
            {
                LaVoixProcessor processor;
                REQUIRE (prepare (processor, channels, channels, sampleRate, blockSize));

                const auto input = makeNoise (channels, 9000, 7u);
                const auto output = render (processor, input, channels, { blockSize });

                INFO ("fréquence " << sampleRate << ", bloc " << blockSize << ", canaux " << channels);

                for (int ch = 0; ch < channels; ++ch)
                    CHECK (identical (input, ch, output, ch));
            }
        }
    }
}

TEST_CASE ("tailles de bloc variables dans une même session", "[processor]")
{
    LaVoixProcessor processor;
    REQUIRE (prepare (processor, 2, 2, 48000.0, 4096));

    const auto input = makeNoise (2, 20000, 11u);
    const auto output = render (processor, input, 2, { 7, 1, 512, 0, 33, 4096 });

    CHECK (identical (input, 0, output, 0));
    CHECK (identical (input, 1, output, 1));
}

TEST_CASE ("mono vers stéréo : le canal est recopié", "[processor]")
{
    LaVoixProcessor processor;
    REQUIRE (prepare (processor, 1, 2, 48000.0, 256));

    const auto input = makeNoise (1, 5000, 3u);
    const auto output = render (processor, input, 2, { 256 });

    CHECK (identical (input, 0, output, 0));
    CHECK (identical (input, 0, output, 1));
}
