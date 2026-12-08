#include "Presets.h"

#include "music/Scales.h"
#include "params/ParamIDs.h"
#include "ui/ModuleCatalog.h"

#include <cstring>

namespace presets
{
const std::vector<Preset>& all()
{
    using namespace ParamIDs;

    // The notes of the harmonies, as their rank in the list of the window.
    constexpr auto octaveDown = (float) (int) scales::Interval::octaveDown;
    constexpr auto thirdUp = (float) (int) scales::Interval::thirdUp;
    constexpr auto fifthUp = (float) (int) scales::Interval::fifthUp;

    static const std::vector<Preset> table {
        { "Par défaut", {} },

        { "Naturel", { { tuneSpeed, 25.0f }, { tuneHuman, 85.0f } } },

        { "Pop moderne",
          { { tuneSpeed, 70.0f }, { tuneHuman, 35.0f },
            { dblOn, 1.0f }, { dblAmount, 35.0f }, { dblDetune, 8.0f }, { dblWidth, 100.0f } } },

        { "Hard-tune", { { tuneSpeed, 100.0f }, { tuneHuman, 0.0f } } },

        { "Voix doublée", { { dblOn, 1.0f }, { dblAmount, 65.0f }, { dblDetune, 12.0f }, { dblWidth, 100.0f } } },

        { "Chœur large",
          { { tuneSpeed, 60.0f }, { tuneHuman, 40.0f },
            { harmOn, 1.0f },
            { harm1Int, thirdUp }, { harm1Lvl, 55.0f },
            { harm2Int, fifthUp }, { harm2Lvl, 45.0f },
            { harm3Int, octaveDown }, { harm3Lvl, 35.0f },
            { harmWidth, 100.0f },
            { dblOn, 1.0f }, { dblAmount, 40.0f }, { dblDetune, 10.0f }, { dblWidth, 100.0f } } },

        { "Robot",
          { { tuneSpeed, 100.0f }, { tuneHuman, 0.0f },
            { harmOn, 1.0f },
            { harm1Int, octaveDown }, { harm1Lvl, 70.0f }, { harm2Lvl, 0.0f }, { harm3Lvl, 0.0f },
            { harmWidth, 0.0f },
            { fmtOn, 1.0f }, { fmtShift, -2.0f } } },

        { "Voix grave", { { fmtOn, 1.0f }, { fmtShift, -5.0f } } },

        { "Voix d'hélium", { { fmtOn, 1.0f }, { fmtShift, 6.0f } } },
    };

    return table;
}

const std::vector<const char*>& styleParameters()
{
    static const std::vector<const char*> ids = []
    {
        std::vector<const char*> list { ParamIDs::tuneOn, ParamIDs::tuneSpeed, ParamIDs::tuneHuman, ParamIDs::tuneAmount };

        for (const auto& effect : effectModules())
        {
            list.push_back (effect.onParam);
            list.insert (list.end(), effect.controls.begin(), effect.controls.end());
        }

        return list;
    }();

    return ids;
}

float valueFor (const Preset& preset, const char* id, float defaultValue)
{
    for (const auto& [named, value] : preset.values)
        if (std::strcmp (named, id) == 0)
            return value;

    return defaultValue;
}

int indexOf (const char* name)
{
    const auto& table = all();

    for (size_t i = 0; i < table.size(); ++i)
        if (std::strcmp (table[i].name, name) == 0)
            return (int) i;

    return -1;
}
} // namespace presets
