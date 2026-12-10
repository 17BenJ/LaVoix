#include "TakeStrip.h"

#include "params/ParamIDs.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace
{
using scan::Status;

// The strip, on the design surface.
constexpr int pad = 10;
constexpr int rowTop = 8, rowHeight = 24;
constexpr int titleWidth = 100;
constexpr int scanWidth = 84, eraseWidth = 84, allAutoWidth = 84, zoomWidth = 24, scaleWidth = 76;
constexpr int dotSize = 8;
constexpr int laneTop = 38, laneHeight = 46;
constexpr int summaryTop = 87, summaryHeight = 15;
constexpr int legendWidth = 250; // at the right of the summary: what the three marks are

constexpr float lineReach = 6.0f;      // how far from a line the mouse still has it, in pixels
constexpr float narrowestRange = 12.0f; // a narrower range is this wide for the mouse
constexpr int clickSlack = 3;           // a button let go this close to where it went down has clicked
constexpr float fullFromDb = 1.0f;      // a mark is full when its module takes this much off it
constexpr float signSize = 5.0f;        // the dot of a choice made by hand

// The take's contour: no height under the floor, full height `range` above it.
constexpr float contourFloorDb = -66.0f, contourRangeDb = 60.0f;
constexpr float contourMargin = 4.0f; // kept free above and below the tallest contour

bool same (double a, double b) noexcept
{
    return juce::exactlyEqual (a, b);
}

/** A sample rate as it is said: "48 kHz", "44,1 kHz". */
juce::String rateText (double hertz)
{
    const auto kilohertz = juce::String (hertz / 1000.0, 2).trimCharactersAtEnd ("0").trimCharactersAtEnd (".");
    return kilohertz.replaceCharacter ('.', ',') + " kHz";
}

juce::String statusTextFor (Status status, int shiftMs, double scanRate, double rate)
{
    switch (status)
    {
        case Status::scanning:   return "scan en cours";
        case Status::full:       return "scan plein (30 min)";
        case Status::noPosition: return "position inconnue";
        case Status::waiting:    return theme::utf8 ("en attente de la lecture…");
        case Status::digesting:  return "analyse en cours";
        case Status::otherRate:
            return theme::utf8 ("scan fait à ") + rateText (scanRate) + " : Efface-le pour scanner " + theme::utf8 ("à ") + rateText (rate);
        case Status::noScan:     return "aucun scan";
        case Status::stopped:    return theme::utf8 ("à l'arrêt");
        case Status::recognised: return "reconnue";
        case Status::outside:    return "hors scan";
        case Status::changed:    return theme::utf8 ("prise modifiée");
        case Status::shifted:
            return theme::utf8 ("prise décalée de ") + juce::String (std::abs (shiftMs)) + " ms ("
                 + theme::utf8 (shiftMs >= 0 ? "plus tard" : "plus tôt") + ")";
    }

    return {};
}

/** Red while it scans, the cleaning's colour when all is well, amber when
    something is asked of the user. */
juce::Colour statusColourFor (Status status)
{
    switch (status)
    {
        case Status::scanning:   return theme::danger;
        case Status::recognised: return theme::cleaning;

        case Status::full:
        case Status::noPosition:
        case Status::otherRate:
        case Status::changed:
        case Status::shifted:    return theme::warning;

        case Status::waiting:
        case Status::digesting:
        case Status::noScan:
        case Status::stopped:
        case Status::outside:    break;
    }

    return theme::textDim;
}

/** The length of song the lane shows: "2,5 s", "40 s", "21 min 20 s". */
juce::String scaleText (double seconds)
{
    if (seconds < 10.0 && ! same (seconds, std::floor (seconds)))
        return juce::String (seconds, 1).replaceCharacter ('.', ',') + " s";

    const int whole = (int) std::lround (seconds);

    if (whole < 60)
        return juce::String (whole) + " s";

    const int rest = whole % 60;
    return juce::String (whole / 60) + " min" + (rest > 0 ? " " + juce::String (rest) + " s" : juce::String());
}

juce::String exportText (const scan::Summary& summary)
{
    if (! summary.known)
        return {};

    if (summary.otherRate)
        return theme::utf8 ("Dernier export : fait à ") + rateText (summary.renderRate) + theme::utf8 (", le scan est à ")
             + rateText (summary.scanRate) + theme::utf8 (" — traité comme en Live");

    auto text = theme::utf8 ("Dernier export : prise reconnue à ") + juce::String (summary.recognised) + " %";
    juce::StringArray rest;

    if (summary.changed > 0)
        rest.add (theme::utf8 ("modifiée : ") + juce::String (summary.changed) + " %");

    if (summary.outside > 0)
        rest.add ("hors scan : " + juce::String (summary.outside) + " %");

    if (! rest.isEmpty())
        text += " (" + rest.joinIntoString (", ") + ")";

    if (summary.shiftKnown && summary.shiftMs != 0)
        text += theme::utf8 (" — décalée de ") + juce::String (std::abs (summary.shiftMs)) + " ms";

    return text;
}

/** The steps of the scale: 2.5 s, then twice as much each time. */
int scaleStepOf (double seconds)
{
    const double steps = std::log2 (juce::jmax (seconds, LaVoixProcessor::minStripSeconds) / LaVoixProcessor::minStripSeconds);
    return juce::jlimit (0, 10, (int) std::lround (steps));
}

double scaleOfStep (int step)
{
    return LaVoixProcessor::minStripSeconds * (double) (1 << juce::jlimit (0, 10, step));
}

void style (juce::Label& label, juce::Font font, juce::Colour colour, juce::Justification justification)
{
    label.setFont (font);
    label.setColour (juce::Label::textColourId, colour);
    label.setJustificationType (justification);
    label.setMinimumHorizontalScale (1.0f);
    label.setBorderSize ({});
    label.setInterceptsMouseClicks (false, false);
}
} // namespace

