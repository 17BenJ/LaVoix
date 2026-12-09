#pragma once

#include "PluginProcessor.h"
#include "Theme.h"
#include "scan/Engine.h"
#include "scan/Scan.h"

#include <memory>
#include <utility>
#include <vector>

/** The strip of the Scan mode, "LA PRISE": the take the plugin has scanned,
    laid along the time of the song, with a mark for each noise the cleaners
    found in it - a range for a breath, a line topped by a circle for a mouth
    noise, a line topped by a square for a pop; full when its module takes
    it at the settings in place, faint when it is left alone.

    Above the lane: Scanner, what the plugin is doing, the scale of the lane
    and Effacer. Under it: what the last export made of the take.

    Nothing here changes the sound, and a click on a mark does nothing yet.
    Component ID "takeStrip". */
class TakeStrip final : public juce::Component,
                        public juce::TooltipClient
{
public:
    explicit TakeStrip (LaVoixProcessor& owner);

    /** Follows the plugin; thirty times a second. */
    void refresh();

    //==========================================================================
    // What is on show, for the tests.

    juce::String getStatusText() const { return statusText; }
    juce::String getSummaryText() const { return summaryText; }

    /** What is written in the middle of the lane; empty when there is a take. */
    juce::String getHintText() const { return hintText; }

    /** A mark as it is drawn, in pixels of the design surface from the left
        of the lane. A line has its left and its right at the same place. */
    struct ShownMark
    {
        scan::Kind kind = scan::Kind::breath;
        float left = 0.0f, right = 0.0f;
        bool full = false;
    };

    std::vector<ShownMark> getShownMarks() const;

    /** What the tooltip says at this place of the lane; empty where there is no mark. */
    juce::String describeAt (float x) const;

    double getViewStartSeconds() const noexcept { return viewStart; }
    double getViewSeconds() const noexcept { return viewSeconds; }

    /** How high the take's contour is drawn at this place of the lane: 0
        where nothing was scanned or nothing is heard, 1 for the loudest. */
    float getContourAt (float x) const;

    /** Where the playhead is drawn in the lane; -1 when it is out of sight. */
    float getPlayheadX() const;

    /** Moves the view along the song; the playback takes it back. */
    void scrollBy (double seconds);

    /** How long "Effacer ?" waits for its second click. */
    static constexpr int eraseConfirmMs = 3000;

    //==========================================================================
    juce::String getTooltip() override;
    void paint (juce::Graphics& g) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent& event) override;
    void mouseDrag (const juce::MouseEvent& event) override;
    void mouseWheelMove (const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel) override;

private:
    /** Everything the picture is made from. */
    struct Shown
    {
        std::shared_ptr<const scan::Scan> scan;
        scan::Status status = scan::Status::noScan;
        int shiftMs = 0;
        bool armed = false, playing = false;
        double playSeconds = -1.0;                         // -1: unknown
        double liveFrom = -1.0, liveTo = -1.0;             // what is being scanned; -1: nothing
        std::vector<std::pair<double, double>> changed;    // seconds of the song
        scan::CleanerSettings settings;
        double viewStart = 0.0, viewSeconds = 0.0;
        bool confirming = false;                           // "Effacer ?"
        juce::String exported;                             // what the last export made of the take

        bool operator== (const Shown& other) const noexcept;
    };

    Shown read() const;
    void show (Shown now, bool somethingElseChanged);
    void zoom (bool closer);
    bool canWiden() const noexcept;
    void scanClicked();
    void eraseClicked();

    double takeStart() const noexcept;
    double takeEnd() const noexcept;
    bool takeFits (double seconds) const noexcept;
    double framed (double seconds) const noexcept;
    double limited (double start) const noexcept;
    float xOf (double seconds) const noexcept;
    bool isFull (const scan::Mark& mark) const noexcept;
    template <typename Each> void eachMarkInView (Each&& each) const;
    const std::vector<float>& contourInView() const;

    LaVoixProcessor& owner;

    juce::TextButton scanButton, eraseButton, zoomOut, zoomIn;
    juce::Label status, scale, summary;
    juce::Component lane;

    Shown shown;
    bool started = false, following = false;
    double viewStart = 0.0, viewSeconds = 0.0;
    juce::uint32 confirmUntil = 0; // 0: no question pending
    double dragStart = 0.0;

    juce::String statusText, summaryText, hintText;
    juce::Colour statusColour;

    // The contour of what is on show, a height per column of the lane: made
    // again only when the scan, the view or the lane's width changes.
    mutable std::vector<float> contour;
    mutable std::shared_ptr<const scan::Scan> contourOf;
    mutable double contourStart = 0.0, contourSeconds = 0.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TakeStrip)
};
