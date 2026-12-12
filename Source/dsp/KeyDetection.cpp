#include "KeyDetection.h"

#include <juce_dsp/juce_dsp.h>
#include <array>
#include <cmath>

namespace re100r
{

namespace
{
    const char* noteNames[] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };

    // Krumhansl-Kessler probe-tone profiles
    constexpr std::array<double, 12> majorProfile { 6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88 };
    constexpr std::array<double, 12> minorProfile { 6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17 };

    double correlate (const std::array<double, 12>& chroma, const std::array<double, 12>& profile, int tonic)
    {
        double mc = 0, mp = 0;
        for (int i = 0; i < 12; ++i) { mc += chroma[(size_t) i]; mp += profile[(size_t) i]; }
        mc /= 12.0; mp /= 12.0;

        double num = 0, dc = 0, dp = 0;
        for (int i = 0; i < 12; ++i)
        {
            const double c = chroma[(size_t) ((i + tonic) % 12)] - mc;
            const double p = profile[(size_t) i] - mp;
            num += c * p; dc += c * c; dp += p * p;
        }
        return dc > 0 && dp > 0 ? num / std::sqrt (dc * dp) : 0.0;
    }
}

MusicalKey detectKey (const juce::AudioBuffer<float>& buffer, double sr)
{
    MusicalKey result;
    const int n = buffer.getNumSamples();
    constexpr int order = 13;
    constexpr int size = 1 << order;
    if (n < size || sr <= 0)
        return result;

    // mono mix
    std::vector<float> mono ((size_t) n, 0.0f);
    for (int c = 0; c < buffer.getNumChannels(); ++c)
        juce::FloatVectorOperations::add (mono.data(), buffer.getReadPointer (c), n);

    juce::dsp::FFT fft (order);
    juce::dsp::WindowingFunction<float> window ((size_t) size, juce::dsp::WindowingFunction<float>::hann);
    std::vector<float> buf ((size_t) size * 2);

    // bin -> pitch-class weights (only the musically useful range, 55 Hz .. 2.1 kHz)
    struct BinMap { int bin; int pc; float w; };
    std::vector<BinMap> bins;
    for (int k = 1; k < size / 2; ++k)
    {
        const double f = k * sr / size;
        if (f < 55.0 || f > 2100.0) continue;
        const double midi = 69.0 + 12.0 * std::log2 (f / 440.0);
        const double nearest = std::round (midi);
        const double dist = std::abs (midi - nearest);          // 0 .. 0.5 semitones
        const float w = (float) std::max (0.0, 1.0 - dist * 2.5); // ignore energy between semitones
        if (w > 0.0f)
            bins.push_back ({ k, ((int) nearest % 12 + 12) % 12, w });
    }

    std::array<double, 12> chroma {};
    const int hop = size / 2;
    for (int start = 0; start + size <= n; start += hop)
    {
        std::copy (mono.begin() + start, mono.begin() + start + size, buf.begin());
        std::fill (buf.begin() + size, buf.end(), 0.0f);
        window.multiplyWithWindowingTable (buf.data(), (size_t) size);
        fft.performFrequencyOnlyForwardTransform (buf.data(), true);

        std::array<double, 12> frame {};
        double total = 0;
        for (const auto& b : bins)
        {
            const double m = std::sqrt ((double) buf[(size_t) b.bin]);  // compress dynamics
            frame[(size_t) b.pc] += m * b.w;
            total += m * b.w;
        }
        if (total <= 1.0e-9) continue;
        for (int i = 0; i < 12; ++i) chroma[(size_t) i] += frame[(size_t) i] / total;  // each frame votes equally
    }

    double best = -2, second = -2;
    for (int t = 0; t < 12; ++t)
        for (int mode = 0; mode < 2; ++mode)
        {
            const double r = correlate (chroma, mode == 0 ? majorProfile : minorProfile, t);
            if (r > best)
            {
                second = best;
                best = r;
                result.tonic = t;
                result.minor = mode == 1;
            }
            else if (r > second)
                second = r;
        }

    if (best <= 0.0)
        return {};
    result.confidence = (float) juce::jlimit (0.0, 1.0, (best - second) * 5.0);
    return result;
}

juce::String keyName (const MusicalKey& k, bool shortForm)
{
    if (! k.isValid()) return "-";
    const juce::String note (noteNames[k.tonic]);
    if (shortForm) return note + (k.minor ? "m" : "");
    return note + (k.minor ? " min" : " maj");
}

MusicalKey parseKey (const juce::String& text)
{
    auto s = text.trim();
    if (s.isEmpty()) return {};

    static const int letterToPc[] = { 9, 11, 0, 2, 4, 5, 7 }; // A B C D E F G
    const auto c = juce::CharacterFunctions::toUpperCase (s[0]);
    if (c < 'A' || c > 'G') return {};
    int pc = letterToPc[c - 'A'];
    s = s.substring (1);
    if (s.startsWithChar ('#')) { pc += 1; s = s.substring (1); }
    else if (s.startsWithChar ('b')) { pc += 11; s = s.substring (1); }

    MusicalKey k;
    k.tonic = pc % 12;
    s = s.trim().toLowerCase();
    k.minor = s.startsWith ("m") && ! s.startsWith ("maj");
    k.confidence = 1.0f;
    return k;
}

int keyShiftSemitones (const MusicalKey& from, const MusicalKey& to)
{
    if (! from.isValid() || ! to.isValid()) return 0;
    int target = to.tonic;
    if (to.minor != from.minor)
        target = to.minor ? (to.tonic + 3) % 12   // relative major of a minor target
                          : (to.tonic + 9) % 12;  // relative minor of a major target
    int d = ((target - from.tonic) % 12 + 12) % 12;
    if (d > 5) d -= 12;
    return d;
}

MusicalKey transposeKey (const MusicalKey& k, int semitones)
{
    if (! k.isValid()) return k;
    MusicalKey r = k;
    r.tonic = ((k.tonic + semitones) % 12 + 12) % 12;
    return r;
}

} // namespace re100r
