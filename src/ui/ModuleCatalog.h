#pragma once

#include <vector>

/** Describes one module of the plugin for the window: its name, the
    parameter that switches it on (null when its switch is kept with the
    project without being a parameter), and the settings to show, in order.

    The window is built from this table, so adding sound processing in a
    later stage never requires touching the layout code. Text is UTF-8. */
struct ModuleDef
{
    const char* name;
    const char* onParam;
    std::vector<const char*> controls;
    bool ready = true; // false: not built yet; the window marks it "bientôt"
};

inline constexpr int numEffects = 10;

/** The four lines of the cleaning column, in the order the sound goes
    through them: de-esser, anti-pop, breaths, mouth noises. */
const std::vector<ModuleDef>& cleaningModules();

const ModuleDef& autotuneModule();

/** The ten creative effects, in display order. */
const std::vector<ModuleDef>& effectModules();
