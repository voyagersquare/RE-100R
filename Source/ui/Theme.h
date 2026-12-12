#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_basics/juce_audio_basics.h>

namespace re100r
{

namespace Colours
{
    inline const juce::Colour windowBg    { 0xff0b0d10 };
    inline const juce::Colour headerBg    { 0xff111317 };
    inline const juce::Colour panelBg     { 0xff0e1013 };
    inline const juce::Colour divider     { 0xff1f2228 };
    inline const juce::Colour grid        { 0xff1b1e23 };
    inline const juce::Colour gridStrong  { 0xff262a31 };
    inline const juce::Colour buttonFill  { 0xff23262b };
    inline const juce::Colour buttonHover { 0xff2c3036 };
    inline const juce::Colour buttonEdge  { 0xff33373e };
    inline const juce::Colour text        { 0xffe8eaed };
    inline const juce::Colour textDim     { 0xff8a9099 };
    inline const juce::Colour textFaint   { 0xff5d636b };
    inline const juce::Colour accent      { 0xff3fa9e0 };
    inline const juce::Colour accentBright{ 0xff62c4f2 };
    inline const juce::Colour accentDeep  { 0xff16405a };
    inline const juce::Colour curve       { 0xfff2f3f5 };
    inline const juce::Colour valueBox    { 0xff181a1e };

    /** Marker colours, cycled like EQ band nodes. */
    inline juce::Colour node (int index)
    {
        static const juce::uint32 palette[] = { 0xffe0464c, 0xffe58a2c, 0xffe8c23a, 0xff4cc46a,
                                                0xff36b3c9, 0xff4c7fe0, 0xffa15ce0, 0xffe05ca8 };
        return juce::Colour (palette[(size_t) (index % 8 + 8) % 8]);
    }
}

namespace Fonts
{
    juce::Font regular (float height);
    juce::Font bold (float height);
}

class Theme final : public juce::LookAndFeel_V4
{
public:
    Theme();

    juce::Typeface::Ptr getTypefaceForFont (const juce::Font&) override;

    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool over, bool down) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool over, bool down) override;
    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;

    void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos,
                           float startAngle, float endAngle, juce::Slider&) override;

    void drawComboBox (juce::Graphics&, int w, int h, bool down, int bx, int by, int bw, int bh, juce::ComboBox&) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override;
    void positionComboBoxText (juce::ComboBox&, juce::Label&) override;

    juce::Font getPopupMenuFont() override;
    void drawPopupMenuBackground (juce::Graphics&, int w, int h) override;

    juce::Font getLabelFont (juce::Label&) override;
    juce::Font getAlertWindowMessageFont() override;
    juce::Font getAlertWindowTitleFont() override;

    void drawTooltip (juce::Graphics&, const juce::String&, int w, int h) override;
    juce::Rectangle<int> getTooltipBounds (const juce::String&, juce::Point<int>, juce::Rectangle<int>) override;

private:
    juce::Typeface::Ptr medium, boldFace;
};

} // namespace re100r
