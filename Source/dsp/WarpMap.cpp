#include "WarpMap.h"

#include <algorithm>
#include <cmath>

namespace re100r
{

namespace warpmath
{
    double warpedLength (const WarpMarker* m, int n, double srcLength) noexcept
    {
        if (n <= 0)
            return srcLength;
        const auto& last = m[n - 1];
        return last.warped + std::max (0.0, srcLength - last.src);
    }

    double warpedAt (const WarpMarker* m, int n, double src) noexcept
    {
        if (n <= 0)
            return src;

        // first marker with marker.src > src
        int lo = 0, hi = n;
        while (lo < hi)
        {
            const int mid = (lo + hi) / 2;
            if (m[mid].src <= src) lo = mid + 1; else hi = mid;
        }

        if (lo == 0)
        {
            // before the first marker: segment from (0,0) to the first marker
            const auto& b = m[0];
            if (b.src <= 0.0)
                return b.warped + (src - b.src);
            return src * (b.warped / b.src);
        }

        if (lo >= n)
        {
            const auto& a = m[n - 1];
            return a.warped + (src - a.src);
        }

        const auto& a = m[lo - 1];
        const auto& b = m[lo];
        const double t = (src - a.src) / (b.src - a.src);
        return a.warped + t * (b.warped - a.warped);
    }

    double srcAt (const WarpMarker* m, int n, double warped) noexcept
    {
        if (n <= 0)
            return warped;

        int lo = 0, hi = n;
        while (lo < hi)
        {
            const int mid = (lo + hi) / 2;
            if (m[mid].warped <= warped) lo = mid + 1; else hi = mid;
        }

        if (lo == 0)
        {
            const auto& b = m[0];
            if (b.warped <= 0.0)
                return b.src + (warped - b.warped);
            return warped * (b.src / b.warped);
        }

        if (lo >= n)
        {
            const auto& a = m[n - 1];
            return a.src + (warped - a.warped);
        }

        const auto& a = m[lo - 1];
        const auto& b = m[lo];
        const double t = (warped - a.warped) / (b.warped - a.warped);
        return a.src + t * (b.src - a.src);
    }

    double slopeAt (const WarpMarker* m, int n, double warped) noexcept
    {
        if (n <= 0)
            return 1.0;

        int lo = 0, hi = n;
        while (lo < hi)
        {
            const int mid = (lo + hi) / 2;
            if (m[mid].warped <= warped) lo = mid + 1; else hi = mid;
        }

        if (lo >= n)
            return 1.0;

        const double aS = lo == 0 ? 0.0 : m[lo - 1].src;
        const double aW = lo == 0 ? 0.0 : m[lo - 1].warped;
        const double dW = m[lo].warped - aW;
        return dW > 1.0e-9 ? (m[lo].src - aS) / dW : 1.0;
    }
}

//==============================================================================
void WarpMap::setMarkers (std::vector<WarpMarker> m)
{
    std::sort (m.begin(), m.end(), [] (const auto& a, const auto& b) { return a.src < b.src; });
    markers.clear();
    for (const auto& mk : m)
    {
        const double prevS = markers.empty() ? 0.0 : markers.back().src;
        const double prevW = markers.empty() ? 0.0 : markers.back().warped;
        if (mk.src > prevS + minSegment * 0.5 && mk.warped > prevW + minSegment * 0.5 && mk.src < srcLength)
            markers.push_back (mk);
    }
}

int WarpMap::addMarkerAtSource (double src)
{
    if (src <= minSegment || src >= srcLength - minSegment)
        return -1;
    if ((int) markers.size() >= WarpSnapshot::maxMarkers)
        return -1;

    const double w = warpedAt (src);
    auto it = std::lower_bound (markers.begin(), markers.end(), src,
                                [] (const WarpMarker& m, double s) { return m.src < s; });

    // keep a minimum distance to neighbours
    if (it != markers.end() && std::abs (it->src - src) < minSegment) return -1;
    if (it != markers.begin() && std::abs (std::prev (it)->src - src) < minSegment) return -1;

    it = markers.insert (it, WarpMarker { src, w });
    return (int) std::distance (markers.begin(), it);
}

double WarpMap::moveMarkerWarped (int index, double newWarped)
{
    if (index < 0 || index >= size())
        return 0.0;

    const double lo = (index == 0 ? 0.0 : markers[(size_t) index - 1].warped) + minSegment;
    const double hi = index + 1 < size() ? markers[(size_t) index + 1].warped - minSegment : 1.0e12;
    markers[(size_t) index].warped = std::clamp (newWarped, lo, std::max (lo, hi));
    return markers[(size_t) index].warped;
}

double WarpMap::moveMarkerSource (int index, double newSrc)
{
    if (index < 0 || index >= size())
        return 0.0;

    const double lo = (index == 0 ? 0.0 : markers[(size_t) index - 1].src) + minSegment;
    const double hi = (index + 1 < size() ? markers[(size_t) index + 1].src : srcLength) - minSegment;
    markers[(size_t) index].src = std::clamp (newSrc, lo, std::max (lo, hi));
    return markers[(size_t) index].src;
}

void WarpMap::removeMarker (int index)
{
    if (index >= 0 && index < size())
        markers.erase (markers.begin() + index);
}

int WarpMap::findMarkerNear (double warped, double tolerance) const
{
    int best = -1;
    double bestDist = tolerance;
    for (int i = 0; i < size(); ++i)
    {
        const double d = std::abs (markers[(size_t) i].warped - warped);
        if (d <= bestDist)
        {
            bestDist = d;
            best = i;
        }
    }
    return best;
}

//==============================================================================
void WarpSnapshot::assign (const WarpMap& map) noexcept
{
    const auto& m = map.getMarkers();
    numMarkers = std::min ((int) m.size(), maxMarkers);
    std::copy (m.begin(), m.begin() + numMarkers, markers.begin());
    srcLength = map.getSourceLength();
}

} // namespace re100r
