#pragma once

#include "AntiPop.h"
#include "BreathControl.h"
#include "DeEsser.h"
#include "MouthCleaner.h"
#include "Orders.h"
#include "PitchCorrector.h"
#include "PitchHistory.h"
#include "PitchShifter.h"
#include "Timeline.h"
#include "VoiceAnalyzer.h"
#include "VoiceStack.h"
#include "music/KeyDetector.h"
#include "music/Scales.h"

#include <array>
#include <atomic>
#include <vector>

/** Everything the voice goes through, in order: the analysis that listens
    to it, a wait, the three cleaners (pops, mouth noises, breaths), the
    de-esser, then the pitch engine: the autotune, the formant, and the
    extra voices of the harmonies and of the doubler.

    The analysis hears the sound as it comes in, and so do the cleaners:
    that is where they find what they are after. The sound itself then
    waits getForesightSamples() before anything is done to it, so that what
    works on it knows what comes next: a cleaner has made up its mind about
    a noise before the first sample of it comes out of the wait. The
    de-esser and the autotune stand at the end of the wait and count time
    from there: they read the analysis as it was when their sound came in.
    Everything works with the settings as they were when its sound came in:
    a knob turned now acts on the sound that comes in now.

    Whatever is switched on, the sound comes out getLatencySamples() late,
    and with everything switched off it comes out exactly as it went in. */
class SignalPath final : private PitchShifter::CycleListener,
                         private CleanerOrders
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

        // The three cleaners. All off: a path left alone is the de-esser
        // and the autotune, as before there were any.
        bool popOn = false, popListen = false;
        float popAmount = 0.5f; // 0..1
        bool mouthOn = false, mouthListen = false;
        float mouthSensitivity = 0.5f; // 0..1
        bool breathOn = false, breathListen = false;
        float breathAmount = 0.4f, breathSensitivity = 0.5f; // 0..1

        // The effects that follow the voice. All off: nothing is added and
        // the voice itself is what it was without them, bit for bit.
        VoiceStack::Settings voices;   // harmonies and doubler
        bool formantOn = false;
        float formantSemitones = 0.0f; // -12..12

        bool operator== (const Settings& other) const noexcept;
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

    /** How long the sound waits before the de-esser and the autotune: a
        whole number of analysis frames. */
    int getForesightSamples() const noexcept { return foresight; }

    //==========================================================================
    // For the window; any thread.

    /** The strongest reduction the de-esser applied since the last call, in dB. */
    float readDeEsserReductionDb() noexcept { return reductionDb.exchange (0.0f, std::memory_order_relaxed); }

    /** The same for the anti-pop and for the breaths. */
    float readPopReductionDb() noexcept { return popReductionDb.exchange (0.0f, std::memory_order_relaxed); }
    float readBreathReductionDb() noexcept { return breathReductionDb.exchange (0.0f, std::memory_order_relaxed); }

    /** Whether a mouth noise was being erased since the last call. */
    bool readMouthClick() noexcept { return mouthClick.exchange (false, std::memory_order_relaxed); }

    /** The scale heard so far. */
    KeyDetector::Estimate getKeyEstimate() const noexcept;

    /** The note being sung, as a MIDI note number with decimals; -1 outside singing. */
    float getSungNote() const noexcept { return sungNote.load (std::memory_order_relaxed); }

    /** The note the autotune is aiming for; -1 when it is off or outside singing. */
    float getTargetNote() const noexcept { return targetNote.load (std::memory_order_relaxed); }

    PitchHistory& getPitchHistory() noexcept { return history; }

    /** See PitchShifter::getLateGrainCount(): must stay at 0. */
    int getLateGrainCount() const noexcept { return lateGrains.load (std::memory_order_relaxed); }

    //==========================================================================
    // For whoever keeps what the cleaners find: the Scan mode.

    /** Who the three cleaners tell what they find, from process(), whatever
        their switches say; nullptr: nobody. Telling changes nothing to the
        sound. Not while process() runs. */
    void setFindings (CleanerFindings* findings) noexcept;

    /** The length of a step of the breath control, and how often the
        anti-pop tells a pop's strength, in samples. */
    int getBreathStepSamples() const noexcept { return breaths.getStepSamples(); }
    int getPopInterval() const noexcept { return antiPop.getPopInterval(); }

    /** How long after an instant everything the cleaners have to say about
        it has been said. */
    int getFindingsDelaySamples() const noexcept;

    /** Where the hiss of this voice lies, as far as the analysis knows.
        Audio thread. */
    float getSibilantFrequencyHz() const noexcept { return analyzer.getSibilantFrequencyHz(); }

    /** Input time: samples taken in since prepare() or reset(), which is
        what the cleaners' findings are dated with. Audio thread. */
    std::int64_t getInputTime() const noexcept { return clock; }

    /** Where to tell the cleaners what to do with sound that is still
        waiting, by input time. Audio thread, between two process(). */
    CleanerOrders& getOrders() noexcept { return *this; }

