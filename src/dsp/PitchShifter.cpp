#include "PitchShifter.h"

#include "Timing.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <limits>

namespace
{
// A few samples worked on at once, on processors that can.
using Pack = juce::dsp::SIMDRegister<float>;
constexpr int packSize = (int) Pack::SIMDNumElements;

inline Pack packFrom (const float* samples) noexcept
{
    alignas (Pack::SIMDRegisterSize) float aligned[Pack::SIMDNumElements];
    std::memcpy (aligned, samples, sizeof (aligned));
    return Pack::fromRawArray (aligned);
}

constexpr double unvoicedSeconds = 0.004;   // between two marks where there is no note
constexpr double searchRange = 0.12;        // around the cycle length the analysis announced
constexpr double voicedCorrelation = 0.5;   // two cycles less alike than this are not a note
constexpr double faintDb = -15.0;           // a cycle this far below the level around it is not one either
constexpr double energySeconds = 0.0004;    // on each side, when looking for the pulse of a cycle
constexpr double steerBack = 0.30;          // of a cycle: how far a mark may be moved towards the pulse…
constexpr double steerAhead = 0.05;         // …in each direction
constexpr double steerBelow = 0.8;          // a mark with this share of the pulse's energy stays
constexpr double resyncStep = 0.10;         // of a cycle: how fast grains go back to their place
constexpr double minRatio = 0.5, maxRatio = 2.0;
constexpr double kaiserBeta = 6.0;

/** How long after an instant the analysis has its frame ready, at most. */
constexpr double frameWaitSeconds = timing::analysisWindowSeconds / 2.0 + 0.004;

double besselI0 (double x) noexcept
{
    double sum = 1.0, term = 1.0;

    for (int k = 1; k < 40; ++k)
    {
        term *= (x / (2.0 * k)) * (x / (2.0 * k));
        sum += term;
    }

    return sum;
}

double sinc (double x) noexcept
{
    const double angle = juce::MathConstants<double>::pi * x;
    return std::abs (x) < 1.0e-9 ? 1.0 : std::sin (angle) / angle;
}
} // namespace

void PitchShifter::prepare (double sampleRate, int numChannels, int inputDelaySamples, int latencySamples)
{
    rate = sampleRate;
    channels = juce::jlimit (1, maxChannels, numChannels);
    inputDelay = juce::jmax (0, inputDelaySamples);
    latency = juce::jmax (inputDelay, latencySamples);

    unvoicedStep = juce::jmax (2.0, std::round (unvoicedSeconds * rate));

    // A grain reaches one cycle back and one cycle ahead of its mark, and
    // can only be laid down once the cycle ahead has been found and heard:
    // two cycles and the wait for the sound, or one cycle and the wait for
    // the analysis, must fit in the latency. Finding where the cycle ahead
    // ends takes half a cycle more of the reduced-rate signal, which comes
    // sooner than the sound; lookUpCycle checks that it fits, cycle by cycle.
    const double forTheSound = 0.5 * (latency - inputDelay - kernelTaps / 2 - 1) - 1.0;
    const double forTheAnalysis = latency - frameWaitSeconds * rate;
    maxSpacing = juce::jmax (1.5 * unvoicedStep, juce::jmin (forTheSound, forTheAnalysis));
    formantRoom = juce::jmax (maxSpacing, forTheAnalysis);

    // What is written ahead of the sample going out: a grain laid down
    // longer than it was cut, for a darker timbre, ends that much further
    // after its spot, and the spot itself is within one cycle of the sound
    // heard last.
    // An extra voice is written later still, by its delay.
    const double ahead = latency + (1.0 + 1.0 / minFormantRatio) * maxSpacing + maxExtraDelaySeconds * rate;
    const int ringSize = juce::nextPowerOfTwo ((int) std::ceil (ahead) + 4 * kernelTaps);
    ringMask = ringSize - 1;

    for (auto& ring : inputRing)
        ring.assign ((size_t) ringSize, 0.0f);

    for (auto& ring : outputRing)
        ring.assign ((size_t) ringSize, 0.0f);

    for (auto& ring : extraRing)
        ring.assign ((size_t) ringSize, 0.0f);

    monoRing.assign ((size_t) ringSize, 0.0f);

    for (int i = 0; i < maxExtraVoices; ++i)
        setExtraVoice (i, extraVoices[(size_t) i]);

    scratch.assign ((size_t) (2.5 * maxSpacing + 0.004 * rate) + 64, 0.0f);
    correlation.assign ((size_t) (0.5 * maxSpacing) + 64, 0.0);

    // Kaiser-windowed sinc: row p reads the sound p / kernelPhases of a
    // sample after the sample at tap kernelTaps / 2 - 1. Row 0 is an exact
    // copy; so is the row after the last, of the next sample.
    kernel.assign ((size_t) ((kernelPhases + 1) * kernelTaps), 0.0f);
    const int half = kernelTaps / 2;
    kernel[(size_t) (kernelPhases * kernelTaps + half)] = 1.0f;

    for (int phase = 0; phase < kernelPhases; ++phase)
    {
        double taps[kernelTaps];
        double sum = 0.0;

        for (int j = 0; j < kernelTaps; ++j)
        {
            const double x = (double) (j - (half - 1)) - (double) phase / kernelPhases;
            const double inside = 1.0 - (x / half) * (x / half);
            taps[j] = sinc (x) * besselI0 (kaiserBeta * std::sqrt (juce::jmax (0.0, inside))) / besselI0 (kaiserBeta);
            sum += taps[j];
        }

        for (int j = 0; j < kernelTaps; ++j)
            kernel[(size_t) (phase * kernelTaps + j)] = phase == 0 ? (j == half - 1 ? 1.0f : 0.0f)
                                                                   : (float) (taps[j] / sum);
    }

    lateGrains = 0;
    reset();
}

