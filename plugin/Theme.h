#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

// The Guitar Lab look (C:\guitar-lab\Source\UI\Theme.h and Tooltip.h), so all of the user's plugins match.
namespace gt::theme
{
    inline const juce::Colour background  { 0xff16181d };
    inline const juce::Colour panel       { 0xff1f2229 };
    inline const juce::Colour panelLight  { 0xff2a2e37 };
    inline const juce::Colour text        { 0xffe6e6e6 };
    inline const juce::Colour textDim     { 0xff9aa0aa };

    inline const juce::Colour early       { 0xff4aa3ff }; // blue: a take that came early on this note
    inline const juce::Colour late        { 0xffff8a3d }; // orange: a take that came late
    inline const juce::Colour good        { 0xff3ecf6e };
    inline const juce::Colour bad         { 0xffff4d5e };
    inline const juce::Colour accent      { 0xffffc94a };
    inline const juce::Colour onAccent    { 0xff1b1c20 }; // text on an accent-coloured button
    inline const juce::Colour outline     { 0xff3a3f4a }; // thin edge of buttons, boxes and text fields
    inline const juce::Colour phosphor    { 0xff8dffb4 }; // the glowing pointer of the knobs

    // One colour per take: the original first.
    inline const juce::Colour takeColours[4] { juce::Colour (0xffe6e6e6), juce::Colour (0xffffc94a),
                                               juce::Colour (0xff5dff9a), juce::Colour (0xffc58cff) };

    // The main action of a panel: filled with the accent colour, dark text.
    inline void primary (juce::Button& b)
    {
        b.setColour (juce::TextButton::buttonColourId, accent);
        b.setColour (juce::TextButton::textColourOffId, onAccent);
        b.setColour (juce::TextButton::textColourOnId, onAccent);
    }

    // Applies the dark colours to standard JUCE widgets.
    class LookAndFeel : public juce::LookAndFeel_V4
    {
    public:
        LookAndFeel()
        {
            setColourScheme ({ panel, background, panelLight, textDim, text, accent, juce::Colours::black, accent, text });
            setColour (juce::TooltipWindow::backgroundColourId, juce::Colour (0xff101216));
            setColour (juce::TooltipWindow::textColourId, text);
            setColour (juce::TooltipWindow::outlineColourId, accent.withAlpha (0.6f));
            setColour (juce::Slider::backgroundColourId, panelLight.brighter (0.35f)); // the empty part of the track stays visible
            setColour (juce::TextButton::buttonColourId, panelLight);
            setColour (juce::ComboBox::backgroundColourId, panelLight);
            setColour (juce::ComboBox::outlineColourId, outline);
            setColour (juce::ComboBox::arrowColourId, textDim);
            setColour (juce::TextEditor::backgroundColourId, background);
            setColour (juce::TextEditor::outlineColourId, outline);
            setColour (juce::TextEditor::focusedOutlineColourId, accent);
            setColour (juce::Slider::textBoxOutlineColourId, outline);
            setColour (juce::Slider::textBoxBackgroundColourId, background);
        }

        // Buttons: rounded, flat, a thin edge; lighter when the mouse is over them, darker while pressed.
        void drawButtonBackground (juce::Graphics& g, juce::Button& button, const juce::Colour& colour,
                                   bool highlighted, bool down) override
        {
            const auto r = button.getLocalBounds().toFloat().reduced (0.5f);
            auto fill = colour.withMultipliedAlpha (button.isEnabled() ? 1.0f : 0.45f);
            if (down)             fill = fill.darker (0.25f);
            else if (highlighted) fill = fill.brighter (fill.getPerceivedBrightness() > 0.5f ? 0.08f : 0.25f);
            g.setColour (fill);
            g.fillRoundedRectangle (r, 6.0f);
            if (colour == panelLight) // plain buttons get an edge; coloured ones stand out by their fill
            {
                g.setColour (button.hasKeyboardFocus (false) ? accent.withAlpha (0.7f) : outline);
                g.drawRoundedRectangle (r, 6.0f, 1.0f);
            }
        }

