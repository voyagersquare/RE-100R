#pragma once

#include "AudioFileIO.h"
#include "Analysis.h"
#include "OfflineRenderer.h"

namespace re100r
{

struct BatchSettings
{
    bool        matchTempo = true;
    double      targetBpm = 120.0;
    bool        smartTempo = true;     // treat 64 / 128 as the same tempo (pick the closer octave)
    MusicalKey  targetKey;             // invalid = keep each file's key
    double      extraPitch = 0.0;      // semitones, added after the key shift
    EngineType  engine = EngineType::rubberBandR3;
    bool        preserveFormants = false;
    ExportFormat format = ExportFormat::wav24;
    bool        normalise = false;
    juce::File  outputFolder;          // empty = next to each source file
    juce::String suffix;               // empty = automatic (_128bpm_Cm)
};

struct BatchResult
{
    bool       ok = false;
    double     detectedBpm = 0.0;
    MusicalKey detectedKey;
    double     speed = 1.0;
    double     pitch = 0.0;
    juce::File output;
    juce::String error;
};

/** Decode -> analyse (tempo + key) -> stretch/shift -> write. Safe to call from a worker thread. */
BatchResult processBatchFile (const juce::File& input, const BatchSettings&, juce::AudioFormatManager&,
                              const std::function<bool (double progress)>& progress = {});

} // namespace re100r
