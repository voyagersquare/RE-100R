#include "WarpView.h"

#include <cmath>

namespace re100r
{

juce::String formatTime (double s, bool millis)
{
    const bool neg = s < 0;
    s = std::abs (s);
    const int m = (int) (s / 60.0);
    const double sec = s - m * 60.0;
    auto secStr = millis ? juce::String (sec, 3) : juce::String (sec, 1);
    if (sec < 10.0) secStr = "0" + secStr;
    return (neg ? "-" : "") + juce::String (m) + ":" + secStr;
}

namespace
{
    constexpr float rulerH = 24.0f;
    constexpr float overviewH = 22.0f;
    constexpr float axisH = 16.0f;
    constexpr float markerHitPx = 7.0f;
    const juce::Colour trimColour (0xffe2b33c);
}

//==============================================================================
WarpView::WarpView (WarpMap& m, const PeakCache& p) : map (m), peaks (p)
{
    setOpaque (true);
    setWantsKeyboardFocus (false);

    rangeBox.addItem (juce::String::fromUTF8 ("\xc3\x97" "2"), 1);
    rangeBox.addItem (juce::String::fromUTF8 ("\xc3\x97" "4"), 2);
    rangeBox.addItem (juce::String::fromUTF8 ("\xc3\x97" "8"), 3);
    rangeBox.setSelectedId (1, juce::dontSendNotification);
    rangeBox.setTooltip ("Vertical range of the playback-rate curve");
    rangeBox.onChange = [this]
    {
        curveRange = std::pow (2.0, (double) rangeBox.getSelectedId());
        repaint();
    };
    addAndMakeVisible (rangeBox);

    optionsButton.onClick = [this]
    {
        juce::PopupMenu menu;
        menu.addSectionHeader ("View");
        menu.addItem (1, "Snap markers to beat grid", true, snapToGrid);
        menu.addItem (2, "Show transients", true, showTransients);
        menu.addItem (3, "Follow playhead", true, follow);
        menu.addSeparator();
        menu.addItem (4, "Zoom to fit");
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&optionsButton),
                            [safe = juce::Component::SafePointer<WarpView> (this)] (int r)
                            {
                                if (safe == nullptr) return;
                                if (r == 1) safe->snapToGrid = ! safe->snapToGrid;
                                if (r == 2) safe->showTransients = ! safe->showTransients;
                                if (r == 3) safe->follow = ! safe->follow;
                                if (r == 4) safe->zoomToFit();
                                if (r > 0 && safe->onViewOptionsChanged) safe->onViewOptionsChanged();
                                safe->repaint();
                            });
    };
    addAndMakeVisible (optionsButton);
}

void WarpView::setSource (double sr, int64_t n)
{
    sampleRate = sr;
    numSamples = n;
    selected = hovered = -1;
    zoomToFit();
}

void WarpView::setSpeed (double s)
{
    if (std::abs (s - speed) < 1.0e-9) return;
    // keep the view showing the same musical region
    const double k = speed / s;
    viewStart *= k;
    viewEnd *= k;
    speed = s;
    clampView();
    repaint();
}

void WarpView::setGrid (double sourceBpm, double firstBeat)
{
    bpm = sourceBpm;
    gridOffset = firstBeat;
    repaint();
}

void WarpView::setPlayhead (double srcSeconds, bool isPlaying)
{
    playheadSrc = srcSeconds;
    playing = isPlaying;

    if (follow && playing && drag == Drag::none)
    {
        const double t = map.warpedAt (srcSeconds) / speed;
        const double span = viewEnd - viewStart;
        if (t > viewStart + span * 0.92 || t < viewStart)
        {
            viewStart = t - span * 0.08;
            viewEnd = viewStart + span;
            clampView();
        }
    }
    repaint();
}

void WarpView::setLoop (bool enabled, double s0, double s1)
{
    loopOn = enabled;
    loopStartSrc = s0;
    loopEndSrc = s1;
    repaint();
}

//==============================================================================
juce::Rectangle<float> WarpView::rulerArea() const    { return getLocalBounds().toFloat().removeFromTop (rulerH); }
juce::Rectangle<float> WarpView::overviewArea() const { return getLocalBounds().toFloat().removeFromBottom (overviewH); }
juce::Rectangle<float> WarpView::mainArea() const
{
    return getLocalBounds().toFloat().withTrimmedTop (rulerH).withTrimmedBottom (overviewH);
}

double WarpView::outLength() const noexcept { return map.warpedLength() / speed; }

float WarpView::timeToX (double t) const noexcept
{
    const auto a = mainArea();
    return a.getX() + (float) ((t - viewStart) / (viewEnd - viewStart)) * a.getWidth();
}

double WarpView::xToTime (float x) const noexcept
{
    const auto a = mainArea();
    return viewStart + (double) ((x - a.getX()) / a.getWidth()) * (viewEnd - viewStart);
}

double WarpView::markerOutTime (int i) const noexcept { return map.getMarkers()[(size_t) i].warped / speed; }

float WarpView::curveYForRate (double rate, juce::Rectangle<float> a) const noexcept
{
    const auto mid = a.getCentreY();
    const double v = std::log2 (juce::jmax (1.0e-3, rate)) / std::log2 (curveRange);
    return mid - (float) juce::jlimit (-1.1, 1.1, v) * (a.getHeight() * 0.5f - 22.0f);
}

void WarpView::clampView()
{
    const double len = juce::jmax (0.5, outLength());
    double span = juce::jlimit (0.01, len * 1.5 + 1.0, viewEnd - viewStart);
    viewStart = juce::jlimit (-span * 0.25, juce::jmax (0.0, len - span * 0.75), viewStart);
    viewEnd = viewStart + span;
}

void WarpView::zoomToFit()
{
    const double len = juce::jmax (0.5, outLength());
    viewStart = -len * 0.01;
    viewEnd = len * 1.01;
    repaint();
}

