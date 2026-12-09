#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <cstdint>

namespace testing
{
/** A host that tells the plugin where it is in the song, or does not. */
struct FakeHost final : juce::AudioPlayHead
{
    std::int64_t position = 0; // of the first sample of the next block
    bool playing = false, givesPosition = true;

    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo info;
        info.setIsPlaying (playing);

        if (givesPosition)
            info.setTimeInSamples ((int64_t) position);

        return info;
    }
};
} // namespace testing