void PitchShifter::reset() noexcept
{
    for (auto& ring : inputRing)
        std::fill (ring.begin(), ring.end(), 0.0f);

    for (auto& ring : outputRing)
        std::fill (ring.begin(), ring.end(), 0.0f);

    for (auto& ring : extraRing)
        std::fill (ring.begin(), ring.end(), 0.0f);

    std::fill (monoRing.begin(), monoRing.end(), 0.0f);

    now = -1;

    // Silence before the first sample: one cycle of it, ending at time 0.
    marks.fill ({});
    mark (0).position = -unvoicedStep;
    mark (1).position = 0.0;
    newestMark = 1;
    pending = {};

    lead = {};
    leadFrontier = now - latency; // nothing laid down: nothing waits
    extraSingers.fill ({});
}

void PitchShifter::setFormantRatio (float ratio) noexcept
{
    formant = std::isfinite (ratio) ? (double) juce::jlimit (minFormantRatio, maxFormantRatio, ratio) : 1.0;
}

void PitchShifter::setExtraVoice (int index, const ExtraVoice& voice) noexcept
{
    if (index < 0 || index >= maxExtraVoices)
        return;

    const auto i = (size_t) index;
    auto& kept = extraVoices[i];
    kept.left = std::isfinite (voice.left) ? voice.left : 0.0f;
    kept.right = std::isfinite (voice.right) ? voice.right : 0.0f;
    kept.delaySeconds = std::isfinite (voice.delaySeconds)
                            ? juce::jlimit (0.0f, (float) maxExtraDelaySeconds, voice.delaySeconds)
                            : 0.0f;
    kept.notesOnly = voice.notesOnly;

    extraLater[i] = (std::int64_t) std::llround ((double) kept.delaySeconds * rate);

    const bool sings = ! (juce::exactlyEqual (kept.left, 0.0f) && juce::exactlyEqual (kept.right, 0.0f));

    // A voice that comes in starts where the voice itself is: its first
    // grain fades in like any other.
    if (sings && ! extraSinging[i])
        extraSingers[i] = lead;

    extraSinging[i] = sings;
}

