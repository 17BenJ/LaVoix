#pragma once

#include "FakeHost.h"
#include "PluginProcessor.h"
#include "dsp/SignalPath.h"
#include "scan/Capture.h"
#include "scan/Fingerprint.h"
#include "scan/Recognizer.h"
#include "scan/Scan.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <cmath>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

/** Benches for the Scan mode: a song played to the capture as a host would
    play it, without the plugin around it and without a thread; then the
    plugin itself, played by a host that says where it is in the song. */
namespace testing
{
/** A stretch of the song the host plays, in samples: [from, to[. */
struct Play
{
    std::int64_t from = 0, to = 0;
};

/** What the capture is told of the path it listens to. */
inline scan::CaptureFormat captureFormatFor (double sampleRate)
{
    SignalPath path;
    path.prepare (sampleRate, 1);

    scan::CaptureFormat format;
    format.sampleRate = sampleRate;
    format.stepSamples = path.getBreathStepSamples();
    format.foresightSamples = path.getForesightSamples();
    format.popInterval = path.getPopInterval();
    format.findingsDelay = path.getFindingsDelaySamples();
    return format;
}

/** The path, the fingerprint and the capture, wired as the plugin wires
    them. The queue is emptied by hand. */
struct ScanRig
{
    explicit ScanRig (double sampleRate = 48000.0, int queueCapacity = 1 << 16)
        : format (captureFormatFor (sampleRate)), queue (queueCapacity), recorder (queue), builder (format)
    {
        path.prepare (sampleRate, 1);
        path.setFindings (&recorder);
        fingerprinter.prepare (sampleRate);
        recorder.prepare (format);
        block.reserve (1 << 16);
    }

    /** One block as the host hands it: `song[position, position + numSamples[`,
        silence beyond the song or when the host does not play. What the
        host plays is captured. */
    void feed (const juce::AudioBuffer<float>& song, std::int64_t position, int numSamples, bool hostPlays, bool drainAfter = true)
    {
        block.assign ((size_t) numSamples, 0.0f);

        if (hostPlays)
            for (int i = 0; i < numSamples; ++i)
                if (position + i >= 0 && position + i < song.getNumSamples())
                    block[(size_t) i] = song.getSample (0, (int) (position + i));

        work (position, numSamples, hostPlays);

        if (drainAfter)
            drain();
    }

    /** What the audio thread does with a block that lies in `block`. */
    void work (std::int64_t position, int numSamples, bool hostPlays) noexcept
    {
        recorder.block (path.getInputTime(), numSamples, position, hostPlays, path.getSibilantFrequencyHz(), generation);

        if (hostPlays)
        {
            const float* heard[1] = { block.data() };

            fingerprinter.push (heard, 1, numSamples, position, [this] (std::int64_t subCell)
            {
                if (subCell % scan::subCellsPerCell == scan::subCellsPerCell - 1 && fingerprinter.hasCellEndingAt (subCell))
                    recorder.cell (subCell / scan::subCellsPerCell, fingerprinter.cellEndingAt (subCell));
            });
        }
        else
        {
            fingerprinter.reset();
        }

        float* channel[1] = { block.data() };
        path.process (channel, 1, numSamples, settings);
    }

    /** Hands the builder what waits in the queue. */
    void drain()
    {
        scan::Event events[256];

        for (;;)
        {
            const int count = queue.pop (events, 256);

            if (count == 0)
                break;

            for (int i = 0; i < count; ++i)
                builder.push (events[i]);
        }

        collect();
    }

    /** Nothing more will come: what is open is finished as it stands. */
    void flush()
    {
        drain();
        builder.flush();
        collect();
    }

    void collect()
    {
        for (auto& done : builder.takeFinished())
            finished.push_back (std::move (done));
    }

    scan::CaptureFormat format;
    SignalPath path;
    scan::Fingerprinter fingerprinter;
    scan::EventQueue queue;
    scan::Recorder recorder;
    scan::TakeBuilder builder;
    std::vector<scan::Finished> finished;
    std::uint32_t generation = 0;

