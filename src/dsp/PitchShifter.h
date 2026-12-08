#pragma once

#include "VoiceAnalyzer.h"

#include <array>
#include <cstdint>
#include <vector>

/** Moves the pitch of the voice without changing its timbre or its length.

    A sung note is a string of nearly identical cycles, one per pulse of the
    vocal cords. The shifter finds them one by one, cuts a short grain of
    sound around each, and lays the grains down again closer together (the
    note goes up) or further apart (it goes down). Each grain keeps the
    resonances of the mouth, so the voice stays the same voice.

    Where there is no note (consonants, breaths, silence) the grains are
    laid down exactly where they were taken: the sound comes out untouched.

    Everything is counted in input time, the rank of a sample since
    prepare() or reset(); the analysis must be reset at the same moment. */
class PitchShifter
{
public:
    static constexpr int maxChannels = 2;
    static constexpr float minFormantRatio = 0.5f, maxFormantRatio = 2.0f;

    /** Told about every cycle of the voice, in order; answers with the pitch
        ratio to apply to it (1 = unchanged, 2 = an octave up). */
    class CycleListener
    {
    public:
        virtual ~CycleListener() = default;

        /** `voiced`: the cycle belongs to a sung note, at `midiNote`;
            otherwise the answer is ignored. `seconds`: how long it lasts. */
        virtual float cycleFound (bool voiced, float midiNote, float seconds) noexcept = 0;
    };

    /** `inputDelaySamples`: how late the sound reaches process() compared
        with the analysis. `latencySamples`: how late the sound leaves. */
    void prepare (double sampleRate, int numChannels, int inputDelaySamples, int latencySamples);
    void reset() noexcept;

    /** nullptr: every cycle is left where it is. */
    void setListener (CycleListener* listenerToUse) noexcept { listener = listenerToUse; }

    /** 1: the timbre as sung; 2: an octave brighter; 0.5: an octave darker.
        Taken by each grain as it is laid down. Only sung notes change. */
    void setFormantRatio (float ratio) noexcept;

    /** Once per input sample, right after analyzer.push().
        input: the sample of input time (now - inputDelaySamples);
        shifted and dry: the samples of input time (now - latencySamples). */
    void process (const VoiceView& voice, const float* input, float* shifted, float* dry,
                  int numChannels) noexcept;

    /** Grains that could not be laid down in time since prepare(). The
        latency is chosen so that this never happens: it must stay at 0. */
    int getLateGrainCount() const noexcept { return lateGrains; }

private:
    /** Where a cycle of the voice starts. */
    struct Mark
    {
        double position = 0.0; // input time
        double moved = 0.0;    // how far it was moved, to sit on the pulse, from one cycle after the mark before
        double ratio = 1.0;    // asked for the cycle that starts here
        bool voiced = false;   // that cycle belongs to a note
    };

    /** What is known about the cycle after the newest mark. */
    struct Pending
    {
        bool known = false;  // the analysis has been asked
        bool voiced = false; // it announced a note there
        int lagLow = 0, lagHigh = 0; // where the next cycle is looked for, in reduced-rate samples
        int window = 0;              // how much sound is compared
        int energyHalf = 0;
        double leastEnergy = 0.0;    // of that sound, for it to be a cycle of the voice
        std::int64_t base = 0;       // the first reduced-rate sample needed: half a window before the mark
        int length = 0;              // how much of the reduced-rate signal is needed, from there
    };

    static constexpr int numMarks = 64; // a power of two
    static constexpr int kernelTaps = 16;
    static constexpr int kernelPhases = 128;

    Mark& mark (std::int64_t index) noexcept { return marks[(size_t) (index & (numMarks - 1))]; }

    bool findNextMark (const VoiceView& voice) noexcept;
    void lookUpCycle (const VoiceView& voice, double from) noexcept;
    bool followCycle (const VoiceView& voice, double from, double& cycleSamples, double& next) noexcept;
    bool placeNextGrain() noexcept;
    void placePlainGrain (double position, double left, double right) noexcept;
    void placeStretchedGrain (double position, double left, double right, double stretch) noexcept;

    double rate = 0.0;
    int channels = 1, inputDelay = 0, latency = 0;
    double unvoicedStep = 0.0; // between two marks where there is no note
    double maxSpacing = 0.0;   // between two marks at most, for the latency to be enough
    double formant = 1.0;      // how many times shorter the grains of a note are laid down
    double formantRoom = 0.0;  // how early a grain may start before its spot, whenever the analysis answers

    // Sound, by input time
    std::array<std::vector<float>, maxChannels> inputRing, outputRing;
    std::int64_t ringMask = 0;
    std::int64_t now = -1;

    // Reading between two samples
    std::vector<float> kernel; // kernelPhases × kernelTaps

    // Cycles found
    std::array<Mark, numMarks> marks;
    std::int64_t newestMark = 1;
    Pending pending;
    std::vector<float> scratch;
    std::vector<double> correlation;

    // Grains laid down
    std::int64_t currentMark = 1; // the last mark at or before `synthesis`
    double synthesis = 0.0;       // where the next grain goes

    CycleListener* listener = nullptr;
    int lateGrains = 0;
};