void WarpView::zoomBy (double factor, double anchor)
{
    const double newSpan = juce::jlimit (0.01, juce::jmax (0.5, outLength()) * 1.5 + 1.0, (viewEnd - viewStart) * factor);
    const double rel = (anchor - viewStart) / (viewEnd - viewStart);
    viewStart = anchor - rel * newSpan;
    viewEnd = viewStart + newSpan;
    clampView();
    repaint();
}

//==============================================================================
int WarpView::hitMarker (juce::Point<float> p) const
{
    const auto a = mainArea().getUnion (rulerArea());
    if (! a.contains (p)) return -1;

    int best = -1;
    float bestD = markerHitPx;
    for (int i = 0; i < map.size(); ++i)
    {
        const float d = std::abs (timeToX (markerOutTime (i)) - p.x);
        if (d <= bestD) { bestD = d; best = i; }
    }
    return best;
}

double WarpView::snapWarped (double warped) const
{
    if (! snapToGrid || bpm <= 0.0)
        return warped;

    // subdivide the beat when zoomed in so that grid lines are at least ~12 px apart
    const double beat = 60.0 / bpm;
    const double pxPerWarpedSec = mainArea().getWidth() / ((viewEnd - viewStart) * speed);
    double step = beat;
    while (step * pxPerWarpedSec > 48.0 && step > beat / 16.0) step *= 0.5;
    while (step * pxPerWarpedSec < 12.0) step *= 2.0;

    const double snapped = gridOffset + std::round ((warped - gridOffset) / step) * step;
    const double tolPx = 10.0;
    return std::abs (snapped - warped) * pxPerWarpedSec <= tolPx ? snapped : warped;
}

double WarpView::snapSourceToTransient (double src, float tolPx) const
{
    if (analysis == nullptr || analysis->transients.empty())
        return src;

    const float x = timeToX (map.warpedAt (src) / speed);
    double best = src;
    float bestD = tolPx;
    for (const auto& t : analysis->transients)
    {
        const float d = std::abs (timeToX (map.warpedAt (t.time) / speed) - x);
        if (d < bestD) { bestD = d; best = t.time; }
    }
    return best;
}

void WarpView::edited (bool commit)
{
    repaint();
    if (onMarkersEdited) onMarkersEdited (commit);
}

//==============================================================================
double WarpView::trimStartOut() const noexcept { return map.warpedAt (edit.trimStart) / speed; }
double WarpView::trimEndOut() const noexcept   { return map.warpedAt (edit.endOr (sourceLength())) / speed; }
float WarpView::fadeHandleY() const noexcept   { return mainArea().getY() + 46.0f; }

WarpView::Drag WarpView::hitEditHandle (juce::Point<float> p) const
{
    if (numSamples == 0) return Drag::none;
    const auto a = mainArea();
    if (! a.contains (p)) return Drag::none;

    const float xs = timeToX (trimStartOut()), xe = timeToX (trimEndOut());
    const float fiX = timeToX (trimStartOut() + edit.fadeIn), foX = timeToX (trimEndOut() - edit.fadeOut);
    const float fy = fadeHandleY();
    if (p.getDistanceFrom ({ fiX, fy }) <= 8.0f) return Drag::fadeIn;
    if (p.getDistanceFrom ({ foX, fy }) <= 8.0f) return Drag::fadeOut;

    // trim flags live in a band just above the time axis
    const float bandBottom = a.getBottom() - axisH, bandTop = bandBottom - 26.0f;
    if (p.y >= bandTop && p.y <= bandBottom)
    {
        if (p.x >= xs - 4.0f && p.x <= xs + 12.0f) return Drag::trimStart;
        if (p.x >= xe - 12.0f && p.x <= xe + 4.0f) return Drag::trimEnd;
    }
    return Drag::none;
}

void WarpView::dragEdit (Drag d, double t, bool noSnap)
{
    const double len = sourceLength();
    const double outLen = outLength();
    auto toSrc = [&] (double outT)
    {
        double s = map.srcAt (juce::jlimit (0.0, outLen, outT) * speed);
        if (! noSnap) s = snapSourceToTransient (s, 8.0f);
        return s;
    };

    switch (d)
    {
        case Drag::trimStart:
            edit.trimStart = juce::jlimit (0.0, juce::jmax (0.0, edit.endOr (len) - 0.05), toSrc (t));
            if (edit.trimStart < 1.0e-4) edit.trimStart = 0.0;
            break;
        case Drag::trimEnd:
        {
            const double e = juce::jlimit (edit.trimStart + 0.05, len, toSrc (t));
            edit.trimEnd = e >= len - 1.0e-4 ? -1.0 : e;
            break;
        }
        case Drag::fadeIn:
        {
            const double region = trimEndOut() - trimStartOut();
            edit.fadeIn = juce::jlimit (0.0, juce::jmax (0.0, region - edit.fadeOut), t - trimStartOut());
            if (edit.fadeIn < 0.002) edit.fadeIn = 0.0;
            break;
        }
        case Drag::fadeOut:
        {
            const double region = trimEndOut() - trimStartOut();
            edit.fadeOut = juce::jlimit (0.0, juce::jmax (0.0, region - edit.fadeIn), trimEndOut() - t);
            if (edit.fadeOut < 0.002) edit.fadeOut = 0.0;
            break;
        }
        default: break;
    }
    // keep fades inside the (possibly shrunk) region
    const double region = juce::jmax (0.0, trimEndOut() - trimStartOut());
    if (edit.fadeIn + edit.fadeOut > region)
    {
        const double k = region / (edit.fadeIn + edit.fadeOut);
        edit.fadeIn *= k;
        edit.fadeOut *= k;
    }
}