        // Check boxes: a rounded box with an accent-coloured tick and edge when on.
        void drawTickBox (juce::Graphics& g, juce::Component&, float x, float y, float w, float h,
                          bool ticked, bool enabled, bool highlighted, bool) override
        {
            const auto r = juce::Rectangle<float> (x, y, w, h).reduced (1.0f);
            const float alpha = enabled ? 1.0f : 0.4f;
            if (ticked)
            {
                g.setColour (accent.withAlpha (0.15f * alpha));
                g.fillRoundedRectangle (r, 4.0f);
                g.setColour (accent.withMultipliedAlpha (0.8f * alpha));
                g.drawRoundedRectangle (r, 4.0f, 1.2f);
                auto tick = getTickShape (0.75f);
                g.setColour (accent.withMultipliedAlpha (alpha));
                g.fillPath (tick, tick.getTransformToScaleToFit (r.reduced (3.0f, 3.5f), false));
            }
            else
            {
                g.setColour (background.withMultipliedAlpha (alpha));
                g.fillRoundedRectangle (r, 4.0f);
                g.setColour ((highlighted ? textDim.brighter (0.3f) : textDim).withMultipliedAlpha (alpha));
                g.drawRoundedRectangle (r, 4.0f, 1.2f);
            }
        }

        // Drop-down boxes: same shape as the buttons, with a small arrow.
        void drawComboBox (juce::Graphics& g, int width, int height, bool, int, int, int, int, juce::ComboBox& box) override
        {
            const auto r = juce::Rectangle<float> (0.0f, 0.0f, (float) width, (float) height).reduced (0.5f);
            auto fill = box.findColour (juce::ComboBox::backgroundColourId);
            if (box.isMouseOver (true) && box.isEnabled()) fill = fill.brighter (0.25f);
            g.setColour (fill.withMultipliedAlpha (box.isEnabled() ? 1.0f : 0.45f));
            g.fillRoundedRectangle (r, 6.0f);
            g.setColour (box.hasKeyboardFocus (true) ? accent.withAlpha (0.7f) : box.findColour (juce::ComboBox::outlineColourId));
            g.drawRoundedRectangle (r, 6.0f, 1.0f);

            const float cx = (float) width - 15.0f, cy = (float) height * 0.5f;
            juce::Path arrow;
            arrow.startNewSubPath (cx - 4.5f, cy - 2.0f);
            arrow.lineTo (cx, cy + 2.5f);
            arrow.lineTo (cx + 4.5f, cy - 2.0f);
            g.setColour (box.findColour (juce::ComboBox::arrowColourId).withAlpha (box.isEnabled() ? 1.0f : 0.3f));
            g.strokePath (arrow, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        // Tabs: plain text on the page colour; the open tab is bright, bold and underlined in the accent colour.
        int getTabButtonBestWidth (juce::TabBarButton& button, int tabDepth) override
        {
            const auto font = getTabButtonFont (button, (float) tabDepth);
            return juce::GlyphArrangement::getStringWidthInt (font, button.getButtonText().trim()) + 36;
        }

        int getTabButtonOverlap (int) override { return -2; } // a small gap between tabs

        juce::Font getTabButtonFont (juce::TabBarButton&, float) override
        {
            return juce::Font (juce::FontOptions (15.0f, juce::Font::bold));
        }

        void drawTabButton (juce::TabBarButton& button, juce::Graphics& g, bool over, bool) override
        {
            const auto r = button.getActiveArea().toFloat();
            const bool front = button.isFrontTab();
            if (front || over)
            {
                g.setColour (front ? panel : panelLight.withAlpha (0.5f));
                g.fillRoundedRectangle (r.withTrimmedBottom (-6.0f), 6.0f); // rounded top corners only (the bottom is cut off)
            }
            if (front)
            {
                g.setColour (accent);
                g.fillRect (r.withTop (r.getBottom() - 3.0f).reduced (10.0f, 0.0f));
            }
            g.setColour (front ? text : (over ? text.withAlpha (0.85f) : textDim));
            g.setFont (getTabButtonFont (button, r.getHeight()));
            g.drawText (button.getButtonText().trim(), button.getTextArea(), juce::Justification::centred, false);
        }

        void drawTabbedButtonBarBackground (juce::TabbedButtonBar& bar, juce::Graphics& g) override
        {
            g.setColour (background);
            g.fillRect (bar.getLocalBounds());
        }

        void drawTabAreaBehindFrontButton (juce::TabbedButtonBar&, juce::Graphics& g, int w, int h) override
        {
            g.setColour (outline);
            g.fillRect (0, h - 1, w, 1); // a thin line under the whole tab row
        }

        // Sliders: a small stop at each end of the track (taller than the knob), so it is clear where the range starts and ends.
        void drawLinearSlider (juce::Graphics& g, int x, int y, int width, int height, float sliderPos, float minSliderPos,
                               float maxSliderPos, juce::Slider::SliderStyle style, juce::Slider& slider) override
        {
            if (! slider.isBar() && slider.isHorizontal())
            {
                const float mid = (float) y + (float) height * 0.5f;
                const float h = juce::jmin ((float) height * 0.8f, 18.0f);
                g.setColour (textDim);
                g.fillRoundedRectangle ((float) x - 1.0f, mid - h * 0.5f, 2.0f, h, 1.0f);
                g.fillRoundedRectangle ((float) (x + width) - 1.0f, mid - h * 0.5f, 2.0f, h, 1.0f);
            }
            juce::LookAndFeel_V4::drawLinearSlider (g, x, y, width, height, sliderPos, minSliderPos, maxSliderPos, style, slider);
        }

        // Knobs: a scale of clear ticks around a dark body (the starting value's tick in the accent colour, so it is
        // clear where a double-tap goes) and a thick, glowing phosphor pointer. Small knobs (the Delay's modulation)
        // leave out the ticks.
        void drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height, float sliderPos, float startAngle,
                               float endAngle, juce::Slider& slider) override
        {
            const auto area = juce::Rectangle<float> ((float) x, (float) y, (float) width, (float) height);
            const float outer = juce::jmin (area.getWidth(), area.getHeight()) * 0.5f - 3.0f;   // room for the long ticks
            const bool ticks = outer >= 16.0f;
            const float radius = ticks ? outer - 5.0f : outer;
            const auto c = area.getCentre();
            const float alpha = slider.isEnabled() ? 1.0f : 0.45f;
            auto pointAt = [c] (float angle, float r) { return c.getPointOnCircumference (r, angle); };
            const float defaultPos = slider.isDoubleClickReturnEnabled()
                                         ? (float) slider.valueToProportionOfLength (slider.getDoubleClickReturnValue()) : 0.0f;

            if (ticks)
                for (int i = 0; i <= 10; ++i)
                {
                    const float angle = startAngle + (float) i / 10.0f * (endAngle - startAngle);
                    const bool major = i == 0 || i == 5 || i == 10;
                    g.setColour (text.withMultipliedAlpha (alpha * (major ? 0.95f : 0.6f)));
                    g.drawLine ({ pointAt (angle, radius + 2.0f), pointAt (angle, outer + (major ? 2.0f : 0.5f)) }, major ? 2.5f : 2.0f);
                }
            const float defaultAngle = startAngle + juce::jlimit (0.0f, 1.0f, defaultPos) * (endAngle - startAngle);
            if (ticks)
            {
                g.setColour (accent.withMultipliedAlpha (alpha));
                g.drawLine ({ pointAt (defaultAngle, radius + 1.5f), pointAt (defaultAngle, outer + 2.5f) }, 3.0f);
            }

            // the track, on the body's edge
            const float angle = startAngle + sliderPos * (endAngle - startAngle);
            juce::Path track;
            track.addCentredArc (c.x, c.y, radius, radius, 0.0f, startAngle, endAngle, true);
            g.setColour (outline.withMultipliedAlpha (alpha));
            g.strokePath (track, juce::PathStrokeType (3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            // the body
            const float body = radius - 3.0f;
            g.setGradientFill (juce::ColourGradient (panelLight.brighter (0.25f), c.x, c.y - body, background, c.x, c.y + body, false));
            g.fillEllipse (juce::Rectangle<float> (body * 2.0f, body * 2.0f).withCentre (c));
            g.setColour ((slider.isMouseOverOrDragging() && slider.isEnabled() ? textDim : outline).withMultipliedAlpha (alpha));
            g.drawEllipse (juce::Rectangle<float> (body * 2.0f, body * 2.0f).withCentre (c), 1.0f);

            // the pointer: a thick bright line out to the track, a narrow glow close around it, and a bright tip
            const auto from = pointAt (angle, body * 0.15f), to = pointAt (angle, radius);
            const float thick = ticks ? 3.5f : 2.5f;
            g.setColour (phosphor.withAlpha (0.35f * alpha));
            g.drawLine ({ from, to }, thick + 3.0f);
            g.setColour (phosphor.brighter (0.5f).withMultipliedAlpha (alpha));
            g.drawLine ({ from, to }, thick);
            g.fillEllipse (juce::Rectangle<float> (thick * 1.8f, thick * 1.8f).withCentre (to));
        }

        // Tooltips: wider and left-aligned so long help texts are easy to read.
        juce::Rectangle<int> getTooltipBounds (const juce::String& tipText, juce::Point<int> screenPos,
                                               juce::Rectangle<int> parentArea) override
        {
            const auto layout = makeTooltipLayout (tipText);
            const int w = (int) layout.getWidth() + 24;
            const int h = (int) layout.getHeight() + 16;
            return juce::Rectangle<int> (screenPos.x > parentArea.getCentreX() ? screenPos.x - (w + 12) : screenPos.x + 24,
                                         screenPos.y > parentArea.getCentreY() ? screenPos.y - (h + 6)  : screenPos.y + 6,
                                         w, h).constrainedWithin (parentArea);
        }

        void drawTooltip (juce::Graphics& g, const juce::String& tipText, int width, int height) override
        {
            g.setColour (findColour (juce::TooltipWindow::backgroundColourId));
            g.fillRoundedRectangle (0, 0, (float) width, (float) height, 5.0f);
            g.setColour (findColour (juce::TooltipWindow::outlineColourId));
            g.drawRoundedRectangle (0.5f, 0.5f, width - 1.0f, height - 1.0f, 5.0f, 1.0f);
            makeTooltipLayout (tipText).draw (g, { 12.0f, 8.0f, width - 24.0f, height - 16.0f });
        }

    private:
        static juce::TextLayout makeTooltipLayout (const juce::String& tip)
        {
            // First line = bold title, rest = normal text.
            const auto title = tip.upToFirstOccurrenceOf ("\n", false, false);
            const auto body  = tip.fromFirstOccurrenceOf ("\n", false, false);

            juce::AttributedString s;
            s.setJustification (juce::Justification::topLeft);
            s.append (title, juce::Font (juce::FontOptions (14.5f, juce::Font::bold)), accent);
            if (body.isNotEmpty())
                s.append ("\n" + body, juce::Font (juce::FontOptions (13.5f)), text);

            juce::TextLayout layout;
            layout.createLayout (s, 420.0f);
            return layout;
        }
    };

    // Tooltip window that waits until the mouse has rested on the same control for a while,
    // and closes the old tip as soon as the mouse moves on.
    class DelayedTooltipWindow : public juce::TooltipWindow
    {
    public:
        explicit DelayedTooltipWindow (juce::Component* parent, int waitMs = 1000)
            : juce::TooltipWindow (parent, 0), wait (waitMs) {}

        juce::String getTipFor (juce::Component& c) override
        {
            const auto tip = juce::TooltipWindow::getTipFor (c);
            const auto now = juce::Time::getMillisecondCounter();
            if (&c != restingOn.getComponent() || tip != restingTip)
            {
                restingOn = &c;
                restingTip = tip;
                restingSince = now;
            }
            return now - restingSince >= (juce::uint32) wait ? tip : juce::String();
        }

    private:
        int wait;
        juce::Component::SafePointer<juce::Component> restingOn;
        juce::String restingTip;
        juce::uint32 restingSince = 0;
    };
}
