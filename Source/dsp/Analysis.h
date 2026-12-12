#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <vector>
#include "WarpMap.h"
#include "KeyDetection.h"

namespace re100r
{

struct Transient
{
    double time     = 0.0; // seconds
    float  strength = 0.0f; // 0..1
};

struct AnalysisResult
{
    std::vector<Transient> transients;
    double bpm = 0.0;            // 0 = unknown
    double firstBeat = 0.0;      // seconds, phase of the beat grid
    MusicalKey key;
};

/** Spectral-flux onset detection + tempo estimation (autocorrelation of the novelty curve). */
AnalysisResult analyseAudio (const juce::AudioBuffer<float>& buffer, double sampleRate);

/** Auto-warp: pins the strongest transient near every grid line (1/subdivision of a beat) onto that line.
    The grid lives on the warped timeline at the source tempo, so a strength of 1 quantises exactly.
    'strength' 0..1 moves each hit only part of the way (keeps some feel). */
std::vector<WarpMarker> quantizeToGrid (const std::vector<Transient>& transients, double bpm, double gridOffset,
                                        double sourceLength, int subdivisionsPerBeat, double strength,
                                        float minTransientStrength = 0.1f);

/** Multi-resolution min/max cache for fast waveform drawing. */
class PeakCache
{
public:
    void build (const juce::AudioBuffer<float>& buffer);
    void clear() { levels.clear(); numSamples = 0; }
    bool isEmpty() const noexcept { return levels.empty(); }

    /** Min/max over [start, end) samples, all channels combined. */
    void getRange (int64_t start, int64_t end, float& minOut, float& maxOut) const noexcept;
    /** RMS-ish envelope over [start, end). */
    float getRms (int64_t start, int64_t end) const noexcept;

private:
    struct Level
    {
        int samplesPerBin = 0;
        std::vector<float> mins, maxs, rms;
    };

    std::vector<Level> levels;
    const juce::AudioBuffer<float>* source = nullptr;
    int64_t numSamples = 0;
};

} // namespace re100r