//==============================================================================
bool TakeStrip::Shown::operator== (const Shown& other) const noexcept
{
    const auto sameSettings = [] (const scan::CleanerSettings& a, const scan::CleanerSettings& b)
    {
        return a.popOn == b.popOn && a.breathOn == b.breathOn && a.mouthOn == b.mouthOn
            && juce::exactlyEqual (a.popAmount, b.popAmount) && juce::exactlyEqual (a.breathAmount, b.breathAmount)
            && juce::exactlyEqual (a.breathSensitivity, b.breathSensitivity)
            && juce::exactlyEqual (a.mouthSensitivity, b.mouthSensitivity);
    };

    const auto sameSpans = [] (const std::vector<std::pair<double, double>>& a, const std::vector<std::pair<double, double>>& b)
    {
        return a.size() == b.size()
            && std::equal (a.begin(), a.end(), b.begin(), [] (const auto& one, const auto& two)
               {
                   return same (one.first, two.first) && same (one.second, two.second);
               });
    };

    return scan == other.scan && status == other.status && shiftMs == other.shiftMs
        && armed == other.armed && playing == other.playing && same (playSeconds, other.playSeconds)
        && same (liveFrom, other.liveFrom) && same (liveTo, other.liveTo)
        && sameSpans (changed, other.changed) && sameSettings (settings, other.settings)
        && same (viewStart, other.viewStart) && same (viewSeconds, other.viewSeconds) && same (rate, other.rate)
        && erasing == other.erasing && handingBack == other.handingBack && dropped == other.dropped
        && exported == other.exported && exportWentWrong == other.exportWentWrong;
}

//==============================================================================
TakeStrip::TakeStrip (LaVoixProcessor& ownerToUse)
    : owner (ownerToUse)
{
    setComponentID ("takeStrip");
    setTitle ("La prise");

    scanButton.setComponentID ("scanButton");
    eraseButton.setComponentID ("eraseButton");
    allAuto.setComponentID ("stripAllAuto");
    zoomOut.setComponentID ("zoomOut");
    zoomIn.setComponentID ("zoomIn");
    status.setComponentID ("scanStatus");
    scale.setComponentID ("stripScale");
    summary.setComponentID ("scanSummary");
    lane.setComponentID ("takeLane");

    scanButton.setButtonText ("Scanner");
    eraseButton.setButtonText ("Effacer");
    allAuto.setButtonText ("Tout auto");
    zoomOut.setButtonText (theme::utf8 ("−"));
    zoomIn.setButtonText ("+");

    scanButton.setTooltip (theme::utf8 ("Écoute la prise pendant la prochaine lecture, pour la connaître"));
    eraseButton.setTooltip (theme::utf8 ("Oublie tout ce qui a été scanné"));
    allAuto.setTooltip (theme::utf8 ("Oublie tes choix : chaque bruit redevient ce que les réglages en font"));
    zoomOut.setTooltip ("Voir plus de la prise");
    zoomIn.setTooltip (theme::utf8 ("Voir la prise de plus près"));

    scanButton.onClick = [this] { scanClicked(); };
    eraseButton.onClick = [this] { eraseClicked(); };
    allAuto.onClick = [this] { allAutoClicked(); };
    zoomOut.onClick = [this] { zoom (false); };
    zoomIn.onClick = [this] { zoom (true); };

    style (status, theme::labelFont(), theme::text, juce::Justification::centredLeft);
    style (scale, theme::valueFont(), theme::textDim, juce::Justification::centred);
    style (summary, theme::valueFont(), theme::textDim, juce::Justification::centredLeft);

    // The lane is drawn by the strip, which also takes its mouse.
    lane.setInterceptsMouseClicks (false, false);

    for (auto* child : std::initializer_list<juce::Component*> { &scanButton, &eraseButton, &allAuto, &zoomOut, &zoomIn,
                                                                  &status, &scale, &summary, &lane })
        addAndMakeVisible (child);

    viewSeconds = owner.getStripSeconds();
    refresh();
}