void WarpView::editChanged (bool commit)
{
    repaint();
    if (onEditChanged) onEditChanged (edit, commit);
}

void WarpView::drawEditRegion (juce::Graphics& g, juce::Rectangle<float> a)
{
    const double len = sourceLength();
    const float xs = timeToX (trimStartOut()), xe = timeToX (trimEndOut());
    const float top = a.getY(), bottom = a.getBottom() - axisH;

    // dim everything outside the trim region
    g.setColour (juce::Colours::black.withAlpha (0.55f));
    if (xs > a.getX()) g.fillRect (juce::Rectangle<float> (a.getX(), top, xs - a.getX(), a.getHeight()));
    if (xe < a.getRight()) g.fillRect (juce::Rectangle<float> (xe, top, a.getRight() - xe, a.getHeight()));

    // fades: shade the attenuated part and draw the gain curve
    const float fy = fadeHandleY();
    auto drawFade = [&] (float x0, float x1, bool in)
    {
        if (std::abs (x1 - x0) < 1.0f) return;
        juce::Path curve, shade;
        const int steps = juce::jlimit (8, 200, (int) std::abs (x1 - x0) / 3);
        for (int i = 0; i <= steps; ++i)
        {
            const float k = (float) i / (float) steps;
            const float gain = in ? std::sin (k * juce::MathConstants<float>::halfPi)
                                  : std::cos (k * juce::MathConstants<float>::halfPi);
            const juce::Point<float> pt (x0 + (x1 - x0) * k, bottom - (bottom - fy) * gain);
            if (i == 0) curve.startNewSubPath (pt); else curve.lineTo (pt);
        }
        shade = curve;
        shade.lineTo (x1, top);
        shade.lineTo (x0, top);
        shade.closeSubPath();
        g.setColour (juce::Colours::black.withAlpha (0.32f));
        g.fillPath (shade);
        g.setColour (trimColour.withAlpha (0.85f));
        g.strokePath (curve, juce::PathStrokeType (1.5f));
    };
    drawFade (xs, timeToX (trimStartOut() + edit.fadeIn), true);
    drawFade (timeToX (trimEndOut() - edit.fadeOut), xe, false);

    // trim edges with flags (only drawn as lines once actually trimmed)
    auto drawEdge = [&] (float x, bool start, bool active, bool hot)
    {
        if (active)
        {
            g.setColour (trimColour.withAlpha (0.9f));
            g.fillRect (x - 0.75f, top, 1.5f, bottom - top);
        }
        juce::Path flag;
        const float fx = start ? x : x - 10.0f, fyTop = bottom - 24.0f;
        flag.addRoundedRectangle (fx, fyTop, 10.0f, 22.0f, 2.0f);
        g.setColour (trimColour.withAlpha (hot ? 1.0f : (active ? 0.85f : 0.45f)));
        g.fillPath (flag);
        g.setColour (juce::Colours::black.withAlpha (0.6f));
        for (int i = 0; i < 3; ++i)
            g.fillRect (fx + 3.0f, fyTop + 7.0f + i * 3.5f, 4.0f, 1.0f);
    };
    drawEdge (xs, true, edit.trimStart > 0.0, hoveredHandle == Drag::trimStart || drag == Drag::trimStart);
    drawEdge (xe, false, edit.endOr (len) < len, hoveredHandle == Drag::trimEnd || drag == Drag::trimEnd);

    // fade handles
    auto drawHandle = [&] (float x, bool hot, bool active)
    {
        auto r = juce::Rectangle<float> (9.0f, 9.0f).withCentre ({ x, fy });
        g.setColour (hot ? trimColour : (active ? trimColour.withAlpha (0.8f) : Colours::panelBg));
        g.fillRect (r);
        g.setColour (trimColour.withAlpha (active || hot ? 1.0f : 0.6f));
        g.drawRect (r, 1.2f);
    };
    drawHandle (timeToX (trimStartOut() + edit.fadeIn), hoveredHandle == Drag::fadeIn || drag == Drag::fadeIn, edit.fadeIn > 0.0);
    drawHandle (timeToX (trimEndOut() - edit.fadeOut), hoveredHandle == Drag::fadeOut || drag == Drag::fadeOut, edit.fadeOut > 0.0);

    if (drag == Drag::fadeIn || drag == Drag::fadeOut || drag == Drag::trimStart || drag == Drag::trimEnd)
    {
        juce::String t;
        if (drag == Drag::fadeIn)  t = "Fade in " + juce::String (edit.fadeIn * 1000.0, 0) + " ms";
        if (drag == Drag::fadeOut) t = "Fade out " + juce::String (edit.fadeOut * 1000.0, 0) + " ms";
        if (drag == Drag::trimStart) t = "Trim start " + formatTime (edit.trimStart);
        if (drag == Drag::trimEnd)   t = "Trim end " + formatTime (edit.endOr (len));
        const float x = drag == Drag::fadeIn || drag == Drag::trimStart ? juce::jmax (xs, timeToX (trimStartOut() + edit.fadeIn)) + 8.0f
                                                                         : juce::jmin (xe, timeToX (trimEndOut() - edit.fadeOut)) - 128.0f;
        g.setFont (Fonts::bold (11.5f));
        g.setColour (trimColour);
        g.drawText (t, juce::Rectangle<float> (x, fy - 7.0f, 120.0f, 14.0f), drag == Drag::fadeIn || drag == Drag::trimStart ? juce::Justification::left : juce::Justification::right);
    }
}

void WarpView::deleteSelectedMarker()
{
    if (selected >= 0 && selected < map.size())
    {
        map.removeMarker (selected);
        selected = hovered = -1;
        edited (true);
    }
}

void WarpView::addMarkersAtTransients()
{
    if (analysis == nullptr) return;
    for (const auto& t : analysis->transients)
        if (t.strength > 0.08f && map.findMarkerNear (map.warpedAt (t.time), 0.03) < 0)
            map.addMarkerAtSource (t.time);
    edited (true);
}