private:
    static constexpr double tuneFadeSeconds = 0.02;

    /** A line of sound, or of anything else there is one of per sample,
        that gives back what it was given `length` samples earlier. */
    struct Wait
    {
        void prepare (int length, float fill = 0.0f);
        void reset() noexcept;

        float exchange (float newest) noexcept
        {
            if (line.empty())
                return newest;

            const float oldest = line[position];
            line[position] = newest;
            position = position + 1 == line.size() ? 0 : position + 1;
            return oldest;
        }

        std::vector<float> line;
        size_t position = 0;
        float emptyValue = 0.0f;
    };

    void claim (std::int64_t first, std::int64_t last) noexcept override;
    void pop (std::int64_t time, float strength, bool inFull) noexcept override;
    void click (std::int64_t firstSample, std::int64_t lastSample, float amount, bool underVoice) noexcept override;
    void breath (std::int64_t time, float weight, float underVoiceDb, float aboveRoomDb, bool inFull) noexcept override;
    void voiceHisses (float sibilantHz) noexcept override;

    float cycleFound (bool voiced, float midiNote, float seconds) noexcept override;
    void extraRatiosFor (bool voiced, float midiNote, float leadRatio, float* ratios) noexcept override;
    void steerEngine() noexcept;
    void apply (const Settings& settings) noexcept;
    void hearFrame (const VoiceView& voice) noexcept;
    void forgetKey() noexcept;
    void publishKey (const KeyDetector::Estimate& estimate) noexcept;
    void chooseScale() noexcept;

    double rate = 0.0;
    int channels = 0;
    int latency = 0;
    int foresight = 0;  // the wait before the de-esser and the autotune
    int mouthDelay = 0; // the part of it that the sound spends inside the mouth cleaner
    int tail = 0;       // what is left to wait after them to make `latency`

    // Input time: samples taken in since prepare() or reset().
    std::int64_t clock = 0;

    VoiceAnalyzer analyzer;
    std::array<Wait, PitchShifter::maxChannels> soundWait, tailWait;
    Wait sibilanceWait, sibilantHzWait;
    Timeline<Settings> settingsThen;
    bool settingsKnown = false;

    // Listening as the sound comes in, working on it as it leaves the wait
    AntiPop antiPop;
    MouthCleaner mouth;
    BreathControl breaths;
    bool cleanersSettled = false; // false: start on the switches' positions, without a fade

    // At the end of the wait
    DeEsser deEsser;
    PitchShifter shifter;
    PitchCorrector corrector;
    VoiceStack stack;
    KeyDetector keyDetector;
    PitchHistory history;

    // Settings of the sound being worked on
    PitchCorrector::Settings correction;
    bool tuneOn = true, locked = false;
    scales::Mask lockedMask = scales::allNotes;
    float mixTarget = 1.0f;

    // Audio thread state
    std::int64_t framesHeard = 0;
    KeyDetector::Estimate key;
    float tuneMix = 1.0f, tuneFadeStep = 0.0f; // how much of what comes out is the engine's sound
    bool tuneMixSettled = false; // false: start on the switch's position, without a fade

    // The formant keeps the voice in the engine as the autotune does. With
    // it, the correction is no longer faded in and out between two sounds:
    // the voice itself gets a share of it, and the timbre slides.
    bool formantOn = false;
    float formantTarget = 0.0f, formantNow = 0.0f, formantStep = 0.0f; // semitones
    float leadShare = 1.0f;       // of the correction, for the voice itself
    float tuneShare = 1.0f;       // of the correction, for the extra voices: the autotune's switch, faded
    float cycleCorrection = 0.0f; // what the corrector answered for the cycle just found, in semitones
    int engineHold = 0;           // samples before the engine may be heard again
    int pointInterval = 1, untilNextPoint = 1;

    // What the other threads may read or ask
    std::atomic<bool> restartRequested { false };
    std::atomic<std::uint32_t> publishedKey { 0 };
    std::atomic<float> reductionDb { 0.0f }, popReductionDb { 0.0f }, breathReductionDb { 0.0f };
    std::atomic<bool> mouthClick { false };
    std::atomic<float> sungNote { -1.0f }, targetNote { -1.0f };
    std::atomic<int> lateGrains { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SignalPath)
};
