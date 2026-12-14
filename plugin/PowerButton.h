#pragma once

#include "Theme.h"

// A section's on/off switch: a big button with a power icon and the section's name. The whole button is the target,
// so it is easy to hit. On: filled with the accent colour. Off: dark, with a dim icon. It is a ToggleButton, so the
// parameter attachments and the tests work the same as with a tick box.
namespace gt
{

class PowerButton : public juce::ToggleButton
{
public:
    using juce::ToggleButton::ToggleButton;

    void paintButton (juce::Graphics& g, bool highlighted, bool down) override
    {
        const auto r = getLocalBounds().toFloat().reduced (0.5f);
        const bool on = getToggleState();
        auto fill = on ? theme::accent : theme::panelLight;
        if (down)
            fill = fill.darker (0.25f);
        else if (highlighted)
            fill = fill.brighter (on ? 0.08f : 0.25f);
        g.setColour (fill.withMultipliedAlpha (isEnabled() ? 1.0f : 0.45f));
        g.fillRoundedRectangle (r, 6.0f);
        if (! on)
        {
            g.setColour (hasKeyboardFocus (false) ? theme::accent.withAlpha (0.7f) : theme::outline);
            g.drawRoundedRectangle (r, 6.0f, 1.0f);
        }

        const auto ink = on ? theme::onAccent : theme::textDim;
        const bool iconOnly = getButtonText().isEmpty();
        const float size = juce::jmin (r.getHeight() - 10.0f, 16.0f);
        auto content = r.reduced (8.0f, 0.0f);
        const auto icon = iconOnly ? juce::Rectangle<float> (size, size).withCentre (r.getCentre())
                                   : content.removeFromLeft (size).withSizeKeepingCentre (size, size);
        // the power sign: a ring open at the top, and a line through the gap
        juce::Path ring;
        ring.addCentredArc (icon.getCentreX(), icon.getCentreY(), size * 0.42f, size * 0.42f, 0.0f,
                            juce::MathConstants<float>::pi * 0.22f, juce::MathConstants<float>::pi * 1.78f, true);
        g.setColour (ink);
        g.strokePath (ring, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.drawLine (icon.getCentreX(), icon.getY() - 0.5f, icon.getCentreX(), icon.getCentreY(), 2.0f);
        if (iconOnly)
            return;
        content.removeFromLeft (7.0f);
        g.setColour (on ? theme::onAccent : theme::text);
        g.setFont (juce::FontOptions (14.0f, juce::Font::bold));
        g.drawFittedText (getButtonText(), content.toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);
    }
};

} // namespace gt
