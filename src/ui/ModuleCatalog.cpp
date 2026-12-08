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
        { "Harmonies", harmOn, { harm1Int, harm2Int, harm3Int, harm1Lvl, harm2Lvl, harm3Lvl, harmWidth } },
        { "Doubleur", dblOn, { dblAmount, dblDetune, dblWidth } },
        { "Formant", fmtOn, { fmtShift } },
        { "Saturation", satOn, { satType, satDrive, satTone, satMix } },
        { "Lo-fi", lofiOn, { lofiBand, lofiCrush, lofiMix } },
        { "Modulation", modOn, { modType, modRate, modDepth, modMix } },
        { "Stutter", stutOn, { stutMode, stutDiv, stutTrig } },
        { "Reverse", revOn, { revLen, revMix } },
        { "Delay", dlyOn, { dlyDiv, dlyFb, dlyFilter, dlyPing, dlyThrow, dlyMix } },
        { "Reverb", rvbOn, { rvbSize, rvbDecay, rvbShimmer, rvbMix } },
    };

    return modules;
}