void TakeStrip::resized()
{
    auto row = juce::Rectangle<int> (pad, rowTop, getWidth() - 2 * pad, rowHeight);
    row.removeFromLeft (titleWidth + 8);
    scanButton.setBounds (row.removeFromLeft (scanWidth));

    eraseButton.setBounds (row.removeFromRight (eraseWidth));
    row.removeFromRight (6);
    allAuto.setBounds (row.removeFromRight (allAutoWidth));
    row.removeFromRight (12);
    zoomIn.setBounds (row.removeFromRight (zoomWidth));
    scale.setBounds (row.removeFromRight (scaleWidth));
    zoomOut.setBounds (row.removeFromRight (zoomWidth));
    row.removeFromRight (12);

    // The status, after its dot.
    row.removeFromLeft (12 + dotSize + 6);
    status.setBounds (row);

    lane.setBounds (pad, laneTop, getWidth() - 2 * pad, laneHeight);
    summary.setBounds (pad, summaryTop, getWidth() - 2 * pad - legendWidth - 10, summaryHeight);
}

//==============================================================================
double TakeStrip::takeStart() const noexcept
{
    const auto& scanned = shown.scan;

    if (scanned == nullptr || scanned->isEmpty())
        return juce::jmax (0.0, shown.playSeconds);

    return (double) scanned->getStart() / scanned->getSampleRate();
}

double TakeStrip::takeEnd() const noexcept
{
    const auto& scanned = shown.scan;

    if (scanned == nullptr || scanned->isEmpty())
        return juce::jmax (0.0, shown.playSeconds);

    return (double) scanned->getEnd() / scanned->getSampleRate();
}

/** Whether all of the take can be seen at once in so many seconds. */
bool TakeStrip::takeFits (double seconds) const noexcept
{
    return shown.scan != nullptr && ! shown.scan->isEmpty() && takeEnd() - takeStart() <= seconds;
}

/** Where the view starts for the take to sit in its middle. */
double TakeStrip::framed (double seconds) const noexcept
{
    return takeStart() - 0.5 * (seconds - (takeEnd() - takeStart()));
}

/** The view never leaves the take: its middle stays on it. */
double TakeStrip::limited (double start) const noexcept
{
    return juce::jlimit (takeStart() - 0.5 * viewSeconds, takeEnd() - 0.5 * viewSeconds, start);
}

float TakeStrip::xOf (double seconds) const noexcept
{
    return viewSeconds > 0.0 ? (float) ((seconds - viewStart) / viewSeconds * (double) lane.getWidth()) : 0.0f;
}

bool TakeStrip::isFull (const scan::Mark& mark) const noexcept
{
    return scan::reductionDb (mark, shown.settings) >= fullFromDb;
}

/** `each (mark, left, right)` for every mark with something in the view; in
    pixels from the left of the lane, not cut to it. */
template <typename Each>
void TakeStrip::eachMarkInView (Each&& each) const
{
    const auto& scanned = shown.scan;

    if (scanned == nullptr || scanned->isEmpty() || viewSeconds <= 0.0)
        return;

    const double rate = scanned->getSampleRate();
    const double viewEnd = viewStart + viewSeconds;

    // In the order of the song.
    for (const auto& mark : scanned->getMarks())
    {
        const double start = (double) mark.start / rate;

        if (start > viewEnd)
            break;

        const double end = (double) (mark.start + mark.length) / rate;

        if (end >= viewStart)
            each (mark, xOf (start), xOf (end));
    }
}

std::vector<TakeStrip::ShownMark> TakeStrip::getShownMarks() const
{
    std::vector<ShownMark> marks;
    const float width = (float) lane.getWidth();

    eachMarkInView ([&] (const scan::Mark& mark, float left, float right)
    {
        ShownMark one;
        one.kind = mark.kind;
        one.full = isFull (mark);
        one.choice = mark.choice;
        one.start = mark.start;

        if (mark.kind == scan::Kind::breath)
        {
            one.left = juce::jmax (0.0f, left);
            one.right = juce::jmin (width, right);
        }
        else
        {
            // A line, where the noise starts.
            if (left < 0.0f || left > width)
                return;

            one.left = one.right = left;
        }

        marks.push_back (one);
    });

    return marks;
}

/** The mark the mouse has at this place of the lane. */
std::optional<TakeStrip::ShownMark> TakeStrip::markAt (float x) const
{
    std::optional<ShownMark> found;
    const auto marks = getShownMarks();

    // A line first, as far as it reaches: it is the smaller target. Of two, the closer.
    float closest = lineReach;

    for (const auto& mark : marks)
        if (mark.kind != scan::Kind::breath && std::abs (x - mark.left) <= closest)
        {
            closest = std::abs (x - mark.left);
            found = mark;
        }

    if (found.has_value())
        return found;

    // Then a range, wide enough to aim at. Of two, the one whose middle is closer.
    closest = std::numeric_limits<float>::max();

    for (const auto& mark : marks)
    {
        if (mark.kind != scan::Kind::breath)
            continue;

        const float reach = 0.5f * juce::jmax (mark.right - mark.left, narrowestRange);
        const float away = std::abs (x - 0.5f * (mark.left + mark.right));

        if (away <= reach && away < closest)
        {
            closest = away;
            found = mark;
        }
    }

    return found;
}

