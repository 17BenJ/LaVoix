#pragma once

#include <cstdint>

/** What somebody who already knows the sound tells the cleaners to do with
    it: the Scan mode, which heard the take before.

    Called from the audio thread, between two blocks, about sound that is
    still waiting inside the plugin: nothing here may wait, lock or ask for
    memory. Times are counted in input samples since the cleaners were last
    reset, as CleanerFindings counts them. An order about a sample not
    heard yet, or already played, is ignored. Nothing changes as long as
    nobody gives any order. */
class CleanerOrders
{
public:
    virtual ~CleanerOrders() = default;

    /** From `first` to `last`, the cleaners do what they are told and
        nothing they found themselves. */
    virtual void claim (std::int64_t first, std::int64_t last) noexcept = 0;

    /** The pop going by at `time` is this strong (0 to 1). `inFull`: all of
        it goes, whatever Quantité says - unless it says 0. */
    virtual void pop (std::int64_t time, float strength, bool inFull) noexcept = 0;

    /** A mouth noise to erase, as CleanerFindings::mouthSpike tells of one. */
    virtual void click (std::int64_t firstSample, std::int64_t lastSample, float amount, bool underVoice) noexcept = 0;

    /** How much of a breath the sample at `time` is (0 to 1), its level
        next to the singing's (dB, negative: quieter) and above the room's.
        `inFull`: down to the room, whatever Quantité says - unless it says 0. */
    virtual void breath (std::int64_t time, float weight, float underVoiceDb, float aboveRoomDb, bool inFull) noexcept = 0;

    /** Where this voice hisses, for an analysis that has not learnt it yet. */
    virtual void voiceHisses (float sibilantHz) noexcept = 0;
};
