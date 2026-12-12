#pragma once

#include "Theme.h"
#include "audio/AudioEngine.h"

#include <juce_dsp/juce_dsp.h>

namespace re100r
{

/** Real-time analyser: output spectrum (blue fill) over input spectrum (grey line), styled like the mock-up. */
class SpectrumView final : public juce::Component
{
public:
    SpectrumView (SampleFifo& out, SampleFifo& in);

    void setSampleRate (double sr)          { sampleRate = sr; }
    void update();                          // call from the UI timer
    void paint (juce::Graphics&) override;

private:
    static constexpr int order = 12;
    static constexpr int size = 1 << order;

    struct Analyser
    {
        std::vector<float> ring = std::vector<float> (size, 0.0f);
        int writePos = 0;
        std::vector<float> db = std::vector<float> (size / 2, -120.0f);
        void pull (SampleFifo&);
    };

    void computeSpectrum (Analyser&);
    juce::Path makePath (const Analyser&, juce::Rectangle<float> area, bool closed) const;
    float freqToX (float f, juce::Rectangle<float> a) const;
    float dbToY (float db, juce::Rectangle<float> a) const;

    SampleFifo& outFifo;
    SampleFifo& inFifo;
    Analyser outA, inA;
    juce::dsp::FFT fft { order };
    juce::dsp::WindowingFunction<float> window { (size_t) size, juce::dsp::WindowingFunction<float>::hann };
    std::vector<float> fftBuf = std::vector<float> (size * 2, 0.0f);
    double sampleRate = 48000.0;
};

} // namespace re100r