void WarpView::clearMarkers()
{
    map.clear();
    selected = hovered = -1;
    edited (true);
}

//==============================================================================
void WarpView::resized()
{
    auto a = mainArea().toNearestInt();
    optionsButton.setBounds (a.getRight() - 36, a.getY() + 8, 28, 26);
    rangeBox.setBounds (optionsButton.getX() - 72, a.getY() + 8, 66, 26);
    clampView();
}

void WarpView::paint (juce::Graphics& g)
{
    g.fillAll (Colours::panelBg);
    const auto main = mainArea();
    const auto ruler = rulerArea();

    g.setColour (Colours::headerBg.darker (0.15f));
    g.fillRect (ruler);

    if (numSamples == 0)
    {
        drawGrid (g, main, ruler);
        g.setColour (Colours::textDim);
        g.setFont (Fonts::bold (18.0f));
        g.drawText ("Drop an audio file or project here, or use File", main, juce::Justification::centred);
        g.setFont (Fonts::regular (13.0f));
        g.setColour (Colours::textFaint);
        g.drawText ("WAV  AIFF  FLAC  MP3  OGG  .re100r", main.translated (0.0f, 26.0f), juce::Justification::centred);
        drawOverview (g, overviewArea());
        return;
    }

    // loop region
    if (loopEndSrc > loopStartSrc)
    {
        const float x0 = timeToX (map.warpedAt (loopStartSrc) / speed);
        const float x1 = timeToX (map.warpedAt (loopEndSrc) / speed);
        const auto c = loopOn ? Colours::accent : Colours::textFaint;
        g.setColour (c.withAlpha (loopOn ? 0.06f : 0.03f));
        g.fillRect (juce::Rectangle<float> (x0, main.getY(), x1 - x0, main.getHeight()));
        g.setColour (c.withAlpha (loopOn ? 0.55f : 0.3f));
        g.fillRect (juce::Rectangle<float> (x0, ruler.getY() + 3.0f, x1 - x0, ruler.getHeight() - 6.0f).getIntersection (ruler));
    }

    drawGrid (g, main, ruler);
    {
        juce::Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (main.toNearestInt());
        drawWaveform (g, main);
        drawEditRegion (g, main);
        drawCurveAndMarkers (g, main);
    }

    // marker handles in the ruler
    for (int i = 0; i < map.size(); ++i)
    {
        const float x = timeToX (markerOutTime (i));
        if (x < main.getX() - 8 || x > main.getRight() + 8) continue;
        juce::Path tri;
        tri.addTriangle (x - 5.0f, ruler.getBottom() - 9.0f, x + 5.0f, ruler.getBottom() - 9.0f, x, ruler.getBottom() - 1.0f);
        g.setColour (Colours::node (i).withAlpha (i == selected || i == hovered ? 1.0f : 0.8f));
        g.fillPath (tri);
    }

    // playhead
    const float px = timeToX (map.warpedAt (playheadSrc) / speed);
    if (px >= main.getX() && px <= main.getRight())
    {
        g.setColour (juce::Colours::white.withAlpha (0.9f));
        g.fillRect (px - 0.75f, main.getY(), 1.5f, main.getHeight());
        juce::Path tri;
        tri.addTriangle (px - 6.0f, ruler.getY() + 2.0f, px + 6.0f, ruler.getY() + 2.0f, px, ruler.getY() + 11.0f);
        g.fillPath (tri);
    }

    drawInfo (g, main);
    drawOverview (g, overviewArea());

    g.setColour (Colours::divider);
    g.fillRect (ruler.getX(), ruler.getBottom() - 1.0f, ruler.getWidth(), 1.0f);
}

void WarpView::drawGrid (juce::Graphics& g, juce::Rectangle<float> main, juce::Rectangle<float> ruler)
{
    const double span = viewEnd - viewStart;
    const float w = main.getWidth();

    // beat grid (warped timeline at the source tempo)
    if (bpm > 0.0 && numSamples > 0)
    {
        const double beatOut = 60.0 / bpm / speed;
        const double pxPerBeat = beatOut / span * w;
        const int beatsPerBar = 4;
        int labelEvery = 1;
        while (pxPerBeat * beatsPerBar * labelEvery < 34.0) labelEvery *= 2;

        const double offOut = gridOffset / speed;
        const auto firstBeat = (int64_t) std::floor ((viewStart - offOut) / beatOut) - 1;
        const auto lastBeat = (int64_t) std::ceil ((viewEnd - offOut) / beatOut) + 1;

        g.setFont (Fonts::regular (11.0f));
        for (int64_t b = firstBeat; b <= lastBeat; ++b)
        {
            const float x = timeToX (offOut + (double) b * beatOut);
            const bool bar = (b % beatsPerBar) == 0;
            if (! bar && pxPerBeat < 7.0) continue;
            const int64_t barIndex = b >= 0 ? b / beatsPerBar : (b - beatsPerBar + 1) / beatsPerBar;
            if (bar && pxPerBeat * beatsPerBar < 7.0 && (barIndex % labelEvery) != 0) continue;

            g.setColour (bar ? Colours::gridStrong : Colours::grid);
            g.fillRect (x, main.getY(), 1.0f, main.getHeight());

            if (bar && (barIndex % labelEvery) == 0)
            {
                g.setColour (Colours::textDim);
                g.drawText (juce::String (barIndex + 1), juce::Rectangle<float> (x + 3.0f, ruler.getY() + 1.0f, 40.0f, 13.0f),
                            juce::Justification::left);
            }
        }
    }

    // time axis (output time) along the bottom, as in the mock-up
    static const double steps[] = { 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1, 2, 5, 10, 15, 30, 60, 120, 300, 600 };
    double step = 600;
    for (double s : steps) if (s / span * w >= 80.0) { step = s; break; }

    g.setFont (Fonts::regular (10.5f));
    for (double t = std::floor (viewStart / step) * step; t <= viewEnd; t += step)
    {
        const float x = timeToX (t);
        if (bpm <= 0.0)
        {
            g.setColour (Colours::grid);
            g.fillRect (x, main.getY(), 1.0f, main.getHeight());
        }
        g.setColour (Colours::textFaint);
        g.drawText (formatTime (t, step < 1.0), juce::Rectangle<float> (x + 3.0f, main.getBottom() - axisH, 70.0f, 13.0f),
                    juce::Justification::left);
    }

    // centre line ("0" of the rate curve) + rate axis labels on the right
    g.setColour (Colours::gridStrong);
    g.fillRect (main.getX(), main.getCentreY(), main.getWidth(), 1.0f);

    g.setFont (Fonts::regular (10.5f));
    static const std::vector<double> labels2 { 0.5, 0.75, 1.0, 1.5, 2.0 };
    static const std::vector<double> labels4 { 0.25, 0.5, 1.0, 2.0, 4.0 };
    static const std::vector<double> labels8 { 0.125, 0.25, 0.5, 1.0, 2.0, 4.0, 8.0 };
    const auto& labels = curveRange > 6.0 ? labels8 : (curveRange > 3.0 ? labels4 : labels2);
    for (double rr : labels)
    {
        const float y = curveYForRate (rr, main);
        g.setColour (Colours::textFaint);
        const auto label = juce::String (rr, rr < 0.2 ? 3 : (rr < 1.0 ? 2 : (rr == std::floor (rr) ? 0 : 1))) + "x";
        g.drawText (label, juce::Rectangle<float> (main.getRight() - 46.0f, y - 7.0f, 40.0f, 13.0f), juce::Justification::right);
    }
}

