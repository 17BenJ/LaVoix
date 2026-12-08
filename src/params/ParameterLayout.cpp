#include "ParameterLayout.h"
#include "ParamIDs.h"
#include "music/Scales.h"

#include <vector>

namespace
{
enum class Kind { toggle, number, choice };
enum class Unit { none, percent, decibels, hertz, seconds, cents, semitones };

/** One row of the parameter table. Text is UTF-8. */
struct Spec
{
    const char* id = nullptr;
    const char* hostName = nullptr; // what the host shows in automation lanes
    const char* label = nullptr;    // what the plugin window shows
    Kind kind = Kind::toggle;
    float minimum = 0.0f, maximum = 1.0f, defaultValue = 0.0f;
    Unit unit = Unit::none;
    float skewCentre = 0.0f;           // > 0: value at the middle of the knob
    juce::StringArray choices;         // for Kind::choice
    const char* offText = nullptr;     // for Kind::toggle, optional custom wording
    const char* onText = nullptr;
    int versionHint = 1;               // 1: published at stage 2. A parameter added later takes a higher one.
};

Spec toggle (const char* id, const char* hostName, const char* label, bool on,
             const char* offText = nullptr, const char* onText = nullptr)
{
    Spec spec;
    spec.id = id;
    spec.hostName = hostName;
    spec.label = label;
    spec.kind = Kind::toggle;
    spec.defaultValue = on ? 1.0f : 0.0f;
    spec.offText = offText;
    spec.onText = onText;
    return spec;
}

Spec number (const char* id, const char* hostName, const char* label,
             float minimum, float maximum, float defaultValue, Unit unit, float skewCentre = 0.0f)
{
    Spec spec;
    spec.id = id;
    spec.hostName = hostName;
    spec.label = label;
    spec.kind = Kind::number;
    spec.minimum = minimum;
    spec.maximum = maximum;
    spec.defaultValue = defaultValue;
    spec.unit = unit;
    spec.skewCentre = skewCentre;
    return spec;
}

Spec percent (const char* id, const char* hostName, const char* label, float defaultValue)
{
    return number (id, hostName, label, 0.0f, 100.0f, defaultValue, Unit::percent);
}

juce::String utf8 (const char* text)
{
    return juce::String::fromUTF8 (text);
}

juce::StringArray list (std::initializer_list<const char*> items)
{
    juce::StringArray result;

    for (const char* item : items)
        result.add (utf8 (item));

    return result;
}

juce::StringArray noteNames()
{
    juce::StringArray result;

    for (int note = 0; note < 12; ++note)
        result.add (scales::noteName (note));

    return result;
}

juce::StringArray scaleNames()
{
    juce::StringArray result;

    for (int type = 0; type < scales::numTypes; ++type)
        result.add (scales::typeName ((scales::Type) type));

    return result;
}

Spec choice (const char* id, const char* hostName, const char* label,
             juce::StringArray choices, int defaultIndex)
{
    Spec spec;
    spec.id = id;
    spec.hostName = hostName;
    spec.label = label;
    spec.kind = Kind::choice;
    spec.defaultValue = (float) defaultIndex;
    spec.choices = std::move (choices);
    return spec;
}

Spec addedLater (Spec spec, int versionHint)
{
    spec.versionHint = versionHint;
    return spec;
}

const std::vector<Spec>& specs()
{
    using namespace ParamIDs;

    static const auto intervals = list ({ "Octave ↓", "Sixte ↓", "Quinte ↓", "Quarte ↓", "Tierce ↓",
                                          "Tierce ↑", "Quarte ↑", "Quinte ↑", "Sixte ↑", "Octave ↑" });

    static const std::vector<Spec> table {
        number (inGain, "Gain entrée", "Entrée", -24.0f, 24.0f, 0.0f, Unit::decibels),
        number (outGain, "Gain sortie", "Sortie", -24.0f, 24.0f, 0.0f, Unit::decibels),

        toggle (deessOn, "De-esser", "De-esser", true),
        percent (deessAmount, "De-esser Quantité", "Quantité", 50.0f),
        percent (deessSoft, "De-esser Douceur", "Douceur", 50.0f),
        toggle (deessListen, "De-esser Écoute", "Écoute", false),

        toggle (tuneOn, "Autotune", "Autotune", true),
        percent (tuneSpeed, "Autotune Vitesse", "Vitesse", 50.0f),
        percent (tuneHuman, "Autotune Humaniser", "Humaniser", 50.0f),
        percent (tuneAmount, "Autotune Quantité", "Quantité", 100.0f),
        choice (tuneKey, "Autotune Tonique", "Tonique", noteNames(), 0),
        choice (tuneScale, "Autotune Gamme", "Gamme", scaleNames(), 0),
        toggle (tuneLock, "Autotune Verrou", "Verrou", false, "Écoute", "Verrou"),

        toggle (harmOn, "Harmonies", "Harmonies", false),
        choice (harm1Int, "Harmonies Voix 1", "Voix 1", intervals, 5),
        choice (harm2Int, "Harmonies Voix 2", "Voix 2", intervals, 7),
        choice (harm3Int, "Harmonies Voix 3", "Voix 3", intervals, 0),
        percent (harm1Lvl, "Harmonies Niveau 1", "Niveau 1", 60.0f),
        percent (harm2Lvl, "Harmonies Niveau 2", "Niveau 2", 40.0f),
        percent (harm3Lvl, "Harmonies Niveau 3", "Niveau 3", 0.0f),
        percent (harmWidth, "Harmonies Largeur", "Largeur", 70.0f),

        toggle (dblOn, "Doubleur", "Doubleur", false),
        percent (dblAmount, "Doubleur Quantité", "Quantité", 50.0f),
        number (dblDetune, "Doubleur Désaccord", "Désaccord", 0.0f, 30.0f, 10.0f, Unit::cents),
        percent (dblWidth, "Doubleur Largeur", "Largeur", 100.0f),

        toggle (fmtOn, "Formant", "Formant", false),
        number (fmtShift, "Formant Décalage", "Formant", -12.0f, 12.0f, 0.0f, Unit::semitones),

        toggle (satOn, "Saturation", "Saturation", false),
        choice (satType, "Saturation Type", "Type", list ({ "Bande", "Lampe", "Fuzz" }), 0),
        percent (satDrive, "Saturation Drive", "Drive", 30.0f),
        number (satTone, "Saturation Ton", "Ton", -100.0f, 100.0f, 0.0f, Unit::percent),
        percent (satMix, "Saturation Mix", "Mix", 100.0f),

        toggle (lofiOn, "Lo-fi", "Lo-fi", false),
        percent (lofiBand, "Lo-fi Bande", "Bande", 60.0f),
        percent (lofiCrush, "Lo-fi Crush", "Crush", 20.0f),
        percent (lofiMix, "Lo-fi Mix", "Mix", 100.0f),

        toggle (modOn, "Modulation", "Modulation", false),
        choice (modType, "Modulation Type", "Type", list ({ "Chorus", "Flanger", "Phaser" }), 0),
        number (modRate, "Modulation Vitesse", "Vitesse", 0.05f, 10.0f, 0.8f, Unit::hertz, 1.0f),
        percent (modDepth, "Modulation Profondeur", "Profondeur", 50.0f),
        percent (modMix, "Modulation Mix", "Mix", 50.0f),

        toggle (stutOn, "Stutter", "Stutter", false),
        choice (stutMode, "Stutter Mode", "Mode", list ({ "Répétition", "Tape-stop", "Hachage" }), 0),
        choice (stutDiv, "Stutter Division", "Division",
                list ({ "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32", "1/64" }), 3),
        toggle (stutTrig, "Stutter Déclencher", "Déclencher", false),

        toggle (revOn, "Reverse", "Reverse", false),
        choice (revLen, "Reverse Durée", "Durée", list ({ "1/4", "1/2", "1 mesure" }), 1),
        percent (revMix, "Reverse Mix", "Mix", 50.0f),

        toggle (dlyOn, "Delay", "Delay", false),
        choice (dlyDiv, "Delay Division", "Division",
                list ({ "1/2", "1/4 pointée", "1/4", "1/8 pointée", "1/4T", "1/8", "1/8T", "1/16" }), 2),
        number (dlyFb, "Delay Feedback", "Feedback", 0.0f, 95.0f, 40.0f, Unit::percent),
        percent (dlyFilter, "Delay Filtre", "Filtre", 50.0f),
        toggle (dlyPing, "Delay Ping-pong", "Ping-pong", true),
        toggle (dlyThrow, "Delay Throw", "Throw", true),
        percent (dlyMix, "Delay Mix", "Mix", 30.0f),

        toggle (rvbOn, "Reverb", "Reverb", false),
        percent (rvbSize, "Reverb Taille", "Taille", 50.0f),
        number (rvbDecay, "Reverb Durée", "Durée", 0.3f, 12.0f, 2.5f, Unit::seconds, 2.5f),
        percent (rvbShimmer, "Reverb Shimmer", "Shimmer", 0.0f),
        percent (rvbMix, "Reverb Mix", "Mix", 25.0f),

        // Added at stage 3. An Audio Unit lists its parameters by version
        // hint first: with a higher one these come after the 60 already in
        // projects and automation lanes, instead of among them.
        addedLater (percent (popAmount, "Anti-pop Quantité", "Quantité", 50.0f), 2),
        addedLater (percent (breathAmount, "Respirations Quantité", "Quantité", 40.0f), 2),
        addedLater (percent (mouthSens, "Bouche Sensibilité", "Sensibilité", 50.0f), 2),
    };

    return table;
}

juce::String unitLabel (Unit unit)
{
    switch (unit)
    {
        case Unit::percent:   return "%";
        case Unit::decibels:  return "dB";
        case Unit::hertz:     return "Hz";
        case Unit::seconds:   return "s";
        case Unit::cents:     return "cents";
        case Unit::semitones: return "dt";
        case Unit::none:      break;
    }

    return {};
}

/** French-style number: at most the given decimals, no trailing zeros, comma. */
juce::String formatNumber (float value, Unit unit)
{
    // Percentages are whole numbers. (juce::String (value, 0) would not do:
    // zero decimals means "default formatting" there, not "no decimals".)
    if (unit == Unit::percent)
        return juce::String (juce::roundToInt (value));

    const int decimals = (unit == Unit::hertz && std::abs (value) < 1.0f) ? 2 : 1;

    auto text = juce::String (value, decimals);

    if (text.containsChar ('.'))
        text = text.trimCharactersAtEnd ("0").trimCharactersAtEnd (".");

    if (text == "-0")
        text = "0";

    return text.replaceCharacter ('.', ',');
}

std::unique_ptr<juce::RangedAudioParameter> makeParameter (const Spec& spec)
{
    const juce::ParameterID id { spec.id, spec.versionHint };
    const auto name = utf8 (spec.hostName);

    switch (spec.kind)
    {
        case Kind::toggle:
        {
            juce::AudioParameterBoolAttributes attributes;

            if (spec.onText != nullptr && spec.offText != nullptr)
            {
                const auto on = utf8 (spec.onText);
                const auto off = utf8 (spec.offText);

                attributes = attributes
                    .withStringFromValueFunction ([on, off] (bool value, int) { return value ? on : off; })
                    .withValueFromStringFunction ([on] (const juce::String& text)
                                                  { return text.trim().equalsIgnoreCase (on); });
            }

            return std::make_unique<juce::AudioParameterBool> (id, name, spec.defaultValue > 0.5f, attributes);
        }

        case Kind::number:
        {
            juce::NormalisableRange<float> range (spec.minimum, spec.maximum);

            if (spec.skewCentre > 0.0f)
                range.setSkewForCentre (spec.skewCentre);

            const auto unit = spec.unit;
            const auto attributes = juce::AudioParameterFloatAttributes()
                .withLabel (unitLabel (unit))
                .withStringFromValueFunction ([unit] (float value, int) { return formatNumber (value, unit); })
                .withValueFromStringFunction ([] (const juce::String& text)
                                              { return text.replaceCharacter (',', '.').getFloatValue(); });

            return std::make_unique<juce::AudioParameterFloat> (id, name, range, spec.defaultValue, attributes);
        }

        case Kind::choice:
        {
            return std::make_unique<juce::AudioParameterChoice> (id, name, spec.choices, (int) spec.defaultValue);
        }
    }

    jassertfalse;
    return {};
}
} // namespace

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    for (const auto& spec : specs())
        layout.add (makeParameter (spec));

    return layout;
}

juce::String parameterLabel (juce::StringRef parameterID)
{
    for (const auto& spec : specs())
        if (parameterID == juce::StringRef (spec.id))
            return utf8 (spec.label);

    jassertfalse;
    return {};
}