std::int64_t PitchShifter::oldestMarkInUse() const noexcept
{
    std::int64_t oldest = lead.currentMark;

    for (size_t i = 0; i < (size_t) maxExtraVoices; ++i)
        if (extraSinging[i])
            oldest = juce::jmin (oldest, extraSingers[i].currentMark);

    return oldest;
}

void PitchShifter::process (const VoiceView& voice, const float* input, float* shifted, float* dry, float* extra,
                            int numChannels) noexcept
{
    ++now;

    const auto writeIndex = (size_t) ((now - inputDelay) & ringMask);

    for (int ch = 0; ch < channels; ++ch)
        inputRing[(size_t) ch][writeIndex] = ch < numChannels ? input[ch] : 0.0f;

    // What the extra voices sing: with one channel, that channel itself.
    if (channels == 2)
        monoRing[writeIndex] = 0.5f * (inputRing[0][writeIndex] + inputRing[1][writeIndex]);

    // Find cycles and lay grains down for as long as what has been heard allows.
    for (;;)
    {
        bool worked = findNextMark (voice);

        while (placeNextGrain (lead, -1))
            worked = true;

        for (int i = 0; i < maxExtraVoices; ++i)
            if (extraSinging[(size_t) i])
                while (placeNextGrain (extraSingers[(size_t) i], i))
                    worked = true;

        if (! worked)
            break;
    }

    const auto readIndex = (size_t) ((now - latency) & ringMask);

    for (int ch = 0; ch < numChannels; ++ch)
    {
        const bool held = ch < channels;
        dry[ch] = held ? inputRing[(size_t) ch][readIndex] : 0.0f;
        shifted[ch] = held ? outputRing[(size_t) ch][readIndex] : 0.0f;
    }

    for (int ch = 0; ch < channels; ++ch)
        outputRing[(size_t) ch][readIndex] = 0.0f;

    for (size_t side = 0; side < 2; ++side)
    {
        if (extra != nullptr)
            extra[side] = extraRing[side][readIndex];

        extraRing[side][readIndex] = 0.0f;
    }
}

//==============================================================================
bool PitchShifter::findNextMark (const VoiceView& voice) noexcept
{
    if (newestMark - oldestMarkInUse() >= numMarks - 4)
        return false; // not reached: grains are laid down as soon as their marks are known

    const double from = mark (newestMark).position;

    if (! pending.known)
    {
        // The frame centred closest to the mark: the next one would be further away.
        if ((double) voice.getNewestFrameTime() < from - 0.5 * voice.getFrameInterval())
            return false;

        lookUpCycle (voice, from);
        pending.known = true;
    }

    if (pending.voiced && voice.getNewestDecimatedIndex() < pending.base + pending.length - 1)
        return false;

    double next = from + unvoicedStep;
    double cycleSamples = 0.0;
    const bool voiced = pending.voiced && followCycle (voice, from, cycleSamples, next);

    if (! voiced)
        next = from + unvoicedStep;

    // By construction (see lookUpCycle): time always moves on, and never by
    // more than the latency can absorb.
    jassert (next - from >= 2.0 && next - from <= maxSpacing);

    const float note = voiced ? (float) (69.0 + 12.0 * std::log2 (rate / (cycleSamples * 440.0))) : 0.0f;
    double ratio = 1.0;
    float extraRatios[maxExtraVoices];
    std::fill (std::begin (extraRatios), std::end (extraRatios), 1.0f);

    if (listener != nullptr)
    {
        const float answer = listener->cycleFound (voiced, note, (float) ((next - from) / rate));

        if (voiced && std::isfinite (answer))
            ratio = juce::jlimit (minRatio, maxRatio, (double) answer);

        float asked[maxExtraVoices];
        std::fill (std::begin (asked), std::end (asked), (float) ratio);
        listener->extraRatiosFor (voiced, note, (float) ratio, asked);

        // Outside notes every voice stays where the sound is.
        if (voiced)
            for (int i = 0; i < maxExtraVoices; ++i)
                extraRatios[i] = std::isfinite (asked[i]) ? juce::jlimit (minExtraRatio, maxExtraRatio, asked[i])
                                                          : (float) ratio;
    }

    mark (newestMark).voiced = voiced;
    mark (newestMark).ratio = ratio;
    std::copy (std::begin (extraRatios), std::end (extraRatios), std::begin (mark (newestMark).extraRatio));

    ++newestMark;
    mark (newestMark) = {};
    mark (newestMark).position = next;
    mark (newestMark).moved = voiced ? (next - from) - cycleSamples : 0.0;
    pending = {};
    return true;
}

