#pragma once

#include "Theme.h"
#include <functional>

namespace re100r
{

/** Rotary knob with a caption above and an editable value box below (as in the header of the mock-up). */
class Knob final : public juce::Component
{
public:
    Knob (const juce::String& caption, double min, double max, double defaultValue, double interval,
          std::function<juce::String (double)> formatter, std::function<double (const juce::String&)> parser = {});

    juce::Slider& slider() noexcept        { return knob; }
    double getValue() const                { return knob.getValue(); }
    void setValue (double v, juce::NotificationType n = juce::sendNotificationSync) { knob.setValue (v, n); }
    void setSkewForCentre (double c)       { knob.setSkewFactorFromMidPoint (c); }

    std::function<void (double)> onChange;

    void resized() override;
    void paint (juce::Graphics&) override;

private:
    void refreshText();

    juce::String caption;
    juce::Slider knob;
    juce::Label value;
    std::function<juce::String (double)> format;
    std::function<double (const juce::String&)> parse;
};

/** Caption + editable value pill (used for BPM). */
class ValueBox final : public juce::Component
{
public:
    ValueBox (const juce::String& caption, const juce::String& tooltip = {});

    void setText (const juce::String& t)   { value.setText (t, juce::dontSendNotification); }
    std::function<void (const juce::String&)> onEdit;

    void resized() override;
    void paint (juce::Graphics&) override;

private:
    juce::String caption;
    juce::Label value;
};

/** Caption + clickable pill that opens a menu (used for the musical key). */
class ClickBox final : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit ClickBox (const juce::String& caption, const juce::String& tooltip = {});

    void setText (const juce::String& t)          { text = t; repaint(); }
    void setHighlighted (bool h)                  { highlighted = h; repaint(); }
    juce::Rectangle<int> getPillBounds() const    { return getLocalBounds().withTrimmedTop (16).removeFromBottom (20); }
    std::function<void()> onClick;

    void paint (juce::Graphics&) override;
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override  { repaint(); }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (onClick && getLocalBounds().contains (e.getPosition())) onClick();
    }

private:
    juce::String caption, text;
    bool highlighted = false;
};

/** Small "● LABEL" pill toggle (like AUTO in the mock-up). */
class PillToggle final : public juce::Button
{
public:
    explicit PillToggle (const juce::String& text) : juce::Button (text) { setClickingTogglesState (true); }
    void paintButton (juce::Graphics&, bool over, bool down) override;
};

/** Square button with a vector icon. */
class IconButton final : public juce::Button
{
public:
    enum class Icon { undo, redo, play, pause, stop, loop, toStart, gear, zoomFit, follow };

    IconButton (Icon i, const juce::String& tooltip, bool toggles = false);
    void setIcon (Icon i)                  { icon = i; repaint(); }
    void paintButton (juce::Graphics&, bool over, bool down) override;

private:
    Icon icon;
};

/** Caption-less header group separator. */
inline void drawVerticalSeparator (juce::Graphics& g, int x, int top, int bottom)
{
    g.setColour (Colours::divider);
    g.fillRect (x, top, 1, bottom - top);
}

} // namespace re100r
