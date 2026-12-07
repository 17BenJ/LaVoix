#include "PluginProcessor.h"
#include "TestHelpers.h"
#include "dsp/LevelMeter.h"
#include "params/ParamIDs.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>
#include <vector>

using Catch::Approx;

TEST_CASE ("crête d'une sinusoïde à 0.5", "[meter]")
{
    std::vector<float> sine (4800);

    for (size_t i = 0; i < sine.size(); ++i)
        sine[i] = 0.5f * std::sin (juce::MathConstants<float>::twoPi * 440.0f * (float) i / 48000.0f);

    LevelMeter meter;
    meter.push (sine.data(), (int) sine.size());
    CHECK (meter.read() == Approx (0.5f).margin (0.001));
}

TEST_CASE ("read remet à zéro", "[meter]")
{
    LevelMeter meter;
    const float samples[] = { 0.3f, 0.7f };
    meter.push (samples, 2);
    CHECK (meter.read() == Approx (0.7f));
    CHECK (meter.read() == Approx (0.0f).margin (1.0e-9));
}

TEST_CASE ("valeurs négatives comptées", "[meter]")
{
    LevelMeter meter;
    const float sample = -0.8f;
    meter.push (&sample, 1);
    CHECK (meter.read() == Approx (0.8f));
}

TEST_CASE ("count nul sans effet", "[meter]")
{
    LevelMeter meter;
    const float sample = 0.9f;
    meter.push (&sample, 0);
    meter.push (nullptr, 0);
    CHECK (meter.read() == Approx (0.0f).margin (1.0e-9));
}

TEST_CASE ("plusieurs blocs entre deux lectures : la plus forte crête reste", "[meter]")
{
    LevelMeter meter;
    const float loud = 0.6f, quiet = 0.1f;
    meter.push (&loud, 1);
    meter.push (&quiet, 1);
    CHECK (meter.read() == Approx (0.6f));
}

TEST_CASE ("une valeur invalide n'empoisonne pas le vumètre", "[meter]")
{
    LevelMeter meter;
    const float samples[] = { std::numeric_limits<float>::quiet_NaN(), 0.3f };
    meter.push (samples, 2);
    CHECK (meter.read() == Approx (0.3f));
    CHECK (meter.read() == Approx (0.0f).margin (1.0e-9));
}

TEST_CASE ("le processeur alimente les deux vumètres", "[meter]")
{
    LaVoixProcessor processor;
    REQUIRE (testing::prepare (processor, 2, 2, 48000.0, 512));

    auto* outGain = processor.getState().getParameter (ParamIDs::outGain);
    outGain->setValueNotifyingHost (outGain->convertTo0to1 (-6.0f));

    juce::AudioBuffer<float> input (2, 24000);

    for (int ch = 0; ch < 2; ++ch)
        juce::FloatVectorOperations::fill (input.getWritePointer (ch), 0.25f, input.getNumSamples());

    // Let the gain settle for 200 ms, then start measuring from a clean slate.
    testing::render (processor, input, 2, { 512 });
    processor.getInputMeter().read();
    processor.getOutputMeter().read();
    testing::render (processor, input, 2, { 512 });

    CHECK (processor.getInputMeter().read() == Approx (0.25f).margin (0.01));
    CHECK (processor.getOutputMeter().read() == Approx (0.125f).margin (0.01));
}

TEST_CASE ("le vumètre d'entrée suit le gain d'entrée", "[meter]")
{
    LaVoixProcessor processor;
    REQUIRE (testing::prepare (processor, 1, 2, 48000.0, 512));

    auto* inGain = processor.getState().getParameter (ParamIDs::inGain);
    inGain->setValueNotifyingHost (inGain->convertTo0to1 (6.0f));

    juce::AudioBuffer<float> input (1, 24000);
    juce::FloatVectorOperations::fill (input.getWritePointer (0), 0.25f, input.getNumSamples());

    testing::render (processor, input, 2, { 512 });
    processor.getInputMeter().read();
    testing::render (processor, input, 2, { 512 });

    CHECK (processor.getInputMeter().read() == Approx (0.499f).margin (0.01));
}

TEST_CASE ("une crête déjà mesurée compte comme les autres", "[meter]")
{
    LevelMeter meter;
    meter.pushPeak (0.2f);
    meter.pushPeak (0.6f);
    meter.pushPeak (std::numeric_limits<float>::quiet_NaN());
    meter.pushPeak (0.4f);
    CHECK (meter.read() == Approx (0.6f));
    CHECK (meter.read() == Approx (0.0f).margin (1.0e-9));

    const float sample = 0.9f;
    meter.pushPeak (0.3f);
    meter.push (&sample, 1);
    CHECK (meter.read() == Approx (0.9f));
}