void WarpView::drawWaveform (juce::Graphics& g, juce::Rectangle<float> a)
{
    if (peaks.isEmpty()) return;

    const int x0 = (int) a.getX(), x1 = (int) a.getRight();
    const float mid = a.getCentreY();
    const float half = a.getHeight() * 0.5f - 18.0f;

    juce::Path wave, rmsPath;
    std::vector<float> tops, bottoms, rmsT;
    tops.reserve ((size_t) (x1 - x0 + 1));
    bottoms.reserve (tops.capacity());
    rmsT.reserve (tops.capacity());

    const double len = (double) numSamples;
    int firstX = -1, lastX = -1;

    for (int x = x0; x <= x1; ++x)
    {
        const double t0 = xToTime ((float) x), t1 = xToTime ((float) x + 1.0f);
        double s0 = map.srcAt (t0 * speed) * sampleRate;
        double s1 = map.srcAt (t1 * speed) * sampleRate;
        if (s1 <= 0.0 || s0 >= len) continue;
        if (firstX < 0) firstX = x;
        lastX = x;

        float mn, mx;
        auto i0 = (int64_t) std::floor (s0), i1 = (int64_t) std::ceil (s1);
        if (i1 <= i0) i1 = i0 + 1;
        peaks.getRange (i0, i1, mn, mx);
        const float rms = peaks.getRms (i0, i1);
        tops.push_back (mid - mx * half);
        bottoms.push_back (mid - mn * half);
        rmsT.push_back (rms * half);
    }

    if (tops.empty()) return;

    wave.startNewSubPath ((float) firstX, tops[0]);
    for (size_t i = 1; i < tops.size(); ++i) wave.lineTo ((float) firstX + (float) i, tops[i]);
    for (size_t i = bottoms.size(); i-- > 0;) wave.lineTo ((float) firstX + (float) i, bottoms[i]);
    wave.closeSubPath();

    rmsPath.startNewSubPath ((float) firstX, mid - rmsT[0]);
    for (size_t i = 1; i < rmsT.size(); ++i) rmsPath.lineTo ((float) firstX + (float) i, mid - rmsT[i]);
    for (size_t i = rmsT.size(); i-- > 0;) rmsPath.lineTo ((float) firstX + (float) i, mid + rmsT[i]);
    rmsPath.closeSubPath();

    juce::ColourGradient grad (Colours::accent.withAlpha (0.10f), 0.0f, mid - half,
                               Colours::accent.withAlpha (0.10f), 0.0f, mid + half, false);
    grad.addColour (0.5, Colours::accent.withAlpha (0.42f));
    g.setGradientFill (grad);
    g.fillPath (wave);

    g.setColour (Colours::accent.withAlpha (0.28f));
    g.fillPath (rmsPath);

    juce::Path topLine, bottomLine;
    topLine.startNewSubPath ((float) firstX, tops[0]);
    bottomLine.startNewSubPath ((float) firstX, bottoms[0]);
    for (size_t i = 1; i < tops.size(); ++i)
    {
        topLine.lineTo ((float) firstX + (float) i, tops[i]);
        bottomLine.lineTo ((float) firstX + (float) i, bottoms[i]);
    }
    g.setColour (Colours::accentBright.withAlpha (0.95f));
    g.strokePath (topLine, juce::PathStrokeType (1.2f));
    g.strokePath (bottomLine, juce::PathStrokeType (1.2f));
    (void) lastX;

    // transients
    if (showTransients && analysis != nullptr)
    {
        for (const auto& tr : analysis->transients)
        {
            const float x = timeToX (map.warpedAt (tr.time) / speed);
            if (x < a.getX() || x > a.getRight()) continue;
            g.setColour (juce::Colours::white.withAlpha (0.15f + 0.45f * tr.strength));
            g.fillRect (x - 0.5f, a.getY() + 2.0f, 1.0f, 8.0f);
            g.fillRect (x - 0.5f, a.getBottom() - axisH - 10.0f, 1.0f, 8.0f);
        }
    }
}

