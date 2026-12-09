#include "Scan.h"

#include "dsp/AntiPop.h"
#include "dsp/BreathJudge.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace scan
{
namespace
{
constexpr float clickReductionDb = 30.0f; // what the mouth cleaner takes off a click (97 %)

// The saved text: Base64 of a header - "LVSC", the format's number, the size
// of what follows once unpacked, its size as packed, a check of the
// unpacked bytes - then those bytes, packed. The header stays out of the
// packing so that a later format, or a text cut short, is told at once.
constexpr char magic[4] = { 'L', 'V', 'S', 'C' };
constexpr int formatNumber = 1;
constexpr size_t headerSize = 4 + 2 + 4 + 4 + 4;
constexpr size_t largestUnpacked = 64u << 20;
constexpr double lowestRate = 8000.0, highestRate = 768000.0;
constexpr std::int64_t furthestCell = std::int64_t (1) << 40;

std::int64_t floorDivide (std::int64_t value, std::int64_t by) noexcept
{
    return value >= 0 ? value / by : -((-value + by - 1) / by);
}

std::int64_t ceilDivide (std::int64_t value, std::int64_t by) noexcept
{
    return -floorDivide (-value, by);
}

std::uint32_t checkOf (const void* data, size_t size) noexcept
{
    const auto* bytes = static_cast<const std::uint8_t*> (data);
    std::uint32_t check = 2166136261u;

    for (size_t i = 0; i < size; ++i)
        check = (check ^ bytes[i]) * 16777619u;

    return check;
}

//==============================================================================
// Bytes that follow one another closely - levels, weights that ramp - are
// written as the difference with the one before: they pack much smaller.
void writeBytes (juce::OutputStream& out, const std::vector<std::uint8_t>& bytes, size_t count)
{
    std::uint8_t previous = 0;

    for (size_t i = 0; i < count; ++i)
    {
        const std::uint8_t value = i < bytes.size() ? bytes[i] : (std::uint8_t) 0;
        out.writeByte ((char) (std::uint8_t) (value - previous));
        previous = value;
    }
}

void writePassage (juce::OutputStream& out, const Passage& passage)
{
    out.writeInt64 (passage.firstCell);
    out.writeInt ((int) passage.cells.size());

    std::uint8_t previous = 0;

    for (const auto& cell : passage.cells)
    {
        out.writeByte ((char) (std::uint8_t) (cell.level - previous));
        previous = cell.level;
    }

    previous = 0;

    for (const auto& cell : passage.cells)
    {
        out.writeByte ((char) (std::uint8_t) (cell.tilt - previous));
        previous = cell.tilt;
    }

    out.writeInt (passage.stepSamples);
    out.writeInt (passage.firstStepMiddle);
    out.writeInt (passage.popInterval);
    out.writeFloat (passage.voiceDb);
    out.writeFloat (passage.roomDb);
    out.writeFloat (passage.sibilantHz);
    out.writeByte (passage.voiceKnown ? 1 : 0);

    out.writeInt ((int) passage.breaths.size());

    for (const auto& breath : passage.breaths)
    {
        const size_t steps = breath.underVoice.size();
        out.writeInt (breath.firstStep);
        out.writeInt ((int) steps);
        writeBytes (out, breath.underVoice, steps);
        writeBytes (out, breath.aboveRoom, steps);

        for (const auto& weights : breath.weight)
            writeBytes (out, weights, steps);
    }

    out.writeInt ((int) passage.clicks.size());

    for (const auto& click : passage.clicks)
    {
        out.writeInt (click.first);
        out.writeInt (click.last);
        out.writeByte ((char) click.amount);
        out.writeByte ((char) click.leastSensitivity);
        out.writeByte (click.underVoice ? 1 : 0);
    }

    out.writeInt ((int) passage.pops.size());

    for (const auto& pop : passage.pops)
    {
        out.writeInt (pop.start);
        out.writeInt ((int) pop.strengths.size());
        writeBytes (out, pop.strengths, pop.strengths.size());
    }
}

juce::String textOf (double rate, const std::vector<Passage>& passages)
{
    juce::MemoryOutputStream unpacked;
    unpacked.writeDouble (rate);
    unpacked.writeInt ((int) passages.size());

    for (const auto& passage : passages)
        writePassage (unpacked, passage);

    juce::MemoryOutputStream packed;

    {
        juce::GZIPCompressorOutputStream packer (packed, 9);
        packer.write (unpacked.getData(), unpacked.getDataSize());
    }

    juce::MemoryOutputStream whole;
    whole.write (magic, sizeof (magic));
    whole.writeShort ((short) formatNumber);
    whole.writeInt ((int) unpacked.getDataSize());
    whole.writeInt ((int) packed.getDataSize());
    whole.writeInt ((int) checkOf (unpacked.getData(), unpacked.getDataSize()));
    whole.write (packed.getData(), packed.getDataSize());

    return juce::Base64::toBase64 (whole.getData(), whole.getDataSize());
}

//==============================================================================
/** Reads what was written, and never past the end: once something is
    missing, everything read is nothing and `ok` says so. */
struct Reader
{
    const std::uint8_t* data = nullptr;
    size_t left = 0;
    bool ok = true;

    bool take (void* into, size_t size) noexcept
    {
        if (! ok || left < size)
        {
            ok = false;
            std::memset (into, 0, size);
            return false;
        }

        std::memcpy (into, data, size);
        data += size;
        left -= size;
        return true;
    }

    std::uint8_t byte() noexcept
    {
        std::uint8_t value = 0;
        take (&value, 1);
        return value;
    }

    std::uint16_t short16() noexcept
    {
        std::uint8_t bytes[2];
        take (bytes, 2);
        return juce::ByteOrder::littleEndianShort (bytes);
    }

    std::uint32_t int32() noexcept
    {
        std::uint8_t bytes[4];
        take (bytes, 4);
        return juce::ByteOrder::littleEndianInt (bytes);
    }

    std::int64_t int64() noexcept
    {
        std::uint8_t bytes[8];
        take (bytes, 8);
        return (std::int64_t) juce::ByteOrder::littleEndianInt64 (bytes);
    }

    float float32() noexcept
    {
        const std::uint32_t bits = int32();
        float value = 0.0f;
        std::memcpy (&value, &bits, sizeof (value));
        return value;
    }

    double float64() noexcept
    {
        const auto bits = (std::uint64_t) int64();
        double value = 0.0;
        std::memcpy (&value, &bits, sizeof (value));
        return value;
    }

    /** `count` bytes written by writeBytes(). The count is checked against
        what is left before anything is set aside for them. */
    bool bytes (std::vector<std::uint8_t>& into, std::uint32_t count)
    {
        if (! ok || left < count)
        {
            ok = false;
            return false;
        }

        into.resize (count);
        std::uint8_t previous = 0;

        for (std::uint32_t i = 0; i < count; ++i)
        {
            previous = (std::uint8_t) (previous + data[i]);
            into[i] = previous;
        }

        data += count;
        left -= count;
        return true;
    }

    /** Whether `count` things of `size` bytes at least can still follow. */
    bool canHold (std::uint32_t count, size_t size) noexcept
    {
        if (ok && (std::uint64_t) count * size > left)
            ok = false;

        return ok;
    }
};

bool readPassage (Reader& in, Passage& passage)
{
    passage.firstCell = in.int64();
    const std::uint32_t numCells = in.int32();

    if (! in.canHold (numCells, 2))
        return false;

    std::vector<std::uint8_t> levels, tilts;

    if (! in.bytes (levels, numCells) || ! in.bytes (tilts, numCells))
        return false;

    passage.cells.resize (numCells);

    for (std::uint32_t i = 0; i < numCells; ++i)
        passage.cells[i] = { levels[i], tilts[i] };

    passage.stepSamples = (std::int32_t) in.int32();
    passage.firstStepMiddle = (std::int32_t) in.int32();
    passage.popInterval = (std::int32_t) in.int32();
    passage.voiceDb = in.float32();
    passage.roomDb = in.float32();
    passage.sibilantHz = in.float32();
    const std::uint8_t voiceKnown = in.byte();
    passage.voiceKnown = voiceKnown == 1;

    if (voiceKnown > 1)
        return false;

    const std::uint32_t numBreaths = in.int32();

    if (! in.canHold (numBreaths, 8))
        return false;

    passage.breaths.resize (numBreaths);

    for (auto& breath : passage.breaths)
    {
        breath.firstStep = (std::int32_t) in.int32();
        const std::uint32_t steps = in.int32();

        if (! in.canHold (steps, 2 + numSensitivities)
            || ! in.bytes (breath.underVoice, steps) || ! in.bytes (breath.aboveRoom, steps))
            return false;

        for (auto& weights : breath.weight)
            if (! in.bytes (weights, steps))
                return false;
    }

    const std::uint32_t numClicks = in.int32();

    if (! in.canHold (numClicks, 11))
        return false;

    passage.clicks.resize (numClicks);

    for (auto& click : passage.clicks)
    {
        click.first = (std::int32_t) in.int32();
        click.last = (std::int32_t) in.int32();
        click.amount = in.byte();
        click.leastSensitivity = in.byte();
        const std::uint8_t underVoice = in.byte();
        click.underVoice = underVoice == 1;

        if (underVoice > 1)
            return false;
    }

    const std::uint32_t numPops = in.int32();

    if (! in.canHold (numPops, 8))
        return false;

    passage.pops.resize (numPops);

    for (auto& pop : passage.pops)
    {
        pop.start = (std::int32_t) in.int32();
        const std::uint32_t count = in.int32();

        if (! in.bytes (pop.strengths, count))
            return false;
    }

    return in.ok;
}

/** Whether passages read from a text are what a scan may hold: in order,
    apart, and everything in each of them inside it. */
bool holdTogether (double rate, const std::vector<Passage>& passages) noexcept
{
    if (! (rate >= lowestRate && rate <= highestRate))
        return false;

    const std::int64_t cellLength = cellSamples (rate);
    std::int64_t freeFrom = 0;

    for (const auto& passage : passages)
    {
        const auto numCells = (std::int64_t) passage.cells.size();

        if (passage.firstCell < freeFrom || passage.firstCell > furthestCell || numCells < 1
            || numCells * cellLength > std::numeric_limits<std::int32_t>::max())
            return false;

        freeFrom = passage.firstCell + numCells;
        const std::int64_t length = numCells * cellLength;
        const std::int64_t step = passage.stepSamples, interval = passage.popInterval;

        if (step < 1 || interval < 1 || passage.firstStepMiddle < 0 || passage.firstStepMiddle >= step
            || ! std::isfinite (passage.voiceDb) || ! std::isfinite (passage.roomDb) || ! std::isfinite (passage.sibilantHz))
            return false;

        std::int64_t freeStep = 0;

        for (const auto& breath : passage.breaths)
        {
            const auto steps = (std::int64_t) breath.underVoice.size();
            const std::int64_t start = passage.firstStepMiddle + breath.firstStep * step - step / 2;

            if (steps < 1 || breath.firstStep < freeStep || start < 0 || start + steps * step > length
                || breath.aboveRoom.size() != breath.underVoice.size())
                return false;

            for (const auto& weights : breath.weight)
                if (weights.size() != breath.underVoice.size())
                    return false;

            freeStep = breath.firstStep + steps;
        }

        for (const auto& click : passage.clicks)
            if (click.first < 0 || click.last < click.first || click.last >= length
                || click.leastSensitivity < 1 || (float) click.leastSensitivity > leastSensitivitySteps)
                return false;

        for (const auto& pop : passage.pops)
            if (pop.strengths.empty() || pop.start < 0 || pop.start + (std::int64_t) pop.strengths.size() * interval > length)
                return false;
    }

    return true;
}

//==============================================================================
/** The cells [fromCell, toCell[ of a passage, with what it knew there. */
Passage cut (const Passage& whole, std::int64_t fromCell, std::int64_t toCell, int cellLength)
{
    Passage piece;
    piece.firstCell = fromCell;
    piece.cells.assign (whole.cells.begin() + (std::ptrdiff_t) (fromCell - whole.firstCell),
                        whole.cells.begin() + (std::ptrdiff_t) (toCell - whole.firstCell));
    piece.stepSamples = whole.stepSamples;
    piece.popInterval = whole.popInterval;
    piece.voiceDb = whole.voiceDb;
    piece.roomDb = whole.roomDb;
    piece.sibilantHz = whole.sibilantHz;
    piece.voiceKnown = whole.voiceKnown;

    // In samples from the start of the whole.
    const std::int64_t from = (fromCell - whole.firstCell) * cellLength;
    const std::int64_t to = (toCell - whole.firstCell) * cellLength;
    const std::int64_t step = juce::jmax (1, whole.stepSamples);
    const std::int64_t interval = juce::jmax (1, whole.popInterval);

    // The piece counts its steps from the first one whose middle lies in it.
    const std::int64_t firstStep = ceilDivide (from - whole.firstStepMiddle, step);
    piece.firstStepMiddle = (std::int32_t) (whole.firstStepMiddle + firstStep * step - from);

    // A breath keeps the steps that lie whole inside the piece.
    for (const auto& breath : whole.breaths)
    {
        const auto steps = (std::int64_t) breath.underVoice.size();
        const std::int64_t start = whole.firstStepMiddle + breath.firstStep * step - step / 2;
        const std::int64_t first = juce::jmax (std::int64_t (0), ceilDivide (from - start, step));
        const std::int64_t end = juce::jmin (steps, floorDivide (to - start, step));

        if (end <= first)
            continue;

        const auto slice = [first, end] (const std::vector<std::uint8_t>& bytes)
        {
            const auto size = (std::int64_t) bytes.size();
            return std::vector<std::uint8_t> (bytes.begin() + (std::ptrdiff_t) juce::jmin (first, size),
                                              bytes.begin() + (std::ptrdiff_t) juce::jmin (end, size));
        };

        Breath kept;
        kept.firstStep = (std::int32_t) (breath.firstStep + first - firstStep);
        kept.underVoice = slice (breath.underVoice);
        kept.aboveRoom = slice (breath.aboveRoom);

        for (size_t i = 0; i < kept.weight.size(); ++i)
            kept.weight[i] = slice (breath.weight[i]);

        piece.breaths.push_back (std::move (kept));
    }

    // A click or a pop is there in full, or not at all.
    for (const auto& click : whole.clicks)
        if (click.first >= from && click.last < to)
        {
            auto kept = click;
            kept.first = (std::int32_t) (click.first - from);
            kept.last = (std::int32_t) (click.last - from);
            piece.clicks.push_back (kept);
        }

    for (const auto& pop : whole.pops)
        if (pop.start >= from && pop.start + (std::int64_t) pop.strengths.size() * interval <= to)
        {
            auto kept = pop;
            kept.start = (std::int32_t) (pop.start - from);
            piece.pops.push_back (std::move (kept));
        }

    return piece;
}

float zeroToOne (float value) noexcept
{
    return std::isfinite (value) ? juce::jlimit (0.0f, 1.0f, value) : 0.0f;
}

std::uint8_t largestOf (const std::vector<std::uint8_t>& bytes) noexcept
{
    return bytes.empty() ? (std::uint8_t) 0 : *std::max_element (bytes.begin(), bytes.end());
}
} // namespace

//==============================================================================
bool Click::operator== (const Click& other) const noexcept
{
    return first == other.first && last == other.last && amount == other.amount
        && leastSensitivity == other.leastSensitivity && underVoice == other.underVoice;
}

bool Pop::operator== (const Pop& other) const noexcept
{
    return start == other.start && strengths == other.strengths;
}

bool Breath::operator== (const Breath& other) const noexcept
{
    return firstStep == other.firstStep && underVoice == other.underVoice && aboveRoom == other.aboveRoom
        && weight == other.weight;
}

bool Passage::operator== (const Passage& other) const noexcept
{
    return firstCell == other.firstCell && cells == other.cells
        && stepSamples == other.stepSamples && firstStepMiddle == other.firstStepMiddle && popInterval == other.popInterval
        && breaths == other.breaths && clicks == other.clicks && pops == other.pops
        && juce::exactlyEqual (voiceDb, other.voiceDb) && juce::exactlyEqual (roomDb, other.roomDb)
        && juce::exactlyEqual (sibilantHz, other.sibilantHz) && voiceKnown == other.voiceKnown;
}

std::uint8_t packWeight (float value) noexcept
{
    return (std::uint8_t) std::lround (zeroToOne (value) * 255.0f);
}

std::uint8_t packBreathDb (float decibels) noexcept
{
    return (std::uint8_t) (std::isfinite (decibels) ? juce::jlimit (0, 255, (int) std::lround (decibels / breathDbStep)) : 0);
}

std::uint8_t packLeastSensitivity (float value) noexcept
{
    return (std::uint8_t) juce::jlimit (1, (int) leastSensitivitySteps, (int) std::ceil (zeroToOne (value) * leastSensitivitySteps));
}

bool isLongEnough (double sampleRate, std::int64_t numCells) noexcept
{
    return (double) numCells * cellSamples (sampleRate) >= shortestPassageSeconds * sampleRate;
}

//==============================================================================
float reductionDb (const Mark& mark, const CleanerSettings& settings) noexcept
{
    switch (mark.kind)
    {
        case Kind::breath:
        {
            if (! settings.breathOn)
                return 0.0f;

            // Between two of the eleven Sensibilités, the weight is in between.
            const float place = zeroToOne (settings.breathSensitivity) * (float) (numSensitivities - 1);
            const int below = juce::jmin (numSensitivities - 1, (int) place);
            const int above = juce::jmin (numSensitivities - 1, below + 1);
            const float lower = (float) mark.strength[(size_t) below], upper = (float) mark.strength[(size_t) above];
            const float weight = (lower + (upper - lower) * (place - (float) below)) / 255.0f;

            // Down to the ceiling Quantité sets under the singing, never under the room.
            const float drop = BreathJudge::dropFor (zeroToOne (settings.breathAmount));
            return weight * juce::jlimit (0.0f, BreathJudge::maxReductionDb, juce::jmin (drop - mark.underVoiceDb, mark.aboveRoomDb));
        }

        case Kind::click:
        {
            const float sensitivity = zeroToOne (settings.mouthSensitivity);
            const bool taken = settings.mouthOn && sensitivity > 0.0f
                            && std::ceil (sensitivity * leastSensitivitySteps - 1.0e-3f) >= (float) mark.leastSensitivity;
            return taken ? clickReductionDb : 0.0f;
        }

        case Kind::pop:
            return settings.popOn ? AntiPop::maxReductionDb * zeroToOne (settings.popAmount) * (float) mark.strength[0] / 255.0f
                                  : 0.0f;
    }

    return 0.0f;
}

//==============================================================================
Scan::Scan (double sampleRate, std::vector<Passage> sortedApart)
    : rate (sampleRate), cellLength (cellSamples (sampleRate)), passages (std::move (sortedApart))
{
    std::int64_t numCells = 0;

    for (const auto& passage : passages)
    {
        numCells += (std::int64_t) passage.cells.size();
        const std::int64_t start = passage.firstCell * cellLength;
        const std::int64_t step = passage.stepSamples;

        for (const auto& breath : passage.breaths)
        {
            Mark mark;
            mark.kind = Kind::breath;
            mark.start = start + passage.firstStepMiddle + breath.firstStep * step - step / 2;
            mark.length = (std::int64_t) breath.underVoice.size() * step;

            for (size_t i = 0; i < mark.strength.size(); ++i)
                mark.strength[i] = largestOf (breath.weight[i]);

            // Its levels: those of the step that stands highest above the room.
            if (! breath.aboveRoom.empty())
            {
                const auto highest = (size_t) (std::max_element (breath.aboveRoom.begin(), breath.aboveRoom.end()) - breath.aboveRoom.begin());
                mark.aboveRoomDb = (float) breath.aboveRoom[highest] * breathDbStep;
                mark.underVoiceDb = highest < breath.underVoice.size() ? (float) breath.underVoice[highest] * breathDbStep : 0.0f;
            }

            marks.push_back (mark);
        }

        for (const auto& click : passage.clicks)
        {
            Mark mark;
            mark.kind = Kind::click;
            mark.start = start + click.first;
            mark.length = (std::int64_t) click.last - click.first + 1;
            mark.leastSensitivity = click.leastSensitivity;
            marks.push_back (mark);
        }

        for (const auto& pop : passage.pops)
        {
            Mark mark;
            mark.kind = Kind::pop;
            mark.start = start + pop.start;
            mark.length = (std::int64_t) pop.strengths.size() * passage.popInterval;
            mark.strength[0] = largestOf (pop.strengths);
            marks.push_back (mark);
        }
    }

    std::stable_sort (marks.begin(), marks.end(), [] (const Mark& a, const Mark& b) { return a.start < b.start; });

    scannedSeconds = rate > 0.0 ? (double) numCells * cellLength / rate : 0.0;

    if (! passages.empty())
        text = textOf (rate, passages);
}

std::int64_t Scan::getStart() const noexcept
{
    return passages.empty() ? 0 : passages.front().firstCell * cellLength;
}

std::int64_t Scan::getEnd() const noexcept
{
    return passages.empty() ? 0 : (passages.back().firstCell + (std::int64_t) passages.back().cells.size()) * cellLength;
}

bool Scan::cellAt (std::int64_t cell, Cell& found) const noexcept
{
    // The first passage that starts after this cell; the one before it may hold it.
    size_t low = 0, high = passages.size();

    while (low < high)
    {
        const size_t middle = low + (high - low) / 2;

        if (passages[middle].firstCell <= cell)
            low = middle + 1;
        else
            high = middle;
    }

    if (low == 0)
        return false;

    const auto& passage = passages[low - 1];
    const std::int64_t place = cell - passage.firstCell;

    if (place >= (std::int64_t) passage.cells.size())
        return false;

    found = passage.cells[(size_t) place];
    return true;
}

Scan Scan::with (double sampleRate, Passage fresh) const
{
    std::vector<Passage> next;

    if (isEmpty() || ! juce::exactlyEqual (sampleRate, rate))
    {
        next.push_back (std::move (fresh));
        return Scan (sampleRate, std::move (next));
    }

    const std::int64_t from = fresh.firstCell, to = from + (std::int64_t) fresh.cells.size();
    bool placed = false;

    const auto place = [&]
    {
        if (! placed)
            next.push_back (std::move (fresh));

        placed = true;
    };

    for (const auto& old : passages)
    {
        const std::int64_t oldTo = old.firstCell + (std::int64_t) old.cells.size();

        if (oldTo <= from)
        {
            next.push_back (old);
        }
        else if (old.firstCell >= to)
        {
            place();
            next.push_back (old);
        }
        else
        {
            // What the old one knew before the new one, and after it.
            if (isLongEnough (rate, from - old.firstCell))
                next.push_back (cut (old, old.firstCell, from, cellLength));

            place();

            if (isLongEnough (rate, oldTo - to))
                next.push_back (cut (old, to, oldTo, cellLength));
        }
    }

    place();
    return Scan (rate, std::move (next));
}

bool Scan::fromText (const juce::String& text, Scan& into)
{
    if (text.isEmpty())
        return false;

    juce::MemoryOutputStream whole;

    if (! juce::Base64::convertFromBase64 (whole, text) || whole.getDataSize() < headerSize)
        return false;

    Reader header { static_cast<const std::uint8_t*> (whole.getData()), whole.getDataSize() };
    char name[sizeof (magic)];
    header.take (name, sizeof (name));

    if (std::memcmp (name, magic, sizeof (magic)) != 0 || header.short16() != formatNumber)
        return false;

    const size_t unpackedSize = header.int32(), packedSize = header.int32();
    const std::uint32_t check = header.int32();

    if (! header.ok || packedSize != header.left || unpackedSize > largestUnpacked)
        return false;

    // Unpacked a little at a time: a size that lies asks for no memory.
    juce::MemoryOutputStream unpacked;

    {
        juce::MemoryInputStream packed (header.data, packedSize, false);
        juce::GZIPDecompressorInputStream unpacker (packed);
        char some[16384];

        for (;;)
        {
            const int got = unpacker.read (some, (int) sizeof (some));

            if (got <= 0)
                break;

            if (unpacked.getDataSize() + (size_t) got > unpackedSize)
                return false;

            unpacked.write (some, (size_t) got);
        }
    }

    if (unpacked.getDataSize() != unpackedSize || checkOf (unpacked.getData(), unpackedSize) != check)
        return false;

    Reader in { static_cast<const std::uint8_t*> (unpacked.getData()), unpackedSize };
    const double rate = in.float64();
    const std::uint32_t numPassages = in.int32();

    if (! in.canHold (numPassages, 49) || numPassages < 1)
        return false;

    std::vector<Passage> passages (numPassages);

    for (auto& passage : passages)
        if (! readPassage (in, passage))
            return false;

    if (! in.ok || in.left != 0 || ! holdTogether (rate, passages))
        return false;

    into = Scan (rate, std::move (passages));
    return true;
}
} // namespace scan