juce::String TakeStrip::describeAt (float x) const
{
    const auto mark = markAt (x);

    if (! mark.has_value())
        return {};

    const bool isBreath = mark->kind == scan::Kind::breath, isPop = mark->kind == scan::Kind::pop;
    const auto& settings = shown.settings;

    auto text = theme::utf8 (isBreath ? "Respiration — " : isPop ? "Pop — " : "Bruit de bouche — ")
              + theme::utf8 (isBreath ? (mark->full ? "retirée" : "laissée")
                                      : ! mark->full ? "laissé" : isPop ? "atténué" : "retiré");

    // Out of play: nothing is taken and no click changes that; why.
    if (scan::isOutOfPlay (mark->kind, settings))
    {
        const bool switchedOn = isBreath ? settings.breathOn : isPop ? settings.popOn : settings.mouthOn;
        return text + theme::utf8 (! switchedOn ? " (module éteint)" : isBreath || isPop ? " (Quantité à 0)" : " (Sensibilité à 0)");
    }

    if (mark->choice != scan::Choice::automatic)
        return text + theme::utf8 (" (ton choix) · clic droit : automatique");

    return text + theme::utf8 (mark->full ? " · clic : garder" : isPop ? " · clic : atténuer" : " · clic : retirer");
}

void TakeStrip::clickAt (float x, bool handBack)
{
    if (const auto mark = markAt (x))
        choose ({ mark->kind, mark->start }, handBack);
}

/** A click on this noise, wherever its mark is by now - out of the view, even. */
void TakeStrip::choose (Aimed noise, bool handBack)
{
    if (shown.scan == nullptr || scan::isOutOfPlay (noise.kind, shown.settings))
        return;

    for (const auto& mark : shown.scan->getMarks())
    {
        if (mark.kind != noise.kind || mark.start != noise.start)
            continue;

        auto wanted = scan::Choice::automatic;

        // What was decided by hand is turned over; what the settings decided, too.
        if (! handBack)
            wanted = mark.choice == scan::Choice::removed ? scan::Choice::kept
                   : mark.choice == scan::Choice::kept    ? scan::Choice::removed
                   : isFull (mark)                        ? scan::Choice::kept
                                                          : scan::Choice::removed;

        owner.setMarkChoice (mark.kind, mark.start, wanted);
        refresh();
        return;
    }
}

/** The loudest 10 ms under each column of the lane, as a height: nothing
    under -66 dB, all of it from -6 dB. Decibels, not amplitude, so that a
    soft word still stands out of a pause. */
const std::vector<float>& TakeStrip::contourInView() const
{
    const int width = lane.getWidth();

    if (contourOf == shown.scan && (int) contour.size() == width
        && juce::exactlyEqual (contourStart, viewStart) && juce::exactlyEqual (contourSeconds, viewSeconds))
        return contour;

    contourOf = shown.scan;
    contourStart = viewStart;
    contourSeconds = viewSeconds;
    contour.assign ((size_t) juce::jmax (0, width), 0.0f);

    if (shown.scan == nullptr || shown.scan->isEmpty() || width <= 0 || viewSeconds <= 0.0)
        return contour;

    const double cell = (double) shown.scan->getCellSamples() / shown.scan->getSampleRate();
    const double column = viewSeconds / (double) width;

    for (const auto& passage : shown.scan->getPassages())
    {
        const auto numCells = (std::int64_t) passage.cells.size();
        const double from = (double) passage.firstCell * cell, to = from + (double) numCells * cell;

        if (numCells == 0 || to <= viewStart || from >= viewStart + viewSeconds)
            continue;

        const int first = juce::jlimit (0, width - 1, (int) std::floor ((from - viewStart) / column));
        const int last = juce::jlimit (0, width - 1, (int) std::ceil ((to - viewStart) / column) - 1);

        for (int x = first; x <= last; ++x)
        {
            const double columnFrom = viewStart + (double) x * column - from;
            const auto firstCell = juce::jmax ((std::int64_t) 0, (std::int64_t) std::floor (columnFrom / cell));
            const auto lastCell = juce::jmin (numCells - 1, (std::int64_t) std::ceil ((columnFrom + column) / cell) - 1);
            std::uint8_t loudest = 0;

            for (auto i = firstCell; i <= lastCell; ++i)
                loudest = juce::jmax (loudest, passage.cells[(size_t) i].level);

            if (loudest > 0)
            {
                scan::Cell heard;
                heard.level = loudest;
                contour[(size_t) x] = juce::jmax (contour[(size_t) x],
                                                  juce::jlimit (0.0f, 1.0f, (scan::levelDbOf (heard) - contourFloorDb) / contourRangeDb));
            }
        }
    }

    return contour;
}

float TakeStrip::getContourAt (float x) const
{
    const auto& heights = contourInView();
    const int column = (int) std::floor (x);
    return column >= 0 && column < (int) heights.size() ? heights[(size_t) column] : 0.0f;
}

