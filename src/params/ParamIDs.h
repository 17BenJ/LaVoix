#pragma once

#include <array>

/** Identifiers of every automatable parameter.

    These strings are stored in saved projects and automation: never rename
    or reuse one. New parameters are appended, existing ones stay.

    The same goes for the order of every list of choices (notes, scales,
    types, divisions): a choice is saved as its rank in the list, and the
    signal path reads it as such. New choices go at the end. */
namespace ParamIDs
{
// Global
inline constexpr const char* inGain = "inGain";
inline constexpr const char* outGain = "outGain";

// De-esser
inline constexpr const char* deessOn = "deessOn";
inline constexpr const char* deessAmount = "deessAmount";
inline constexpr const char* deessSoft = "deessSoft";
inline constexpr const char* deessListen = "deessListen";

// Autotune
inline constexpr const char* tuneOn = "tuneOn";
inline constexpr const char* tuneSpeed = "tuneSpeed";
inline constexpr const char* tuneHuman = "tuneHuman";
inline constexpr const char* tuneAmount = "tuneAmount";
inline constexpr const char* tuneKey = "tuneKey";
inline constexpr const char* tuneScale = "tuneScale";
inline constexpr const char* tuneLock = "tuneLock";

// Harmonies
inline constexpr const char* harmOn = "harmOn";
inline constexpr const char* harm1Int = "harm1Int";
inline constexpr const char* harm2Int = "harm2Int";
inline constexpr const char* harm3Int = "harm3Int";
inline constexpr const char* harm1Lvl = "harm1Lvl";
inline constexpr const char* harm2Lvl = "harm2Lvl";
inline constexpr const char* harm3Lvl = "harm3Lvl";
inline constexpr const char* harmWidth = "harmWidth";

// Doubleur
inline constexpr const char* dblOn = "dblOn";
inline constexpr const char* dblAmount = "dblAmount";
inline constexpr const char* dblDetune = "dblDetune";
inline constexpr const char* dblWidth = "dblWidth";

// Formant
inline constexpr const char* fmtOn = "fmtOn";
inline constexpr const char* fmtShift = "fmtShift";

// Saturation
inline constexpr const char* satOn = "satOn";
inline constexpr const char* satType = "satType";
inline constexpr const char* satDrive = "satDrive";
inline constexpr const char* satTone = "satTone";
inline constexpr const char* satMix = "satMix";

// Lo-fi
inline constexpr const char* lofiOn = "lofiOn";
inline constexpr const char* lofiBand = "lofiBand";
inline constexpr const char* lofiCrush = "lofiCrush";
inline constexpr const char* lofiMix = "lofiMix";

// Modulation
inline constexpr const char* modOn = "modOn";
inline constexpr const char* modType = "modType";
inline constexpr const char* modRate = "modRate";
inline constexpr const char* modDepth = "modDepth";
inline constexpr const char* modMix = "modMix";

// Stutter
inline constexpr const char* stutOn = "stutOn";
inline constexpr const char* stutMode = "stutMode";
inline constexpr const char* stutDiv = "stutDiv";
inline constexpr const char* stutTrig = "stutTrig";

// Reverse
inline constexpr const char* revOn = "revOn";
inline constexpr const char* revLen = "revLen";
inline constexpr const char* revMix = "revMix";

// Delay
inline constexpr const char* dlyOn = "dlyOn";
inline constexpr const char* dlyDiv = "dlyDiv";
inline constexpr const char* dlyFb = "dlyFb";
inline constexpr const char* dlyFilter = "dlyFilter";
inline constexpr const char* dlyPing = "dlyPing";
inline constexpr const char* dlyThrow = "dlyThrow";
inline constexpr const char* dlyMix = "dlyMix";

// Reverb
inline constexpr const char* rvbOn = "rvbOn";
inline constexpr const char* rvbSize = "rvbSize";
inline constexpr const char* rvbDecay = "rvbDecay";
inline constexpr const char* rvbShimmer = "rvbShimmer";
inline constexpr const char* rvbMix = "rvbMix";

// Nettoyage (added after the others: the order above is in saved projects)
inline constexpr const char* popAmount = "popAmount";
inline constexpr const char* breathAmount = "breathAmount";
inline constexpr const char* mouthSens = "mouthSens";

/** Every parameter, in the order the host lists them. */
inline constexpr std::array<const char*, 63> all {
    inGain, outGain,
    deessOn, deessAmount, deessSoft, deessListen,
    tuneOn, tuneSpeed, tuneHuman, tuneAmount, tuneKey, tuneScale, tuneLock,
    harmOn, harm1Int, harm2Int, harm3Int, harm1Lvl, harm2Lvl, harm3Lvl, harmWidth,
    dblOn, dblAmount, dblDetune, dblWidth,
    fmtOn, fmtShift,
    satOn, satType, satDrive, satTone, satMix,
    lofiOn, lofiBand, lofiCrush, lofiMix,
    modOn, modType, modRate, modDepth, modMix,
    stutOn, stutMode, stutDiv, stutTrig,
    revOn, revLen, revMix,
    dlyOn, dlyDiv, dlyFb, dlyFilter, dlyPing, dlyThrow, dlyMix,
    rvbOn, rvbSize, rvbDecay, rvbShimmer, rvbMix,
    popAmount, breathAmount, mouthSens
};
} // namespace ParamIDs