void PitchShifter::lookUpCycle (const VoiceView& voice, double from) noexcept
{
    pending.voiced = false;

    const auto frame = voice.getFrameAt ((std::int64_t) std::llround (from));

    if (! frame.voiced || ! (frame.frequencyHz > 0.0f))
        return;

    // Everything below is counted in samples of the reduced-rate signal.
    const int decimation = voice.getDecimation();
    const double period = rate / ((double) frame.frequencyHz * decimation);
    const int longest = (int) std::floor (maxSpacing / ((1.0 + steerAhead) * decimation)) - 1;

    // One cycle of sound is compared, half of it before the mark and half
    // after (see followCycle).
    const int window = (int) std::lround (period);
    const int before = window / 2, after = window - before;
    const int energyHalf = juce::jmax (1, (int) std::lround (energySeconds * rate / decimation));

    // The grain of this mark starts at the mark before, and goes out one
    // latency after it was heard: what is left of the latency is how far
    // beyond the mark the sound can be waited for.
    const double left = from - mark (newestMark - 1).position;
    const int room = (int) std::floor ((latency - left - voice.getDecimatedWait()) / decimation) - 1;

    const int lagLow = juce::jmax (kernelTaps / 2, (int) std::floor ((1.0 - searchRange) * period));
    const int lagHigh = juce::jmin ((int) std::ceil ((1.0 + searchRange) * period), longest,
                                    room - after - kernelTaps / 2);

    // A cycle that could not be followed to its end is not followed at all.
    if (lagLow > lagHigh || lagHigh <= window)
        return;

    // Beyond the mark: the furthest cycle compared, and the furthest place
    // its pulse is looked for.
    const int reach = juce::jmax (after + lagHigh + kernelTaps / 2,
                                  (int) std::ceil ((1.0 + steerAhead) * (lagHigh + 1)) + energyHalf + 2);
    const int length = before + reach + 1;

    // The pulse is looked for less far than the cycle is compared: capping
    // the lags was enough to stay within the room.
    jassert (reach <= room);

    if ((size_t) length > scratch.size() || (size_t) (lagHigh - lagLow + 3) > correlation.size())
        return;

    pending.voiced = true;
    pending.lagLow = lagLow;
    pending.lagHigh = lagHigh;
    pending.window = window;
    pending.energyHalf = energyHalf;
    pending.base = (std::int64_t) std::llround (from / decimation) - before;
    pending.length = length;

    // The analysis hears a note coming, or going, over 40 ms; at the mark
    // itself the sound may still be silence, or the dying ring of a filter,
    // which repeats very well and is no voice.
    pending.leastEnergy = window * std::pow (10.0, 0.1 * ((double) frame.levelDb + faintDb));
}