float TakeStrip::getPlayheadX() const
{
    if (shown.playSeconds < 0.0)
        return -1.0f;

    const float x = xOf (shown.playSeconds);
    return x >= 0.0f && x <= (float) lane.getWidth() ? x : -1.0f;
}

juce::String TakeStrip::getTooltip()
{
    const auto mouse = getMouseXYRelative();
    return lane.getBounds().contains (mouse) ? describeAt ((float) (mouse.x - lane.getX())) : juce::String();
}

//==============================================================================
TakeStrip::Shown TakeStrip::read() const
{
    auto& engine = owner.getScanEngine();
    const double rate = owner.getSampleRate();

    Shown now;
    now.scan = engine.getScan();
    now.status = engine.getStatus();
    now.shiftMs = engine.getShiftMs();
    now.armed = engine.isArmed();
    now.playing = engine.isPlaying();
    now.rate = rate;
    now.dropped = engine.hasDroppedPassage();

    const auto lastExport = engine.getExportSummary();
    now.exported = exportText (lastExport);
    now.exportWentWrong = lastExport.known && lastExport.otherRate;

    if (rate > 0.0)
    {
        const auto position = engine.getPlayPosition();
        now.playSeconds = position >= 0 ? (double) position / rate : -1.0;

        for (const auto& span : engine.getChangedSpans())
            now.changed.emplace_back ((double) span.first / rate, (double) span.second / rate);
    }

    const auto percent = [this] (const char* id)
    {
        return 0.01f * owner.getState().getRawParameterValue (id)->load();
    };

    using Cleaner = LaVoixProcessor::Cleaner;
    now.settings.popOn = owner.isCleanerOn (Cleaner::antiPop);
    now.settings.breathOn = owner.isCleanerOn (Cleaner::breaths);
    now.settings.mouthOn = owner.isCleanerOn (Cleaner::mouth);
    now.settings.popAmount = percent (ParamIDs::popAmount);
    now.settings.breathAmount = percent (ParamIDs::breathAmount);
    now.settings.breathSensitivity = 0.01f * owner.getBreathSensitivity();
    now.settings.mouthSensitivity = percent (ParamIDs::mouthSens);
    return now;
}

void TakeStrip::refresh()
{
    auto now = read();

    // What is being scanned, from where the capture began to where it is.
    if (now.status == Status::scanning && now.playSeconds >= 0.0)
    {
        now.liveFrom = shown.liveFrom < 0.0 ? now.playSeconds : juce::jmin (shown.liveFrom, now.playSeconds);
        now.liveTo = juce::jmax (shown.liveTo, now.playSeconds);
    }
    else if (now.status == Status::digesting)
    {
        now.liveFrom = shown.liveFrom;
        now.liveTo = shown.liveTo;
    }

    // A question does not wait for ever, and falls once there is nothing left to forget.
    const auto time = juce::Time::getMillisecondCounter();

    const auto stillAsked = [time] (Question& question, bool somethingToForget)
    {
        if (question.isAsked() && ((juce::int32) (time - question.until) >= 0 || ! somethingToForget))
            question = {};

        return question.isAsked();
    };

    now.erasing = stillAsked (eraseQuestion, ! now.scan->isEmpty());
    now.handingBack = stillAsked (autoQuestion, now.scan->hasChoices());

    // The view.
    const double seconds = owner.getStripSeconds();
    const bool scaleChanged = started && ! same (seconds, viewSeconds);
    const bool scanChanged = ! started || now.scan != shown.scan;
    const double middle = viewStart + 0.5 * viewSeconds;
    const bool follows = now.playing && now.playSeconds >= 0.0;

    // The questions below are asked of the take and the playback as they are now.
    const bool moved = scanChanged || ! same (now.playSeconds, shown.playSeconds);
    shown.scan = now.scan;
    shown.playSeconds = now.playSeconds;
    viewSeconds = seconds;

    if (follows)
    {
        // All of the take on show, and the playback within it: nothing
        // moves but the playhead. Otherwise the playhead stays in the
        // middle and the take passes under it.
        const double still = framed (seconds);
        const bool inSight = takeFits (seconds) && now.playSeconds >= still && now.playSeconds <= still + seconds;
        viewStart = inSight ? still : now.playSeconds - 0.5 * seconds;
    }
    else if (following || scanChanged || scaleChanged)
    {
        if (takeFits (seconds))
            viewStart = framed (seconds);
        else if (! started)
            viewStart = now.playSeconds >= 0.0 ? limited (now.playSeconds - 0.5 * seconds) : takeStart();
        else if (scaleChanged)
            viewStart = limited (middle - 0.5 * seconds);
        else
            viewStart = limited (viewStart);
    }

    following = follows;
    started = true;
    now.viewStart = viewStart;
    now.viewSeconds = viewSeconds;
    show (std::move (now), moved);
}

