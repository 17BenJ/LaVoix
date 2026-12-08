#pragma once

#include "dsp/LatePeak.h"
#include "dsp/LevelMeter.h"
#include "dsp/SignalPath.h"
#include "dsp/Timeline.h"

#include <juce_audio_processors/juce_audio_processors.h>

/** The LaVoix audio processor: owns the signal path and everything a host
    needs to load, play and save the plugin. */
class LaVoixProcessor final : public juce::AudioProcessor,
                              private juce::Timer
{
public:
    LaVoixProcessor();
    ~LaVoixProcessor() override;

    //==========================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override;
    using juce::AudioProcessor::processBlock;

    /** The host's own bypass: the sound passes untouched, as late as usual. */
    void processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override;
    using juce::AudioProcessor::processBlockBypassed;

    /** Forgets the sound in progress (the host jumped elsewhere in the song). */
    void reset() override;

    //==========================================================================
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    //==========================================================================
    const juce::String getName() const override { return "LaVoix"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    //==========================================================================
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    //==========================================================================
    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    //==========================================================================
    /** All automatable parameters. */
    juce::AudioProcessorValueTreeState& getState() noexcept { return state; }

    /** The notes of the "Personnalisée" scale: 12 bits, bit 0 = Do. Saved with
        the project but not automatable. Never empty. */
    int getCustomNotes() const noexcept { return customNotes.load(); }
    void setCustomNotes (int mask);

    /** Which of the ten effects has its settings shown in the window (0-9).
        Saved with the project so the window reopens as it was left. */
    int getSelectedEffect() const noexcept { return selectedEffect.load(); }
    void setSelectedEffect (int index) noexcept;

    /** The width the user last gave the window, in pixels (720-1440; the
        height follows from the fixed 16:10 shape). Saved with the project so
        the window reopens at the size it was left. */
    int getEditorWidth() const noexcept { return editorWidth.load(); }
    void setEditorWidth (int width) noexcept;

    static constexpr int defaultEditorWidth = 960;
    static constexpr int minEditorWidth = 720;
    static constexpr int maxEditorWidth = 1440;

    /** Peak levels for the window: input after the input gain, output after
        the output gain, across all channels. */
    LevelMeter& getInputMeter() noexcept { return inputMeter; }
    LevelMeter& getOutputMeter() noexcept { return outputMeter; }

    /** The de-esser and the autotune, and what they report to the window. */
    SignalPath& getSignalPath() noexcept { return signalPath; }

    /** Message thread. Switches the autotune from Écoute to Verrou. With
        `copyDetected`, the scale heard so far (if any) first becomes the
        Tonique and Gamme settings: the lock keeps what the plugin found. A
        choice made by hand (a tonic, a scale, a key of the keyboard) locks
        without copying. */
    void lockScale (bool copyDetected);

    /** Any thread. Forgets the scale heard so far; Écoute starts afresh. */
    void restartListening();

private:
    static constexpr int allNotes = 0xFFF;
    static constexpr int stateVersion = 1;
    static constexpr int lastEffectIndex = 9;
    static constexpr double gainSmoothingSeconds = 0.02;

    using SmoothedGain = juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>;

    void timerCallback() override;
    void process (juce::AudioBuffer<float>& buffer, bool bypassed) noexcept;
    void applyGain (juce::AudioBuffer<float>& buffer, int numChannels, SmoothedGain& gain, float target) noexcept;
    void copyHeardScale();
    void setPlainValue (const char* parameterID, float value);
    float plainValue (const char* parameterID) const noexcept;

    juce::AudioProcessorValueTreeState state;
    std::atomic<int> customNotes { allNotes };
    std::atomic<int> selectedEffect { 0 };
    std::atomic<int> editorWidth { defaultEditorWidth };

    std::atomic<float>* inGainDb = nullptr;
    std::atomic<float>* outGainDb = nullptr;
    SmoothedGain inGain, outGain;
    LevelMeter inputMeter, outputMeter;

    // The sound comes out late: the output gain and the input meter wait
    // for it, so that each acts or moves when its sound is heard.
    std::int64_t clock = 0; // samples taken in since prepareToPlay() or reset()
    Timeline<float> outGainThen;
    bool outGainKnown = false;
    LatePeak inputPeakThen;

    SignalPath signalPath;

    // The settings the audio thread reads at every block, looked up once.
    struct VoiceValues
    {
        std::atomic<float> *deEsserOn = nullptr, *deEsserListen = nullptr, *deEsserAmount = nullptr,
                           *deEsserSoftness = nullptr;
        std::atomic<float> *tuneOn = nullptr, *tuneSpeed = nullptr, *tuneHumanize = nullptr, *tuneAmount = nullptr,
                           *tuneLock = nullptr, *tuneKey = nullptr, *tuneScale = nullptr;
    };

    VoiceValues voice;

    // Whether the lock was on the last time the message thread looked: the
    // host can engage it too (automation, its own panel), and the scale
    // heard must be copied all the same.
    std::atomic<bool> lockSeen { false };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LaVoixProcessor)
};
