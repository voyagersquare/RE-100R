#pragma once

#include <vector>
#include <array>
#include <cstdint>

namespace re100r
{

/** A warp marker pins a position in the source audio (seconds) to a position on the
    warped timeline (seconds, at the original tempo). The global tempo/speed factor is
    applied on top of the warped timeline: outputTime = warpedTime / speed. */
struct WarpMarker
{
    double src    = 0.0;
    double warped = 0.0;

    bool operator== (const WarpMarker& o) const noexcept { return src == o.src && warped == o.warped; }
};

/** Pure mapping functions over a sorted marker array.
    Implicit anchors: (0,0) at the start; after the last marker the audio plays at 1:1. */
namespace warpmath
{
    double warpedLength (const WarpMarker* m, int n, double srcLength) noexcept;
    double warpedAt     (const WarpMarker* m, int n, double src) noexcept;      // src -> warped
    double srcAt        (const WarpMarker* m, int n, double warped) noexcept;   // warped -> src
    double slopeAt      (const WarpMarker* m, int n, double warped) noexcept;   // dSrc/dWarped
}

/** Editable warp map (message thread). */
class WarpMap
{
public:
    static constexpr double minSegment = 0.005; // seconds

    void   setSourceLength (double seconds)          { srcLength = seconds; }
    double getSourceLength() const noexcept          { return srcLength; }

    const std::vector<WarpMarker>& getMarkers() const noexcept { return markers; }
    void   setMarkers (std::vector<WarpMarker> m);
    void   clear()                                    { markers.clear(); }
    int    size() const noexcept                      { return (int) markers.size(); }

    double warpedLength() const noexcept              { return warpmath::warpedLength (markers.data(), size(), srcLength); }
    double warpedAt (double src) const noexcept       { return warpmath::warpedAt (markers.data(), size(), src); }
    double srcAt (double warped) const noexcept       { return warpmath::srcAt (markers.data(), size(), warped); }
    double slopeAt (double warped) const noexcept     { return warpmath::slopeAt (markers.data(), size(), warped); }

    /** Adds a marker at a source position without changing the current mapping. Returns its index or -1. */
    int  addMarkerAtSource (double src);
    /** Adds a marker at a warped (timeline) position without changing the mapping. */
    int  addMarkerAtWarped (double warped)            { return addMarkerAtSource (srcAt (warped)); }
    /** Moves a marker on the timeline (stretches neighbouring segments). Returns the clamped position. */
    double moveMarkerWarped (int index, double newWarped);
    /** Slides the audio under a marker (keeps its timeline position). Returns the clamped source position. */
    double moveMarkerSource (int index, double newSrc);
    void removeMarker (int index);

    /** Index of the marker nearest to the warped position within tolerance (seconds), or -1. */
    int  findMarkerNear (double warped, double tolerance) const;

    /** Local speed of a segment relative to 1:1 (>1 means the audio is played faster). */
    double segmentSpeedAt (double warped) const noexcept { return slopeAt (warped); }

private:
    double srcLength = 0.0;
    std::vector<WarpMarker> markers;
};

/** Fixed-capacity copy used by the audio thread (no allocation). */
struct WarpSnapshot
{
    static constexpr int maxMarkers = 2048;
    std::array<WarpMarker, maxMarkers> markers {};
    int    numMarkers = 0;
    double srcLength  = 0.0;

    void assign (const WarpMap& map) noexcept;
};

/** Output-sample -> source-sample mapping including global speed and sample rates. */
struct TimeMap
{
    const WarpMarker* markers = nullptr;
    int    numMarkers = 0;
    double srcLength  = 0.0;  // seconds
    double speed      = 1.0;  // global speed (1 = original tempo)
    double srcRate    = 44100.0;
    double outRate    = 44100.0;

    double srcSampleAt (double outSample) const noexcept
    {
        const double warped = outSample / outRate * speed;
        return warpmath::srcAt (markers, numMarkers, warped) * srcRate;
    }

    /** dSrcSample / dOutSample at an output position. */
    double rateAt (double outSample) const noexcept
    {
        const double warped = outSample / outRate * speed;
        return warpmath::slopeAt (markers, numMarkers, warped) * speed * srcRate / outRate;
    }

    /** dSrcSample / dOutSample at a source position. */
    double rateAtSource (double srcSample) const noexcept
    {
        const double warped = warpmath::warpedAt (markers, numMarkers, srcSample / srcRate);
        return warpmath::slopeAt (markers, numMarkers, warped) * speed * srcRate / outRate;
    }

    /** Output sample position of a source sample. */
    double outSampleForSource (double srcSample) const noexcept
    {
        return warpmath::warpedAt (markers, numMarkers, srcSample / srcRate) / speed * outRate;
    }

    double outSampleForWarped (double warped) const noexcept   { return warped / speed * outRate; }
    double totalOutputSamples() const noexcept
    {
        return warpmath::warpedLength (markers, numMarkers, srcLength) / speed * outRate;
    }

    static TimeMap fromSnapshot (const WarpSnapshot& s, double speed, double srcRate, double outRate) noexcept
    {
        return { s.markers.data(), s.numMarkers, s.srcLength, speed, srcRate, outRate };
    }

    static TimeMap fromMap (const WarpMap& m, double speed, double srcRate, double outRate) noexcept
    {
        return { m.getMarkers().data(), m.size(), m.getSourceLength(), speed, srcRate, outRate };
    }
};

} // namespace re100r
