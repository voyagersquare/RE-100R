#include "Analysis.h"

#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <cmath>
#include <numeric>

namespace re100r
{

namespace
{
    constexpr int fftOrder = 10;
    constexpr int fftSize = 1 << fftOrder;
    constexpr int hop = 256;

    std::vector<float> monoMix (const juce::AudioBuffer<float>& b)
    {
        const int n = b.getNumSamples();
        const int ch = b.getNumChannels();
        std::vector<float> m ((size_t) n, 0.0f);
        for (int c = 0; c < ch; ++c)
            juce::FloatVectorOperations::add (m.data(), b.getReadPointer (c), n);
        if (ch > 1)
            juce::FloatVectorOperations::multiply (m.data(), 1.0f / (float) ch, n);
        return m;
    }

    /** Log-magnitude spectral flux with a frequency max-filter on the reference frame (SuperFlux-like). */
    std::vector<float> spectralFlux (const std::vector<float>& x)
    {
        const int numFrames = (int) x.size() / hop + 1;
        std::vector<float> flux ((size_t) numFrames, 0.0f);
        if (x.size() < (size_t) fftSize)
            return flux;

        juce::dsp::FFT fft (fftOrder);
        std::vector<float> window ((size_t) fftSize);
        for (int i = 0; i < fftSize; ++i)
            window[(size_t) i] = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) fftSize);

        const int bins = fftSize / 2;
        std::vector<float> buf ((size_t) fftSize * 2), prev ((size_t) bins, 0.0f), cur ((size_t) bins), prevMax ((size_t) bins);

        for (int f = 0; f < numFrames; ++f)
        {
            const int64_t start = (int64_t) f * hop - fftSize / 2;
            for (int i = 0; i < fftSize; ++i)
            {
                const int64_t idx = start + i;
                buf[(size_t) i] = (idx >= 0 && idx < (int64_t) x.size()) ? x[(size_t) idx] * window[(size_t) i] : 0.0f;
            }
            std::fill (buf.begin() + fftSize, buf.end(), 0.0f);
            fft.performFrequencyOnlyForwardTransform (buf.data(), true);

            for (int k = 0; k < bins; ++k)
                cur[(size_t) k] = std::log1p (100.0f * buf[(size_t) k]);

            for (int k = 0; k < bins; ++k)
            {
                const float a = prev[(size_t) std::max (0, k - 1)];
                const float b = prev[(size_t) k];
                const float c = prev[(size_t) std::min (bins - 1, k + 1)];
                prevMax[(size_t) k] = std::max (a, std::max (b, c));
            }

            float sum = 0.0f;
            for (int k = 1; k < bins; ++k)
                sum += std::max (0.0f, cur[(size_t) k] - prevMax[(size_t) k]);

            flux[(size_t) f] = f == 0 ? 0.0f : sum;
            std::swap (prev, cur);
        }

        const float mx = *std::max_element (flux.begin(), flux.end());
        if (mx > 0.0f)
            for (auto& v : flux) v /= mx;
        return flux;
    }

    /** Moves a coarse onset time to the actual start of the attack, using a fine amplitude envelope. */
    double refineOnset (const std::vector<float>& x, double sr, double coarseTime)
    {
        constexpr int blk = 32;
        const int64_t centre = (int64_t) (coarseTime * sr);
        const int64_t from = std::max<int64_t> (0, centre - fftSize / 2);
        const int64_t to = std::min<int64_t> ((int64_t) x.size(), centre + fftSize / 4);
        if (to - from < blk * 4)
            return coarseTime;

        std::vector<float> env;
        for (int64_t p = from; p + blk <= to; p += blk)
        {
            float m = 0.0f;
            for (int i = 0; i < blk; ++i)
                m = std::max (m, std::abs (x[(size_t) (p + i)]));
            env.push_back (m);
        }

        const auto maxIt = std::max_element (env.begin(), env.end());
        const float peak = *maxIt;
        if (peak <= 1.0e-5f)
            return coarseTime;

        const auto minIt = std::min_element (env.begin(), maxIt + 1);
        const float floorLevel = *minIt;
        const float thresh = floorLevel + 0.25f * (peak - floorLevel);

        for (auto it = minIt; it <= maxIt; ++it)
            if (*it >= thresh)
            {
                const int64_t onset = from + (int64_t) std::distance (env.begin(), it) * blk - blk / 2;
                return (double) std::max<int64_t> (0, onset) / sr;
            }
        return coarseTime;
    }
}

