#include "Analysis.h"

#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <cmath>
#include <numeric>
#include <cstdio>
#include <cstdlib>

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

    struct FluxResult
    {
        std::vector<float> flux;   // full band, normalised to max 1
        std::vector<float> low;    // < ~125 Hz (kick drum), normalised to max 1
        std::vector<float> lowMid; // < ~3 kHz (kick, snare, bass, chords - not the hi-hats), normalised to max 1
        std::vector<float> mid;    // ~250 Hz - 5 kHz (snare / clap body), normalised to max 1
    };

    /** Log-magnitude spectral flux with a frequency max-filter on the reference frame (SuperFlux-like). */
    FluxResult spectralFlux (const std::vector<float>& x, double sr)
    {
        const int numFrames = (int) x.size() / hop + 1;
        FluxResult res;
        res.flux.assign ((size_t) numFrames, 0.0f);
        res.low.assign ((size_t) numFrames, 0.0f);
        res.lowMid.assign ((size_t) numFrames, 0.0f);
        res.mid.assign ((size_t) numFrames, 0.0f);
        auto& flux = res.flux;
        if (x.size() < (size_t) fftSize)
            return res;
        const int lowBins = juce::jlimit (2, 40, (int) std::round (125.0 * fftSize / sr));
        const int lowMidBins = juce::jlimit (8, fftSize / 2, (int) std::round (3000.0 * fftSize / sr));
        const int midFrom = juce::jlimit (2, fftSize / 2, (int) std::round (250.0 * fftSize / sr));
        const int midTo = juce::jlimit (midFrom + 1, fftSize / 2, (int) std::round (5000.0 * fftSize / sr));

        juce::dsp::FFT fft (fftOrder);
        std::vector<float> window ((size_t) fftSize);
        for (int i = 0; i < fftSize; ++i)
            window[(size_t) i] = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) fftSize);

        const int bins = fftSize / 2;
        std::vector<float> buf ((size_t) fftSize * 2), prev ((size_t) bins, 0.0f), cur ((size_t) bins), prevMax ((size_t) bins);
        std::vector<float> prevLin ((size_t) bins, 0.0f);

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

            float sum = 0.0f, low = 0.0f, lowMid = 0.0f, mid = 0.0f;
            for (int k = 1; k < bins; ++k)
            {
                const float d = std::max (0.0f, cur[(size_t) k] - prevMax[(size_t) k]);
                sum += d;
                if (k <= lowMidBins) lowMid += d;
                if (k >= midFrom && k <= midTo) mid += d;
                if (k <= lowBins)
                {
                    // linear magnitude: the kick dominates, quiet low-frequency leakage of other drums does not count
                    low += std::max (0.0f, buf[(size_t) k] - prevLin[(size_t) k]);
                    prevLin[(size_t) k] = buf[(size_t) k];
                }
            }

            flux[(size_t) f] = sum;
            res.low[(size_t) f] = low;
            res.lowMid[(size_t) f] = lowMid;
            res.mid[(size_t) f] = mid;
            std::swap (prev, cur);
        }

        for (auto* v : { &res.flux, &res.low, &res.lowMid, &res.mid })
        {
            const float mx = *std::max_element (v->begin(), v->end());
            if (mx > 0.0f)
                for (auto& e : *v) e /= mx;
        }
        return res;
    }

    /** Linear interpolation into a frame curve; 0 outside. */
    inline double sampleCurve (const std::vector<double>& c, double pos) noexcept
    {
        if (pos < 0.0) return 0.0;
        const auto i = (size_t) pos;
        if (i + 1 >= c.size()) return i < c.size() ? c[i] : 0.0;
        const double f = pos - (double) i;
        return c[i] + f * (c[i + 1] - c[i]);
    }

    struct CombFit { double score = 0.0, phase = 0.0, onGrid = 0.0, mean = 0.0; };

    /** How well a beat grid of 'period' frames fits the (max-filtered) novelty curve: mean value on the beats
        at the best phase, relative to the overall mean. */
    CombFit combScore (const std::vector<double>& nov, double meanNov, double period)
    {
        CombFit best;
        const int n = (int) nov.size();
        if (period < 2.0 || n < period * 2.0) return best;
        const double phaseStep = std::max (0.5, period / 96.0);
        for (double ph = 0.0; ph < period; ph += phaseStep)
        {
            double s = 0.0;
            int cnt = 0;
            for (double t = ph; t < n; t += period) { s += sampleCurve (nov, t); ++cnt; }
            if (cnt == 0) continue;
            if (s / cnt > best.mean) { best.mean = s / cnt; best.onGrid = s; best.phase = ph; }
        }
        best.score = best.mean / std::max (1.0e-9, meanNov);
        return best;
    }

    /** Moves a coarse onset time to the actual start of the attack, using a fine amplitude envelope. */
    double refineOnset (const std::vector<float>& x, double sr, double coarseTime)
    {
        // the flux peak of a centred Hann frame can come up to ~1/4 frame before or after the attack, so the
        // attack is searched in -20..+25 ms as the steepest rise of a fine (0.7 ms) peak envelope
        constexpr int blk = 32, look = 8;
        const int64_t centre = (int64_t) (coarseTime * sr);
        const int64_t from = std::max<int64_t> (0, centre - (int64_t) (0.020 * sr) - look * blk);
        const int64_t to = std::min<int64_t> ((int64_t) x.size(), centre + (int64_t) (0.025 * sr));
        if (to - from < blk * (look + 4))
            return coarseTime;

        std::vector<float> env;
        for (int64_t p = from; p + blk <= to; p += blk)
        {
            float m = 0.0f;
            for (int i = 0; i < blk; ++i)
                m = std::max (m, std::abs (x[(size_t) (p + i)]));
            env.push_back (m);
        }
        const int ne = (int) env.size();

        int best = -1;
        float bestRise = 0.0f;
        for (int i = look; i < ne; ++i)
        {
            float before = 0.0f;
            for (int j = i - look; j < i; ++j) before = std::max (before, env[(size_t) j]);
            float after = env[(size_t) i];
            for (int j = i; j < std::min (ne, i + 3); ++j) after = std::max (after, env[(size_t) j]);
            const float rise = after - before;
            if (rise > bestRise) { bestRise = rise; best = i; }
        }
        if (best < 0 || bestRise <= 1.0e-5f)
            return coarseTime;

        float floorLevel = env[(size_t) best - 1], peak = env[(size_t) best];
        for (int j = best - look; j < best; ++j) floorLevel = std::min (floorLevel, env[(size_t) j]);
        for (int j = best; j < std::min (ne, best + look); ++j) peak = std::max (peak, env[(size_t) j]);
        const float thresh = floorLevel + 0.25f * (peak - floorLevel);
        int on = best;
        while (on > best - look + 1 && env[(size_t) on - 1] >= thresh) --on;
        while (on < ne - 1 && env[(size_t) on] < thresh) ++on;
        const int64_t onset = from + (int64_t) on * blk - blk / 2;
        return (double) std::max<int64_t> (0, onset) / sr;
    }
}

