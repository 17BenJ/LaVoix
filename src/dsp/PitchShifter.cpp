#include "PitchShifter.h"

#include "Timing.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <cmath>
#include <limits>

namespace
{
constexpr double unvoicedSeconds = 0.004;   // between two marks where there is no note
constexpr double searchRange = 0.12;        // around the cycle length the analysis announced
constexpr double voicedCorrelation = 0.5;   // two cycles less alike than this are not a note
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
    // the analysis, must fit in the latency.
    const double forTheSound = 0.5 * (latency - inputDelay - kernelTaps / 2 - 1) - 1.0;
    const double forTheAnalysis = latency - frameWaitSeconds * rate;
    maxSpacing = juce::jmax (1.5 * unvoicedStep, juce::jmin (forTheSound, forTheAnalysis));

    const int ringSize = juce::nextPowerOfTwo (latency + (int) std::ceil (maxSpacing) + 4 * kernelTaps);
    ringMask = ringSize - 1;

    for (auto& ring : inputRing)
        ring.assign ((size_t) ringSize, 0.0f);

    for (auto& ring : outputRing)
        ring.assign ((size_t) ringSize, 0.0f);

    scratch.assign ((size_t) (2.5 * maxSpacing + 0.004 * rate) + 64, 0.0f);
    correlation.assign ((size_t) (0.5 * maxSpacing) + 64, 0.0);

    // Kaiser-windowed sinc: row p reads the sound p / kernelPhases of a
    // sample after the sample at tap kernelTaps / 2 - 1. Row 0 is an exact copy.
    kernel.assign ((size_t) (kernelPhases * kernelTaps), 0.0f);
    const int half = kernelTaps / 2;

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

    now = -1;

    // Silence before the first sample: one cycle of it, ending at time 0.
    marks.fill ({});
    mark (0).position = -unvoicedStep;
    mark (1).position = 0.0;
    newestMark = 1;
    pending = {};

    currentMark = 1;
    synthesis = 0.0;
}

