#pragma once

#include "Theme.h"
#include "music/Scales.h"

#include <functional>

/** One octave of piano keys showing which notes belong to the scale, the
    note being sung and the note the autotune is aiming for.
    Clicking a key asks to switch that note in or out. */
class ScaleKeyboard final : public juce::Component
{
public:
    ScaleKeyboard();

    /** The notes to light up. */
    void setMask (scales::Mask newMask);
    scales::Mask getMask() const noexcept { return mask; }

    /** The note being sung and the note aimed for, as MIDI note numbers
        with decimals; anything below 0 for "none". The sung key gets a dot,
        the target key a bright outline. */
    void setLiveNotes (float sungNote, float targetNote);
    int getSungKey() const noexcept { return sungKey; }     // 0 = Do … 11 = Si, or -1
    int getTargetKey() const noexcept { return targetKey; }

    /** Where a key is drawn (0 = Do … 11 = Si). */
    juce::Rectangle<float> getKeyBounds (int note) const;

    /** The key under a point, or -1. Black keys sit on top of white ones. */
    int noteAt (juce::Point<float> position) const;

    /** Called with the note of the key the user clicked. */
    std::function<void (int note)> onNoteClicked;

    void paint (juce::Graphics& g) override;
    void mouseUp (const juce::MouseEvent& event) override;

private:
    scales::Mask mask = scales::allNotes;
    int sungKey = -1, targetKey = -1;
};
