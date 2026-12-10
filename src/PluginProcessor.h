#pragma once

#include "dsp/LatePeak.h"
#include "dsp/LevelMeter.h"
#include "dsp/SignalPath.h"
#include "dsp/Timeline.h"
#include "scan/Engine.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>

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
    /** What still comes out once the host has fed the plugin its latency
        worth of silence after the last sound: the two copies of the doubler,
        the later of which is 19 ms behind the voice. */
    double getTailLengthSeconds() const override { return 0.03; }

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

    /** The cleaners, the de-esser and the autotune, and what they report to the window. */
    SignalPath& getSignalPath() noexcept { return signalPath; }

    //==========================================================================
    /** The four lines of the cleaning column, in the order the window shows
        them. The de-esser's switch and its Écoute are parameters, as they
        always were. The three others keep theirs here: saved with the
        project (the switches) but not automatable, the host having no
        room left for them. */
    enum class Cleaner { deEsser = 0, antiPop, breaths, mouth };
    static constexpr int numCleaners = 4;

    bool isCleanerOn (Cleaner cleaner) const noexcept;
    void setCleanerOn (Cleaner cleaner, bool on);

    /** Écoute: hear only what a cleaner removes. One at a time: switching
        one on switches the three others off. Never saved. */
    bool isCleanerListening (Cleaner cleaner) const noexcept;
    void setCleanerListening (Cleaner cleaner, bool on);

    /** What the breath control takes for a breath, 0 to 100. Saved with the
        project, not automatable. */
    static constexpr float defaultBreathSensitivity = 50.0f;
    float getBreathSensitivity() const noexcept { return breathSensitivity.load(); }
    void setBreathSensitivity (float percent);

    /** Which cleaner has its settings shown in the window (0-3). */
    int getSelectedCleaner() const noexcept { return selectedCleaner.load(); }
    void setSelectedCleaner (int index) noexcept;

    //==========================================================================
    /** The two ways of working. Live: the plugin cleans the voice as it
        hears it, and nothing more. Scan: it can also listen to the whole
        take once and keep what it found. Saved with the project, by name;
        not automatable. */
    enum class Mode { live = 0, scan = 1 };
    Mode getMode() const noexcept { return mode.load() == (int) Mode::scan ? Mode::scan : Mode::live; }
    void setMode (Mode newMode);

    /** The Scan mode's own: what it has scanned, whether it is scanning,
        what it makes of what the host plays. */
    scan::Engine& getScanEngine() noexcept { return scanEngine; }

    /** What is decided by hand for a noise of the take - the mark of this
        kind that starts at this sample of the song: it stays, it goes, or
        the settings decide again. Saved with the project. */
    void setMarkChoice (scan::Kind kind, std::int64_t start, scan::Choice choice);

    /** Every noise of the take back to what the settings make of it. */
    void clearMarkChoices();

    /** How many seconds of the song the strip of the take shows across the
        window (2.5 to 2560). Saved with the project, not automatable. */
    static constexpr double defaultStripSeconds = 10.0;
    static constexpr double minStripSeconds = 2.5;
    static constexpr double maxStripSeconds = 2560.0;
    double getStripSeconds() const noexcept { return stripSeconds.load(); }
    void setStripSeconds (double seconds);

    //==========================================================================
    /** Message thread. Gives the plugin the style of a preset (its rank in
        presets::all()): the ten effects in full and the character of the
        autotune, each setting moved as a gesture of the user. Neither the
        scale, nor the cleaning column, nor the gains. A rank outside the
        list does nothing. */
    void applyPreset (int index);

    /** The preset last chosen, 0 for "Par défaut". Saved with the project,
        by name; not automatable. */
    int getPresetIndex() const noexcept { return presetIndex.load(); }

    /** Message thread. Whether a style setting is no longer what the preset
        gives it (to a thousandth of its range): worked out, never saved, so
        an automation that moves one shows it too. */
    bool isPresetModified() const;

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
    static constexpr int stateVersion = 3;
    static constexpr int lastEffectIndex = 9;
    static constexpr double gainSmoothingSeconds = 0.02;

    using SmoothedGain = juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>;

    void timerCallback() override;
    void process (juce::AudioBuffer<float>& buffer, bool bypassed) noexcept;
    scan::Transport readTransport() const noexcept;
    void applyGain (juce::AudioBuffer<float>& buffer, int numChannels, SmoothedGain& gain, float target) noexcept;
    void copyHeardScale();
    void setPlainValue (const char* parameterID, float value);
    float plainValue (const char* parameterID) const noexcept;

    juce::AudioProcessorValueTreeState state;
    std::atomic<int> customNotes { allNotes };
    std::atomic<int> selectedEffect { 0 };
    std::atomic<int> editorWidth { defaultEditorWidth };

    // The cleaners' own settings, [0] unused: the de-esser's are parameters.
    std::array<std::atomic<bool>, numCleaners> cleanerOn { { { true }, { true }, { true }, { true } } };
    std::array<std::atomic<bool>, numCleaners> cleanerListening { { { false }, { false }, { false }, { false } } };
    std::atomic<float> breathSensitivity { defaultBreathSensitivity };
    std::atomic<int> selectedCleaner { 0 };
    std::atomic<int> presetIndex { 0 };
    std::atomic<int> mode { (int) Mode::live };
    std::atomic<double> stripSeconds { defaultStripSeconds };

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
    scan::Engine scanEngine;

    // In Scan mode the engine and the path take a block by pieces of this
    // many samples at most (5 ms): see process().
    static constexpr int maxScanChannels = 2;
    int scanSliceSamples = 240;

    // The settings the audio thread reads at every block, looked up once.
    struct VoiceValues
    {
        std::atomic<float> *deEsserOn = nullptr, *deEsserListen = nullptr, *deEsserAmount = nullptr,
                           *deEsserSoftness = nullptr;
        std::atomic<float> *tuneOn = nullptr, *tuneSpeed = nullptr, *tuneHumanize = nullptr, *tuneAmount = nullptr,
                           *tuneLock = nullptr, *tuneKey = nullptr, *tuneScale = nullptr;
        std::atomic<float> *popAmount = nullptr, *breathAmount = nullptr, *mouthSensitivity = nullptr;
        std::atomic<float> *harmonyOn = nullptr, *harmonyWidth = nullptr;
        std::array<std::atomic<float>*, VoiceStack::numHarmonies> harmonyInterval {}, harmonyLevel {};
        std::atomic<float> *doublerOn = nullptr, *doublerAmount = nullptr, *doublerDetune = nullptr,
                           *doublerWidth = nullptr;
        std::atomic<float> *formantOn = nullptr, *formantShift = nullptr;
    };

    VoiceValues voice;

    // Whether the lock was on the last time the message thread looked: the
    // host can engage it too (automation, its own panel), and the scale
    // heard must be copied all the same.
    std::atomic<bool> lockSeen { false };

    // How many edits of the scan the host has been told about (message thread).
    std::uint32_t scanEditsSeen = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LaVoixProcessor)
};