    SignalPath::Settings settings;
    std::vector<float> block;
};

/** What a song gives once scanned. */
struct BenchScan
{
    scan::CaptureFormat format;
    scan::Scan scan;
    std::vector<scan::Passage> passages; // as they came out, before they were merged
};

/** Plays stretches of a song to a ScanRig, one after the other, each at its
    own positions. Between two of them the host stops for 0.3 s (silence,
    nothing captured) if `hostStopsBetween`; otherwise it jumps, as a loop
    does. At the end the host goes on running, stopped, for 0.3 s if
    `hostKeepsRunningAfter`; otherwise nothing more comes. The passages are
    merged into the scan in the order they come out. */
inline BenchScan scanSong (const juce::AudioBuffer<float>& song, const std::vector<Play>& plays,
                           bool hostStopsBetween = true, bool hostKeepsRunningAfter = true,
                           double sampleRate = 48000.0, const std::vector<int>& blocks = { 512 },
                           int queueCapacity = 1 << 16)
{
    ScanRig rig (sampleRate, queueCapacity);
    size_t turn = 0;

    const auto nextBlock = [&] { return blocks[turn++ % blocks.size()]; };

    const auto stopped = [&] (double seconds)
    {
        for (auto left = (std::int64_t) std::llround (seconds * sampleRate); left > 0;)
        {
            const int length = (int) juce::jmin ((std::int64_t) nextBlock(), left);
            rig.feed (song, 0, length, false);
            left -= length;
        }
    };

    for (size_t i = 0; i < plays.size(); ++i)
    {
        if (i > 0 && hostStopsBetween)
            stopped (0.3);

        for (std::int64_t position = plays[i].from; position < plays[i].to;)
        {
            const int length = (int) juce::jmin ((std::int64_t) nextBlock(), plays[i].to - position);
            rig.feed (song, position, length, true);
            position += length;
        }
    }

    if (hostKeepsRunningAfter)
        stopped (0.3);

    rig.flush();

    BenchScan result;
    result.format = rig.format;

    for (const auto& done : rig.finished)
    {
        result.passages.push_back (done.passage);
        result.scan = result.scan.with (sampleRate, done.passage);
    }

    return result;
}

/** The mark of this kind that starts closest to `seconds`, if one does within `withinSeconds`. */
inline const scan::Mark* markNear (const scan::Scan& scanned, scan::Kind kind, double seconds, double withinSeconds)
{
    const scan::Mark* closest = nullptr;
    double distance = withinSeconds;

    for (const auto& mark : scanned.getMarks())
    {
        const double away = std::abs ((double) mark.start / scanned.getSampleRate() - seconds);

        if (mark.kind == kind && away <= distance)
        {
            closest = &mark;
            distance = away;
        }
    }

    return closest;
}

//==============================================================================
/** A scan that holds nothing but the cells of `song[from, to[`, heard at
    those positions: one passage, or none if not one cell is whole. */
inline scan::Scan fingerprintOnly (const juce::AudioBuffer<float>& song, std::int64_t from, std::int64_t to,
                                   double sampleRate = 48000.0)
{
    scan::Fingerprinter fingerprinter;
    fingerprinter.prepare (sampleRate);

    std::vector<float> heard ((size_t) juce::jmax (std::int64_t (0), to - from), 0.0f);

    for (std::int64_t i = from; i < to; ++i)
        if (i >= 0 && i < song.getNumSamples())
            heard[(size_t) (i - from)] = song.getSample (0, (int) i);

    scan::Passage passage;
    passage.stepSamples = (std::int32_t) std::lround (0.002 * sampleRate);
    passage.popInterval = (std::int32_t) std::lround (0.001 * sampleRate);
    const float* channel[1] = { heard.data() };

    fingerprinter.push (channel, 1, (int) heard.size(), from, [&] (std::int64_t subCell)
    {
        if (subCell % scan::subCellsPerCell != scan::subCellsPerCell - 1 || ! fingerprinter.hasCellEndingAt (subCell))
            return;

        if (passage.cells.empty())
            passage.firstCell = subCell / scan::subCellsPerCell;

        passage.cells.push_back (fingerprinter.cellEndingAt (subCell));
    });

    return passage.cells.empty() ? scan::Scan() : scan::Scan (sampleRate, { passage });
}

/** What a Recognizer said of a song. */
struct Heard
{
    int recognised = 0, changed = 0, outside = 0;
    std::vector<std::pair<std::int64_t, scan::Verdict>> cells; // in the order the verdicts fell
    bool shiftKnown = false;
    int shiftSamples = 0;

