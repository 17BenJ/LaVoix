#pragma once

#include "dsp/Orders.h"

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
} // namespace testing
