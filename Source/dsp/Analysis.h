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
    double firstBeat = 0.0;      // seconds: position of a downbeat (bar line), in [-0.02, one bar)
    MusicalKey key;
    std::vector<float> onsetEnvelope;   // onset novelty curve (for beat tracking)
    double envelopeRate = 0.0;          // frames per second of onsetEnvelope
};

/** Spectral-flux onsets, tempo (comb-filter tempo search with loop-length snapping), downbeat and key. */
AnalysisResult analyseAudio (const juce::AudioBuffer<float>& buffer, double sampleRate);

/** Dynamic-programming beat tracker (follows tempo drift). Returns beat times in seconds. */
std::vector<double> trackBeats (const AnalysisResult&, double bpm, double sourceLength);

/** Auto-warp: tracks the beats of the recording at 'bpm' (so it follows a drifting tempo), pins every beat - and,
    with subdivisions > 1, the strongest hit near every 1/subdivision of a beat - onto the grid line it belongs to.
    The grid lives on the warped timeline: line k is at gridOffset + k * 60 / bpm.
    'strength' 0..1: 1 quantises exactly, less keeps part of each hit's deviation from the smoothed tempo. */
std::vector<WarpMarker> autoWarp (const AnalysisResult&, double bpm, double gridOffset, double sourceLength,
                                  int subdivisionsPerBeat, double strength);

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
