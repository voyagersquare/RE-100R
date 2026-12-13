#pragma once

#include "Theme.h"
#include "Controls.h"
#include "dsp/WarpMap.h"
#include "dsp/Analysis.h"
#include "dsp/EditRegion.h"

#include <functional>

namespace re100r
{

juce::String formatTime (double seconds, bool millis = true);

/** The main warp editor: waveform on the warped (output) timeline, coloured warp markers sitting on a
    white "playback-rate" curve (the EQ-curve of the mock-up), transients, beat grid, loop and overview. */
class WarpView final : public juce::Component
{
public:
    WarpView (WarpMap& map, const PeakCache& peaks);

    void setSource (double sampleRate, int64_t numSamples);
    void setAnalysis (const AnalysisResult* a)          { analysis = a; repaint(); }
    void setSpeed (double s);
    void setGrid (double sourceBpm, double firstBeatSeconds);
    void setPlayhead (double srcSeconds, bool isPlaying);
    void setLoop (bool enabled, double startSrc, double endSrc);
    void setSnap (bool s)                                { snapToGrid = s; }
    bool getSnap() const noexcept                        { return snapToGrid; }
    void setFollow (bool f)                              { follow = f; }

    void zoomToFit();
    void zoomBy (double factor, double anchorTime);
    void deleteSelectedMarker();
    void addMarkersAtTransients();
    void clearMarkers();
    int  getSelectedMarker() const noexcept              { return selected; }

    /** Trim + fades (drawn as dimmed edges and fade curves with draggable handles). */
    void setEditRegion (const EditRegion& e)             { edit = e; repaint(); }
    const EditRegion& getEditRegion() const noexcept     { return edit; }
    /** commit == true at the end of a gesture. */
    std::function<void (const EditRegion&, bool commit)> onEditChanged;

    /** commit == true at the end of a gesture (undo point). */
    std::function<void (bool commit)> onMarkersEdited;
    std::function<void (double srcSeconds)> onSeek;
    std::function<void (double startSrc, double endSrc)> onLoopChanged;
    std::function<void()> onViewOptionsChanged;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    /** Text shown while no audio is loaded. */
    void setEmptyHint (const juce::String& main, const juce::String& sub) { emptyHint = main; emptySubHint = sub; repaint(); }

private:
    juce::String emptyHint { "Drop an audio file or project here, or use File" };
    juce::String emptySubHint { "WAV  AIFF  FLAC  MP3  OGG  .re100r" };
    enum class Drag { none, marker, markerSource, pan, loop, overview, trimStart, trimEnd, fadeIn, fadeOut };

    // geometry
    juce::Rectangle<float> rulerArea() const;
    juce::Rectangle<float> mainArea() const;
    juce::Rectangle<float> overviewArea() const;
    float timeToX (double outSeconds) const noexcept;
    double xToTime (float x) const noexcept;
    double outLength() const noexcept;
    double markerOutTime (int i) const noexcept;
    float curveYForRate (double rate, juce::Rectangle<float> a) const noexcept;

    int hitMarker (juce::Point<float> p) const;
    Drag hitEditHandle (juce::Point<float> p) const;
    double sourceLength() const noexcept                 { return sampleRate > 0 ? (double) numSamples / sampleRate : 0.0; }
    double trimStartOut() const noexcept;
    double trimEndOut() const noexcept;
    float fadeHandleY() const noexcept;
    void dragEdit (Drag, double outTime, bool noSnap);
    void editChanged (bool commit);
    void drawEditRegion (juce::Graphics&, juce::Rectangle<float>);
    double snapWarped (double warped) const;
    double snapSourceToTransient (double src, float pixelTolerance) const;
    void clampView();
    void showContextMenu (const juce::MouseEvent&);
    void edited (bool commit);

    // painting
    void drawGrid (juce::Graphics&, juce::Rectangle<float> main, juce::Rectangle<float> ruler);
    void drawWaveform (juce::Graphics&, juce::Rectangle<float>);
    void drawCurveAndMarkers (juce::Graphics&, juce::Rectangle<float>);
    void drawOverview (juce::Graphics&, juce::Rectangle<float>);
    void drawInfo (juce::Graphics&, juce::Rectangle<float>);

    WarpMap& map;
    const PeakCache& peaks;
    const AnalysisResult* analysis = nullptr;

    double sampleRate = 44100.0;
    int64_t numSamples = 0;
    double speed = 1.0;
    double bpm = 0.0, gridOffset = 0.0;
    double viewStart = 0.0, viewEnd = 10.0;
    double playheadSrc = 0.0;
    bool playing = false, follow = true, snapToGrid = true, showTransients = true;
    bool loopOn = false;
    double loopStartSrc = 0.0, loopEndSrc = 0.0;
    double curveRange = 2.0;

    int hovered = -1, selected = -1;
    Drag drag = Drag::none;
    bool dragMoved = false;
    double dragStartTime = 0.0, dragStartViewStart = 0.0, grabOffset = 0.0;
    std::vector<WarpMarker> markersAtDragStart;
    double loopDragAnchor = 0.0;
    EditRegion edit, editAtDragStart;
    Drag hoveredHandle = Drag::none;

    juce::ComboBox rangeBox;
    IconButton optionsButton { IconButton::Icon::gear, "View options" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WarpView)
};

} // namespace re100r