void PitchShifter::process (const VoiceAnalyzer& analyzer, const float* input, float* shifted, float* dry,
                            int numChannels) noexcept
{
    ++now;

    const auto writeIndex = (size_t) ((now - inputDelay) & ringMask);

    for (int ch = 0; ch < channels; ++ch)
        inputRing[(size_t) ch][writeIndex] = ch < numChannels ? input[ch] : 0.0f;

    // Find cycles and lay grains down for as long as what has been heard allows.
    for (;;)
    {
        bool worked = findNextMark (analyzer);

        while (placeNextGrain())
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
}

//==============================================================================
bool PitchShifter::findNextMark (const VoiceAnalyzer& analyzer) noexcept
{
    if (newestMark - currentMark >= numMarks - 4)
        return false; // not reached: grains are laid down as soon as their marks are known

    const double from = mark (newestMark).position;

    if (! pending.known)
    {
        // The frame centred closest to the mark: the next one would be further away.
        if ((double) analyzer.getNewestFrameTime() < from - 0.5 * analyzer.getFrameInterval())
            return false;

        lookUpCycle (analyzer, from);
        pending.known = true;
    }

    if (pending.voiced && analyzer.getNewestDecimatedIndex() < pending.end - pending.window + pending.length - 1)
        return false;

    double next = from + unvoicedStep;
    double cycleSamples = 0.0;
    const bool voiced = pending.voiced && followCycle (analyzer, from, cycleSamples, next);

    if (! voiced)
        next = from + unvoicedStep;

    // By construction (see lookUpCycle): time always moves on, and never by
    // more than the latency can absorb.
    jassert (next - from >= 2.0 && next - from <= maxSpacing);

    const float note = voiced ? (float) (69.0 + 12.0 * std::log2 (rate / (cycleSamples * 440.0))) : 0.0f;
    double ratio = 1.0;

    if (listener != nullptr)
    {
        const float answer = listener->cycleFound (voiced, note, (float) ((next - from) / rate));

        if (voiced && std::isfinite (answer))
            ratio = juce::jlimit (minRatio, maxRatio, (double) answer);
    }

    mark (newestMark).voiced = voiced;
    mark (newestMark).ratio = ratio;

    ++newestMark;
    mark (newestMark) = {};
    mark (newestMark).position = next;
    pending = {};
    return true;
}

void PitchShifter::lookUpCycle (const VoiceAnalyzer& analyzer, double from) noexcept
{
    pending.voiced = false;

    const auto frame = analyzer.getFrameAt ((std::int64_t) std::llround (from));

    if (! frame.voiced || ! (frame.frequencyHz > 0.0f))
        return;

    // Everything below is counted in samples of the reduced-rate signal.
    const int decimation = analyzer.getDecimation();
    const double period = rate / ((double) frame.frequencyHz * decimation);
    const int longest = (int) std::floor (maxSpacing / ((1.0 + steerAhead) * decimation)) - 1;

    const int lagLow = juce::jmax (kernelTaps / 2, (int) std::floor ((1.0 - searchRange) * period));
    const int lagHigh = juce::jmin ((int) std::ceil ((1.0 + searchRange) * period), longest);

    if (lagLow > lagHigh)
        return;

    const int window = (int) std::lround (period);
    const int energyHalf = juce::jmax (1, (int) std::lround (energySeconds * rate / decimation));

    // Beyond the mark: the furthest cycle compared, and the furthest place
    // its pulse is looked for.
    const int reach = juce::jmax (lagHigh + kernelTaps / 2,
                                  (int) std::ceil ((1.0 + steerAhead) * (lagHigh + 1)) + energyHalf + 2);
    const int length = window + reach + 1;

    if ((size_t) length > scratch.size() || (size_t) (lagHigh - lagLow + 3) > correlation.size())
        return;

    pending.voiced = true;
    pending.lagLow = lagLow;
    pending.lagHigh = lagHigh;
    pending.window = window;
    pending.energyHalf = energyHalf;
    pending.end = (std::int64_t) std::llround (from / decimation);
    pending.length = length;
}

bool PitchShifter::followCycle (const VoiceAnalyzer& analyzer, double from, double& cycleSamples, double& next) noexcept
{
    const int decimation = analyzer.getDecimation();
    const int window = pending.window;
    const std::int64_t base = pending.end - window; // scratch[i] is the reduced-rate sample base + i
    jassert (analyzer.getNewestDecimatedIndex() >= base + pending.length - 1); // all of it has been heard

    for (int i = 0; i < pending.length; ++i)
        scratch[(size_t) i] = analyzer.getDecimated (base + i);

    // How much the sound just before the mark looks like the sound `lag`
    // later: 1 when the two are the same, whatever their level.
    double referenceEnergy = 0.0;

    for (int i = 0; i < window; ++i)
        referenceEnergy += (double) scratch[(size_t) i] * scratch[(size_t) i];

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
bool PitchShifter::placeNextGrain() noexcept
{
    // The grain to lay down is the one of the last mark at or before the spot.
    while (currentMark < newestMark && mark (currentMark + 1).position <= synthesis)
        ++currentMark;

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

    auto first = (std::int64_t) std::ceil (synthesis - left);
    const auto last = (std::int64_t) std::floor (synthesis + right);
    const std::int64_t leaving = now - latency; // the sample about to go out

    if (first < leaving)
    {
        first = leaving;
        lateGrains = juce::jmin (lateGrains, std::numeric_limits<int>::max() - 1) + 1;
    }

    // Reading the sound `shift` samples away from where it is written.
    const double shift = centre.position - synthesis;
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
        const double x = (double) index - synthesis;
        const double fade = std::cos (quarterTurn * (x < 0.0 ? x / left : x / right));
        const auto weight = (float) (fade * fade);
        const auto target = (size_t) (index & ringMask);
        const std::int64_t source = index + offset;

        for (int ch = 0; ch < channels; ++ch)
        {
            const auto& in = inputRing[(size_t) ch];
            float value = 0.0f;

            if (phase == 0)
            {
                value = in[(size_t) (source & ringMask)];
            }
            else
            {
                for (int j = 0; j < kernelTaps; ++j)
                    value += taps[j] * in[(size_t) ((source + j - (kernelTaps / 2 - 1)) & ringMask)];
            }

            outputRing[(size_t) ch][target] += weight * value;
        }
    }

    // The next grain goes one cycle further, shortened or stretched by the
    // ratio asked. At a ratio of 1 it lands exactly on its own mark.
    double next = after + (synthesis - centre.position) + right * (1.0 / centre.ratio - 1.0);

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
    return true;
}