bool PitchShifter::followCycle (const VoiceView& voice, double from, double& cycleSamples, double& next) noexcept
{
    const int decimation = voice.getDecimation();
    const int window = pending.window;
    const std::int64_t base = pending.base; // scratch[i] is the reduced-rate sample base + i
    jassert (voice.getNewestDecimatedIndex() >= base + pending.length - 1); // all of it has been heard

    for (int i = 0; i < pending.length; ++i)
        scratch[(size_t) i] = voice.getDecimated (base + i);

    // How much one cycle of sound, centred on the mark, looks like the sound
    // `lag` later: 1 when the two are the same, whatever their level. Centred
    // on the mark, because the best lag is then the length of the very cycle
    // that starts there, the one the grain of this mark is laid down with.
    // Measured on the sound before the mark, it would be the length the
    // voice had half a cycle earlier, and a moving note would keep part of
    // its movement however hard it is corrected.
    double referenceEnergy = 0.0;

    for (int i = 0; i < window; ++i)
        referenceEnergy += (double) scratch[(size_t) i] * scratch[(size_t) i];

    if (referenceEnergy < pending.leastEnergy)
        return false;

    const auto likeness = [this, window, referenceEnergy] (int lag, int phase)
    {
        const float* taps = kernel.data() + (size_t) (phase * kernelTaps);
        double product = 0.0, energy = 0.0;

        for (int i = 0; i < window; ++i)
        {
            double later = scratch[(size_t) (i + lag)];

            if (phase != 0)
            {
                later = 0.0;

                for (int j = 0; j < kernelTaps; ++j)
                    later += (double) taps[j] * scratch[(size_t) (i + lag - (kernelTaps / 2 - 1) + j)];
            }

            product += scratch[(size_t) i] * later;
            energy += later * later;
        }

        const double scale = std::sqrt (referenceEnergy * energy);
        return scale > 1.0e-20 ? product / scale : 0.0;
    };

    // Every whole lag around the cycle length that was announced…
    const int firstLag = pending.lagLow - 1;
    const int numLags = pending.lagHigh - pending.lagLow + 3;

    for (int n = 0; n < numLags; ++n)
        correlation[(size_t) n] = likeness (firstLag + n, 0);

    int peak = 1;

    for (int n = 1; n <= numLags - 2; ++n)
        if (correlation[(size_t) n] > correlation[(size_t) peak])
            peak = n;

    if (correlation[(size_t) peak] < voicedCorrelation)
        return false;

    // …then between the lags, by quarters, around the best one: a cycle is
    // rarely a whole number of samples, and marks that drifted by a hair at
    // every cycle would soon sit anywhere.
    constexpr int quarters = 4;
    double fine[2 * quarters + 1];
    bool known[2 * quarters + 1] = {};
    const int bestLag = firstLag + peak;

    const auto at = [&] (int q) // the likeness at bestLag - 1 + q / 4
    {
        if (! known[q])
        {
            fine[q] = q % quarters == 0 ? correlation[(size_t) (peak - 1 + q / quarters)]
                                        : likeness (bestLag - 1 + q / quarters, (q % quarters) * (kernelPhases / quarters));
            known[q] = true;
        }

        return fine[q];
    };

    int best = quarters;

    for (const int q : { quarters - 2, quarters + 2 })
        if (at (q) > at (best))
            best = q;

    for (const int q : { best - 1, best + 1 })
        if (at (q) > at (best))
            best = q;

    double offset = (double) best;
    const double curve = at (best - 1) - 2.0 * at (best) + at (best + 1);

    if (curve < 0.0)
        offset += juce::jlimit (-0.5, 0.5, 0.5 * (at (best - 1) - at (best + 1)) / curve);

    const double lag = (double) (bestLag - 1) + offset / quarters;

    // The next mark is one cycle after this one. If it then sits away from
    // the pulse of its cycle, where the energy is, it is moved towards it:
    // a grain centred on the pulse carries the whole ring of the mouth, a
    // grain centred between two pulses cuts it in two.
    double position = from / decimation + lag - (double) base; // in scratch
    const int centre = (int) std::lround (position);
    const int low = juce::jmin (centre, (int) std::ceil (position - steerBack * lag));
    const int high = juce::jmax (centre, (int) std::floor (position + steerAhead * lag));
    const int reachEachSide = pending.energyHalf;

    if (low - reachEachSide >= 0 && high + reachEachSide < pending.length)
    {
        double energy = 0.0;

        for (int i = low - reachEachSide; i <= low + reachEachSide; ++i)
            energy += (double) scratch[(size_t) i] * scratch[(size_t) i];

        double highest = energy, atCentre = energy;
        int loudest = low;

        for (int i = low; i <= high; ++i)
        {
            if (i > low)
            {
                const double leaving = scratch[(size_t) (i - 1 - reachEachSide)];
                const double entering = scratch[(size_t) (i + reachEachSide)];
                energy += entering * entering - leaving * leaving;
            }

            if (i == centre)
                atCentre = energy;

            if (energy > highest)
            {
                highest = energy;
                loudest = i;
            }
        }

        if (atCentre < steerBelow * highest)
            position = (double) loudest;
    }

    cycleSamples = lag * decimation;
    next = (position + (double) base) * decimation;
    return true;
}

