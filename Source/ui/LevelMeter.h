#pragma once

#include "Theme.h"

namespace re100r
{

/** IN / OUT stereo peak meters with peak-hold ticks and a dB scale (right column of the mock-up). */
class LevelMeter final : public juce::Component
{
public:
    void setLevels (float inL, float inR, float outL, float outR);   // linear peaks since last call
    void paint (juce::Graphics&) override;

private:
    struct Channel
    {
        float db = -100.0f, holdDb = -100.0f;
        int holdFrames = 0;
        void update (float linear);
    };

    static float dbToY (float db, juce::Rectangle<float> area);
    void drawBar (juce::Graphics&, const Channel&, juce::Rectangle<float> area);

    Channel ch[4];
};

} // namespace re100r
