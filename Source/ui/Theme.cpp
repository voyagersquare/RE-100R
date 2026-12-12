#include "Theme.h"
#include "BinaryData.h"

namespace re100r
{

namespace
{
    juce::Typeface::Ptr mediumFace()
    {
        static auto tf = juce::Typeface::createSystemTypefaceFor (BinaryData::InterMedium_otf, BinaryData::InterMedium_otfSize);
        return tf;
    }

    juce::Typeface::Ptr boldFace()
    {
        static auto tf = juce::Typeface::createSystemTypefaceFor (BinaryData::InterBold_otf, BinaryData::InterBold_otfSize);
        return tf;
    }
}

namespace Fonts
{
    juce::Font regular (float h) { return juce::Font (juce::FontOptions (mediumFace()).withHeight (h)); }
    juce::Font bold (float h)    { return juce::Font (juce::FontOptions (boldFace()).withHeight (h)); }
}

//==============================================================================
Theme::Theme()
{
    medium = mediumFace();
    boldFace = re100r::boldFace();

    using namespace Colours;
    setColour (juce::ResizableWindow::backgroundColourId, windowBg);
    setColour (juce::DocumentWindow::backgroundColourId, windowBg);
    setColour (juce::TextButton::buttonColourId, buttonFill);
    setColour (juce::TextButton::buttonOnColourId, accentDeep);
    setColour (juce::TextButton::textColourOffId, text);
    setColour (juce::TextButton::textColourOnId, text);
    setColour (juce::ComboBox::backgroundColourId, buttonFill);
    setColour (juce::ComboBox::textColourId, text);
    setColour (juce::ComboBox::outlineColourId, buttonEdge);
    setColour (juce::ComboBox::arrowColourId, textDim);
    setColour (juce::PopupMenu::backgroundColourId, juce::Colour (0xff1a1d21));
    setColour (juce::PopupMenu::textColourId, text);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, accentDeep);
    setColour (juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
    setColour (juce::PopupMenu::headerTextColourId, textDim);
    setColour (juce::Label::textColourId, text);
    setColour (juce::Label::textWhenEditingColourId, text);
    setColour (juce::Label::backgroundWhenEditingColourId, valueBox);
    setColour (juce::Label::outlineWhenEditingColourId, accent);
    setColour (juce::TextEditor::backgroundColourId, valueBox);
    setColour (juce::TextEditor::textColourId, text);
    setColour (juce::TextEditor::highlightColourId, accentDeep);
    setColour (juce::TextEditor::outlineColourId, buttonEdge);
    setColour (juce::TextEditor::focusedOutlineColourId, accent);
    setColour (juce::CaretComponent::caretColourId, accentBright);
    setColour (juce::Slider::rotarySliderFillColourId, accent);
    setColour (juce::Slider::thumbColourId, accent);
    setColour (juce::Slider::trackColourId, accent);
    setColour (juce::Slider::backgroundColourId, buttonFill);
    setColour (juce::Slider::textBoxTextColourId, text);
    setColour (juce::Slider::textBoxBackgroundColourId, valueBox);
    setColour (juce::Slider::textBoxOutlineColourId, buttonEdge);
    setColour (juce::AlertWindow::backgroundColourId, juce::Colour (0xff15171b));
    setColour (juce::AlertWindow::textColourId, text);
    setColour (juce::AlertWindow::outlineColourId, buttonEdge);
    setColour (juce::ToggleButton::textColourId, text);
    setColour (juce::ToggleButton::tickColourId, accent);
    setColour (juce::ToggleButton::tickDisabledColourId, textDim);
    setColour (juce::ListBox::backgroundColourId, valueBox);
    setColour (juce::ListBox::textColourId, text);
    setColour (juce::ScrollBar::thumbColourId, buttonEdge);
    setColour (juce::ProgressBar::backgroundColourId, valueBox);
    setColour (juce::ProgressBar::foregroundColourId, accent);
    setColour (juce::TooltipWindow::backgroundColourId, juce::Colour (0xff1c1f24));
    setColour (juce::TooltipWindow::textColourId, text);
    setColour (juce::TooltipWindow::outlineColourId, buttonEdge);

    auto scheme = getDarkColourScheme();
    scheme.setUIColour (ColourScheme::windowBackground, juce::Colour (0xff15171b));
    scheme.setUIColour (ColourScheme::widgetBackground, buttonFill);
    scheme.setUIColour (ColourScheme::menuBackground, juce::Colour (0xff1a1d21));
    scheme.setUIColour (ColourScheme::outline, buttonEdge);
    scheme.setUIColour (ColourScheme::defaultText, text);
    scheme.setUIColour (ColourScheme::defaultFill, accentDeep);
    scheme.setUIColour (ColourScheme::highlightedText, juce::Colours::white);
    scheme.setUIColour (ColourScheme::highlightedFill, accent);
    scheme.setUIColour (ColourScheme::menuText, text);
    setColourScheme (scheme);
}

juce::Typeface::Ptr Theme::getTypefaceForFont (const juce::Font& f)
{
    if (f.getTypefaceName() == juce::Font::getDefaultSansSerifFontName()
        || f.getTypefaceName() == "<Sans-Serif>")
        return f.isBold() ? boldFace : medium;
    return LookAndFeel_V4::getTypefaceForFont (f);
}

//==============================================================================
void Theme::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool down)
{
    auto r = b.getLocalBounds().toFloat().reduced (0.5f);
    const float corner = 5.0f;
    const bool on = b.getToggleState();

    auto fill = on ? Colours::accentDeep.withAlpha (0.55f) : (over ? Colours::buttonHover : Colours::buttonFill);
    if (down) fill = fill.brighter (0.08f);
    if (! b.isEnabled()) fill = fill.withMultipliedAlpha (0.5f);

    g.setColour (fill);
    g.fillRoundedRectangle (r, corner);
    g.setColour (on ? Colours::accent : Colours::buttonEdge.withAlpha (over ? 1.0f : 0.7f));
    g.drawRoundedRectangle (r, corner, on ? 1.2f : 1.0f);
}

