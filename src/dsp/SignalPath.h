#pragma once

#include "DeEsser.h"
#include "PitchCorrector.h"
#include "PitchHistory.h"
#include "PitchShifter.h"
#include "VoiceAnalyzer.h"
#include "music/KeyDetector.h"
#include "music/Scales.h"

#include <atomic>

/** Everything the voice goes through, in order: the analysis that listens
    to it, the de-esser, then the autotune.

    Whatever is switched on, the sound comes out getLatencySamples() late,
    and with everything switched off it comes out exactly as it went in. */
class SignalPath final : private PitchShifter::CycleListener
{
public:
    struct Settings
    {
        bool deEsserOn = true, deEsserListen = false;
        float deEsserAmount = 0.5f, deEsserSoftness = 0.5f; // 0..1

        bool tuneOn = true;
        float tuneSpeed = 0.5f, tuneHumanize = 0.5f, tuneAmount = 1.0f; // 0..1

        /** Verrou: correct to `lockedMask`. Écoute: find the scale by
            listening, and correct to the nearest semitone until it is sure. */
        bool scaleLocked = false;
        scales::Mask lockedMask = scales::allNotes;
    };

    SignalPath() = default;

    void prepare (double sampleRate, int numChannels);

    /** Forgets the sound in progress; what has been learnt of the scale stays. */
    void reset() noexcept;

    /** Any thread: forget the scale learnt so far and listen afresh. */
    void restartListening() noexcept;

    /** Audio thread. Processes the block in place. */
    void process (float* const* channels, int numChannels, int numSamples, const Settings& settings) noexcept;

    int getLatencySamples() const noexcept { return latency; }

    //==========================================================================
    // For the window; any thread.

    /** The strongest reduction the de-esser applied since the last call, in dB. */
    float readDeEsserReductionDb() noexcept { return reductionDb.exchange (0.0f, std::memory_order_relaxed); }

    /** The scale heard so far. */
    KeyDetector::Estimate getKeyEstimate() const noexcept;

    /** The note being sung, as a MIDI note number with decimals; -1 outside singing. */
    float getSungNote() const noexcept { return sungNote.load (std::memory_order_relaxed); }

    /** The note the autotune is aiming for; -1 when it is off or outside singing. */
    float getTargetNote() const noexcept { return targetNote.load (std::memory_order_relaxed); }

    PitchHistory& getPitchHistory() noexcept { return history; }

    /** See PitchShifter::getLateGrainCount(): must stay at 0. */
    int getLateGrainCount() const noexcept { return lateGrains.load (std::memory_order_relaxed); }

private:
    static constexpr double tuneFadeSeconds = 0.02;

    float cycleFound (bool voiced, float midiNote, float seconds) noexcept override;
    void hearFrame() noexcept;
    void forgetKey() noexcept;
    void publishKey (const KeyDetector::Estimate& estimate) noexcept;
    void chooseScale() noexcept;

    double rate = 0.0;
    int channels = 0;
    int latency = 0;

    VoiceAnalyzer analyzer;
    DeEsser deEsser;
    PitchShifter shifter;
    PitchCorrector corrector;
    KeyDetector keyDetector;
    PitchHistory history;

    // Settings of the block being processed
    PitchCorrector::Settings correction;
    bool tuneOn = true, locked = false;
    scales::Mask lockedMask = scales::allNotes;

    // Audio thread state
    std::int64_t framesHeard = 0;
    KeyDetector::Estimate key;
    float tuneMix = 1.0f, tuneFadeStep = 0.0f;
    bool tuneMixSettled = false; // false: start on the switch's position, without a fade
    int pointInterval = 1, untilNextPoint = 1;

    // What the other threads may read or ask
    std::atomic<bool> restartRequested { false };
    std::atomic<std::uint32_t> publishedKey { 0 };
    std::atomic<float> reductionDb { 0.0f };
    std::atomic<float> sungNote { -1.0f }, targetNote { -1.0f };
    std::atomic<int> lateGrains { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SignalPath)
};