AnalysisResult analyseAudio (const juce::AudioBuffer<float>& buffer, double sr)
{
    AnalysisResult r;
    if (buffer.getNumSamples() < fftSize * 2 || sr <= 0.0)
        return r;

    const auto x = monoMix (buffer);
    const auto flux = spectralFlux (x);
    const int n = (int) flux.size();
    const double frameRate = sr / hop;

    // ---------------------------------------------------------------- onsets
    const int w = std::max (3, (int) (0.10 * frameRate));
    const int localMax = std::max (2, (int) (0.03 * frameRate));
    const int minGap = std::max (2, (int) (0.045 * frameRate));
    int lastPeak = -minGap;

    std::vector<double> prefix ((size_t) n + 1, 0.0);
    for (int i = 0; i < n; ++i) prefix[(size_t) i + 1] = prefix[(size_t) i] + flux[(size_t) i];

    for (int i = 1; i < n - 1; ++i)
    {
        const int a = std::max (0, i - w), b = std::min (n, i + w + 1);
        const double mean = (prefix[(size_t) b] - prefix[(size_t) a]) / (double) (b - a);
        const double threshold = mean * 1.25 + 0.04;
        const float v = flux[(size_t) i];
        if (v < threshold)
            continue;

        bool isMax = true;
        for (int j = std::max (0, i - localMax); j <= std::min (n - 1, i + localMax) && isMax; ++j)
            if (flux[(size_t) j] > v) isMax = false;
        if (! isMax || i - lastPeak < minGap)
            continue;

        lastPeak = i;
        const double coarse = (double) i * hop / sr;
        r.transients.push_back ({ refineOnset (x, sr, coarse), juce::jlimit (0.0f, 1.0f, v) });
    }

    // ---------------------------------------------------------------- tempo
    if ((double) x.size() / sr >= 4.0)
    {
        std::vector<double> nov ((size_t) n);
        for (int i = 0; i < n; ++i)
        {
            const int a = std::max (0, i - w), b = std::min (n, i + w + 1);
            const double mean = (prefix[(size_t) b] - prefix[(size_t) a]) / (double) (b - a);
            nov[(size_t) i] = std::max (0.0, (double) flux[(size_t) i] - mean);
        }

        const int minLag = (int) std::floor (frameRate * 60.0 / 200.0);
        const int maxLag = std::min (n / 2, (int) std::ceil (frameRate * 60.0 / 55.0));
        if (maxLag > minLag + 2)
        {
            auto ac = [&] (int lag)
            {
                if (lag <= 0 || lag >= n) return 0.0;
                double s = 0.0;
                for (int i = lag; i < n; ++i) s += nov[(size_t) i] * nov[(size_t) (i - lag)];
                return s / (double) (n - lag);
            };

            std::vector<double> acv ((size_t) (maxLag * 4 + 2), 0.0);
            for (int lag = 1; lag < (int) acv.size(); ++lag) acv[(size_t) lag] = ac (lag);

            int bestLag = 0;
            double bestScore = 0.0;
            for (int lag = minLag; lag <= maxLag; ++lag)
            {
                const double bpm = 60.0 * frameRate / lag;
                const double oct = std::log2 (bpm / 120.0);
                const double weight = std::exp (-0.5 * oct * oct / (0.9 * 0.9));
                double score = acv[(size_t) lag];
                if (2 * lag < (int) acv.size()) score += 0.5 * acv[(size_t) (2 * lag)];
                if (4 * lag < (int) acv.size()) score += 0.25 * acv[(size_t) (4 * lag)];
                score *= weight;
                if (score > bestScore) { bestScore = score; bestLag = lag; }
            }

            if (bestLag > 0)
            {
                // parabolic refinement
                double lag = bestLag;
                const double y0 = acv[(size_t) bestLag - 1], y1 = acv[(size_t) bestLag], y2 = acv[(size_t) bestLag + 1];
                const double d = y0 - 2.0 * y1 + y2;
                if (std::abs (d) > 1.0e-12)
                    lag += juce::jlimit (-0.5, 0.5, 0.5 * (y0 - y2) / d);

                double bpm = 60.0 * frameRate / lag;
                while (bpm < 70.0)  bpm *= 2.0;
                while (bpm >= 180.0) bpm *= 0.5;
                r.bpm = std::round (bpm * 100.0) / 100.0;

                // beat phase: offset maximising novelty on the grid
                const double period = 60.0 * frameRate / r.bpm;
                double bestPhaseScore = -1.0;
                for (int ph = 0; ph < (int) period; ++ph)
                {
                    double s = 0.0;
                    for (double t = ph; t < n; t += period) s += nov[(size_t) t];
                    if (s > bestPhaseScore) { bestPhaseScore = s; r.firstBeat = ph * hop / sr; }
                }

                // refine tempo and phase with a least-squares fit of strong onsets to the beat grid
                double beatLen = 60.0 / r.bpm, phase = r.firstBeat;
                for (int iter = 0; iter < 3; ++iter)
                {
                    double sk = 0, st = 0, skk = 0, skt = 0;
                    int cnt = 0;
                    for (const auto& tr : r.transients)
                    {
                        if (tr.strength < 0.3f) continue;
                        const double k = std::round ((tr.time - phase) / beatLen);
                        const double res = tr.time - (phase + k * beatLen);
                        if (std::abs (res) > beatLen * 0.12) continue;
                        sk += k; st += tr.time; skk += k * k; skt += k * tr.time; ++cnt;
                    }
                    const double den = cnt * skk - sk * sk;
                    if (cnt < 8 || std::abs (den) < 1.0e-9) break;
                    const double b = (cnt * skt - sk * st) / den;
                    const double a = (st - b * sk) / cnt;
                    if (b < beatLen * 0.97 || b > beatLen * 1.03) break;
                    beatLen = b;
                    phase = a;
                }
                r.bpm = std::round (60.0 / beatLen * 100.0) / 100.0;
                r.firstBeat = std::fmod (std::fmod (phase, beatLen) + beatLen, beatLen);
                if (r.firstBeat > beatLen - 0.02) r.firstBeat -= beatLen;   // a beat right at the start
            }
        }
    }

    r.key = detectKey (buffer, sr);
    return r;
}