void TakeStrip::show (Shown now, bool somethingElseChanged)
{
    const bool changed = somethingElseChanged || ! (now == shown);
    shown = std::move (now);

    const bool empty = shown.scan == nullptr || shown.scan->isEmpty();
    statusText = statusTextFor (shown.status, shown.shiftMs, empty ? 0.0 : shown.scan->getSampleRate(), shown.rate);
    statusColour = statusColourFor (shown.status);

    const bool busy = shown.status == Status::scanning || shown.status == Status::digesting;
    hintText = empty && ! busy ? theme::utf8 ("Appuie sur Scanner, puis lance la lecture") : juce::String();

    // Under the lane, what most needs doing something about: a passage on
    // show that is no longer the take; a passage the plugin could not keep
    // up with; failing those, what the last export made of the take.
    summaryText.clear();
    bool asksSomething = true;

    for (const auto& span : shown.changed)
        if (span.second > viewStart && span.first < viewStart + viewSeconds)
        {
            summaryText = theme::utf8 ("Prise modifiée ici : re-scanne ce passage");
            break;
        }

    if (summaryText.isEmpty() && shown.dropped)
        summaryText = theme::utf8 ("Un passage n'a pas pu être scanné : re-scanne-le");

    if (summaryText.isEmpty())
    {
        summaryText = shown.exported;
        asksSomething = shown.exportWentWrong;
    }

    status.setText (statusText, juce::dontSendNotification);
    summary.setText (summaryText, juce::dontSendNotification);
    summary.setColour (juce::Label::textColourId, asksSomething && summaryText.isNotEmpty() ? theme::warning : theme::textDim);
    scale.setText (scaleText (viewSeconds), juce::dontSendNotification);

    scanButton.setButtonText (shown.armed ? theme::utf8 ("Arrêter") : juce::String ("Scanner"));
    scanButton.setColour (juce::TextButton::buttonColourId, shown.armed ? theme::danger.withMultipliedSaturation (0.8f).darker (0.5f)
                                                                         : theme::inset);

    // A scan made at another sample rate must be erased before anything is scanned.
    scanButton.setEnabled (shown.status != Status::otherRate);

    const auto asking = theme::warning.darker (0.6f);
    eraseButton.setButtonText (shown.erasing ? "Effacer ?" : "Effacer");
    eraseButton.setColour (juce::TextButton::buttonColourId, shown.erasing ? asking : theme::inset);
    eraseButton.setEnabled (! empty);
    allAuto.setButtonText (shown.handingBack ? "Tout auto ?" : "Tout auto");
    allAuto.setColour (juce::TextButton::buttonColourId, shown.handingBack ? asking : theme::inset);
    allAuto.setEnabled (! empty && shown.scan->hasChoices());

    const int step = scaleStepOf (viewSeconds);
    zoomIn.setEnabled (step > 0);
    zoomOut.setEnabled (canWiden());

    if (changed)
        repaint();
}

/** Wider only until all of the take is on show. */
bool TakeStrip::canWiden() const noexcept
{
    const double wanted = juce::jmax (LaVoixProcessor::defaultStripSeconds, takeEnd() - takeStart());
    return viewSeconds < wanted && scaleStepOf (viewSeconds) < 10;
}

void TakeStrip::zoom (bool closer)
{
    const int step = scaleStepOf (owner.getStripSeconds());

    if (closer)
        owner.setStripSeconds (scaleOfStep (step - 1));
    else if (canWiden())
        owner.setStripSeconds (scaleOfStep (step + 1));

    refresh();
}

void TakeStrip::scanClicked()
{
    auto& engine = owner.getScanEngine();
    engine.setArmed (! engine.isArmed());
    refresh();
}

/** A click on a button that asks first. True when it is the answer: the
    question was asked, and long enough ago for this not to be the second
    click of a double-click - which leaves the question as it is. Otherwise
    the question is asked, and the other button's falls: one at a time. */
bool TakeStrip::confirms (Question& question, Question& other)
{
    const auto time = juce::Time::getMillisecondCounter();

    if (question.isAsked())
    {
        if ((juce::int32) (time - question.askedAt) < confirmGuardMs)
            return false;

        question = {};
        return true;
    }

    other = {};
    question.askedAt = time;
    question.until = juce::jmax ((juce::uint32) 1, time + (juce::uint32) eraseConfirmMs); // never 0, which says that nothing is asked
    return false;
}

void TakeStrip::eraseClicked()
{
    if (confirms (eraseQuestion, autoQuestion))
        owner.getScanEngine().erase();

    refresh();
}

void TakeStrip::allAutoClicked()
{
    if (confirms (autoQuestion, eraseQuestion))
        owner.clearMarkChoices();

    refresh();
}

void TakeStrip::scrollBy (double seconds)
{
    if (following)
        return;

    viewStart = limited (viewStart + seconds);
    refresh();
}

//==============================================================================
void TakeStrip::mouseDown (const juce::MouseEvent& event)
{
    dragStart = viewStart;
    scrolled = false;
    handsBack = event.mods.isRightButtonDown() || event.mods.isCtrlDown() || event.mods.isAltDown();
    aimed.reset();

    // The mark under the hand now: during playback it will have moved on
    // by the time the button is let go.
    const auto laneBox = lane.getBounds();

    if (laneBox.contains (event.getPosition()))
        if (const auto mark = markAt (event.position.x - (float) laneBox.getX()))
            aimed = Aimed { mark->kind, mark->start };
}

