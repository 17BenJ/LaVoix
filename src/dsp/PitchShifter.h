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
    static constexpr int maxExtraVoices = 5;
    static constexpr double maxExtraDelaySeconds = 0.030;
    static constexpr float minExtraRatio = 0.45f, maxExtraRatio = 2.25f;

    /** One more voice made of the same grains. */
    struct ExtraVoice
    {
        float left = 0.0f, right = 0.0f; // its gain on each side; both 0: silent, and free
        float delaySeconds = 0.0f;       // how much later than the voice itself it comes out
        bool notesOnly = true;           // false: consonants, breaths and all
    };

    /** Told about every cycle of the voice, in order; answers with the pitch
        ratio to apply to it (1 = unchanged, 2 = an octave up). */
    class CycleListener
    {
    public:
        virtual ~CycleListener() = default;

        /** `voiced`: the cycle belongs to a sung note, at `midiNote`;
            otherwise the answer is ignored. `seconds`: how long it lasts. */
        virtual float cycleFound (bool voiced, float midiNote, float seconds) noexcept = 0;

        /** Right after cycleFound(), for the same cycle: the pitch ratio of
            each extra voice. `ratios` holds maxExtraVoices of them, each
            already set to `leadRatio`, the one kept for the voice itself. */
        virtual void extraRatiosFor (bool /*voiced*/, float /*midiNote*/, float /*leadRatio*/, float* /*ratios*/) noexcept {}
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

    /** Sets one of the extra voices: the same cycles as the voice itself, at
        the ratios the listener gives it, made of the two channels mixed.
        Taken by each grain as it is laid down; a voice that was silent
        starts where the voice itself is. */
    void setExtraVoice (int index, const ExtraVoice& voice) noexcept;

    /** What that extra voice is set to; a silent one for an index there is none of. */
    ExtraVoice getExtraVoice (int index) const noexcept
    {
        return index >= 0 && index < maxExtraVoices ? extraVoices[(size_t) index] : ExtraVoice();
    }

    /** Once per input sample, right after analyzer.push().
        input: the sample of input time (now - inputDelaySamples);
        shifted and dry: the samples of input time (now - latencySamples);
        extra: the extra voices at that same time, left then right (nullptr:
        not wanted). */
    void process (const VoiceView& voice, const float* input, float* shifted, float* dry, float* extra,
                  int numChannels) noexcept;

    void process (const VoiceView& voice, const float* input, float* shifted, float* dry, int numChannels) noexcept
    {
        process (voice, input, shifted, dry, nullptr, numChannels);
    }

    /** Puts the grains of the voice itself back on their marks, and forgets
        what was asked of the cycles found so far: from there on, at a ratio
        of 1, what is laid down adds up to the sound itself again. The grain
        that follows does not join the ones before: to be called while the
        shifted sound is not listened to, and listened to again only after
        getLeadSamplesPending(). */
    void returnLeadToItsMarks() noexcept;

    /** How many samples, counting the one process() has just given, still
        hold something of the grains the voice itself has laid down so far:
        what comes out after them was all decided since. At most the latency
        and one cycle of the voice. */
    int getLeadSamplesPending() const noexcept
    {
        const std::int64_t ahead = leadFrontier - (now - latency);
        return ahead > 0 ? (int) ahead : 0;
    }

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
        float extraRatio[maxExtraVoices] = { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f }; // asked for each extra voice
    };

    /** Where one voice is in laying its grains down. */
    struct Singer
    {
        std::int64_t currentMark = 1; // the last mark at or before `synthesis`
        double synthesis = 0.0;       // where the next grain goes
        std::int64_t lastLaid = 0;    // the mark of the last grain laid down
    };

    /** One way a grain takes: read in a ring of sound, added to a ring of output. */
    struct Route
    {
        const float* from = nullptr;
        float* to = nullptr;
        float gain = 1.0f;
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
    bool placeNextGrain (Singer& singer, int extraIndex) noexcept;
    void placePlainGrain (double spot, std::int64_t later, double position, double left, double right,
                          const Route* routes, int numRoutes) noexcept;
    void placeStretchedGrain (double spot, std::int64_t later, double position, double left, double right,
                              double stretch, const Route* routes, int numRoutes) noexcept;
    std::int64_t oldestMarkInUse() const noexcept;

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
    Singer lead;
    std::int64_t leadFrontier = 0; // the first sample none of the voice's own grains has reached yet

    // The extra voices
    std::array<ExtraVoice, maxExtraVoices> extraVoices;
    std::array<Singer, maxExtraVoices> extraSingers;
    std::array<std::int64_t, maxExtraVoices> extraLater {}; // their delays, in samples
    std::array<bool, maxExtraVoices> extraSinging {};
    std::vector<float> monoRing;                            // the two channels mixed, by input time
    std::array<std::vector<float>, 2> extraRing;            // left and right

    CycleListener* listener = nullptr;
    int lateGrains = 0;
};
