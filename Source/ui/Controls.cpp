#include "Controls.h"

namespace re100r
{

namespace
{
    void styleValueLabel (juce::Label& l)
    {
        l.setJustificationType (juce::Justification::centred);
        l.setFont (Fonts::bold (13.5f));
        l.setColour (juce::Label::textColourId, Colours::text);
        l.setColour (juce::Label::backgroundColourId, Colours::valueBox);
        l.setEditable (false, true, false);
    }

    void drawCaption (juce::Graphics& g, const juce::String& text, juce::Rectangle<int> area)
    {
        g.setColour (Colours::textDim);
        g.setFont (Fonts::bold (11.5f));
        g.drawText (text, area, juce::Justification::centred, false);
    }
}

//==============================================================================
Knob::Knob (const juce::String& cap, double min, double max, double def, double interval,
            std::function<juce::String (double)> formatter, std::function<double (const juce::String&)> parser)
    : caption (cap), format (std::move (formatter)), parse (std::move (parser))
{
    knob.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    knob.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    knob.setRange (min, max, interval);
    knob.setValue (def, juce::dontSendNotification);
    knob.setDoubleClickReturnValue (true, def);
    knob.setMouseDragSensitivity (220);
    knob.setVelocityBasedMode (false);
    knob.onValueChange = [this]
    {
        refreshText();
        if (onChange) onChange (knob.getValue());
    };
    addAndMakeVisible (knob);

    styleValueLabel (value);
    value.onTextChange = [this]
    {
        const auto t = value.getText();
        const double v = parse ? parse (t) : t.retainCharacters ("-0123456789.,").replaceCharacter (',', '.').getDoubleValue();
        knob.setValue (v, juce::sendNotificationSync);
        refreshText();
    };
    addAndMakeVisible (value);
    refreshText();
}

void Knob::refreshText()
{
    value.setText (format ? format (knob.getValue()) : juce::String (knob.getValue(), 2), juce::dontSendNotification);
}

void Knob::resized()
{
    auto r = getLocalBounds();
    r.removeFromTop (16);
    auto box = r.removeFromBottom (20);
    value.setBounds (box.withSizeKeepingCentre (juce::jmin (box.getWidth(), 76), box.getHeight()));
    knob.setBounds (r.withSizeKeepingCentre (r.getHeight() + 4, r.getHeight()).reduced (0, 1));
}

void Knob::paint (juce::Graphics& g)
{
    drawCaption (g, caption, getLocalBounds().removeFromTop (14));
    g.setColour (Colours::valueBox);
    g.fillRoundedRectangle (value.getBounds().toFloat(), 3.0f);
}

//==============================================================================
ValueBox::ValueBox (const juce::String& cap, const juce::String& tooltip) : caption (cap)
{
    styleValueLabel (value);
    value.setTooltip (tooltip);
    value.onTextChange = [this] { if (onEdit) onEdit (value.getText()); };
    addAndMakeVisible (value);
}

void ValueBox::resized()
{
    auto r = getLocalBounds();
    r.removeFromTop (16);
    value.setBounds (r.removeFromBottom (20));
}

void ValueBox::paint (juce::Graphics& g)
{
    drawCaption (g, caption, getLocalBounds().removeFromTop (14));
}

//==============================================================================
ClickBox::ClickBox (const juce::String& cap, const juce::String& tooltip) : caption (cap)
{
    setTooltip (tooltip);
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void ClickBox::paint (juce::Graphics& g)
{
    drawCaption (g, caption, getLocalBounds().removeFromTop (14));
    auto r = getPillBounds().toFloat();
    g.setColour (isMouseOver() ? Colours::valueBox.brighter (0.12f) : Colours::valueBox);
    g.fillRect (r);
    if (highlighted)
    {
        g.setColour (Colours::accent.withAlpha (0.8f));
        g.drawRect (r, 1.0f);
    }
    g.setColour (Colours::text);
    g.setFont (Fonts::bold (13.0f));
    g.drawText (text, r.reduced (4.0f, 0.0f), juce::Justification::centred, true);
}

//==============================================================================
void PillToggle::paintButton (juce::Graphics& g, bool over, bool)
{
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    const bool on = getToggleState();
    g.setColour (on ? Colours::accentDeep.withAlpha (0.7f) : (over ? Colours::buttonHover : Colours::buttonFill));
    g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
    g.setColour (on ? Colours::accent : Colours::buttonEdge);
    g.drawRoundedRectangle (r, r.getHeight() * 0.5f, 1.0f);

    const float dot = 6.0f;
    auto dotArea = juce::Rectangle<float> (dot, dot).withCentre ({ r.getX() + 13.0f, r.getCentreY() });
    g.setColour (on ? Colours::accentBright : Colours::textFaint);
    g.fillEllipse (dotArea);

    g.setColour (on ? Colours::text : Colours::textDim);
    g.setFont (Fonts::bold (12.5f));
    g.drawText (getButtonText(), r.withTrimmedLeft (22.0f).withTrimmedRight (8.0f), juce::Justification::centred, false);
}

//==============================================================================
IconButton::IconButton (Icon i, const juce::String& tooltip, bool toggles) : juce::Button (tooltip), icon (i)
{
    setTooltip (tooltip);
    setClickingTogglesState (toggles);
}

void IconButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    const bool on = getToggleState();
    auto fill = on ? Colours::accentDeep.withAlpha (0.55f) : (over ? Colours::buttonHover : Colours::buttonFill);
    if (down) fill = fill.brighter (0.08f);
    g.setColour (fill);
    g.fillRoundedRectangle (r, 5.0f);
    g.setColour (on ? Colours::accent : Colours::buttonEdge.withAlpha (0.7f));
    g.drawRoundedRectangle (r, 5.0f, 1.0f);

    const auto c = r.getCentre();
    const float s = juce::jmin (r.getWidth(), r.getHeight()) * 0.28f;
    const auto colour = isEnabled() ? (on ? Colours::accentBright : Colours::text) : Colours::textFaint;
    g.setColour (colour);
    const juce::PathStrokeType stroke (1.7f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);

    juce::Path p;
    switch (icon)
    {
        case Icon::undo:
        case Icon::redo:
        {
            const float dir = icon == Icon::undo ? 1.0f : -1.0f;
            p.startNewSubPath (c.x + dir * s * 0.9f, c.y + s);
            p.lineTo (c.x + dir * s * 0.9f, c.y - s * 0.3f);
            p.quadraticTo (c.x + dir * s * 0.9f, c.y - s, c.x + dir * s * 0.2f, c.y - s);
            p.lineTo (c.x - dir * s, c.y - s);
            g.strokePath (p, stroke);
            juce::Path head;
            head.startNewSubPath (c.x - dir * s * 0.45f, c.y - s * 1.5f);
            head.lineTo (c.x - dir * s, c.y - s);
            head.lineTo (c.x - dir * s * 0.45f, c.y - s * 0.5f);
            g.strokePath (head, stroke);
            break;
        }
        case Icon::play:
            p.addTriangle (c.x - s * 0.7f, c.y - s, c.x - s * 0.7f, c.y + s, c.x + s, c.y);
            g.fillPath (p);
            break;
        case Icon::pause:
            g.fillRoundedRectangle (c.x - s * 0.8f, c.y - s, s * 0.55f, s * 2.0f, 1.0f);
            g.fillRoundedRectangle (c.x + s * 0.25f, c.y - s, s * 0.55f, s * 2.0f, 1.0f);
            break;
        case Icon::stop:
            g.fillRoundedRectangle (c.x - s * 0.8f, c.y - s * 0.8f, s * 1.6f, s * 1.6f, 1.5f);
            break;
        case Icon::toStart:
            g.fillRect (c.x - s, c.y - s, s * 0.35f, s * 2.0f);
            p.addTriangle (c.x + s, c.y - s, c.x + s, c.y + s, c.x - s * 0.5f, c.y);
            g.fillPath (p);
            break;
        case Icon::loop:
        {
            p.addRoundedRectangle (c.x - s * 1.1f, c.y - s * 0.75f, s * 2.2f, s * 1.5f, s * 0.6f);
            g.strokePath (p, stroke);
            juce::Path head;
            head.addTriangle (c.x + s * 0.1f, c.y - s * 1.2f, c.x + s * 0.1f, c.y - s * 0.3f, c.x + s * 0.7f, c.y - s * 0.75f);
            g.fillPath (head);
            break;
        }
        case Icon::gear:
        {
            const float ro = s * 1.05f, ri = s * 0.75f;
            for (int i = 0; i < 16; ++i)
            {
                const float a = juce::MathConstants<float>::twoPi * (float) i / 16.0f;
                const float rr = (i % 2 == 0) ? ro : ri;
                const auto pt = c + juce::Point<float> (std::sin (a), -std::cos (a)) * rr;
                if (i == 0) p.startNewSubPath (pt); else p.lineTo (pt);
            }
            p.closeSubPath();
            g.strokePath (p, juce::PathStrokeType (1.4f));
            g.drawEllipse (juce::Rectangle<float> (s * 0.7f, s * 0.7f).withCentre (c), 1.4f);
            break;
        }
        case Icon::zoomFit:
        {
            p.startNewSubPath (c.x - s, c.y);
            p.lineTo (c.x + s, c.y);
            g.strokePath (p, stroke);
            juce::Path a;
            a.addTriangle (c.x - s * 1.2f, c.y, c.x - s * 0.5f, c.y - s * 0.55f, c.x - s * 0.5f, c.y + s * 0.55f);
            a.addTriangle (c.x + s * 1.2f, c.y, c.x + s * 0.5f, c.y - s * 0.55f, c.x + s * 0.5f, c.y + s * 0.55f);
            g.fillPath (a);
            g.fillRect (c.x - s * 1.3f, c.y - s, 1.4f, s * 2.0f);
            g.fillRect (c.x + s * 1.3f - 1.4f, c.y - s, 1.4f, s * 2.0f);
            break;
        }
        case Icon::follow:
        {
            g.fillRect (c.x - 0.8f, c.y - s * 1.1f, 1.6f, s * 2.2f);
            p.addTriangle (c.x + s * 0.4f, c.y - s * 0.5f, c.x + s * 0.4f, c.y + s * 0.5f, c.x + s * 1.1f, c.y);
            g.fillPath (p);
            break;
        }
    }
}

} // namespace re100r
