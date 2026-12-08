#pragma once

#include <utility>
#include <vector>

/** The presets of the top strip: a name, and what it asks of the settings
    that make a style. Text is UTF-8. */
namespace presets
{
struct Preset
{
    const char* name;
    std::vector<std::pair<const char*, float>> values; // parameter ID → value in the parameter's own unit
};

/** Every preset, in the order of the menu. all()[0] is "Par défaut": it
    names nothing, so every style setting goes back to how the plugin is born. */
const std::vector<Preset>& all();

/** Every parameter a preset sets: the ten effects in full and the character
    of the autotune. Never the scale of the song, the cleaning column or the
    gains: those belong to the take, not to a style. */
const std::vector<const char*>& styleParameters();

/** What `preset` gives the style parameter `id`: its own value, or `defaultValue`. */
float valueFor (const Preset& preset, const char* id, float defaultValue);

/** The rank of the preset called `name`, or -1 when there is none. */
int indexOf (const char* name);
} // namespace presets
