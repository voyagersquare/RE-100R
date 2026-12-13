#pragma once

#include <juce_core/juce_core.h>

#include "dsp/WarpMap.h"
#include "dsp/EditRegion.h"
#include "dsp/StretchEngines.h"

namespace re100r
{

/** Everything that makes up a RE-100R session (.re100r files are JSON). */
struct ProjectState
{
    static constexpr const char* fileExtension = ".re100r";
    static constexpr int formatVersion = 1;

    juce::File audioFile;
    EngineType engine = EngineType::rubberBandR3;
    double tempoPercent = 100.0;
    double sourceBpm = 120.0;
    double gridOffset = 0.0;
    double pitch = 0.0, formant = 0.0, gainDb = 0.0;
    bool   keepFormants = false;
    std::vector<WarpMarker> markers;
    bool   loopOn = false;
    double loopStart = 0.0, loopEnd = 0.0;
    EditRegion edit;
    bool   reversed = false;
    bool   clickOn = false;
    double clickVolumeDb = -12.0;
    bool   snap = true;
    juce::String sourceKey;    // empty = use the detected key
    bool   hostSync = true;    // VST3: follow the DAW's tempo and position
    int    startBar = 1;       // VST3: DAW bar where the audio's bar 1 sits (startOnPlay == false)
    bool   startOnPlay = true; // VST3: start from the plugin's playhead whenever the DAW starts

    juce::String toJson (const juce::File& projectFile) const;
    /** Returns an error message, or empty on success. Resolves the audio file relative to the project. */
    juce::String fromJson (const juce::String& json, const juce::File& projectFile);
};

} // namespace re100r
