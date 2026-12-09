#include "scan/Fingerprint.h"
#include "support/AllocationGuard.h"
#include "support/Take.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <map>
#include <vector>

using namespace testing;

// The fingerprint: what the Scan mode keeps of a sound to know it again.

namespace
{
constexpr double sampleRate = 48000.0;

/** The aligned cells a reading gave, by rank. */
using Cells = std::map<std::int64_t, scan::Cell>;

/** Feeds `sound`, from one of its samples to another, to the fingerprinter
    as the song from `position` on, in blocks of these sizes one after the
    other. Keeps every aligned cell given. */
void feed (scan::Fingerprinter& fingerprinter, const juce::AudioBuffer<float>& sound, int from, int to,
           std::int64_t position, const std::vector<int>& blocks, Cells& cells)
{
    size_t next = 0;

    for (int done = from; done < to;)
    {
        const int size = juce::jmin (blocks[next++ % blocks.size()], to - done);
        const float* channels[2] = { sound.getReadPointer (0) + done,
                                     sound.getReadPointer (sound.getNumChannels() > 1 ? 1 : 0) + done };

        fingerprinter.push (channels, sound.getNumChannels(), size, position + (done - from),
                            [&] (std::int64_t subCell)
                            {
                                if (subCell % scan::subCellsPerCell == scan::subCellsPerCell - 1
                                    && fingerprinter.hasCellEndingAt (subCell))
                                    cells[subCell / scan::subCellsPerCell] = fingerprinter.cellEndingAt (subCell);
                            });
        done += size;
    }
}

/** The aligned cells of the sound heard from one of its samples on, each
    sample at its own place in the song. */
Cells cellsOf (const juce::AudioBuffer<float>& sound, int from = 0, const std::vector<int>& blocks = { 512 })
{
    scan::Fingerprinter fingerprinter;
    fingerprinter.prepare (sampleRate);

    Cells cells;
    feed (fingerprinter, sound, from, sound.getNumSamples(), from, blocks, cells);
    return cells;
}
} // namespace

TEST_CASE ("une cellule dure 10 ms aux fréquences usuelles", "[fingerprint]")
{
    CHECK (scan::cellSamples (44100.0) == 440);
    CHECK (scan::cellSamples (48000.0) == 480);
    CHECK (scan::cellSamples (88200.0) == 880);
    CHECK (scan::cellSamples (96000.0) == 960);
    CHECK (scan::cellSamples (176400.0) == 1760);
    CHECK (scan::cellSamples (192000.0) == 1920);

    CHECK (scan::subCellSamples (48000.0) * scan::subCellsPerCell == scan::cellSamples (48000.0));

    scan::Fingerprinter fingerprinter;
    fingerprinter.prepare (44100.0);
    CHECK (fingerprinter.getSubCellSamples() == 44);
    CHECK (fingerprinter.getCellSamples() == 440);
}

TEST_CASE ("le même son au même endroit donne les mêmes cellules, d'où qu'on parte et quels que soient les blocs",
           "[fingerprint]")
{
    const auto take = makeTake();
    const auto whole = cellsOf (take.sound);
    const auto late = cellsOf (take.sound, 123457, { 1, 37, 480, 2048, 0, 5 });

    // The sub-cell a reading starts in has no sample before its first one:
    // it does not count, and neither does the cell it is part of.
    REQUIRE_FALSE (whole.empty());
    CHECK (whole.begin()->first == 1);
    const std::int64_t lastRank = take.sound.getNumSamples() / scan::cellSamples (sampleRate) - 1;
    CHECK (whole.rbegin()->first == lastRank);
    CHECK ((std::int64_t) whole.size() == lastRank);

    REQUIRE_FALSE (late.empty());
    CHECK (late.begin()->first == 258);
    CHECK (late.rbegin()->first == lastRank);
    CHECK ((std::int64_t) late.size() == lastRank - 257);

    int different = 0;

    for (const auto& [rank, cell] : late)
    {
        const auto same = whole.find (rank);

        if (same == whole.end() || same->second != cell)
            ++different;
    }

    CHECK (different == 0);

    // The take is a voice in a room: its cells are not all alike.
    std::map<int, int> levels;

    for (const auto& [rank, cell] : whole)
        ++levels[cell.level];

    CHECK (levels.size() > 20);
}

TEST_CASE ("6 dB de plus : le niveau monte de 15 crans, la pente ne bouge pas", "[fingerprint]")
{
    const auto take = makeTake();
    auto louder = take.sound;
    louder.applyGain (2.0f);

    const auto before = cellsOf (take.sound), after = cellsOf (louder);
    REQUIRE (before.size() == after.size());

    int compared = 0, wrongLevel = 0, wrongTilt = 0;

    for (const auto& [rank, cell] : before)
    {
        if (cell.level == 0)
            continue;

        const auto& other = after.at (rank);
        ++compared;
        wrongLevel += std::abs ((int) other.level - (int) cell.level - 15) > 1 ? 1 : 0;
        wrongTilt += std::abs ((int) other.tilt - (int) cell.tilt) > 1 ? 1 : 0;
    }

    CHECK (compared > 900);
    CHECK (wrongLevel == 0);
    CHECK (wrongTilt == 0);
}