//==============================================================================
std::vector<WarpMarker> quantizeToGrid (const std::vector<Transient>& transients, double bpm, double gridOffset,
                                        double sourceLength, int subdivisions, double strength, float minStrength)
{
    std::vector<WarpMarker> out;
    if (bpm <= 0.0 || sourceLength <= 0.0 || subdivisions <= 0)
        return out;

    const double step = 60.0 / bpm / subdivisions;
    const double tolerance = step * 0.45;
    strength = juce::jlimit (0.0, 1.0, strength);

    // assign each candidate transient to its nearest grid line, keep the best per line
    struct Pick { double t = 0, grid = 0, score = -1; };
    std::vector<Pick> picks;
    for (const auto& tr : transients)
    {
        if (tr.strength < minStrength || tr.time <= WarpMap::minSegment || tr.time >= sourceLength - WarpMap::minSegment)
            continue;
        const double k = std::round ((tr.time - gridOffset) / step);
        const double grid = gridOffset + k * step;
        const double dist = std::abs (tr.time - grid);
        if (dist > tolerance) continue;
        const double score = tr.strength * (1.0 - 0.5 * dist / tolerance);

        if (! picks.empty() && std::abs (picks.back().grid - grid) < step * 0.5)
        {
            if (score > picks.back().score) picks.back() = { tr.time, grid, score };
        }
        else
            picks.push_back ({ tr.time, grid, score });
    }

    for (const auto& p : picks)
    {
        const double warped = p.t + strength * (p.grid - p.t);
        const double prevS = out.empty() ? 0.0 : out.back().src;
        const double prevW = out.empty() ? 0.0 : out.back().warped;
        if (warped <= prevW + WarpMap::minSegment || p.t <= prevS + WarpMap::minSegment || warped <= WarpMap::minSegment)
            continue;
        out.push_back ({ p.t, warped });
    }
    return out;
}