AnalysisResult analyseAudio (const juce::AudioBuffer<float>& buffer, double sr)
{
    AnalysisResult r;
    if (buffer.getNumSamples() < fftSize * 2 || sr <= 0.0)
        return r;

    const auto x = monoMix (buffer);
    const auto fluxes = spectralFlux (x, sr);
    const auto& flux = fluxes.flux;
    const int n = (int) flux.size();
    const double frameRate = sr / hop;

    // ---------------------------------------------------------------- onsets
    const int w = std::max (3, (int) (0.10 * frameRate));
    const int localMax = std::max (2, (int) (0.03 * frameRate));
    const int minGap = std::max (2, (int) (0.045 * frameRate));
    int lastPeak = -minGap;

    std::vector<double> prefix ((size_t) n + 1, 0.0);
    for (int i = 0; i < n; ++i) prefix[(size_t) i + 1] = prefix[(size_t) i] + flux[(size_t) i];

    for (int i = 0; i < n - 1; ++i)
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

    // ---------------------------------------------------------------- novelty curve
    // (tempo uses the band below ~3 kHz plus a little of the full band: hi-hats are loud in a spectral flux but
    //  are not what a listener taps along to)
    std::vector<double> tempoCurve ((size_t) n), low ((size_t) n), snareCurve ((size_t) n);
    for (int i = 0; i < n; ++i)
    {
        tempoCurve[(size_t) i] = fluxes.lowMid[(size_t) i] + 0.25 * flux[(size_t) i];
        low[(size_t) i] = fluxes.low[(size_t) i];
        snareCurve[(size_t) i] = std::max (0.0, (double) fluxes.mid[(size_t) i] - 0.5 * fluxes.low[(size_t) i]);
    }
    std::vector<double> tprefix ((size_t) n + 1, 0.0);
    for (int i = 0; i < n; ++i) tprefix[(size_t) i + 1] = tprefix[(size_t) i] + tempoCurve[(size_t) i];
    std::vector<double> nov ((size_t) n);
    for (int i = 0; i < n; ++i)
    {
        const int a = std::max (0, i - w), b = std::min (n, i + w + 1);
        const double mean = (tprefix[(size_t) b] - tprefix[(size_t) a]) / (double) (b - a);
        nov[(size_t) i] = std::max (0.0, tempoCurve[(size_t) i] - mean);
    }
    r.onsetEnvelope.assign (nov.begin(), nov.end());
    r.envelopeRate = frameRate;

    // ---------------------------------------------------------------- tempo
    const double duration = (double) x.size() / sr;
    int strongOnsets = 0;
    for (const auto& t : r.transients) if (t.strength > 0.15f) ++strongOnsets;

    if (duration >= 1.2 && strongOnsets >= 4)
    {
        const int spread = std::max (1, (int) std::round (0.012 * frameRate));
        struct TempoGuess { double bpm = 0.0, phase = 0.0; int rotation = -1; };   // phase in frames
        auto guessTempo = [&] (const std::vector<double>& nov, const std::vector<double>& low,
                               const std::vector<double>& snareCurve, double duration) -> TempoGuess
        {
            const int n = (int) nov.size();
            // max-filter (+-12 ms) so slightly early / late hits still count as "on the beat"
            std::vector<double> novMax ((size_t) n);
            for (int i = 0; i < n; ++i)
            {
                double m = 0.0;
                for (int j = std::max (0, i - spread); j <= std::min (n - 1, i + spread); ++j) m = std::max (m, nov[(size_t) j]);
                novMax[(size_t) i] = m;
            }
            const double meanNov = std::accumulate (novMax.begin(), novMax.end(), 0.0) / std::max (1, n);

            // 1) candidate periods from the autocorrelation (circular for loop-length material)
            const bool circular = duration <= 30.0;
            const double minBpm = 50.0, maxBpm = 220.0;
            const int minLag = std::max (2, (int) std::floor (frameRate * 60.0 / maxBpm));
            const int maxLag = std::min (circular ? n - 1 : n / 2, (int) std::ceil (frameRate * 60.0 / minBpm));
            std::vector<double> acv ((size_t) std::max (0, maxLag + 2), 0.0);
            for (int lag = minLag; lag <= maxLag + 1 && lag < (int) acv.size(); ++lag)
            {
                double sum = 0.0;
                if (circular)
                    for (int i = 0; i < n; ++i) sum += nov[(size_t) i] * nov[(size_t) ((i + lag) % n)];
                else
                    for (int i = lag; i < n; ++i) sum += nov[(size_t) i] * nov[(size_t) (i - lag)];
                acv[(size_t) lag] = sum / (double) (circular ? n : n - lag);
            }

            std::vector<std::pair<double, double>> peaks;   // (value, lag)
            for (int lag = minLag + 1; lag < maxLag; ++lag)
                if (acv[(size_t) lag] > acv[(size_t) lag - 1] && acv[(size_t) lag] >= acv[(size_t) lag + 1])
                {
                    const double y0 = acv[(size_t) lag - 1], y1 = acv[(size_t) lag], y2 = acv[(size_t) lag + 1];
                    const double d = y0 - 2.0 * y1 + y2;
                    const double l = std::abs (d) > 1.0e-12 ? lag + juce::jlimit (-0.5, 0.5, 0.5 * (y0 - y2) / d) : (double) lag;
                    peaks.push_back ({ y1, l });
                }
            std::sort (peaks.begin(), peaks.end(), [] (auto& p, auto& q) { return p.first > q.first; });
            if (peaks.size() > 8) peaks.resize (8);

            std::vector<double> candidates;   // BPM
            for (const auto& [v, lag] : peaks)
            {
                juce::ignoreUnused (v);
                const double bpm = 60.0 * frameRate / lag;
                for (double m : { 0.5, 1.0, 2.0 })
                {
                    const double c = bpm * m;
                    if (c >= 60.0 && c <= 200.0) candidates.push_back (c);
                }
            }
            // loop-length tempi: a loop usually holds a whole number of bars
            if (duration <= 40.0)
                for (int bars : { 1, 2, 4, 8, 16 })
                    for (int beatsPerBar : { 4 })
                    {
                        const double c = 60.0 * bars * beatsPerBar / duration;
                        if (c >= 60.0 && c <= 200.0) candidates.push_back (c);
                    }

            // 2) score every candidate (fine search around it). A good beat grid is precise (the grid points land on
            //    strong onsets) and covers the music (most onset energy sits on grid points):
            //    score = precision^3 * coverage * prior. Precision alone prefers half tempo (only the kicks),
            //    coverage alone prefers double tempo.
            double totalOnset = 0.0;
            {
                const double mx = *std::max_element (nov.begin(), nov.end());
                for (int i = 1; i + 1 < n; ++i)
                    if (nov[(size_t) i] > 0.1 * mx && nov[(size_t) i] >= nov[(size_t) i - 1] && nov[(size_t) i] > nov[(size_t) i + 1])
                        totalOnset += novMax[(size_t) i];
            }
            totalOnset = std::max (1.0e-9, totalOnset);

            double bestBpm = 0.0, bestScore = 0.0, bestPhase = 0.0, bestPrecision = 0.0;
            // log-Gaussian tempo prior: most music is felt between ~80 and ~160 BPM
            auto prior = [] (double bpm) { const double o = std::log2 (bpm / 115.0) / 0.75; return std::exp (-0.5 * o * o); };
            for (const double c : candidates)
            {
                for (double f = -0.012; f <= 0.0121; f += 0.002)
                {
                    const double bpm = c * (1.0 + f);
                    const double period = 60.0 * frameRate / bpm;
                    const auto fit = combScore (novMax, meanNov, period);
                    const double coverage = juce::jlimit (0.0, 1.0, fit.onGrid / totalOnset);
                    const double score = fit.score * fit.score * fit.score * coverage * prior (bpm);
                    if (score > bestScore) { bestScore = score; bestBpm = bpm; bestPhase = fit.phase; bestPrecision = fit.score; }
                }
                if (std::getenv ("RE100R_DEBUG") != nullptr)
                {
                    const auto fit = combScore (novMax, meanNov, 60.0 * frameRate / c);
                    std::fprintf (stderr, "  cand %7.2f  prec %.3f  cov %.3f  prior %.3f\n", c, fit.score, fit.onGrid / totalOnset, prior (c));
                }
            }

            if (! (bestBpm > 0.0 && bestPrecision > 1.3))
                return {};

            // 2b) octave decision by the backbeat: snare / clap on beats 2 and 4, kick on 1 and 3. At double tempo
            //     the snare lands on beat 3 (half-time feel), at half tempo between the beats.
            int backbeatRotation = -1;
            {
                auto peakNear = [&] (const std::vector<double>& c, double frame)
                {
                    double m = 0.0;
                    for (int j = -spread; j <= spread; ++j) m = std::max (m, sampleCurve (c, frame + j));
                    return m;
                };
                struct Option { double bpm, phase, contrast; int rotation; };
                std::vector<Option> opts;
                for (double m : { 0.5, 1.0, 2.0 })
                {
                    const double bpm = bestBpm * m;
                    if (bpm < 60.0 || bpm > 200.0) continue;
                    const double period = 60.0 * frameRate / bpm;
                    auto fit = combScore (novMax, meanNov, period);
                    // the comb can lock onto off-beat accents (e.g. reggaeton snares): the beats are where the kicks are
                    {
                        auto kickOn = [&] (double ph)
                        {
                            double sum = 0.0;
                            for (double t = ph; t < n; t += period) sum += peakNear (low, t);
                            return sum;
                        };
                        const double alt = std::fmod (fit.phase + period * 0.5, period);
                        if (kickOn (alt) > 1.5 * kickOn (fit.phase) + 0.05) fit.phase = alt;
                    }
                    double sn[4] = {}, kk[4] = {};
                    int cnt[4] = {};
                    // loops are read circularly so that even a one-bar loop has all four beats
                    if (n / period < 3.8) continue;   // fewer than four beats in the file: no bar to judge
                    const int beatsInFile = (int) std::ceil ((n - fit.phase) / period);
                    const int numBeats = circular ? std::max (4, beatsInFile) : beatsInFile;
                    int k = 0;
                    for (; k < numBeats; ++k)
                    {
                        double t = fit.phase + k * period;
                        if (circular) t = std::fmod (t, (double) n);
                        sn[k % 4] += peakNear (snareCurve, t);
                        kk[k % 4] += peakNear (low, t);
                        ++cnt[k % 4];
                    }
                    for (int i = 0; i < 4; ++i) if (cnt[i] > 0) { sn[i] /= cnt[i]; kk[i] /= cnt[i]; }
                    Option best { bpm, fit.phase, -1.0e9, 0 };
                    for (int rot = 0; rot < 4; ++rot)
                    {
                        // a real backbeat has the snare on BOTH 2 and 4
                        const double s24 = std::min (sn[(rot + 1) % 4], sn[(rot + 3) % 4]), s13 = std::max (sn[rot], sn[(rot + 2) % 4]);
                        const double k13 = 0.5 * (kk[rot] + kk[(rot + 2) % 4]), k24 = 0.5 * (kk[(rot + 1) % 4] + kk[(rot + 3) % 4]);
                        const double c = (s24 - s13) + 0.5 * (k13 - k24) + 0.15 * (kk[rot] - kk[(rot + 2) % 4]);
                        if (c > best.contrast) best = { bpm, fit.phase, c, rot };
                    }
                    if (k >= 4) opts.push_back (best);
                    if (std::getenv ("RE100R_DEBUG") != nullptr)
                        std::fprintf (stderr, "  backbeat %7.2f  phase %.3f  contrast %.3f  rot %d  sn %.2f %.2f %.2f %.2f  kk %.2f %.2f %.2f %.2f  beats %d\n", bpm, fit.phase / frameRate, best.contrast, best.rotation,
                                      sn[0], sn[1], sn[2], sn[3], kk[0], kk[1], kk[2], kk[3], k);
                }
                const Option* winner = nullptr;
                for (const auto& o : opts)
                    if (winner == nullptr || o.contrast > winner->contrast) winner = &o;
                double runnerUp = -1.0e9;
                for (const auto& o : opts)
                    if (&o != winner) runnerUp = std::max (runnerUp, o.contrast);
                if (winner != nullptr && winner->contrast > 0.12 && winner->contrast > runnerUp + 0.05)
                {
                    bestBpm = winner->bpm;
                    bestPhase = winner->phase;
                    backbeatRotation = winner->rotation;
                }
                else
                    for (const auto& o : opts)
                        if (std::abs (o.bpm - bestBpm) < 1.0e-6) bestPhase = o.phase;   // keeps the kick-checked phase
            }

            return { bestBpm, bestPhase, backbeatRotation };
        };

        // long files: the tempo is found on 30 s from the middle, then refined over the whole file
        const bool windowed = duration > 32.0;
        const int w0 = windowed ? juce::jlimit (0, n - 1, (int) ((duration * 0.5 - 15.0) * frameRate)) : 0;
        const int nW = windowed ? std::min (n - w0, (int) (30.0 * frameRate)) : n;
        auto slice = [&] (const std::vector<double>& v) { return std::vector<double> (v.begin() + w0, v.begin() + w0 + nW); };
        const auto guess = guessTempo (slice (nov), slice (low), slice (snareCurve), windowed ? 30.0 : duration);

        if (guess.bpm > 0.0)
        {
            const double bestBpm = guess.bpm, bestPhase = guess.phase + w0;
            const int backbeatRotation = guess.rotation;

            // 3) least-squares refinement of tempo and phase from the onsets close to the grid, starting on the
            //    analysis window and widening it step by step (a long file needs a very exact tempo)
            double beatLen = 60.0 / bestBpm, phase = bestPhase / frameRate;
            {
                const double centre = (w0 + nW * 0.5) / frameRate;
                double half = std::max (8.0, nW * 0.5 / frameRate);
                const double initialBeat = beatLen;
                for (int iter = 0; iter < 24; ++iter)
                {
                    const double from = centre - half, to = centre + half;
                    double sk = 0, st = 0, skk = 0, skt = 0, sw = 0;
                    for (const auto& tr : r.transients)
                    {
                        if (tr.strength < 0.2f || tr.time < from || tr.time > to) continue;
                        const double k = std::round ((tr.time - phase) / beatLen);
                        const double res = tr.time - (phase + k * beatLen);
                        if (std::abs (res) > beatLen * 0.1) continue;
                        const double wgt = tr.strength;
                        sk += wgt * k; st += wgt * tr.time; skk += wgt * k * k; skt += wgt * k * tr.time; sw += wgt;
                    }
                    const double den = sw * skk - sk * sk;
                    if (sw < 3.0 || std::abs (den) < 1.0e-9) break;
                    const double b = (sw * skt - sk * st) / den;
                    const double a = (st - b * sk) / sw;
                    if (b < initialBeat * 0.98 || b > initialBeat * 1.02) break;
                    beatLen = b;
                    phase = a;
                    if (from <= 0.0 && to >= duration && iter >= 3) break;
                    half *= 1.5;
                }
            }

            // 4) loops: snap to an exact whole number of bars when that is within a quarter beat (max 2.5 %)
            bool isLoop = false;
            {
                const double beats = duration / beatLen;
                if (beats <= 4.0 * 32.0)
                    for (int multiple : { 4, 2 })
                    {
                        const double whole = std::round (beats / multiple) * multiple;
                        if (whole >= 4.0 && std::abs (whole - beats) / beats < std::min (0.025, 0.25 / beats))
                        {
                            beatLen = duration / whole;
                            isLoop = true;
                            break;
                        }
                    }
            }

            r.bpm = std::round (60.0 / beatLen * 100.0) / 100.0;
            beatLen = 60.0 / r.bpm;
            phase = std::fmod (std::fmod (phase, beatLen) + beatLen, beatLen);
            if (phase > beatLen - 0.03) phase -= beatLen;   // a beat right at the start of the file

            // 5) downbeat: from the backbeat if there is one, else the beat of the bar with the most kick onsets
            const double bar = 4.0 * beatLen;
            int bestB = 0;
            double bestLow = -1.0;
            int firstHitBeat = 0;
            for (const auto& tr : r.transients)
                if (tr.strength > 0.3f)
                {
                    firstHitBeat = (int) ((std::llround ((tr.time - phase) / beatLen) % 4 + 4) % 4);
                    break;
                }
            double lowSum[4] = {};
            for (int bIdx = 0; bIdx < 4 && backbeatRotation < 0; ++bIdx)
            {
                for (double t = phase + bIdx * beatLen; t < duration; t += bar)
                {
                    double m = 0.0;
                    const double centre = t * frameRate;
                    for (int j = -spread; j <= spread; ++j) m = std::max (m, sampleCurve (low, centre + j));
                    lowSum[bIdx] += m;
                }
                if (lowSum[bIdx] > bestLow) { bestLow = lowSum[bIdx]; bestB = bIdx; }
            }
            if (backbeatRotation < 0)
            {
                // kick on every beat (four-on-the-floor) says nothing about "1": then the first strong hit is "1"
                double second = 0.0;
                for (int bIdx = 0; bIdx < 4; ++bIdx) if (bIdx != bestB) second = std::max (second, lowSum[bIdx]);
                if (bestLow < 1.3 * second) bestB = firstHitBeat;
            }
            if (backbeatRotation >= 0)
            {
                // the rotation was found on the comb phase; the refined phase is within a fraction of a beat of it
                const double combPhase = bestPhase / frameRate;
                const double shift = std::round ((combPhase - phase) / beatLen);
                bestB = (int) (((backbeatRotation + (int64_t) shift) % 4 + 4) % 4);
            }
            // a loop that starts on a beat starts on "1" (as every DAW assumes)
            if (isLoop && std::abs (phase) < 0.08 * beatLen)
                bestB = 0;
            r.firstBeat = phase + bestB * beatLen;
            if (std::getenv ("RE100R_DEBUG") != nullptr)
                std::fprintf (stderr, "  downbeat: combPhase %.4f  refined phase %.4f  rotation %d  bestB %d\n", bestPhase / frameRate, phase, backbeatRotation, bestB);
            if (r.firstBeat > bar - 0.03) r.firstBeat -= bar;
        }
    }

    r.key = detectKey (buffer, sr);
    return r;
}