TEST_CASE ("les octets d'une cellule disent des décibels", "[fingerprint]")
{
    // A sine at -20 dB RMS: 1 kHz at 48 kHz.
    const int length = scan::cellSamples (sampleRate);
    const double amplitude = juce::Decibels::decibelsToGain (-20.0) * std::sqrt (2.0);
    const double step = juce::MathConstants<double>::twoPi * 1000.0 / sampleRate;
    double energy = 0.0, difference = 0.0, previous = amplitude * std::sin (-step);

    for (int i = 0; i < length; ++i)
    {
        const double x = amplitude * std::sin (step * i);
        energy += x * x;
        difference += (x - previous) * (x - previous);
        previous = x;
    }

    const auto cell = scan::packCell (energy, difference, length);
    CHECK (std::abs (scan::levelDbOf (cell) - -20.0f) <= 0.2f);

    // The difference of a sine of frequency f is a sine 2 sin (pi f / rate) times as large.
    const float tiltDb = (float) (20.0 * std::log10 (2.0 * std::sin (step * 0.5)));
    CHECK (std::abs (scan::tiltDbOf (cell) - tiltDb) <= 0.13f);

    // Silence, and what cannot be a sound at all.
    CHECK (scan::packCell (0.0, 0.0, length) == scan::Cell {});
    CHECK (scan::levelDbOf (scan::Cell {}) < -150.0f);
    CHECK (scan::packCell (std::numeric_limits<double>::quiet_NaN(), 1.0, length) == scan::Cell {});
    CHECK (scan::packCell (std::numeric_limits<double>::infinity(), 1.0, length) == scan::Cell {});
    CHECK (scan::packCell (1.0, 1.0, 0) == scan::Cell {});

    // Under -96 dB it is silence; just above, the first step.
    const double under = std::pow (10.0, -97.0 / 10.0) * length, above = std::pow (10.0, -95.9 / 10.0) * length;
    CHECK (scan::packCell (under, under, length).level == 0);
    CHECK (scan::packCell (under, under, length).tilt == 0);
    CHECK (scan::packCell (above, above, length).level == 1);

    // The loudest and the brightest there can be stay within a byte.
    CHECK (scan::packCell (1.0e6 * length, 4.0e6 * length, length).level == 255);
    CHECK (scan::packCell (1.0 * length, 4.0 * length, length).tilt >= 250);
    CHECK (scan::packCell (1.0 * length, 1.0e-12 * length, length).tilt == 0);
}

TEST_CASE ("un silence numérique : niveau 0", "[fingerprint]")
{
    juce::AudioBuffer<float> silence (1, 48000);
    silence.clear();

    const auto cells = cellsOf (silence);
    REQUIRE (cells.size() == 99);

    for (const auto& [rank, cell] : cells)
    {
        INFO ("cellule " << rank);
        CHECK (cell == scan::Cell {});
    }
}

TEST_CASE ("une position négative ne donne rien", "[fingerprint]")
{
    const auto take = makeTake();
    scan::Fingerprinter fingerprinter;
    fingerprinter.prepare (sampleRate);

    Cells cells;
    feed (fingerprinter, take.sound, 0, 48000, -100000, { 480 }, cells);
    CHECK (cells.empty());
    CHECK (fingerprinter.getRunLength() == 0);

    // A count-in that runs into the song: the song starts from nothing at
    // the first block the host places at or after zero.
    cells.clear();
    feed (fingerprinter, take.sound, 0, 48000, -240, { 480 }, cells);
    REQUIRE_FALSE (cells.empty());
    CHECK (cells.begin()->first == 1);

    Cells fromZero;
    scan::Fingerprinter other;
    other.prepare (sampleRate);
    juce::AudioBuffer<float> shifted (1, 48000);
    shifted.clear();
    shifted.copyFrom (0, 0, take.sound, 0, 240, 48000 - 240);
    feed (other, shifted, 0, 48000 - 240, 0, { 512 }, fromZero);

    // The first block (240 samples before zero) gave nothing; what follows is
    // the sound from its sample 480 on, at position 240.
    for (const auto& [rank, cell] : cells)
    {
        INFO ("cellule " << rank);
        REQUIRE (fromZero.count (rank) == 1);
        CHECK (fromZero.at (rank) == cell);
    }
}

