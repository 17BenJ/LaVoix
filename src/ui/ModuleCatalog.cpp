#include "ModuleCatalog.h"

#include "params/ParamIDs.h"

using namespace ParamIDs;

const std::vector<ModuleDef>& cleaningModules()
{
    static const std::vector<ModuleDef> modules {
        { "De-esser", deessOn, { deessAmount, deessSoft, deessListen } },
        { "Anti-pop", nullptr, { popAmount } },
        { "Respirations", nullptr, { breathAmount } },
        { "Bouche", nullptr, { mouthSens } },
    };

    return modules;
}

const ModuleDef& autotuneModule()
{
    static const ModuleDef module { "Autotune", tuneOn,
                                    { tuneSpeed, tuneHuman, tuneAmount, tuneKey, tuneScale, tuneLock } };
    return module;
}

const std::vector<ModuleDef>& effectModules()
{
    static const std::vector<ModuleDef> modules {
        // Each voice of the harmonies with its level, then what they share.
        { "Harmonies", harmOn, { harm1Int, harm1Lvl, harm2Int, harm2Lvl, harm3Int, harm3Lvl, harmWidth } },
        { "Doubleur", dblOn, { dblAmount, dblDetune, dblWidth } },
        { "Formant", fmtOn, { fmtShift } },

        // Not built yet: their settings exist and are kept, their sound comes later.
        { "Saturation", satOn, { satType, satDrive, satTone, satMix }, false },
        { "Lo-fi", lofiOn, { lofiBand, lofiCrush, lofiMix }, false },
        { "Modulation", modOn, { modType, modRate, modDepth, modMix }, false },
        { "Stutter", stutOn, { stutMode, stutDiv, stutTrig }, false },
        { "Reverse", revOn, { revLen, revMix }, false },
        { "Delay", dlyOn, { dlyDiv, dlyFb, dlyFilter, dlyPing, dlyThrow, dlyMix }, false },
        { "Reverb", rvbOn, { rvbSize, rvbDecay, rvbShimmer, rvbMix }, false },
    };

    return modules;
}
