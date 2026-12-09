#pragma once

#include "Fingerprint.h"

#include <juce_core/juce_core.h>

#include <array>
#include <cstdint>
#include <vector>

/** What the plugin keeps of a take it has listened to: where it was heard,
    what it sounded like there, and what the cleaners found in it. No sound
    is kept. */
namespace scan
{
inline constexpr int numSensitivities = 11; // Sensibilité at 0, 10, ... 100 %
inline constexpr double maxScanSeconds = 1800.0;
inline constexpr double shortestPassageSeconds = 0.5;

/** A mouth noise. Positions in samples from the start of its passage. */
struct Click
{
    std::int32_t first = 0, last = 0;  // the samples erased in full
    std::uint8_t amount = 0;           // how much of them goes, x 255
    std::uint8_t leastSensitivity = 0; // the lowest Sensibilité that takes it, in 1/250, rounded up; 1 at least
    bool underVoice = false;           // a note is being sung: only the high part goes

    bool operator== (const Click& other) const noexcept;
    bool operator!= (const Click& other) const noexcept { return ! (*this == other); }
};

/** A pop: how strong it is (x 255), every Passage::popInterval samples from `start`. */
struct Pop
{
    std::int32_t start = 0;
    std::vector<std::uint8_t> strengths;

    bool operator== (const Pop& other) const noexcept;
    bool operator!= (const Pop& other) const noexcept { return ! (*this == other); }
};

/** A stretch of steps where at least one Sensibilité finds a breath. For
    each step: how far under the singing and above the room it is (in
    half-decibels), and how much of a breath it is (x 255) for each of the
    eleven Sensibilités - between two of them, the weight is in between. */
struct Breath
{
    std::int32_t firstStep = 0;
    std::vector<std::uint8_t> underVoice, aboveRoom;
    std::array<std::vector<std::uint8_t>, numSensitivities> weight;

    bool operator== (const Breath& other) const noexcept;
    bool operator!= (const Breath& other) const noexcept { return ! (*this == other); }
};

/** A stretch of the song heard in one go. It starts on a cell. The middle
    of step `i` is firstStepMiddle + i * stepSamples samples from its start,
    and firstStepMiddle is less than a step. */
struct Passage
{
    std::int64_t firstCell = 0;
    std::vector<Cell> cells;
    std::int32_t stepSamples = 0, firstStepMiddle = 0, popInterval = 0;
    std::vector<Breath> breaths; // in order, apart
    std::vector<Click> clicks;
    std::vector<Pop> pops;

    // What is usually learnt on the way
    float voiceDb = 0.0f, roomDb = 0.0f, sibilantHz = 0.0f;
    bool voiceKnown = false;

    bool operator== (const Passage& other) const noexcept;
    bool operator!= (const Passage& other) const noexcept { return ! (*this == other); }
};

/** What the bytes of a passage hold. */
std::uint8_t packWeight (float zeroToOne) noexcept;
std::uint8_t packBreathDb (float decibels) noexcept;             // half-decibels, 0 to 127.5 dB
std::uint8_t packLeastSensitivity (float zeroToOne) noexcept;    // never under the Sensibilité it stands for
inline constexpr float breathDbStep = 0.5f;
inline constexpr float leastSensitivitySteps = 250.0f;

/** Whether so many cells make a passage worth keeping. */
bool isLongEnough (double sampleRate, std::int64_t numCells) noexcept;

//==============================================================================
enum class Kind { breath, click, pop };

/** A noise of the take, for the strip: where it is in the song, in samples,
    and what is needed to tell what the cleaners make of it.
    Breath: strength[i] is its largest weight at Sensibilité i; its levels
    are those of the step that stands highest above the room.
    Click: leastSensitivity. Pop: strength[0] is its greatest strength. */
struct Mark
{
    Kind kind = Kind::breath;
    std::int64_t start = 0, length = 0;
    std::array<std::uint8_t, numSensitivities> strength {};
    float underVoiceDb = 0.0f, aboveRoomDb = 0.0f; // how far under the singing, above the room: 0 or more
    std::uint8_t leastSensitivity = 0;
};

/** The cleaners' settings that decide what happens to a mark; 0 to 1. */
struct CleanerSettings
{
    bool popOn = true, breathOn = true, mouthOn = true;
    float popAmount = 0.0f, breathAmount = 0.0f, breathSensitivity = 0.0f, mouthSensitivity = 0.0f;
};

/** What its module takes off a mark where it is strongest, in dB; 0: it is left alone. */
float reductionDb (const Mark& mark, const CleanerSettings& settings) noexcept;

//==============================================================================
/** The scan of a take: passages in the order of the song, that do not
    overlap, all heard at the same sample rate. A scan never changes; a new
    passage makes a new scan. */
class Scan
{
public:
    /** Nothing scanned. */
    Scan() = default;

    /** Trusts what it is handed: passages in order, apart, that hold together. */
    Scan (double sampleRate, std::vector<Passage> sortedApart);

    double getSampleRate() const noexcept { return rate; }
    int getCellSamples() const noexcept { return cellLength; }
    bool isEmpty() const noexcept { return passages.empty(); }

    const std::vector<Passage>& getPassages() const noexcept { return passages; }

    /** In the order of the song. */
    const std::vector<Mark>& getMarks() const noexcept { return marks; }

    double getScannedSeconds() const noexcept { return scannedSeconds; }

    /** Where the first passage starts and the last one ends, in samples of
        the song; 0 and 0 when nothing is scanned. */
    std::int64_t getStart() const noexcept;
    std::int64_t getEnd() const noexcept;

    /** The cell scanned at this place of the song, if there is one. No
        allocation, no lock: the audio thread asks. */
    bool cellAt (std::int64_t cell, Cell& found) const noexcept;

    /** This scan with one more passage: what was known where it lies is
        replaced, the rest is kept - an older passage cut in two keeps what
        it knew on either side; a remainder too short to be a passage is
        dropped; a breath that is cut is shortened, a click or a pop that is
        cut is dropped. A scan made at another sample rate, or an empty one,
        gives way to the new passage alone. */
    Scan with (double sampleRate, Passage fresh) const;

    /** The scan as text, for the saved state; empty when nothing is
        scanned. Made once, with the scan. */
    const juce::String& toText() const noexcept { return text; }

    /** Reads what toText() wrote. Anything else - cut short, damaged,
        written by a later version, or that does not hold together - gives
        false and leaves `into` alone. */
    static bool fromText (const juce::String& text, Scan& into);

private:
    double rate = 0.0;
    int cellLength = 0;
    std::vector<Passage> passages;
    std::vector<Mark> marks;
    double scannedSeconds = 0.0;
    juce::String text;
};
} // namespace scan