TEST_CASE ("un saut de position : aucune cellule à cheval", "[fingerprint]")
{
    const auto take = makeTake();
    const auto whole = cellsOf (take.sound);

    scan::Fingerprinter fingerprinter;
    fingerprinter.prepare (sampleRate);

    // One second from the start, then, without a stop, one second from 50 000.
    Cells cells;
    feed (fingerprinter, take.sound, 0, 48000, 0, { 512 }, cells);
    CHECK (fingerprinter.getRunLength() == 999);
    feed (fingerprinter, take.sound, 50000, 98000, 50000, { 512 }, cells);

    for (std::int64_t rank = 1; rank < 100; ++rank)
        CHECK (cells.count (rank) == 1);

    // 50 000 falls in sub-cell 1041: the first whole one after the jump is
    // 1042, the first aligned cell made of whole ones is 105.
    for (std::int64_t rank = 100; rank <= 104; ++rank)
    {
        INFO ("cellule " << rank);
        CHECK (cells.count (rank) == 0);
        CHECK_FALSE (fingerprinter.hasCellEndingAt (rank * 10 + 9));
    }

    for (std::int64_t rank = 105; rank < 98000 / 480; ++rank)
    {
        INFO ("cellule " << rank);
        REQUIRE (cells.count (rank) == 1);
        CHECK (cells.at (rank) == whole.at (rank));
    }

    // Back to the start: what was heard before the jump no longer counts.
    cells.clear();
    feed (fingerprinter, take.sound, 0, 4800, 0, { 512 }, cells);
    CHECK (fingerprinter.getRunLength() == 99);
    CHECK (cells.size() == 9);
    CHECK_FALSE (fingerprinter.hasCellEndingAt (1999));
}

TEST_CASE ("une cellule peut finir à n'importe quelle milliseconde", "[fingerprint]")
{
    const auto take = makeTake();
    const int sub = scan::subCellSamples (sampleRate);

    // The same sound, 5 ms later in the song.
    scan::Fingerprinter early, late;
    early.prepare (sampleRate);
    late.prepare (sampleRate);
    Cells unused;
    feed (early, take.sound, 0, 96000, 0, { 480 }, unused);
    feed (late, take.sound, 0, 96000, 5 * sub, { 480 }, unused);

    int compared = 0;

    for (std::int64_t last = 1500; last < 1990; ++last)
    {
        INFO ("sous-cellule " << last);
        REQUIRE (early.hasCellEndingAt (last));
        REQUIRE (late.hasCellEndingAt (last + 5));
        CHECK (early.cellEndingAt (last) == late.cellEndingAt (last + 5));
        ++compared;
    }

    CHECK (compared == 490);

    // Only the last 1024 sub-cells are kept, and none that is not heard yet.
    CHECK (early.hasCellEndingAt (1999));
    CHECK_FALSE (early.hasCellEndingAt (2000));
    CHECK (early.hasCellEndingAt (1999 - 1023 + 9));
    CHECK_FALSE (early.hasCellEndingAt (1999 - 1023 + 8));
    CHECK (early.cellEndingAt (2000) == scan::Cell {});
}

TEST_CASE ("stéréo : la moyenne des deux canaux", "[fingerprint]")
{
    const auto take = makeTake();
    juce::AudioBuffer<float> stereo (2, take.sound.getNumSamples());
    stereo.copyFrom (0, 0, take.sound, 0, 0, take.sound.getNumSamples());
    stereo.copyFrom (1, 0, take.sound, 0, 0, take.sound.getNumSamples());

    // Two channels alike are the mono sound.
    const auto mono = cellsOf (take.sound);
    CHECK (cellsOf (stereo) == mono);

    // One channel silent: half the sound, 6 dB under.
    stereo.clear (1, 0, stereo.getNumSamples());
    const auto half = cellsOf (stereo);
    REQUIRE (half.size() == mono.size());
    int compared = 0, wrong = 0;

    for (const auto& [rank, cell] : mono)
        if (cell.level > 20)
        {
            ++compared;
            wrong += std::abs ((int) cell.level - (int) half.at (rank).level - 15) > 1 ? 1 : 0;
        }

    CHECK (compared > 500);
    CHECK (wrong == 0);
}

TEST_CASE ("l'empreinte : aucune allocation", "[fingerprint]")
{
    const auto take = makeTake();
    scan::Fingerprinter fingerprinter;
    fingerprinter.prepare (sampleRate);

    const float* channels[1] = { take.sound.getReadPointer (0) };
    int cells = 0;
    long allocations = 0;

    {
        const AllocationGuard guard;

        for (int done = 0; done + 480 <= 96000; done += 480)
        {
            channels[0] = take.sound.getReadPointer (0) + done;
            fingerprinter.push (channels, 1, 480, done, [&] (std::int64_t subCell)
            {
                if (fingerprinter.hasCellEndingAt (subCell))
                    cells += fingerprinter.cellEndingAt (subCell).level > 0 ? 1 : 0;
            });
        }

        fingerprinter.reset();
        allocations = guard.getCount();
    }

    CHECK (allocations == 0);
    CHECK (cells > 1000);
}