//==============================================================================
std::vector<double> trackBeats (const AnalysisResult& a, double bpm, double sourceLength)
{
    std::vector<double> beats;
    const auto& env = a.onsetEnvelope;
    const int n = (int) env.size();
    const double rate = a.envelopeRate;
    if (bpm <= 0.0 || n < 8 || rate <= 0.0) return beats;

    const double period = 60.0 / bpm * rate;   // frames
    if (period < 4.0 || n < period * 1.5) return beats;

    // normalise the onset curve
    double mean = 0.0, sq = 0.0;
    for (float v : env) { mean += v; sq += (double) v * v; }
    mean /= n;
    const double sd = std::sqrt (std::max (1.0e-12, sq / n - mean * mean));
    std::vector<double> o ((size_t) n);
    for (int i = 0; i < n; ++i) o[(size_t) i] = env[(size_t) i] / sd;

    // Ellis (2007): C(t) = O(t) + max_p [ C(p) - alpha * log((t - p) / period)^2 ]
    const double alpha = 120.0;
    std::vector<double> score ((size_t) n);
    std::vector<int> back ((size_t) n, -1);
    const int dMin = std::max (1, (int) std::floor (period * 0.6)), dMax = (int) std::ceil (period * 1.6);
    for (int t = 0; t < n; ++t)
    {
        double best = -1.0e30;
        int arg = -1;
        for (int d = dMin; d <= dMax && t - d >= 0; ++d)
        {
            const double l = std::log ((double) d / period);
            const double v = score[(size_t) (t - d)] - alpha * l * l;
            if (v > best) { best = v; arg = t - d; }
        }
        score[(size_t) t] = o[(size_t) t] + (arg >= 0 ? std::max (0.0, best) : 0.0);
        back[(size_t) t] = (arg >= 0 && best > 0.0) ? arg : -1;
    }

    // start from the best frame in the last period
    int t = n - 1;
    double bestEnd = -1.0;
    for (int i = std::max (0, n - (int) std::ceil (period)); i < n; ++i)
        if (score[(size_t) i] > bestEnd) { bestEnd = score[(size_t) i]; t = i; }

    std::vector<int> frames;
    while (t >= 0) { frames.push_back (t); t = back[(size_t) t]; }
    std::reverse (frames.begin(), frames.end());

    // snap each beat to a nearby onset (the envelope frame is coarse)
    const double snap = std::min (0.035, 0.08 * 60.0 / bpm);
    for (const int f : frames)
    {
        double bt = (double) f / rate;
        double bestD = snap;
        float bestS = 0.0f;
        for (const auto& tr : a.transients)
        {
            const double d = std::abs (tr.time - bt);
            if (d < snap && (tr.strength > bestS * 1.5f || (d < bestD && tr.strength > bestS * 0.67f)))
            {
                bestS = tr.strength;
                bestD = d;
            }
        }
        if (bestS > 0.0f)
            for (const auto& tr : a.transients)
                if (tr.strength == bestS && std::abs (tr.time - bt) <= bestD + 1.0e-9) { bt = tr.time; break; }
        if (bt > 0.0 && bt < sourceLength && (beats.empty() || bt > beats.back() + 0.25 * 60.0 / bpm))
            beats.push_back (bt);
    }
    return beats;
}

