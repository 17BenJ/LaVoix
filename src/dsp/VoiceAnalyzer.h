#pragma once

#include "Decimator.h"
#include "PitchDetector.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

/** What the analysis heard in 40 ms of voice. */
struct VoiceFrame
{
    float frequencyHz = 0.0f; // the sung note; 0 when none was found
    float clarity = 0.0f;     // 0 to 1: how clearly the sound repeats
    float levelDb = -120.0f;
    bool voiced = false;      // a held note, as opposed to a consonant, a breath or silence
    bool pitched = false;     // the same, however low the take was recorded: for who compares levels by itself
};

/** Listens to the voice once, for everyone.

    The de-esser, the autotune and (later) the harmonies all need to know
    what the voice is doing; this class works it out from the mono sum of
    the input and hands the same answers to all of them:

    - several hundred times a second, a VoiceFrame: note, clarity, level;
    - the low part of the signal at a reduced rate, in which the cycles of
      the voice can be found one by one;
    - for every sample, how much it sounds like an "s".

    Time is counted in input samples since prepare() or reset(). */
class VoiceAnalyzer
{
public:
    static constexpr float voicedClarity = 0.6f;
    static constexpr float voicedLevelDb = -60.0f;
    static constexpr float pitchedLevelDb = -100.0f; // under this, a pitch cannot be told from the arithmetic's own noise

    /** How far back a VoiceView can go, in frames (half a second). */
    static constexpr int maxViewFrames = 192;

    void prepare (double sampleRate);
    void reset() noexcept;

    /** Takes the next input sample. Its input time is the number of samples
        pushed before it. */
    void push (float monoSample) noexcept;

    /** Samples pushed since prepare() or reset(): the input time of the next one. */
    std::int64_t getSampleCount() const noexcept { return sampleCount; }

    //==========================================================================
    /** Input samples between two frames. */
    int getFrameInterval() const noexcept { return frameInterval; }

    /** The input time at the centre of the newest frame; negative until
        there is one. A frame is about the 40 ms around its centre, so it
        appears a little more than 20 ms after that instant. */
    std::int64_t getNewestFrameTime() const noexcept { return newestFrameTime (frameCount); }

    /** Frames produced since prepare() or reset(). */
    std::int64_t getFrameCount() const noexcept { return frameCount; }

    /** The frame centred closest to an input time. The last 64 are kept;
        asking outside them gives the oldest or the newest. */
    VoiceFrame getFrameAt (std::int64_t inputTime) const noexcept { return frameAt (inputTime, 0); }

    //==========================================================================
    /** One sample of the reduced-rate signal is kept out of this many. */
    int getDecimation() const noexcept { return decimation; }

    /** Index i of the reduced-rate signal is the instant i × getDecimation()
        of the input: the delay of the filter is already taken out. */
    std::int64_t getNewestDecimatedIndex() const noexcept { return decimatedCount - 1 - filterDelay; }

    /** How many input samples after an instant the reduced-rate signal
        reaches it, at most. */
    int getDecimatedWait() const noexcept { return (filterDelay + 2) * decimation; }

    /** The reduced-rate signal (below about 4.5 kHz, rumble removed).
        0 outside the 4096 newest samples. */
    float getDecimated (std::int64_t index) const noexcept { return decimatedAt (index, 0); }

    //==========================================================================
    /** 0 to 1: how much the sample just pushed belongs to a sibilant.
        A hiss that lasts is the background, not a consonant: after a few
        seconds of it alone, this is 0. */
    float getSibilance() const noexcept { return sibilance; }

    /** Where this voice's sibilants sit, 4 to 10 kHz; 6.5 kHz until some
        have been heard. */
    float getSibilantFrequencyHz() const noexcept { return sibilantHz; }

    /** Where this voice was heard to hiss before. Taken only as long as
        the analysis has learnt nothing of its own about it; it goes on
        learning from there. */
    void suggestSibilantFrequencyHz (float frequencyHz) noexcept;

private:
    friend class VoiceView;

    struct Biquad
    {
        void setHighPass (double sampleRate, double frequencyHz, double q) noexcept;
        void reset() noexcept { z1 = z2 = 0.0f; }

