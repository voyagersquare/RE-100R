#include "OfflineRenderer.h"

#include <algorithm>
#include <cmath>

namespace re100r
{

namespace
{
    bool renderStreamingOffline (const juce::AudioBuffer<float>& source, double sr, const RenderSettings& s,
                                 juce::AudioBuffer<float>& result, const std::function<bool (double)>& progress)
    {
        const int ch = source.getNumChannels();
        const int64_t inLen = source.getNumSamples();

        WarpMap wm;
        wm.setSourceLength ((double) inLen / sr);
        wm.setMarkers (s.markers);
        const auto tm = TimeMap::fromMap (wm, s.speed, sr, sr);
        const double lenSec = (double) inLen / sr;
        const int64_t outStart = (int64_t) std::llround (tm.outSampleForSource (std::clamp (s.edit.trimStart, 0.0, lenSec) * sr));
        const int64_t outEnd = s.edit.trimEnd < 0.0 ? (int64_t) std::llround (tm.totalOutputSamples())
                                                    : (int64_t) std::llround (tm.outSampleForSource (s.edit.endOr (lenSec) * sr));
        const int64_t outLen = outEnd - outStart;
        if (inLen <= 0 || outLen <= 0)
            return false;

        constexpr int block = 4096;
        auto engine = StretchEngine::create (s.engine);
        engine->prepare (ch, sr, block, false);
        engine->setParams (s.params);

        SourceAudio src { source.getArrayOfReadPointers(), ch, inLen };
        engine->start (src, tm, outStart);

        result.setSize (ch, (int) outLen, false, true, false);
        std::vector<float*> outPtrs ((size_t) ch);

        for (int64_t pos = 0; pos < outLen; pos += block)
        {
            const int n = (int) std::min<int64_t> (block, outLen - pos);
            for (int c = 0; c < ch; ++c) outPtrs[(size_t) c] = result.getWritePointer (c, (int) pos);
            engine->render (src, tm, outStart + pos, outPtrs.data(), n);
            if (progress && ! progress ((double) (pos + n) / (double) outLen))
                return false;
        }

        // fades
        const double fi = s.edit.fadeIn * sr, fo = s.edit.fadeOut * sr;
        if (fi > 0.5 || fo > 0.5)
            for (int c = 0; c < ch; ++c)
            {
                float* d = result.getWritePointer (c);
                for (int64_t i = 0; i < outLen; ++i)
                    if ((double) i < fi || (double) (outLen - i) < fo)
                        d[i] *= fadeGain ((double) i, (double) outLen, fi, fo);
            }
        return true;
    }
}

bool renderOffline (const juce::AudioBuffer<float>& source, double sampleRate, const RenderSettings& settings,
                    juce::AudioBuffer<float>& result, const std::function<bool (double)>& progress)
{
    // The export runs exactly the same streaming path as live playback, so the file sounds
    // identical to what was heard, and warp markers stay sample-locked for every engine.
    if (! renderStreamingOffline (source, sampleRate, settings, result, progress))
        return false;

    if (settings.normalise)
    {
        const float peak = result.getMagnitude (0, result.getNumSamples());
        if (peak > 1.0e-6f)
            result.applyGain (juce::Decibels::decibelsToGain (-0.3f) / peak);
    }
    else if (settings.gainDb != 0.0)
    {
        result.applyGain (juce::Decibels::decibelsToGain ((float) settings.gainDb));
    }
    return true;
}

} // namespace re100r
