#pragma once

#include "StretchEngines.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <functional>

namespace re100r
{

struct RenderSettings
{
    EngineType              engine = EngineType::rubberBandR3;
    StretchParams           params;
    double                  speed  = 1.0;   // global speed factor
    std::vector<WarpMarker> markers;
    double                  gainDb = 0.0;
    bool                    normalise = false;
};

/** Renders the whole warped/stretched result at the source sample rate (non-realtime,
    but through the same streaming engine as playback). Progress callback returns false to cancel. */
bool renderOffline (const juce::AudioBuffer<float>& source, double sampleRate,
                    const RenderSettings& settings, juce::AudioBuffer<float>& result,
                    const std::function<bool (double progress)>& progress = {});

} // namespace re100r
