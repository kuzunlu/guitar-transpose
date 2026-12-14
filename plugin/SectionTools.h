#pragma once

#include "PluginProcessor.h"
#include "PowerButton.h"
#include "Theme.h"

// Two small tools every section's header can show.
namespace gt
{

// The levels going into and coming out of one section (-60 ... +6 dB), with a clip light that stays on for two
// seconds when either went over 0 dB. Click it to clear the light.
class SectionMeter final : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    SectionMeter (TransposeProcessor& p, int sectionIndex) : proc (p), section (sectionIndex)
    {
        setTooltip ("Levels\nTop: going into this section. Bottom: coming out. The light turns red when either went over 0 dB "
                    "(click it to clear).");
    }

    void visibilityChanged() override
    {
        if (isShowing())
            startTimerHz (30);
        else
            stopTimer();
    }

    void mouseDown (const juce::MouseEvent&) override
    {
        clipFrames = 0;
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        auto light = r.removeFromRight (10.0f).withSizeKeepingCentre (8.0f, 8.0f);
        r.removeFromRight (3.0f);
        g.setFont (juce::FontOptions (9.0f));
        for (int i = 0; i < 2; ++i)
        {
            auto row = juce::Rectangle<float> (r.getX(), r.getY() + (float) i * r.getHeight() / 2.0f, r.getWidth(), r.getHeight() / 2.0f - 1.0f);
            g.setColour (theme::textDim);
            g.drawText (i == 0 ? "IN" : "OUT", row.removeFromLeft (20.0f), juce::Justification::centredLeft);
            g.setColour (theme::panelLight);
            g.fillRect (row);
            const float db = level[(size_t) i];
            const float w = row.getWidth() * juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 66.0f);
            g.setColour (db > -0.5f ? juce::Colour (0xffd9534f) : db > -6.0f ? theme::accent : juce::Colour (0xff5cb85c));
            g.fillRect (row.withWidth (w));
            g.setColour (theme::textDim.withAlpha (0.6f));
            g.fillRect (juce::Rectangle<float> (row.getX() + row.getWidth() * 60.0f / 66.0f, row.getY(), 1.0f, row.getHeight()));
        }
        g.setColour (clipFrames > 0 ? juce::Colour (0xffd9534f) : theme::panelLight);
        g.fillEllipse (light);
    }

private:
    void timerCallback() override
    {
        auto& s = proc.sectionLevels[(size_t) section];
        const float peaks[2] = { s.in.exchange (0.0f), s.out.exchange (0.0f) };
        for (int i = 0; i < 2; ++i)
        {
            level[(size_t) i] = juce::jmax (juce::Decibels::gainToDecibels (peaks[i], -90.0f), level[(size_t) i] - 1.2f);
            if (peaks[i] > 1.0f)
                clipFrames = 60;
        }
        if (clipFrames > 0)
            --clipFrames;
        repaint();
    }

    TransposeProcessor& proc;
    int section;
    std::array<float, 2> level { -90.0f, -90.0f };
    int clipFrames = 0;
};

// The section preset menu: save the section's settings under a name, or load one (only this section changes).
inline void showSectionPresetMenu (TransposeProcessor& proc, juce::Component& button, const juce::String& section)
{
    juce::PopupMenu menu;
    menu.addItem (1, "Save " + section + " preset...");
    menu.addSeparator();
    const auto files = proc.presets().sectionPresets (section);
    for (int i = 0; i < files.size(); ++i)
        menu.addItem (100 + i, files[i].getFileNameWithoutExtension());
    if (files.isEmpty())
        menu.addItem (-1, "(no " + section + " presets yet)", false);
    menu.addSeparator();
    menu.addItem (2, "Show the folder");
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&button),
                        [&proc, section, files] (int id)
                        {
                            if (id >= 100 && id - 100 < files.size())
                                proc.presets().loadSection (files[id - 100]);
                            else if (id == 2)
                            {
                                proc.presets().sectionFolder (section).createDirectory();
                                proc.presets().sectionFolder (section).startAsProcess();
                            }
                            else if (id == 1)
                            {
                                auto* w = new juce::AlertWindow ("Save " + section + " preset",
                                                                 "Only the " + section + " settings are saved. A name:", juce::MessageBoxIconType::NoIcon);
                                w->addTextEditor ("name", {});
                                w->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
                                w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
                                w->enterModalState (true, juce::ModalCallbackFunction::create ([&proc, section, w] (int r)
                                                                                               {
                                                                                                   if (r == 1)
                                                                                                       proc.presets().saveSection (section, w->getTextEditorContents ("name"));
                                                                                               }),
                                                    true);
                            }
                        });
}

// The EQ button of the Delay and the Reverb: the same place (left of View) and look on both. On: the section's EQ
// view takes the place of its big view. onToggle gets the new state.
inline void setUpEqButton (juce::TextButton& b, const juce::String& sectionName, std::function<void (bool)> onToggle)
{
    b.setClickingTogglesState (true);
    b.setTooltip ("EQ\nA parametric EQ on the " + sectionName + " sound only, never on your dry guitar: up to 8 bands, every "
                  "type, with the spectrum behind the curves. Click again to go back to the " + sectionName + " view.");
    b.setColour (juce::TextButton::buttonColourId, theme::panelLight);
    b.setColour (juce::TextButton::buttonOnColourId, theme::accent.withAlpha (0.85f));
    b.setColour (juce::TextButton::textColourOnId, theme::onAccent);
    b.setColour (juce::TextButton::textColourOffId, theme::text);
    b.onClick = [&b, onToggle] { onToggle (b.getToggleState()); };
}

// The power button right beside the EQ button: the whole EQ on or off from any view.
inline const juce::String eqPowerTip = "EQ on/off\nSwitches this section's EQ off and on, from any view. The bands stay as "
                                       "they are, so you can compare with and without.";

} // namespace gt