    /** Of the cells that were scanned, how many were recognised: 0 to 1. */
    double share() const { return recognised + changed > 0 ? (double) recognised / (double) (recognised + changed) : 0.0; }
};

/** Plays stretches of a song to a Recognizer, each at its own positions;
    between two, a jump: a new reading. */
inline Heard recognise (const scan::Scan& scanned, const juce::AudioBuffer<float>& song, const std::vector<Play>& plays,
                        double sampleRate = 48000.0, const std::vector<int>& blocks = { 512 })
{
    scan::Fingerprinter fingerprinter;
    fingerprinter.prepare (sampleRate);
    scan::Recognizer recognizer;
    recognizer.prepare (sampleRate);

    Heard heard;
    std::vector<float> block;
    size_t turn = 0;

    const auto note = [&heard] (scan::Recognizer::Judged judged)
    {
        if (judged.verdict == scan::Verdict::none)
            return;

        heard.recognised += judged.verdict == scan::Verdict::recognised ? 1 : 0;
        heard.changed += judged.verdict == scan::Verdict::changed ? 1 : 0;
        heard.outside += judged.verdict == scan::Verdict::outside ? 1 : 0;
        heard.cells.emplace_back (judged.cell, judged.verdict);
    };

    // A reading that ends: its last cells are judged with what they had.
    const auto finish = [&]
    {
        scan::Recognizer::Judged last[scan::Recognizer::lookAheadCells];
        const int count = recognizer.finish (last);

        for (int i = 0; i < count; ++i)
            note (last[i]);
    };

    for (const auto& play : plays)
    {
        finish();
        recognizer.reset();

        for (std::int64_t position = play.from; position < play.to;)
        {
            const int length = (int) juce::jmin ((std::int64_t) blocks[turn++ % blocks.size()], play.to - position);
            block.assign ((size_t) length, 0.0f);

            for (int i = 0; i < length; ++i)
                if (position + i >= 0 && position + i < song.getNumSamples())
                    block[(size_t) i] = song.getSample (0, (int) (position + i));

            const float* channel[1] = { block.data() };

            fingerprinter.push (channel, 1, length, position, [&] (std::int64_t subCell)
            {
                note (recognizer.push (fingerprinter, subCell, scanned));
            });

            position += length;
        }
    }

    finish();
    heard.shiftKnown = recognizer.isShiftKnown();
    heard.shiftSamples = recognizer.getShiftSamples();
    return heard;
}
//==============================================================================
/** The song `samples` later (earlier if negative); silence where nothing comes from. */
inline juce::AudioBuffer<float> moved (const juce::AudioBuffer<float>& song, int samples)
{
    juce::AudioBuffer<float> result (1, song.getNumSamples());
    result.clear();

    for (int i = 0; i < song.getNumSamples(); ++i)
        if (i - samples >= 0 && i - samples < song.getNumSamples())
            result.setSample (0, i, song.getSample (0, i - samples));

    return result;
}

/** What the plugin gives out for `song[stretch.from, stretch.to[`, which the
    host plays at those very positions: silence where the song has nothing.
    The host is left playing. `beforeBlock (index)` is called before each
    block is handed over. */
inline juce::AudioBuffer<float> play (LaVoixProcessor& processor, FakeHost& host, const juce::AudioBuffer<float>& song,
                                      Play stretch, const std::vector<int>& blocks = { 512 },
                                      const std::function<void (int)>& beforeBlock = nullptr)
{
    const int outputs = processor.getTotalNumOutputChannels();
    const int channels = juce::jmax (processor.getTotalNumInputChannels(), outputs);

    juce::AudioBuffer<float> output (outputs, (int) juce::jmax (std::int64_t (0), stretch.to - stretch.from));
    juce::AudioBuffer<float> block;
    juce::MidiBuffer midi;
    processor.setPlayHead (&host);
    host.playing = true;
    size_t turn = 0;

    for (std::int64_t position = stretch.from; position < stretch.to;)
    {
        const int length = (int) juce::jmin ((std::int64_t) blocks[turn % blocks.size()], stretch.to - position);
        block.setSize (channels, length, false, false, true);
        block.clear();

        for (int i = 0; i < length; ++i)
            if (position + i >= 0 && position + i < song.getNumSamples())
                for (int ch = 0; ch < channels; ++ch)
                    block.setSample (ch, i, song.getSample (0, (int) (position + i)));

        host.position = position;

        if (beforeBlock != nullptr)
            beforeBlock ((int) turn);

        processor.processBlock (block, midi);

        for (int ch = 0; ch < outputs; ++ch)
            output.copyFrom (ch, (int) (position - stretch.from), block, ch, 0, length);

        position += length;
        ++turn;
    }

    host.position = stretch.to;
    return output;
}

/** What the plugin gives out when the host plays `song[loop.from, loop.to[`
    `turns` times in a row, then goes straight on to `until`. A host that
    splits its blocks where the song loops hands a short one there. One that
    does not (FakeHost::splitsAtLoop) lets the loop fall inside a block: the
    end of the loop, then its beginning, and all it says is where the block
    starts. */
inline juce::AudioBuffer<float> playLoop (LaVoixProcessor& processor, FakeHost& host, const juce::AudioBuffer<float>& song,
                                          Play loop, int turns, std::int64_t until, const std::vector<int>& blocks = { 512 },
                                          const std::function<void (int)>& beforeBlock = nullptr)
{
    const int outputs = processor.getTotalNumOutputChannels();
    const int channels = juce::jmax (processor.getTotalNumInputChannels(), outputs);
    const std::int64_t total = (loop.to - loop.from) * turns + juce::jmax (std::int64_t (0), until - loop.to);

    juce::AudioBuffer<float> output (outputs, (int) total);
    juce::AudioBuffer<float> block;
    juce::MidiBuffer midi;
    processor.setPlayHead (&host);
    host.playing = true;

    std::int64_t position = loop.from;
    int jumpsLeft = turns - 1;
    size_t turn = 0;

    for (std::int64_t done = 0; done < total;)
    {
        auto length = juce::jmin ((std::int64_t) blocks[turn % blocks.size()], total - done);

        if (host.splitsAtLoop && jumpsLeft > 0)
            length = juce::jmin (length, loop.to - position);

        block.setSize (channels, (int) length, false, false, true);
        block.clear();
        host.position = position;

        for (int i = 0; i < (int) length; ++i)
        {
            if (position >= 0 && position < song.getNumSamples())
                for (int ch = 0; ch < channels; ++ch)
                    block.setSample (ch, i, song.getSample (0, (int) position));

            if (++position == loop.to && jumpsLeft > 0)
            {
                position = loop.from;
                --jumpsLeft;
            }
        }

        if (beforeBlock != nullptr)
            beforeBlock ((int) turn);

        processor.processBlock (block, midi);

        for (int ch = 0; ch < outputs; ++ch)
            output.copyFrom (ch, (int) done, block, ch, 0, (int) length);

        done += length;
        ++turn;
    }

    host.position = position;
    return output;
}

/** The song as a host that loops hands it over: `song[loop.from, loop.to[`
    `turns` times in a row, then straight on to `until`. */
inline juce::AudioBuffer<float> looped (const juce::AudioBuffer<float>& song, Play loop, int turns, std::int64_t until)
{
    const std::int64_t length = loop.to - loop.from;
    const std::int64_t total = length * turns + juce::jmax (std::int64_t (0), until - loop.to);
    juce::AudioBuffer<float> stream (1, (int) total);
    stream.clear();

    for (std::int64_t i = 0; i < total; ++i)
    {
        const std::int64_t position = i < length * turns ? loop.from + i % length : loop.to + (i - length * turns);

        if (position >= 0 && position < song.getNumSamples())
            stream.setSample (0, (int) i, song.getSample (0, (int) position));
    }

    return stream;
}

/** The host stopped, where it is: the plugin is handed silence. What
    comes out meanwhile is returned. */
inline juce::AudioBuffer<float> idle (LaVoixProcessor& processor, FakeHost& host, double seconds)
{
    const int outputs = processor.getTotalNumOutputChannels();
    const int channels = juce::jmax (processor.getTotalNumInputChannels(), outputs);
    const auto total = (std::int64_t) std::llround (seconds * processor.getSampleRate());
    const int numBlocks = (int) ((total + 511) / 512);

    juce::AudioBuffer<float> output (outputs, numBlocks * 512);
    juce::AudioBuffer<float> block (channels, 512);
    juce::MidiBuffer midi;
    processor.setPlayHead (&host);
    host.playing = false;

    for (int i = 0; i < numBlocks; ++i)
    {
        block.clear();
        processor.processBlock (block, midi);

        for (int ch = 0; ch < outputs; ++ch)
            output.copyFrom (ch, i * 512, block, ch, 0, 512);
    }

    return output;
}

/** Scan mode, Scanner, the host plays the stretch and stops; then the time
    it takes for the passage to be in the scan. False if that took too long. */
inline bool scanWithPlugin (LaVoixProcessor& processor, FakeHost& host, const juce::AudioBuffer<float>& song, Play stretch)
{
    processor.setMode (LaVoixProcessor::Mode::scan);
    processor.getScanEngine().setArmed (true);
    play (processor, host, song, stretch);
    idle (processor, host, 0.3);
    return processor.getScanEngine().waitForDigestion (20000);
}
} // namespace testing