//==============================================================================
/** A grain as it was cut, from one mark before to one mark after its own,
    laid down around `spot` and written `later` samples after that. */
void PitchShifter::placePlainGrain (double spot, std::int64_t later, double position, double left, double right,
                                    const Route* routes, int numRoutes) noexcept
{
    auto first = (std::int64_t) std::ceil (spot - left);
    const auto last = (std::int64_t) std::floor (spot + right);
    const std::int64_t leaving = now - latency; // the sample about to go out

    if (first + later < leaving)
    {
        first = leaving - later;
        lateGrains = juce::jmin (lateGrains, std::numeric_limits<int>::max() - 1) + 1;
    }

    // Reading the sound `shift` samples away from where it is laid down.
    const double shift = position - spot;
    double whole = std::floor (shift);
    int phase = (int) std::lround ((shift - whole) * kernelPhases);

    if (phase == kernelPhases)
    {
        phase = 0;
        whole += 1.0;
    }

    const auto offset = (std::int64_t) whole;
    const float* taps = kernel.data() + (size_t) (phase * kernelTaps);
    constexpr double quarterTurn = juce::MathConstants<double>::halfPi;

    for (std::int64_t index = first; index <= last; ++index)
    {
        const double x = (double) index - spot;
        const double fade = std::cos (quarterTurn * (x < 0.0 ? x / left : x / right));
        const auto weight = (float) (fade * fade);
        const auto target = (size_t) ((index + later) & ringMask);
        const std::int64_t source = index + offset;
        const float* read = nullptr;
        float value = 0.0f;

        for (int r = 0; r < numRoutes; ++r)
        {
            const Route& route = routes[r];

            // Two routes from the same sound read it once.
            if (route.from != read)
            {
                read = route.from;
                value = 0.0f;

                if (phase == 0)
                {
                    value = read[(size_t) (source & ringMask)];
                }
                else
                {
                    for (int j = 0; j < kernelTaps; ++j)
                        value += taps[j] * read[(size_t) ((source + j - (kernelTaps / 2 - 1)) & ringMask)];
                }
            }

            route.to[target] += (weight * route.gain) * value;
        }
    }
}

/** The same grain laid down `stretch` times shorter, and as much louder as
    keeps its power: the sample `x` after the spot is the sound `x * stretch`
    after the mark. */
