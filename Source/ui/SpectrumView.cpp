#include "SpectrumView.h"

namespace re100r
{

namespace
{
    constexpr float minDb = -120.0f, maxDb = 0.0f;
    constexpr float minF = 20.0f, maxF = 20000.0f;
}

SpectrumView::SpectrumView (SampleFifo& out, SampleFifo& in) : outFifo (out), inFifo (in)
{
    setOpaque (true);
}

void SpectrumView::Analyser::pull (SampleFifo& fifo)
{
    float tmp[2048];
    int n;
    while ((n = fifo.pull (tmp, 2048)) > 0)
        for (int i = 0; i < n; ++i)
        {
            ring[(size_t) writePos] = tmp[i];
            writePos = (writePos + 1) % size;
        }
}

void SpectrumView::computeSpectrum (Analyser& a)
{
    for (int i = 0; i < size; ++i)
        fftBuf[(size_t) i] = a.ring[(size_t) ((a.writePos + i) % size)];
    std::fill (fftBuf.begin() + size, fftBuf.end(), 0.0f);
    window.multiplyWithWindowingTable (fftBuf.data(), (size_t) size);
    fft.performFrequencyOnlyForwardTransform (fftBuf.data(), true);

    const float norm = 4.0f / (float) size;   // hann gain compensation
    for (int k = 0; k < size / 2; ++k)
    {
        const float db = juce::Decibels::gainToDecibels (fftBuf[(size_t) k] * norm, minDb);
        auto& v = a.db[(size_t) k];
        v = db > v ? v + 0.6f * (db - v) : v + 0.12f * (db - v);   // fast attack, slow release
    }
}

void SpectrumView::update()
{
    outA.pull (outFifo);
    inA.pull (inFifo);
    computeSpectrum (outA);
    computeSpectrum (inA);
    repaint();
}

float SpectrumView::freqToX (float f, juce::Rectangle<float> a) const
{
    return a.getX() + a.getWidth() * std::log (f / minF) / std::log (maxF / minF);
}

float SpectrumView::dbToY (float db, juce::Rectangle<float> a) const
{
    return juce::jmap (db, maxDb, minDb, a.getY(), a.getBottom());
}

juce::Path SpectrumView::makePath (const Analyser& an, juce::Rectangle<float> a, bool closed) const
{
    const int w = (int) a.getWidth();
    std::vector<float> ys ((size_t) w + 1);
    const float binHz = (float) sampleRate / (float) size;

    for (int x = 0; x <= w; ++x)
    {
        const float f0 = minF * std::pow (maxF / minF, (float) x / (float) w);
        const float f1 = minF * std::pow (maxF / minF, (float) (x + 1) / (float) w);
        const float b0 = f0 / binHz, b1 = f1 / binHz;
        float db;
        if (b1 - b0 < 1.0f)
        {
            // interpolate between bins (low frequencies)
            const int i = juce::jlimit (0, size / 2 - 2, (int) b0);
            const float t = juce::jlimit (0.0f, 1.0f, b0 - (float) i);
            db = an.db[(size_t) i] + t * (an.db[(size_t) i + 1] - an.db[(size_t) i]);
        }
        else
        {
            db = minDb;
            for (int i = (int) b0; i <= juce::jmin (size / 2 - 1, (int) b1); ++i)
                db = juce::jmax (db, an.db[(size_t) i]);
        }
        // slight pink tilt so the display reads like a mixing analyser (+3 dB/oct around 1 kHz)
        db += 3.0f * std::log2 (juce::jmax (f0, 1.0f) / 1000.0f);
        ys[(size_t) x] = dbToY (juce::jlimit (minDb, maxDb, db), a);
    }

    // light smoothing
    std::vector<float> sm (ys.size());
    for (size_t i = 0; i < ys.size(); ++i)
    {
        float s = 0, wsum = 0;
        for (int k = -2; k <= 2; ++k)
        {
            const auto j = (size_t) juce::jlimit (0, (int) ys.size() - 1, (int) i + k);
            const float wk = 3.0f - (float) std::abs (k);
            s += ys[j] * wk; wsum += wk;
        }
        sm[i] = s / wsum;
    }

    juce::Path p;
    p.startNewSubPath (a.getX(), sm[0]);
    for (int x = 1; x <= w; ++x)
        p.lineTo (a.getX() + (float) x, sm[(size_t) x]);

    if (closed)
    {
        p.lineTo (a.getRight(), a.getBottom());
        p.lineTo (a.getX(), a.getBottom());
        p.closeSubPath();
    }
    return p;
}

void SpectrumView::paint (juce::Graphics& g)
{
    g.fillAll (Colours::panelBg);
    auto a = getLocalBounds().toFloat();

    // grid
    g.setFont (Fonts::regular (10.5f));
    for (float f : { 20.f, 50.f, 100.f, 200.f, 500.f, 1000.f, 2000.f, 5000.f, 10000.f, 20000.f })
    {
        const float x = freqToX (f, a);
        g.setColour (f == 100.f || f == 1000.f || f == 10000.f ? Colours::gridStrong : Colours::grid);
        g.fillRect (x, a.getY(), 1.0f, a.getHeight());
        g.setColour (Colours::textFaint);
        const auto txt = f >= 1000.f ? juce::String ((int) (f / 1000.f)) + " kHz" : juce::String ((int) f) + " Hz";
        auto box = juce::Rectangle<float> (x - 30.f, a.getBottom() - 15.f, 60.f, 13.f);
        auto just = juce::Justification::centred;
        if (f <= 20.f)    { box = box.withX (x + 3.f); just = juce::Justification::left; }
        if (f >= 20000.f) { box = box.withRightX (x - 3.f); just = juce::Justification::right; }
        g.drawText (txt, box, just);
    }
    for (float db : { -20.f, -40.f, -60.f, -80.f, -100.f })
    {
        const float y = dbToY (db, a);
        g.setColour (Colours::grid);
        g.fillRect (a.getX(), y, a.getWidth(), 1.0f);
        if ((int) db % 40 == 0)
        {
            g.setColour (Colours::textFaint);
            g.drawText (juce::String ((int) db) + " dB", juce::Rectangle<float> (4.f, y - 13.f, 60.f, 12.f), juce::Justification::left);
        }
    }

    auto plot = a.withTrimmedBottom (16.0f);
    auto hasSignal = [] (const Analyser& an) { return *std::max_element (an.db.begin(), an.db.end()) > -110.0f; };

    // input (pre-stretch) as a grey line
    if (hasSignal (inA))
    {
        g.setColour (juce::Colour (0xff8b9097).withAlpha (0.55f));
        g.strokePath (makePath (inA, plot, false), juce::PathStrokeType (1.2f));
    }

    // output as filled blue
    if (hasSignal (outA))
    {
    auto filled = makePath (outA, plot, true);
    g.setGradientFill (juce::ColourGradient (Colours::accent.withAlpha (0.30f), 0.0f, plot.getY(),
                                             Colours::accent.withAlpha (0.03f), 0.0f, plot.getBottom(), false));
    g.fillPath (filled);
    g.setColour (Colours::accentBright);
    g.strokePath (makePath (outA, plot, false), juce::PathStrokeType (1.5f));
    }

    g.setColour (Colours::textDim);
    g.setFont (Fonts::bold (11.0f));
    g.drawText ("ANALYZER", juce::Rectangle<float> (a.getRight() - 110.f, 6.f, 100.f, 14.f), juce::Justification::right);
    g.setFont (Fonts::regular (10.5f));
    g.setColour (Colours::accentBright);
    g.drawText ("out", juce::Rectangle<float> (a.getRight() - 110.f, 22.f, 72.f, 13.f), juce::Justification::right);
    g.setColour (juce::Colour (0xff8b9097));
    g.drawText ("in", juce::Rectangle<float> (a.getRight() - 40.f, 22.f, 30.f, 13.f), juce::Justification::right);

    g.setColour (Colours::divider);
    g.fillRect (0.0f, 0.0f, a.getWidth(), 1.0f);
}

} // namespace re100r
