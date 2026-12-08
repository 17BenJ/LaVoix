#pragma once

#include "Controls.h"
#include "PluginProcessor.h"

#include <array>
#include <vector>

/** The cleaning column: one line for each cleaner (de-esser, anti-pop,
    breaths, mouth noises) with its switch and a sign of what it is removing,
    and under them the settings of the chosen line with its Écoute. */
class CleaningPanel final : public juce::Component
{
public:
    /** A line's bar is full at this much reduction, and falls back this fast. */
    static constexpr float fullScaleDb = 18.0f;
    static constexpr float fallDbPerSecond = 36.0f;

    /** The mouth's dot stays lit this long after a click was erased. */
    static constexpr float dotSeconds = 0.150f;

    explicit CleaningPanel (LaVoixProcessor& owner);
    ~CleaningPanel() override;

    /** Shows what the cleaners have removed since the last call. */
    void tick (float secondsElapsed);

    /** Brings the column in line with the plugin's current state. */
    void refresh();

    /** What a line shows: its bar, in dB; for the mouth, the full scale
        while its dot is lit and 0 otherwise. */
    float getShownReductionDb (LaVoixProcessor::Cleaner cleaner) const noexcept;

    /** Shows a reduction, in dB: the bar jumps up to it at once, and falls
        back by itself afterwards. For the mouth, anything above 0 is a click
        being erased: the dot lights, and goes out by itself. */
    void showReduction (LaVoixProcessor::Cleaner cleaner, float reductionDb, float secondsElapsed);

    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    class Row;

    using Cleaner = LaVoixProcessor::Cleaner;
    static constexpr int numLines = LaVoixProcessor::numCleaners;

    void layoutSettings();

    LaVoixProcessor& owner;
    juce::OwnedArray<Row> rows;

    Knob deEsserAmount, deEsserSoftness, popAmount, breathAmount, mouthSensitivity;
    LocalKnob breathSensitivity;
    SwitchControl deEsserListen;
    LocalSwitch popListen, breathListen, mouthListen;

    /** What each line shows when it is chosen: its knobs, then its Écoute. */
    std::array<std::vector<juce::Component*>, (size_t) numLines> settings;
    juce::Rectangle<int> settingsArea;
    int shownLine = -1;
};