void PitchShifter::placeStretchedGrain (double spot, std::int64_t later, double position, double left, double right,
                                        double stretch, const Route* routes, int numRoutes) noexcept
{
    auto first = (std::int64_t) std::ceil (spot - left / stretch);
    const auto last = (std::int64_t) std::floor (spot + right / stretch);
    const std::int64_t leaving = now - latency;

    if (first + later < leaving)
    {
        first = leaving - later;
        lateGrains = juce::jmin (lateGrains, std::numeric_limits<int>::max() - 1) + 1;
    }

    const double gain = std::sqrt (stretch);
    constexpr int centreTap = kernelTaps / 2 - 1;
    static_assert (kernelTaps % packSize == 0, "the taps are worked on a pack at a time");

    // The grain has two sides, each with its own fade. This is the inner loop
    // of every voice whose timbre is moved, and of a grain up to twice as
    // long as it was cut: no cosine and no long chain of sums per sample.
    const auto middle = (std::int64_t) std::ceil (spot); // the first sample of the right side

    const auto lay = [&] (std::int64_t from, std::int64_t to, double side)
    {
        if (from > to)
            return;

        // The fade is the square of a cosine, which is half of one plus the
        // cosine of twice the angle; and a cosine whose angle grows by as
        // much at every sample is a point going round a circle.
        const double turn = juce::MathConstants<double>::pi * stretch / side;
        const double startAngle = ((double) from - spot) * turn;
        const double stepCos = std::cos (turn), stepSin = std::sin (turn);
        double c = std::cos (startAngle), sn = std::sin (startAngle);

        for (std::int64_t index = from; index <= to; ++index)
        {
            const auto weight = (float) (gain * 0.5 * (1.0 + c));
            const double turned = c * stepCos - sn * stepSin;
            sn = sn * stepCos + c * stepSin;
            c = turned;

            // Every sample is read at its own place between two samples of
            // the sound: with the two nearest rows of the kernel, mixed.
            const double place = position + ((double) index - spot) * stretch;
            auto whole = (std::int64_t) place;

            if ((double) whole > place)
                --whole;

            const double fraction = (place - (double) whole) * kernelPhases;
            const int phase = juce::jlimit (0, kernelPhases - 1, (int) fraction);
            const auto mix = (float) juce::jlimit (0.0, 1.0, fraction - phase);
            const float* row = kernel.data() + (size_t) (phase * kernelTaps);
            const float* nextRow = row + kernelTaps;
            const Pack mixed = Pack::expand (mix);
            Pack taps[kernelTaps / packSize];

            for (int j = 0; j < kernelTaps / packSize; ++j)
            {
                const Pack here = packFrom (row + j * packSize);
                taps[j] = here + (packFrom (nextRow + j * packSize) - here) * mixed;
            }

            const auto target = (size_t) ((index + later) & ringMask);
            const std::int64_t source = whole - centreTap;
            const auto sourceStart = (size_t) (source & ringMask);
            const bool inOnePiece = sourceStart + (size_t) kernelTaps <= (size_t) ringMask + 1;
            const float* read = nullptr;
            float value = 0.0f;

            for (int r = 0; r < numRoutes; ++r)
            {
                const Route& route = routes[r];

                // Two routes from the same sound read it once.
                if (route.from != read)
                {
                    read = route.from;
                    const float* sound = read + sourceStart;
                    float aroundTheEnd[kernelTaps];

                    if (! inOnePiece)
                    {
                        for (int j = 0; j < kernelTaps; ++j)
                            aroundTheEnd[j] = read[(size_t) ((source + j) & ringMask)];

                        sound = aroundTheEnd;
                    }

                    // The same sums whether the sound is in one piece or not:
                    // the result must not depend on where in the ring it lies.
                    Pack sum = Pack::expand (0.0f);

                    for (int j = 0; j < kernelTaps / packSize; ++j)
                        sum += taps[j] * packFrom (sound + j * packSize);

                    value = sum.sum();
                }

                route.to[target] += (weight * route.gain) * value;
            }
        }
    };

    lay (first, juce::jmin (last, middle - 1), left);
    lay (juce::jmax (first, middle), last, right);
}

/** Lays down the next grain of one voice: the voice itself (`extraIndex`
    below 0) or one of the extra voices. */