void TakeStrip::mouseDrag (const juce::MouseEvent& event)
{
    if (lane.getWidth() <= 0 || ! lane.getBounds().contains (event.getMouseDownPosition()))
        return;

    // Beyond what a hand trembles by, this is scrolling: no click will come of it.
    if (event.getDistanceFromDragStart() > clickSlack)
        scrolled = true;

    // The take follows the hand.
    const double wanted = dragStart - (double) event.getDistanceFromDragStartX() / (double) lane.getWidth() * viewSeconds;
    scrollBy (wanted - viewStart);
}

void TakeStrip::mouseUp (const juce::MouseEvent& event)
{
    const auto wanted = std::exchange (aimed, std::nullopt);

    if (wanted.has_value() && ! scrolled && lane.getBounds().contains (event.getPosition()))
        choose (*wanted, handsBack);
}

/** A hand over a mark that takes a click. */
void TakeStrip::mouseMove (const juce::MouseEvent& event)
{
    bool takesAClick = false;

    if (lane.getBounds().contains (event.getPosition()))
        if (const auto mark = markAt (event.position.x - (float) lane.getX()))
            takesAClick = ! scan::isOutOfPlay (mark->kind, shown.settings);

    setMouseCursor (takesAClick ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
}

void TakeStrip::mouseExit (const juce::MouseEvent&)
{
    setMouseCursor (juce::MouseCursor::NormalCursor);
}

void TakeStrip::mouseWheelMove (const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel)
{
    if (! lane.getBounds().contains (event.getPosition()))
        return;

    const float moved = std::abs (wheel.deltaX) > std::abs (wheel.deltaY) ? wheel.deltaX : wheel.deltaY;
    scrollBy (-(double) moved * 0.5 * viewSeconds);
}

//==============================================================================
void TakeStrip::paint (juce::Graphics& g)
{
    theme::drawPanel (g, getLocalBounds().toFloat());
    theme::drawTitle (g, { pad, rowTop, titleWidth, rowHeight }, "LA PRISE", theme::cleaning);

    // What the plugin is doing: a dot, then the words.
    g.setColour (statusColour);
    g.fillEllipse (juce::Rectangle<float> ((float) dotSize, (float) dotSize)
                       .withCentre ({ (float) status.getX() - 6.0f - 0.5f * (float) dotSize, (float) status.getBounds().getCentreY() }));

    const auto well = lane.getBounds().toFloat();
    theme::drawWell (g, well);

    {
        juce::Graphics::ScopedSaveState clipped (g);
        g.reduceClipRegion (lane.getBounds().reduced (1));

        const float left = well.getX(), top = well.getY() + 1.0f, bottom = well.getBottom() - 1.0f;

        const auto stretch = [&] (double fromSeconds, double toSeconds)
        {
            return juce::Rectangle<float>::leftTopRightBottom (left + xOf (fromSeconds), top, left + xOf (toSeconds), bottom);
        };

        // What was scanned, a little lighter than the lane.
        if (shown.scan != nullptr && ! shown.scan->isEmpty())
        {
            const double rate = shown.scan->getSampleRate();
            const double cell = (double) shown.scan->getCellSamples() / rate;

            for (const auto& passage : shown.scan->getPassages())
            {
                const double from = (double) passage.firstCell * cell;
                const auto area = stretch (from, from + (double) passage.cells.size() * cell);

                if (area.getRight() < well.getX() || area.getX() > well.getRight())
                    continue;

                g.setColour (theme::text.withAlpha (0.06f));
                g.fillRect (area);
                g.setColour (theme::textDim.withAlpha (0.4f));
                g.drawRect (area, 1.0f);
            }

            // The take itself: tall where it sings, flat in its pauses -
            // orange where it was not recognised.
            const auto& heights = contourInView();
            const float middle = 0.5f * (top + bottom), reach = 0.5f * (bottom - top) - contourMargin;
            std::vector<char> notRecognised (heights.size(), 0);

            for (const auto& span : shown.changed)
            {
                const int from = juce::jmax (0, (int) std::floor (xOf (span.first)));
                const int to = juce::jmin ((int) heights.size(), (int) std::ceil (xOf (span.second)));

                for (int x = from; x < to; ++x)
                    notRecognised[(size_t) x] = 1;
            }

            juce::RectangleList<float> recognised, changedOnes;

            for (size_t x = 0; x < heights.size(); ++x)
                if (heights[x] > 0.0f)
                {
                    const float half = juce::jmax (0.5f, heights[x] * reach);
                    (notRecognised[x] != 0 ? changedOnes : recognised)
                        .addWithoutMerging ({ left + (float) x, middle - half, 1.0f, 2.0f * half });
                }

            g.setColour (theme::textDim.withAlpha (0.55f));
            g.fillRectList (recognised);
            g.setColour (theme::warning.withAlpha (0.75f));
            g.fillRectList (changedOnes);
        }

        // What is being scanned.
        if (shown.liveFrom >= 0.0 && shown.liveTo > shown.liveFrom)
        {
            g.setColour (theme::danger.withAlpha (0.22f));
            g.fillRect (stretch (shown.liveFrom, shown.liveTo));
        }

        // Where the take was not recognised.
        for (const auto& span : shown.changed)
        {
            const auto area = stretch (span.first, span.second);
            g.setColour (theme::warning.withAlpha (0.12f));
            g.fillRect (area);
            g.setColour (theme::warning);
            g.drawRect (area, 1.0f);
        }

        // The noises. One decided by hand is signed in the clear colour,
        // full or faint: a dot above it, and an edging around a range.
        const float headY = well.getY() + 10.0f, footY = well.getBottom() - 5.0f;
        const auto dot = juce::Rectangle<float> (signSize, signSize);

        eachMarkInView ([&] (const scan::Mark& mark, float markLeft, float markRight)
        {
            const bool full = isFull (mark);
            const bool byHand = mark.choice != scan::Choice::automatic;

            if (mark.kind == scan::Kind::breath)
            {
                const auto range = juce::Rectangle<float>::leftTopRightBottom (left + markLeft, well.getY() + 16.0f,
                                                                               juce::jmax (left + markLeft + 2.0f, left + markRight), footY);
                g.setColour (theme::cleaning.withAlpha (full ? 0.45f : 0.15f));
                g.fillRoundedRectangle (range, 3.0f);

                if (byHand)
                {
                    g.setColour (theme::text.withAlpha (0.8f));
                    g.drawRoundedRectangle (range.reduced (0.5f), 3.0f, 1.0f);

                    // Over the middle of what is in sight of it.
                    const float middleX = 0.5f * (juce::jmax (range.getX(), well.getX()) + juce::jmin (range.getRight(), well.getRight()));
                    g.setColour (theme::text);
                    g.fillEllipse (dot.withCentre ({ middleX, well.getY() + 10.5f }));
                }

                return;
            }

            const float x = left + markLeft;
            const auto head = juce::Rectangle<float> (7.0f, 7.0f).withCentre ({ x, headY });
            g.setColour (theme::cleaning.withAlpha (full ? 0.9f : 0.3f));
            g.fillRect (juce::Rectangle<float>::leftTopRightBottom (x - 0.75f, headY, x + 0.75f, footY));

            if (mark.kind == scan::Kind::click)
                g.fillEllipse (head);
            else
                g.fillRect (head);

            if (byHand)
            {
                g.setColour (theme::text);
                g.fillEllipse (dot.withCentre ({ x, well.getY() + 4.0f }));
            }
        });

        // Where the song is.
        const float playhead = getPlayheadX();

        if (playhead >= 0.0f)
        {
            g.setColour (theme::text);
            g.fillRect (juce::Rectangle<float>::leftTopRightBottom (left + playhead - 0.75f, top, left + playhead + 0.75f, bottom));
        }
    }

    if (hintText.isNotEmpty())
    {
        g.setColour (theme::textDim);
        g.setFont (theme::labelFont());
        g.drawText (hintText, lane.getBounds(), juce::Justification::centred, false);
    }

    // What the three marks are, once there is a take to show them on.
    if (shown.scan != nullptr && ! shown.scan->isEmpty())
    {
        struct Entry
        {
            scan::Kind kind;
            const char* name;
        };

        const Entry entries[] = { { scan::Kind::pop, "pop" },
                                  { scan::Kind::click, "bruit de bouche" },
                                  { scan::Kind::breath, "respiration" } };

        const auto font = theme::valueFont();
        g.setFont (font);
        auto row = juce::Rectangle<float> ((float) (getWidth() - pad - legendWidth), (float) summaryTop,
                                           (float) legendWidth, (float) summaryHeight);

        // From the right.
        for (const auto& entry : entries)
        {
            const juce::String name (entry.name);
            const float width = juce::GlyphArrangement::getStringWidth (font, name);
            g.setColour (theme::textDim);
            g.drawText (name, row.removeFromRight (width + 1.0f), juce::Justification::centredLeft, false);
            row.removeFromRight (5.0f);

            const auto icon = row.removeFromRight (12.0f);
            const float middleY = icon.getCentreY();
            g.setColour (theme::cleaning.withAlpha (0.9f));

            if (entry.kind == scan::Kind::breath)
            {
                g.setColour (theme::cleaning.withAlpha (0.45f));
                g.fillRoundedRectangle (icon.withSizeKeepingCentre (12.0f, 8.0f), 2.0f);
            }
            else
            {
                const auto head = juce::Rectangle<float> (6.0f, 6.0f).withCentre ({ icon.getCentreX(), middleY - 3.0f });
                g.fillRect (juce::Rectangle<float>::leftTopRightBottom (icon.getCentreX() - 0.75f, middleY - 3.0f,
                                                                       icon.getCentreX() + 0.75f, middleY + 6.0f));

                if (entry.kind == scan::Kind::click)
                    g.fillEllipse (head);
                else
                    g.fillRect (head);
            }

            row.removeFromRight (14.0f);
        }
    }
}
