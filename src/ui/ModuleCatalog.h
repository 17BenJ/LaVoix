#pragma once

#include <vector>

/** Describes one module of the plugin for the window: its name, the
    parameter that switches it on, and the settings to show, in order.

    The window is built from this table, so adding sound processing in a
    later stage never requires touching the layout code. Text is UTF-8. */
struct ModuleDef
{
    const char* name;
    const char* onParam;
    std::vector<const char*> controls;
};

inline constexpr int numEffects = 10;

const ModuleDef& deEsserModule();
const ModuleDef& autotuneModule();

/** The ten creative effects, in display order. */
const std::vector<ModuleDef>& effectModules();
