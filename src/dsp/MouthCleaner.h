#pragma once

#include "Ahead.h"
#include "Findings.h"
#include "VoiceAnalyzer.h"

#include <array>
#include <cstdint>
#include <vector>

/** Erases the small noises of the mouth: the click of a tongue, of lips
    that part, a drop of saliva.

    A click is a spike in the high part of the sound that stands alone: a
    few milliseconds long, well above everything around it. hear() finds
    them in the sound as it comes in, a tenth of a second after the fact,
    once it has seen what follows. Consonants are spikes too, and are left
    alone: what is followed by a note that starts is the beginning of a
    word or of a syllable, what comes right after the voice has stopped is
    the end of a word, and what comes in a row is a creaky voice, not a
    string of clicks.

    process() works on the sound later, and erases each click in place:
    under a sung note only the high part goes down for the length of the
    click, and the note stays whole; elsewhere everything does.

    The sound comes out getDelaySamples() after it went in (2 ms): taking
    the high part out without bending the rest needs a look a little
    further. Off, or with no click going by, it comes out bit for bit. */
class MouthCleaner
{
public:
    static constexpr int maxChannels = 2;

    struct Settings
    {
        bool on = true;
        bool listen = false; // hear only what is being removed
    };

    /** `foresightSamples`: how long after hear() a sample comes out of
        process(). process() must be handed each sample getDelaySamples()
        sooner than that. */
    void prepare (double sampleRate, int numChannels, int foresightSamples);
    void reset() noexcept;
    void setSettings (const Settings&) noexcept;

    /** 0 to 1; read by hear(). 0: nothing is taken for a click. */
    void setSensitivity (float sensitivity) noexcept;

    /** How long process() keeps the sound. */
    int getDelaySamples() const noexcept { return delaySamples; }

    /** Once per input sample, right after analyzer.push(). */
    void hear (float monoSample, const VoiceAnalyzer& analyzer) noexcept;

    /** One sample per channel in; out, the sample of getDelaySamples()
        ago, clicks erased. */
    void process (const float* input, float* output, int numChannels) noexcept;

    /** True while a click is being erased. */
    bool isErasing() const noexcept { return erasing; }

    /** Whoever wants to be told of every spike that a Sensibilité high
        enough takes for a click; nullptr: nobody. With somebody to tell,
        every spike is measured, whatever Sensibilité is - what is erased
        stays the same. Not while hear() runs. */
    void setFindings (CleanerFindings* newFindings) noexcept { findings = newFindings; }

    /** How long after an instant every spike that holds it has been told. */
    int getFindingsDelaySamples() const noexcept;

    /** What somebody who knows the sound already has to say about it,
        while it is still waiting: from `first` to `last` (input times),
        the clicks are those told with orderClick(), and what hear() found
        is left alone. Out of reach - not heard yet, or already given back -
        nothing happens. Not while hear() or process() runs. */
    void claim (std::int64_t first, std::int64_t last) noexcept;

    /** A click to erase, as CleanerFindings::mouthSpike tells of one: the
        first and the last sample erased in full, how much of them (0 to 1),
        and whether only the high part goes. */
    void orderClick (std::int64_t firstSample, std::int64_t lastSample, float amount, bool underVoice) noexcept;

private:
    /** Second-order filter keeping what lies above its frequency. */
    struct HighPass
    {
        void tune (double sampleRate, double frequencyHz) noexcept;
        void reset() noexcept { s1 = s2 = 0.0f; }

        float process (float x) noexcept
        {
            const float v3 = x - s2;
            const float v1 = a1 * s1 + a2 * v3;
            const float v2 = s2 + a2 * s1 + a3 * v3;
            s1 = 2.0f * v1 - s1;
            s2 = 2.0f * v2 - s2;
            return x - damping * v1 - v2;
        }

        float a1 = 0.0f, a2 = 0.0f, a3 = 0.0f, damping = 0.0f;
        float s1 = 0.0f, s2 = 0.0f;
    };

    /** A spike that some Sensibilité takes for a click, and what it is
        measured by. */
    struct Spike
    {
        std::int64_t first = 0, last = 0; // the slots it lasts
        float ratio = 0.0f;               // how far above its surroundings it stands
        bool sung = false;                // the voice is still there right after it
        std::int64_t sinceVoice = 0;      // samples from the voice last heard before it to its top
    };

    /** What was ordered for a sample. */
    struct Told
    {
        bool claimed = false;
        float everything = 0.0f, highOnly = 0.0f;
    };

    template <typename Raise>
    void spread (std::int64_t start, std::int64_t end, float amount, Raise&& raise) const noexcept;

    float slotAt (std::int64_t index) const noexcept;
    int slotsIn (double seconds) const noexcept;
    int longestSpikeAt (float sensitivityThen) const noexcept;
    bool measure (std::int64_t slot, const VoiceAnalyzer& analyzer, Spike& spike) const noexcept;
    bool takesForClick (const Spike& spike, float sensitivityThen) const noexcept;
    float leastSensitivityFor (const Spike& spike) const noexcept;
    void erase (Ahead& where, std::int64_t firstSlot, std::int64_t lastSlot, float amount) noexcept;

    double sampleRate = 48000.0;
    int foresight = 0, delaySamples = 0;
    Settings settings;
    float sensitivity = 0.5f; // of the sound heard now
    CleanerFindings* findings = nullptr;

    // Listening: the peaks of the high part, a few thousand a second
    HighPass highPass;
    float envelope = 0.0f, envelopeFall = 0.0f;
    int slotLength = 1, inSlot = 0;
    float slotPeak = 0.0f;
    std::vector<float> slots; // a power of two long
    std::vector<float> slotSensitivities; // Sensibilité when each slot was heard
    std::int64_t slotCount = 0;
    int hindsight = 0, localSlots = 1, guardSlots = 1, nearSlots = 1, farSlots = 1;
    int beforeSamples = 0, afterSamples = 0, edgeSamples = 1;
    int frameBefore = 0, frameAfterFirst = 0, frameAfterLast = 0, frameAround = 0, frameStep = 1;
    std::int64_t lastVoice = 0; // the latest instant with a held note, as far as hear() has looked

    // What hear() decided, by input time: how much to take off everything,
    // and how much off the high part only
    Ahead everything, highOnly;

    // What was ordered, by input time, and how much of the say it has now
    AheadOf<Told> told;
    float scanMix = 0.0f, scanStep = 1.0f;

    // Erasing
    std::array<std::vector<float>, maxChannels> kept; // each sample twice, to read a stretch in one go
    int keptLength = 1, keptPosition = 0;
    std::vector<float> lowTaps; // what is not the high part: a symmetric low-pass
    float onMix = 1.0f, onStep = 1.0f;
    float listenMix = 0.0f, listenStep = 1.0f;
    bool erasing = false;
};