//==============================================================================
void PeakCache::build (const juce::AudioBuffer<float>& buffer)
{
    levels.clear();
    source = &buffer;
    numSamples = buffer.getNumSamples();
    const int ch = buffer.getNumChannels();
    if (numSamples == 0 || ch == 0)
        return;

    Level base;
    base.samplesPerBin = 64;
    const auto bins = (size_t) ((numSamples + 63) / 64);
    base.mins.resize (bins);
    base.maxs.resize (bins);
    base.rms.resize (bins);

    for (size_t b = 0; b < bins; ++b)
    {
        const int start = (int) b * 64;
        const int len = (int) std::min<int64_t> (64, numSamples - start);
        float mn = 1.0f, mx = -1.0f, sq = 0.0f;
        for (int c = 0; c < ch; ++c)
        {
            const float* d = buffer.getReadPointer (c, start);
            for (int i = 0; i < len; ++i)
            {
                mn = std::min (mn, d[i]);
                mx = std::max (mx, d[i]);
                sq += d[i] * d[i];
            }
        }
        base.mins[b] = mn;
        base.maxs[b] = mx;
        base.rms[b] = std::sqrt (sq / (float) (len * ch));
    }
    levels.push_back (std::move (base));

    while (levels.back().mins.size() > 64)
    {
        const auto& prev = levels.back();
        Level next;
        next.samplesPerBin = prev.samplesPerBin * 4;
        const size_t nb = (prev.mins.size() + 3) / 4;
        next.mins.resize (nb);
        next.maxs.resize (nb);
        next.rms.resize (nb);
        for (size_t b = 0; b < nb; ++b)
        {
            float mn = 1.0f, mx = -1.0f, sq = 0.0f;
            int cnt = 0;
            for (size_t j = b * 4; j < std::min (prev.mins.size(), b * 4 + 4); ++j)
            {
                mn = std::min (mn, prev.mins[j]);
                mx = std::max (mx, prev.maxs[j]);
                sq += prev.rms[j] * prev.rms[j];
                ++cnt;
            }
            next.mins[b] = mn;
            next.maxs[b] = mx;
            next.rms[b] = std::sqrt (sq / (float) std::max (1, cnt));
        }
        levels.push_back (std::move (next));
    }
}

void PeakCache::getRange (int64_t start, int64_t end, float& minOut, float& maxOut) const noexcept
{
    minOut = maxOut = 0.0f;
    start = std::max<int64_t> (0, start);
    end = std::min (end, numSamples);
    if (end <= start || levels.empty())
        return;

    const int64_t len = end - start;
    if (len < 64 && source != nullptr)
    {
        float mn = 1.0f, mx = -1.0f;
        for (int c = 0; c < source->getNumChannels(); ++c)
        {
            const float* d = source->getReadPointer (c);
            for (int64_t i = start; i < end; ++i)
            {
                mn = std::min (mn, d[i]);
                mx = std::max (mx, d[i]);
            }
        }
        minOut = mn; maxOut = mx;
        return;
    }

    size_t li = 0;
    while (li + 1 < levels.size() && levels[li + 1].samplesPerBin * 2 <= len)
        ++li;

    const auto& L = levels[li];
    const size_t b0 = (size_t) (start / L.samplesPerBin);
    const size_t b1 = std::min (L.mins.size(), (size_t) ((end + L.samplesPerBin - 1) / L.samplesPerBin));
    float mn = 1.0f, mx = -1.0f;
    for (size_t b = b0; b < b1; ++b)
    {
        mn = std::min (mn, L.mins[b]);
        mx = std::max (mx, L.maxs[b]);
    }
    if (mn > mx) mn = mx = 0.0f;
    minOut = mn; maxOut = mx;
}

float PeakCache::getRms (int64_t start, int64_t end) const noexcept
{
    start = std::max<int64_t> (0, start);
    end = std::min (end, numSamples);
    if (end <= start || levels.empty())
        return 0.0f;

    const int64_t len = end - start;
    size_t li = 0;
    while (li + 1 < levels.size() && levels[li + 1].samplesPerBin * 2 <= len)
        ++li;

    const auto& L = levels[li];
    const size_t b0 = (size_t) (start / L.samplesPerBin);
    const size_t b1 = std::max (b0 + 1, std::min (L.rms.size(), (size_t) ((end + L.samplesPerBin - 1) / L.samplesPerBin)));
    float sq = 0.0f;
    for (size_t b = b0; b < b1 && b < L.rms.size(); ++b) sq += L.rms[b] * L.rms[b];
    return std::sqrt (sq / (float) (b1 - b0));
}

} // namespace re100r
