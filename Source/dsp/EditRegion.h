#pragma once

#include <algorithm>
#include <cmath>

namespace re100r
{

/** Trim + fades applied to playback and export. Trim points are SOURCE seconds (they stay attached to the
    audio when warping); fade lengths are OUTPUT seconds. */
struct EditRegion
{
    double trimStart = 0.0;    // source seconds
    double trimEnd   = -1.0;   // source seconds, < 0 = end of file
    double fadeIn    = 0.0;    // output seconds
    double fadeOut   = 0.0;    // output seconds

    double endOr (double length) const noexcept  { return trimEnd < 0.0 ? length : std::min (trimEnd, length); }
    bool isTrimmed (double length) const noexcept { return trimStart > 0.0 || endOr (length) < length; }
    bool operator== (const EditRegion& o) const noexcept
    {
        return trimStart == o.trimStart && trimEnd == o.trimEnd && fadeIn == o.fadeIn && fadeOut == o.fadeOut;
    }
    bool operator!= (const EditRegion& o) const noexcept { return ! operator== (o); }
};

/** Equal-power-ish (sine) fade gain at a position inside a region of 'length' samples. */
inline float fadeGain (double pos, double length, double fadeInSamples, double fadeOutSamples) noexcept
{
    constexpr double halfPi = 1.5707963267948966;
    double g = 1.0;
    if (fadeInSamples > 0.5 && pos < fadeInSamples)
        g *= std::sin (halfPi * std::clamp (pos / fadeInSamples, 0.0, 1.0));
    const double fromEnd = length - pos;
    if (fadeOutSamples > 0.5 && fromEnd < fadeOutSamples)
        g *= std::sin (halfPi * std::clamp (fromEnd / fadeOutSamples, 0.0, 1.0));
    return (float) g;
}

} // namespace re100r