bool PitchShifter::placeNextGrain (Singer& singer, int extraIndex) noexcept
{
    auto& currentMark = singer.currentMark;
    auto& synthesis = singer.synthesis;

    // The grain to lay down is the one of the last mark at or before the
    // spot. A mark that was moved onto its pulse takes the spot with it:
    // counted from the marks, the pulses are not where they were, and the
    // cycles that come out must stay evenly spaced all the same.
    while (currentMark < newestMark && mark (currentMark + 1).position <= synthesis + mark (currentMark + 1).moved)
    {
        ++currentMark;
        synthesis += mark (currentMark).moved;
    }

    if (currentMark >= newestMark)
        return false; // where this cycle ends is not known yet

    const Mark centre = mark (currentMark);
    const double before = mark (currentMark - 1).position;
    const double after = mark (currentMark + 1).position;

    if (now - inputDelay < (std::int64_t) std::floor (after) + kernelTaps / 2)
        return false; // the end of the grain has not been heard yet

    // From the mark before to the mark after, fading in then out: laid down
    // on their marks, the grains add up to the sound itself.
    const double left = centre.position - before;
    const double right = after - centre.position;

    const std::int64_t leaving = now - latency; // the sample about to go out

    // The timbre of a note is moved by laying its grains down shorter (it
    // goes up) or longer (it goes down) than they were cut: every resonance
    // of the mouth moves by that much, and the grains stay as far apart, so
    // the note stays the same. Anything else keeps its timbre.
    double stretch = centre.voiced ? formant : 1.0;

    if (stretch < 1.0)
    {
        // A longer grain starts earlier: no earlier than what is sure to be
        // left of the latency whenever the analysis answers (the same figure
        // for every grain, or the timbre would flutter with the analysis
        // frames), nor than what is left now. Only the lowest voices are
        // held back.
        const double room = juce::jmin (formantRoom, synthesis - (double) leaving);

        if (left > stretch * room)
            stretch = room > left ? left / room : 1.0;
    }

    // The voice itself: each channel where it was. An extra voice: the two
    // channels mixed, to the left and to the right, later.
    Route routes[2];
    int numRoutes = 0;
    std::int64_t later = 0;
    double ratio = centre.ratio;

    if (extraIndex < 0)
    {
        for (int ch = 0; ch < channels; ++ch)
            routes[numRoutes++] = { inputRing[(size_t) ch].data(), outputRing[(size_t) ch].data(), 1.0f };

        leadFrontier = juce::jmax (leadFrontier, (std::int64_t) std::floor (synthesis + right / stretch) + 1);
    }
    else
    {
        const auto& voice = extraVoices[(size_t) extraIndex];
        ratio = (double) centre.extraRatio[extraIndex];
        later = extraLater[(size_t) extraIndex];

        if (centre.voiced || ! voice.notesOnly)
        {
            const float* sound = channels == 1 ? inputRing[0].data() : monoRing.data();

            if (! juce::exactlyEqual (voice.left, 0.0f))
                routes[numRoutes++] = { sound, extraRing[0].data(), voice.left };

            if (! juce::exactlyEqual (voice.right, 0.0f))
                routes[numRoutes++] = { sound, extraRing[1].data(), voice.right };
        }
    }

    if (numRoutes > 0)
    {
        if (juce::exactlyEqual (stretch, 1.0))
            placePlainGrain (synthesis, later, centre.position, left, right, routes, numRoutes);
        else
            placeStretchedGrain (synthesis, later, centre.position, left, right, stretch, routes, numRoutes);
    }

    // The next grain goes one cycle further, shortened or stretched by the
    // ratio asked: one cycle of the voice, which is the way to the next mark
    // less what that mark was moved by. At a ratio of 1 every grain lands
    // exactly on its own mark.
    const double cycle = right - mark (currentMark + 1).moved;
    double next = synthesis + cycle / ratio;

    if (! centre.voiced)
    {
        // Outside notes, grains drift back to their marks, then stay there.
        const double away = next - after;
        const double step = resyncStep * right;

        if (away <= step)
            next = after;
        else if (away <= 0.5 * right)
            next -= step;
        else
            next += step;
    }

    synthesis = next;
    singer.lastLaid = currentMark;
    return true;
}

void PitchShifter::returnLeadToItsMarks() noexcept
{
    // The grain of its mark is down already: the next one, then.
    if (lead.lastLaid == lead.currentMark && lead.currentMark < newestMark)
        ++lead.currentMark;

    lead.synthesis = mark (lead.currentMark).position;

    for (std::int64_t i = lead.currentMark; i < newestMark; ++i)
        mark (i).ratio = 1.0;

    // Sound is whole again from that grain's own mark on.
    leadFrontier = juce::jmax (leadFrontier, (std::int64_t) std::floor (lead.synthesis) + 1);
}
