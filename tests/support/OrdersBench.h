#pragma once

#include "dsp/Orders.h"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace testing
{
/** Keeps every order it is given, in the order they came. */
struct ToldOrders final : CleanerOrders
{
    struct Claim
    {
        std::int64_t first, last;
    };

    struct Pop
    {
        std::int64_t time;
        float strength;
        bool inFull;
    };

    struct Click
    {
        std::int64_t first, last;
        float amount;
        bool underVoice;
    };

    struct Breath
    {
        std::int64_t time;
        float weight, underVoiceDb, aboveRoomDb;
        bool inFull;
    };

    ToldOrders()
    {
        claims.reserve (100000);
        pops.reserve (1000000);
        clicks.reserve (10000);
        breaths.reserve (2000000);
        hisses.reserve (1000);
    }

    void claim (std::int64_t first, std::int64_t last) noexcept override { claims.push_back ({ first, last }); }
    void pop (std::int64_t time, float strength, bool inFull) noexcept override { pops.push_back ({ time, strength, inFull }); }

    void click (std::int64_t first, std::int64_t last, float amount, bool underVoice) noexcept override
    {
        clicks.push_back ({ first, last, amount, underVoice });
    }

    void breath (std::int64_t time, float weight, float underVoiceDb, float aboveRoomDb, bool inFull) noexcept override
    {
        breaths.push_back ({ time, weight, underVoiceDb, aboveRoomDb, inFull });
    }

    void voiceHisses (float sibilantHz) noexcept override { hisses.push_back (sibilantHz); }

    void clear()
    {
        claims.clear();
        pops.clear();
        clicks.clear();
        breaths.clear();
        hisses.clear();
    }

    std::vector<Claim> claims;
    std::vector<Pop> pops;
    std::vector<Click> clicks;
    std::vector<Breath> breaths;
    std::vector<float> hisses;
};

/** Hands every order on to the cleaners, and counts them on the way. It
    allocates nothing. */
struct CountedOrders final : CleanerOrders
{
    void claim (std::int64_t first, std::int64_t last) noexcept override
    {
        ++claims;
        claimed += last - first + 1;
        firstClaimed = claims == 1 ? first : std::min (firstClaimed, first);
        lastClaimed = claims == 1 ? last : std::max (lastClaimed, last);

        if (onwards != nullptr)
            onwards->claim (first, last);
    }

    void pop (std::int64_t time, float strength, bool inFull) noexcept override
    {
        ++pops;

        if (onwards != nullptr)
            onwards->pop (time, strength, inFull);
    }

    void click (std::int64_t first, std::int64_t last, float amount, bool underVoice) noexcept override
    {
        ++clicks;

        if (onwards != nullptr)
            onwards->click (first, last, amount, underVoice);
    }

    void breath (std::int64_t time, float weight, float underVoiceDb, float aboveRoomDb, bool inFull) noexcept override
    {
        ++breaths;

        if (onwards != nullptr)
            onwards->breath (time, weight, underVoiceDb, aboveRoomDb, inFull);
    }

    void voiceHisses (float sibilantHz) noexcept override
    {
        ++hisses;
        lastHissHz = sibilantHz;

        if (onwards != nullptr)
            onwards->voiceHisses (sibilantHz);
    }

    void forget() noexcept
    {
        claims = pops = clicks = breaths = hisses = 0;
        claimed = firstClaimed = lastClaimed = 0;
        lastHissHz = 0.0f;
    }

    bool saidNothing() const noexcept { return claims + pops + clicks + breaths + hisses == 0; }

    CleanerOrders* onwards = nullptr;
    std::int64_t claims = 0, pops = 0, clicks = 0, breaths = 0, hisses = 0;
    std::int64_t claimed = 0;                       // samples, all claims together
    std::int64_t firstClaimed = 0, lastClaimed = 0; // input times
    float lastHissHz = 0.0f;
};
} // namespace testing