juce::Font Theme::getTextButtonFont (juce::TextButton&, int h)
{
    return Fonts::bold (juce::jmin (14.5f, (float) h * 0.52f));
}

void Theme::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool)
{
    g.setFont (getTextButtonFont (b, b.getHeight()));
    g.setColour (b.isEnabled() ? Colours::text : Colours::textFaint);
    g.drawFittedText (b.getButtonText(), b.getLocalBounds().reduced (6, 0), juce::Justification::centred, 1);
}

//==============================================================================
void Theme::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                              float startAngle, float endAngle, juce::Slider& s)
{
    const auto bounds = juce::Rectangle<int> (x, y, w, h).toFloat();
    const float d = juce::jmin (bounds.getWidth(), bounds.getHeight()) - 2.0f;
    const auto c = bounds.getCentre();
    const float rad = d * 0.5f;

    // dark body
    g.setColour (juce::Colour (0xff1a1c20));
    g.fillEllipse (juce::Rectangle<float> (d, d).withCentre (c));

    const float arcR = rad - 2.0f;
    const float thickness = 3.0f;

    // value arc (bipolar sliders start from the centre)
    const bool bipolar = s.getMinimum() < 0.0 && s.getMaximum() > 0.0;
    const float zeroPos = bipolar ? (float) s.valueToProportionOfLength (0.0) : 0.0f;
    const float a0 = startAngle + zeroPos * (endAngle - startAngle);
    const float a1 = startAngle + pos * (endAngle - startAngle);

    juce::Path track;
    track.addCentredArc (c.x, c.y, arcR, arcR, 0.0f, startAngle, endAngle, true);
    g.setColour (juce::Colour (0xff2a2e34));
    g.strokePath (track, juce::PathStrokeType (thickness, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    juce::Path arc;
    arc.addCentredArc (c.x, c.y, arcR, arcR, 0.0f, juce::jmin (a0, a1), juce::jmax (a0, a1), true);
    g.setColour (s.isEnabled() ? Colours::accent : Colours::textFaint);
    g.strokePath (arc, juce::PathStrokeType (thickness, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // inner cap
    const float capD = d * 0.62f;
    juce::ColourGradient cg (juce::Colour (0xff2b2f35), c.x, c.y - capD * 0.5f,
                             juce::Colour (0xff15171a), c.x, c.y + capD * 0.5f, false);
    g.setGradientFill (cg);
    g.fillEllipse (juce::Rectangle<float> (capD, capD).withCentre (c));

    // pointer
    juce::Path p;
    p.addRoundedRectangle (-1.1f, -capD * 0.5f + 1.5f, 2.2f, capD * 0.36f, 1.0f);
    g.setColour (Colours::text);
    g.fillPath (p, juce::AffineTransform::rotation (a1).translated (c));
}

//==============================================================================
void Theme::drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box)
{
    auto r = juce::Rectangle<int> (w, h).toFloat().reduced (0.5f);
    g.setColour (box.isMouseOver (true) ? Colours::buttonHover : Colours::buttonFill);
    g.fillRoundedRectangle (r, 5.0f);
    g.setColour (Colours::buttonEdge.withAlpha (0.8f));
    g.drawRoundedRectangle (r, 5.0f, 1.0f);

    // chevron
    const float cx = (float) w - 16.0f, cy = (float) h * 0.5f;
    juce::Path chev;
    chev.startNewSubPath (cx - 4.0f, cy - 2.0f);
    chev.lineTo (cx, cy + 2.0f);
    chev.lineTo (cx + 4.0f, cy - 2.0f);
    g.setColour (Colours::textDim);
    g.strokePath (chev, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

juce::Font Theme::getComboBoxFont (juce::ComboBox& b)   { return Fonts::bold (juce::jmin (14.0f, (float) b.getHeight() * 0.5f)); }

void Theme::positionComboBoxText (juce::ComboBox& box, juce::Label& label)
{
    label.setBounds (8, 1, box.getWidth() - 30, box.getHeight() - 2);
    label.setFont (getComboBoxFont (box));
}

juce::Font Theme::getPopupMenuFont()                     { return Fonts::regular (14.5f); }

void Theme::drawPopupMenuBackground (juce::Graphics& g, int w, int h)
{
    g.fillAll (findColour (juce::PopupMenu::backgroundColourId));
    g.setColour (Colours::buttonEdge);
    g.drawRect (0, 0, w, h);
}

juce::Font Theme::getLabelFont (juce::Label& l)          { return l.getFont(); }
juce::Font Theme::getAlertWindowMessageFont()            { return Fonts::regular (14.5f); }
juce::Font Theme::getAlertWindowTitleFont()              { return Fonts::bold (17.0f); }

void Theme::drawTooltip (juce::Graphics& g, const juce::String& text, int w, int h)
{
    auto r = juce::Rectangle<int> (w, h).toFloat();
    g.setColour (findColour (juce::TooltipWindow::backgroundColourId));
    g.fillRoundedRectangle (r, 4.0f);
    g.setColour (Colours::buttonEdge);
    g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, 1.0f);
    g.setColour (Colours::text);
    g.setFont (Fonts::regular (13.0f));
    g.drawFittedText (text, juce::Rectangle<int> (w, h).reduced (8, 4), juce::Justification::centredLeft, 4);
}

juce::Rectangle<int> Theme::getTooltipBounds (const juce::String& text, juce::Point<int> pos, juce::Rectangle<int> parent)
{
    const auto f = Fonts::regular (13.0f);
    juce::GlyphArrangement ga;
    ga.addLineOfText (f, text, 0.0f, 0.0f);
    const int w = juce::jmin (420, (int) std::ceil (ga.getBoundingBox (0, -1, true).getWidth()) + 18);
    const int h = 26;
    return juce::Rectangle<int> (pos.x > parent.getCentreX() ? pos.x - (w + 12) : pos.x + 18,
                                 pos.y > parent.getCentreY() ? pos.y - (h + 8) : pos.y + 18, w, h)
               .constrainedWithin (parent);
}

} // namespace re100r