        float process (float x) noexcept
        {
            const float y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }

        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
        float z1 = 0.0f, z2 = 0.0f;
    };

    // What can be asked for, and what is kept so that a VoiceView can still
    // answer as the analysis did maxViewFrames ago.
    static constexpr int visibleDecimated = 4096;
    static constexpr int visibleFrames = 64;
    static constexpr int frameMemory = 256; // a power of two, visibleFrames + maxViewFrames
    static constexpr int filterDelay = 6;   // of the decimator, in reduced-rate samples
    static constexpr float defaultSibilantHz = 6500.0f;

    void analyseFrame() noexcept;
    VoiceFrame frameAt (std::int64_t inputTime, int framesAgo) const noexcept;
    float decimatedAt (std::int64_t index, int decimatedAgo) const noexcept;
    void followSibilance (float sample) noexcept;
    std::int64_t frameTime (std::int64_t frameIndex) const noexcept;
    std::int64_t newestFrameTime (std::int64_t count) const noexcept;

    double sampleRate = 0.0;
    std::int64_t sampleCount = 0;

    // Reduced-rate signal
    Decimator decimator;
    int decimation = 1;
    Biquad rumbleFilter;
    std::vector<float> decimated; // a power of two long
    std::int64_t decimatedMask = 0;
    std::int64_t decimatedCount = 0;

    // Frames
    PitchDetector detector;
    int windowSize = 0;
    int frameHop = 0;      // reduced-rate samples between two frames
    int frameInterval = 0; // the same in input samples
    int untilNextFrame = 0;
    std::vector<float> window;
    std::array<VoiceFrame, frameMemory> frames;
    std::int64_t frameCount = 0;

    // Sibilance
    bool sibilanceAvailable = false;
    Biquad hissFilterA, hissFilterB;
    float envelopeCoefficient = 0.0f, levelRelease = 0.0f, crossingDecay = 0.0f;
    float hissEnergy = 0.0f, totalEnergy = 0.0f, voiceLevel = 0.0f;
    float steadyCoefficient = 0.0f, floorRise = 1.0f;
    float steadyHiss = 0.0f, hissFloor = 0.0f; // the hiss that is always there
    float lastHiss = 0.0f;
    int persistence = 0, persistenceSamples = 1;
    float crossings = 0.0f, crossingTime = 0.0f;
    float sibilance = 0.0f;
    float sibilantHz = defaultSibilantHz;
    bool sibilantLearnt = false; // by listening, since reset()
};

//==============================================================================
/** The analysis as it was `samplesAgo` ago: what it had heard by then, and
    nothing of what it has heard since.

    The sound waits inside the plugin before it is worked on. Whoever works
    on it at the end of the wait counts time from the moment the sound gets
    there, `samplesAgo` behind the analyzer, and reads the analysis through
    this: it sees exactly what it would see without the wait.

    `samplesAgo` is a whole number of frames, at most
    VoiceAnalyzer::maxViewFrames. Made anew wherever it is needed: it only
    holds on to the analyzer, which must have been prepared. */
class VoiceView
{
public:
    VoiceView (const VoiceAnalyzer& analyzerToRead, int samplesAgo = 0) noexcept; // implicit on purpose

    int getFrameInterval() const noexcept { return analyzer.getFrameInterval(); }
    std::int64_t getNewestFrameTime() const noexcept;
    std::int64_t getFrameCount() const noexcept { return std::max ((std::int64_t) 0, analyzer.frameCount - framesAgo); }
    VoiceFrame getFrameAt (std::int64_t inputTime) const noexcept { return analyzer.frameAt (inputTime, framesAgo); }

    int getDecimation() const noexcept { return analyzer.getDecimation(); }
    std::int64_t getNewestDecimatedIndex() const noexcept;
    int getDecimatedWait() const noexcept { return analyzer.getDecimatedWait(); }
    float getDecimated (std::int64_t index) const noexcept { return analyzer.decimatedAt (index, decimatedAgo); }

private:
    const VoiceAnalyzer& analyzer;
    int framesAgo = 0, decimatedAgo = 0;
};