void WarpView::drawCurveAndMarkers (juce::Graphics& g, juce::Rectangle<float> a)
{
    const int x0 = (int) a.getX(), x1 = (int) a.getRight();
    const int n = x1 - x0 + 1;
    const double end = outLength();

    // playback rate per pixel, then smoothed - gives the soft "EQ curve" look
    std::vector<float> raw ((size_t) n), ys ((size_t) n);
    for (int i = 0; i < n; ++i)
    {
        double t = juce::jlimit (0.0, end, xToTime ((float) (x0 + i) + 0.5f));
        raw[(size_t) i] = (float) std::log2 (juce::jmax (1.0e-3, map.slopeAt (t * speed) * speed));
    }
    const int radius = 7;
    std::vector<double> prefix ((size_t) n + 1, 0.0);
    for (int i = 0; i < n; ++i) prefix[(size_t) i + 1] = prefix[(size_t) i] + raw[(size_t) i];
    for (int i = 0; i < n; ++i)
    {
        const int lo = juce::jmax (0, i - radius), hi = juce::jmin (n, i + radius + 1);
        const double v = (prefix[(size_t) hi] - prefix[(size_t) lo]) / (hi - lo);
        ys[(size_t) i] = curveYForRate (std::pow (2.0, v), a);
    }

    juce::Path curve;
    curve.startNewSubPath ((float) x0, ys[0]);
    for (int i = 1; i < n; ++i) curve.lineTo ((float) (x0 + i), ys[(size_t) i]);

    juce::Path fill (curve);
    fill.lineTo ((float) x1, a.getCentreY());
    fill.lineTo ((float) x0, a.getCentreY());
    fill.closeSubPath();
    g.setColour (juce::Colours::white.withAlpha (0.04f));
    g.fillPath (fill);

    g.setColour (juce::Colours::white.withAlpha (0.10f));
    g.strokePath (curve, juce::PathStrokeType (5.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour (Colours::curve);
    g.strokePath (curve, juce::PathStrokeType (2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // markers: line + node on the curve
    for (int i = 0; i < map.size(); ++i)
    {
        const float x = timeToX (markerOutTime (i));
        if (x < a.getX() - 10 || x > a.getRight() + 10) continue;
        const auto col = Colours::node (i);
        const bool active = i == selected || i == hovered;

        g.setColour (col.withAlpha (active ? 0.75f : 0.35f));
        g.fillRect (x - 0.5f, a.getY(), 1.0f, a.getHeight());

        const int idx = juce::jlimit (0, n - 1, (int) x - x0);
        const float y = ys[(size_t) idx];
        const float r = active ? 8.0f : 6.5f;

        g.setColour (juce::Colours::black.withAlpha (0.35f));
        g.fillEllipse (juce::Rectangle<float> (r * 2.0f + 3.0f, r * 2.0f + 3.0f).withCentre ({ x, y + 1.0f }));
        juce::ColourGradient cg (col.brighter (0.35f), x - r * 0.5f, y - r, col.darker (0.25f), x + r * 0.5f, y + r, false);
        g.setGradientFill (cg);
        g.fillEllipse (juce::Rectangle<float> (r * 2.0f, r * 2.0f).withCentre ({ x, y }));
        if (i == selected)
        {
            g.setColour (juce::Colours::white);
            g.drawEllipse (juce::Rectangle<float> (r * 2.0f + 4.0f, r * 2.0f + 4.0f).withCentre ({ x, y }), 1.5f);
        }
    }
}

void WarpView::drawInfo (juce::Graphics& g, juce::Rectangle<float> a)
{
    const int i = drag == Drag::marker || drag == Drag::markerSource ? selected : (hovered >= 0 ? hovered : selected);
    juce::String text;
    if (i >= 0 && i < map.size())
    {
        const auto& m = map.getMarkers()[(size_t) i];
        const double before = map.slopeAt (m.warped - 1.0e-6) * speed;
        const double after = map.slopeAt (m.warped + 1.0e-6) * speed;
        text << "Marker " << (i + 1) << "   src " << formatTime (m.src) << "  " << juce::String::fromUTF8 ("\xe2\x86\x92")
             << "  " << formatTime (m.warped / speed) << "   rate " << juce::String (before, 3) << "x | "
             << juce::String (after, 3) << "x";
    }
    else
    {
        text << map.size() << (map.size() == 1 ? " warp marker" : " warp markers") << "   output "
             << formatTime (outLength());
    }

    g.setFont (Fonts::regular (11.5f));
    g.setColour (Colours::textDim);
    g.drawText (text, juce::Rectangle<float> (a.getX() + 14.0f, a.getY() + 6.0f, a.getWidth() - 220.0f, 14.0f),
                juce::Justification::left);
}

void WarpView::drawOverview (juce::Graphics& g, juce::Rectangle<float> a)
{
    g.setColour (Colours::headerBg.darker (0.1f));
    g.fillRect (a);
    g.setColour (Colours::divider);
    g.fillRect (a.getX(), a.getY(), a.getWidth(), 1.0f);
    if (numSamples == 0 || peaks.isEmpty()) return;

    const double len = outLength();
    const float mid = a.getCentreY() + 0.5f, half = a.getHeight() * 0.5f - 3.0f;
    g.setColour (Colours::accent.withAlpha (0.55f));
    for (int x = 0; x < (int) a.getWidth(); ++x)
    {
        const double t0 = len * x / a.getWidth(), t1 = len * (x + 1) / a.getWidth();
        const auto s0 = (int64_t) (map.srcAt (t0 * speed) * sampleRate), s1 = (int64_t) (map.srcAt (t1 * speed) * sampleRate);
        float mn, mx;
        peaks.getRange (s0, juce::jmax (s0 + 1, s1), mn, mx);
        g.fillRect (a.getX() + (float) x, mid - mx * half, 1.0f, juce::jmax (1.0f, (mx - mn) * half));
    }

    const float vx0 = a.getX() + (float) (viewStart / len) * a.getWidth();
    const float vx1 = a.getX() + (float) (viewEnd / len) * a.getWidth();
    auto view = juce::Rectangle<float> (vx0, a.getY() + 1.0f, vx1 - vx0, a.getHeight() - 1.0f).getIntersection (a);
    g.setColour (juce::Colours::white.withAlpha (0.07f));
    g.fillRect (view);
    g.setColour (juce::Colours::white.withAlpha (0.35f));
    g.drawRect (view, 1.0f);

    const float px = a.getX() + (float) (map.warpedAt (playheadSrc) / speed / len) * a.getWidth();
    g.setColour (juce::Colours::white);
    g.fillRect (px - 0.5f, a.getY(), 1.0f, a.getHeight());
}

//==============================================================================
void WarpView::mouseMove (const juce::MouseEvent& e)
{
    const auto eh = hitEditHandle (e.position);
    const int h = numSamples > 0 && eh == Drag::none ? hitMarker (e.position) : -1;
    if (h != hovered || eh != hoveredHandle)
    {
        hovered = h;
        hoveredHandle = eh;
        repaint();
    }
    setMouseCursor (h >= 0 || eh != Drag::none ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
}

void WarpView::mouseExit (const juce::MouseEvent&)
{
    if (hovered >= 0 || hoveredHandle != Drag::none) { hovered = -1; hoveredHandle = Drag::none; repaint(); }
}

void WarpView::mouseDown (const juce::MouseEvent& e)
{
    if (numSamples == 0) return;
    dragMoved = false;
    dragStartTime = xToTime (e.position.x);
    dragStartViewStart = viewStart;
    markersAtDragStart = map.getMarkers();

    if (overviewArea().contains (e.position))
    {
        drag = Drag::overview;
        mouseDrag (e);
        return;
    }

    if (e.mods.isPopupMenu())
    {
        showContextMenu (e);
        return;
    }

    if (const auto eh = hitEditHandle (e.position); eh != Drag::none)
    {
        drag = eh;
        editAtDragStart = edit;
        repaint();
        return;
    }

    const int h = hitMarker (e.position);
    if (h >= 0)
    {
        selected = h;
        drag = e.mods.isShiftDown() ? Drag::markerSource : Drag::marker;
        grabOffset = dragStartTime - markerOutTime (h);
        repaint();
        return;
    }

    if (rulerArea().contains (e.position))
    {
        drag = Drag::loop;
        loopDragAnchor = map.srcAt (juce::jlimit (0.0, outLength(), dragStartTime) * speed);
        return;
    }

    selected = -1;
    drag = Drag::pan;
    repaint();
}

void WarpView::mouseDrag (const juce::MouseEvent& e)
{
    if (drag == Drag::none) return;
    if (e.getDistanceFromDragStart() > 2) dragMoved = true;
    const double t = xToTime (e.position.x);

    switch (drag)
    {
        case Drag::overview:
        {
            const auto a = overviewArea();
            const double centre = outLength() * (double) ((e.position.x - a.getX()) / a.getWidth());
            const double span = viewEnd - viewStart;
            viewStart = centre - span * 0.5;
            viewEnd = viewStart + span;
            clampView();
            repaint();
            break;
        }
        case Drag::marker:
        {
            if (! dragMoved) break;
            double warped = (t - grabOffset) * speed;
            if (! e.mods.isAltDown()) warped = snapWarped (warped);
            map.moveMarkerWarped (selected, warped);
            edited (false);
            break;
        }
        case Drag::markerSource:
        {
            if (! dragMoved) break;
            // slide the audio under the marker: pick the source that was under the mouse at drag start
            WarpMap original = map;
            original.setMarkers (markersAtDragStart);
            const double startSrc = markersAtDragStart[(size_t) selected].src;
            const double delta = original.srcAt ((t - grabOffset) * speed) - original.srcAt ((dragStartTime - grabOffset) * speed);
            double newSrc = startSrc - delta;
            if (! e.mods.isAltDown()) newSrc = snapSourceToTransient (newSrc, 8.0f);
            map.moveMarkerSource (selected, newSrc);
            edited (false);
            break;
        }
        case Drag::pan:
        {
            if (! dragMoved) break;
            const double span = viewEnd - viewStart;
            const double dt = (double) (e.position.x - e.mouseDownPosition.x) / mainArea().getWidth() * span;
            viewStart = dragStartViewStart - dt;
            viewEnd = viewStart + span;
            clampView();
            setMouseCursor (juce::MouseCursor::DraggingHandCursor);
            repaint();
            break;
        }
        case Drag::loop:
        {
            if (! dragMoved) break;
            const double s = map.srcAt (juce::jlimit (0.0, outLength(), t) * speed);
            loopStartSrc = juce::jmin (loopDragAnchor, s);
            loopEndSrc = juce::jmax (loopDragAnchor, s);
            if (onLoopChanged) onLoopChanged (loopStartSrc, loopEndSrc);
            repaint();
            break;
        }
        case Drag::trimStart:
        case Drag::trimEnd:
        case Drag::fadeIn:
        case Drag::fadeOut:
            if (! dragMoved) break;
            dragEdit (drag, t, e.mods.isAltDown());
            editChanged (false);
            break;
        case Drag::none: break;
    }
}

void WarpView::mouseUp (const juce::MouseEvent& e)
{
    const auto d = drag;
    drag = Drag::none;
    setMouseCursor (hovered >= 0 ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);

    if (d == Drag::trimStart || d == Drag::trimEnd || d == Drag::fadeIn || d == Drag::fadeOut)
    {
        if (edit != editAtDragStart) editChanged (true);
        repaint();
        return;
    }

    if ((d == Drag::marker || d == Drag::markerSource) && dragMoved)
    {
        if (map.getMarkers() != markersAtDragStart) edited (true);
        return;
    }

    if ((d == Drag::pan || d == Drag::loop || d == Drag::marker) && ! dragMoved && ! e.mods.isPopupMenu())
    {
        // plain click: move the playhead
        const double t = juce::jlimit (0.0, outLength(), xToTime (e.position.x));
        if (onSeek) onSeek (map.srcAt (t * speed));
    }
    repaint();
}

void WarpView::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (numSamples == 0 || ! mainArea().contains (e.position) || e.mods.isPopupMenu()) return;

    if (const auto eh = hitEditHandle (e.position); eh != Drag::none)
    {
        if (eh == Drag::trimStart) edit.trimStart = 0.0;
        if (eh == Drag::trimEnd)   edit.trimEnd = -1.0;
        if (eh == Drag::fadeIn)    edit.fadeIn = 0.0;
        if (eh == Drag::fadeOut)   edit.fadeOut = 0.0;
        editChanged (true);
        return;
    }

    const int h = hitMarker (e.position);
    if (h >= 0)
    {
        map.removeMarker (h);
        selected = hovered = -1;
        edited (true);
        return;
    }

    const double t = juce::jlimit (0.0, outLength(), xToTime (e.position.x));
    double src = map.srcAt (t * speed);
    if (! e.mods.isAltDown()) src = snapSourceToTransient (src, 10.0f);
    const int idx = map.addMarkerAtSource (src);
    if (idx >= 0)
    {
        selected = idx;
        edited (true);
    }
}

void WarpView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (numSamples == 0) return;
    const bool horizontal = std::abs (w.deltaX) > std::abs (w.deltaY) || e.mods.isShiftDown();
    if (horizontal)
    {
        const double span = viewEnd - viewStart;
        const float delta = std::abs (w.deltaX) > std::abs (w.deltaY) ? w.deltaX : w.deltaY;
        viewStart -= delta * span * 0.25;
        viewEnd = viewStart + span;
        clampView();
        repaint();
    }
    else
    {
        zoomBy (std::pow (1.25, -w.deltaY * 4.0), xToTime (e.position.x));
    }
}

void WarpView::showContextMenu (const juce::MouseEvent& e)
{
    const int h = hitMarker (e.position);
    const double t = juce::jlimit (0.0, outLength(), xToTime (e.position.x));

    juce::PopupMenu m;
    m.addItem (1, "Add warp marker here");
    m.addItem (2, "Delete marker", h >= 0);
    m.addItem (6, "Reset marker (straighten)", h >= 0);
    m.addSeparator();
    m.addItem (3, "Add markers at all transients", analysis != nullptr && ! analysis->transients.empty());
    m.addItem (4, "Clear all markers", map.size() > 0);
    m.addSeparator();
    m.addItem (5, "Loop this segment");
    m.addSeparator();
    m.addItem (8, "Trim start here");
    m.addItem (9, "Trim end here");
    m.addItem (10, "Remove trim and fades", edit != EditRegion());
    m.addSeparator();
    m.addItem (7, "Zoom to fit");

    m.showMenuAsync (juce::PopupMenu::Options().withMousePosition(),
                     [safe = juce::Component::SafePointer<WarpView> (this), h, t] (int r)
                     {
                         if (safe == nullptr) return;
                         auto& self = *safe;
                         switch (r)
                         {
                             case 1:
                             {
                                 const int idx = self.map.addMarkerAtSource (self.snapSourceToTransient (self.map.srcAt (t * self.speed), 10.0f));
                                 if (idx >= 0) { self.selected = idx; self.edited (true); }
                                 break;
                             }
                             case 2: self.selected = h; self.deleteSelectedMarker(); break;
                             case 3: self.addMarkersAtTransients(); break;
                             case 4: self.clearMarkers(); break;
                             case 5:
                             {
                                 // segment between surrounding markers (or file edges)
                                 const double w = t * self.speed;
                                 double s0 = 0.0, s1 = self.map.getSourceLength();
                                 for (const auto& mk : self.map.getMarkers())
                                 {
                                     if (mk.warped <= w) s0 = mk.src;
                                     else { s1 = mk.src; break; }
                                 }
                                 self.loopStartSrc = s0;
                                 self.loopEndSrc = s1;
                                 if (self.onLoopChanged) self.onLoopChanged (s0, s1);
                                 self.repaint();
                                 break;
                             }
                             case 6:
                             {
                                 // put the marker back where the neighbours' straight line would put it
                                 const auto& mk = self.map.getMarkers();
                                 const double ps = h > 0 ? mk[(size_t) h - 1].src : 0.0, pw = h > 0 ? mk[(size_t) h - 1].warped : 0.0;
                                 double ns, nw;
                                 if (h + 1 < (int) mk.size()) { ns = mk[(size_t) h + 1].src; nw = mk[(size_t) h + 1].warped; }
                                 else { ns = self.map.getSourceLength(); nw = mk[(size_t) h].warped + (ns - mk[(size_t) h].src); }
                                 const double k = (mk[(size_t) h].src - ps) / juce::jmax (1.0e-9, ns - ps);
                                 self.map.moveMarkerWarped (h, pw + k * (nw - pw));
                                 self.edited (true);
                                 break;
                             }
                             case 7: self.zoomToFit(); break;
                             case 8: self.dragEdit (Drag::trimStart, t, false); self.editChanged (true); break;
                             case 9: self.dragEdit (Drag::trimEnd, t, false); self.editChanged (true); break;
                             case 10: self.edit = EditRegion(); self.editChanged (true); break;
                             default: break;
                         }
                     });
}

} // namespace re100r
