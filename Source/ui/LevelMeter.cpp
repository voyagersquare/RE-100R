#include "LevelMeter.h"

namespace re100r
{

namespace
{
    constexpr float minDb = -60.0f;
    constexpr float maxDb = 0.0f;
}

void LevelMeter::Channel::update (float linear)
{
    const float newDb = juce::Decibels::gainToDecibels (linear, -100.0f);
    db = newDb > db ? newDb : juce::jmax (newDb, db - 1.2f);   // ~36 dB/s fall at 30 fps

    if (db >= holdDb) { holdDb = db; holdFrames = 45; }
    else if (--holdFrames < 0) holdDb = juce::jmax (db, holdDb - 0.8f);
}

void LevelMeter::setLevels (float inL, float inR, float outL, float outR)
{
    ch[0].update (inL);
    ch[1].update (inR);
    ch[2].update (outL);
    ch[3].update (outR);
    repaint();
}

float LevelMeter::dbToY (float db, juce::Rectangle<float> a)
{
    // gentle non-linear scale so -6/-12/-24 get room, like the mock-up
    const float n = juce::jlimit (0.0f, 1.0f, (db - minDb) / (maxDb - minDb));
    const float shaped = std::pow (n, 1.6f);
    return a.getBottom() - shaped * a.getHeight();
}

void LevelMeter::drawBar (juce::Graphics& g, const Channel& c, juce::Rectangle<float> a)
{
    g.setColour (juce::Colour (0xff15181c));
    g.fillRect (a);

    const float y = dbToY (c.db, a);
    if (y < a.getBottom())
    {
        juce::ColourGradient grad (Colours::accentBright, 0.0f, a.getY(), Colours::accent.withAlpha (0.85f), 0.0f, a.getBottom(), false);
        if (c.db > -0.5f) grad = juce::ColourGradient (juce::Colour (0xffff5b5b), 0.0f, a.getY(), Colours::accent, 0.0f, a.getBottom(), false);
        g.setGradientFill (grad);
        g.fillRect (a.withTop (y));
    }

    if (c.holdDb > minDb)
    {
        const float hy = dbToY (c.holdDb, a);
        g.setColour (c.holdDb > -0.5f ? juce::Colour (0xffff5b5b) : Colours::accentBright);
        g.fillRect (a.getX(), hy - 1.0f, a.getWidth(), 2.0f);
    }
}

void LevelMeter::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    g.fillAll (Colours::panelBg);
    g.setColour (Colours::divider);
    g.fillRect (0.0f, 0.0f, 1.0f, r.getHeight());

    auto header = r.removeFromTop (22.0f);
    r.removeFromBottom (8.0f);
    auto scale = r.removeFromLeft (30.0f);
    r.removeFromRight (6.0f);

    const float groupW = (r.getWidth() - 8.0f) * 0.5f;
    auto inArea = r.removeFromLeft (groupW);
    r.removeFromLeft (8.0f);
    auto outArea = r.removeFromLeft (groupW);

    g.setFont (Fonts::bold (12.0f));
    g.setColour (Colours::text);
    g.drawText ("IN", juce::Rectangle<float> (inArea.getX(), header.getY(), inArea.getWidth(), header.getHeight()), juce::Justification::centred);
    g.drawText ("OUT", juce::Rectangle<float> (outArea.getX(), header.getY(), outArea.getWidth(), header.getHeight()), juce::Justification::centred);

    // scale
    g.setFont (Fonts::regular (10.5f));
    for (float db : { 0.0f, -3.0f, -6.0f, -12.0f, -24.0f, -48.0f })
    {
        const float y = dbToY (db, inArea);
        g.setColour (Colours::textFaint);
        g.drawText (juce::String ((int) db), juce::Rectangle<float> (scale.getX(), y - 6.0f, scale.getWidth() - 4.0f, 12.0f),
                    juce::Justification::centredRight);
        g.setColour (Colours::grid);
        g.fillRect (scale.getRight() - 2.0f, y, 3.0f, 1.0f);
    }

    const float barW = (inArea.getWidth() - 4.0f) * 0.5f;
    drawBar (g, ch[0], inArea.withWidth (barW));
    drawBar (g, ch[1], inArea.withTrimmedLeft (barW + 4.0f));
    drawBar (g, ch[2], outArea.withWidth (barW));
    drawBar (g, ch[3], outArea.withTrimmedLeft (barW + 4.0f));
}

} // namespace re100r