std::vector<WarpMarker> autoWarp (const AnalysisResult& a, double bpm, double gridOffset, double sourceLength,
                                  int subdivisions, double strength)
{
    std::vector<WarpMarker> out;
    if (bpm <= 0.0 || sourceLength <= 0.0) return out;
    subdivisions = juce::jlimit (1, 8, subdivisions);
    strength = juce::jlimit (0.0, 1.0, strength);
    const double P = 60.0 / bpm;

    const auto beats = trackBeats (a, bpm, sourceLength);
    if (beats.size() < 2) return out;

    // grid index of every tracked beat: consecutive beats are consecutive grid lines
    std::vector<int64_t> idx (beats.size());
    idx[0] = (int64_t) std::llround ((beats[0] - gridOffset) / P);
    for (size_t i = 1; i < beats.size(); ++i)
        idx[i] = idx[i - 1] + std::max<int64_t> (1, std::llround ((beats[i] - beats[i - 1]) / P));
    auto gridAt = [&] (size_t i) { return gridOffset + (double) idx[i] * P; };

    // smoothed beat times (local linear fit over +-4 beats) -> the "natural" tempo curve without the micro-timing
    std::vector<double> smooth (beats.size());
    for (size_t i = 0; i < beats.size(); ++i)
    {
        const size_t lo = i >= 4 ? i - 4 : 0, hi = std::min (beats.size() - 1, i + 4);
        double sk = 0, st = 0, skk = 0, skt = 0;
        const double cnt = (double) (hi - lo + 1);
        for (size_t j = lo; j <= hi; ++j)
        {
            const double k = (double) idx[j];
            sk += k; st += beats[j]; skk += k * k; skt += k * beats[j];
        }
        const double den = cnt * skk - sk * sk;
        if (std::abs (den) < 1.0e-12) { smooth[i] = beats[i]; continue; }
        const double b = (cnt * skt - sk * st) / den, c = (st - b * sk) / cnt;
        smooth[i] = c + b * (double) idx[i];
    }
    // natural warped position of a source time: map the smoothed curve linearly onto the grid
    auto natural = [&] (double t)
    {
        size_t i = 0;
        while (i + 2 < smooth.size() && t > smooth[i + 1]) ++i;
        const double s0 = smooth[i], s1 = smooth[i + 1];
        const double g0 = gridAt (i), g1 = gridAt (i + 1);
        return g0 + (t - s0) / std::max (1.0e-9, s1 - s0) * (g1 - g0);
    };

    struct Pin { double src, target; };
    std::vector<Pin> pins;
    for (size_t i = 0; i < beats.size(); ++i)
    {
        pins.push_back ({ beats[i], gridAt (i) });
        if (subdivisions > 1 && i + 1 < beats.size())
        {
            const double len = beats[i + 1] - beats[i];
            const double tol = 0.38 * len / subdivisions;
            for (int j = 1; j < subdivisions; ++j)
            {
                const double q = beats[i] + len * j / subdivisions;
                const Transient* best = nullptr;
                double bestScore = 0.0;
                for (const auto& tr : a.transients)
                {
                    const double d = std::abs (tr.time - q);
                    if (d > tol || tr.strength < 0.1f) continue;
                    const double sc = tr.strength * (1.0 - 0.5 * d / tol);
                    if (sc > bestScore) { bestScore = sc; best = &tr; }
                }
                if (best != nullptr)
                    pins.push_back ({ best->time, gridAt (i) + (gridAt (i + 1) - gridAt (i)) * j / subdivisions });
            }
        }
    }
    std::sort (pins.begin(), pins.end(), [] (const Pin& p, const Pin& q) { return p.src < q.src; });

    for (const auto& p : pins)
    {
        if (p.src <= WarpMap::minSegment || p.src >= sourceLength - WarpMap::minSegment) continue;
        const double nat = natural (p.src);
        // deviations of a few ms are below what the onset detector can resolve: leave those hits alone
        // (an already tight performance must stay where it is), fade in the correction above that
        const double dev = p.target - nat;
        const double fade = juce::jlimit (0.0, 1.0, (std::abs (dev) - 0.0025) / 0.004);
        const double warped = nat + strength * fade * dev;
        const double prevS = out.empty() ? 0.0 : out.back().src;
        const double prevW = out.empty() ? 0.0 : out.back().warped;
        if (warped <= prevW + WarpMap::minSegment || p.src <= prevS + WarpMap::minSegment) continue;
        if (out.size() >= (size_t) WarpSnapshot::maxMarkers - 1) break;
        out.push_back ({ p.src, warped });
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
