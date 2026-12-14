#pragma once

#include "Controls.h"
#include "KnobLayout.h"
#include "Theme.h"

#include <juce_audio_processors/juce_audio_processors.h>

// The controls under a section's display (Tremolo and Envelope filter, PLAN 21): groups of knobs, choice boxes and
// switches, each one bound to a parameter, laid out as rows of knobs (KnobLayout.h). A group takes up to
// rowsPerColumn controls; nextColumn() starts the next one.
namespace gt
{

class ControlGrid final : public juce::Component
{
public:
    static constexpr int rowHeight = 34, rowsPerColumn = 5;

    explicit ControlGrid (juce::AudioProcessorValueTreeState& s, int columnCount) : state (s), columns (columnCount) {}

    void nextColumn()
    {
        ++buildColumn;
        buildRow = 0;
    }

    void addSlider (const juce::String& id, const juce::String& name, const juce::String& tip)
    {
        auto& c = add (id, name, tip);
        c.slider = std::make_unique<FineSlider> (juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow);
        knobs::makeKnob (*c.slider);
        c.slider->setTooltip (tip);
        c.sliderAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, id, *c.slider);
        c.slider->setParameter (*state.getParameter (id));
        addAndMakeVisible (*c.slider);
    }

    void addCombo (const juce::String& id, const juce::String& name, const juce::String& tip)
    {
        auto& c = add (id, name, tip);
        c.combo = std::make_unique<juce::ComboBox>();
        c.combo->addItemList (state.getParameter (id)->getAllValueStrings(), 1);
        c.combo->setTooltip (tip);
        c.comboAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (state, id, *c.combo);
        addAndMakeVisible (*c.combo);
    }

    void addToggle (const juce::String& id, const juce::String& name, const juce::String& tip)
    {
        auto& c = add (id, {}, tip);
        c.toggle = std::make_unique<juce::ToggleButton> (name);
        c.toggle->setTooltip (tip);
        c.buttonAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, id, *c.toggle);
        addAndMakeVisible (*c.toggle);
    }

    // A control that does nothing with the current settings: dimmed (it can still be set).
    void setUsed (const juce::String& id, bool used)
    {
        if (auto* c = find (id))
        {
            c->label.setAlpha (used ? 1.0f : 0.4f);
            c->control()->setAlpha (used ? 1.0f : 0.4f);
        }
    }

    // A control that belongs to one setting only (Harmonic's): hidden otherwise.
    void setShown (const juce::String& id, bool shown)
    {
        if (auto* c = find (id))
        {
            c->label.setVisible (shown);
            c->control()->setVisible (shown);
        }
    }

    juce::Component* controlFor (const juce::String& id)   // for the tests
    {
        auto* c = find (id);
        return c != nullptr ? c->control() : nullptr;
    }

    void resized() override
    {
        std::vector<knobs::Item> items;
        for (auto& c : cells)
            items.push_back ({ c->toggle != nullptr ? nullptr : &c->label, c->control(),
                               c->slider != nullptr ? knobs::Item::knob : c->combo != nullptr ? knobs::Item::combo : knobs::Item::toggle,
                               c->column });
        knobs::layout (items, getLocalBounds());
    }

private:
    struct Cell
    {
        juce::String id;
        int column = 0, row = 0;
        juce::Label label;
        std::unique_ptr<FineSlider> slider;
        std::unique_ptr<juce::ComboBox> combo;
        std::unique_ptr<juce::ToggleButton> toggle;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> sliderAttachment;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> comboAttachment;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> buttonAttachment;

        juce::Component* control() const
        {
            if (slider != nullptr)
                return slider.get();
            if (combo != nullptr)
                return combo.get();
            return toggle.get();
        }
    };

    Cell& add (const juce::String& id, const juce::String& name, const juce::String& tip)
    {
        if (buildRow >= rowsPerColumn)
            nextColumn();
        auto& c = *cells.emplace_back (std::make_unique<Cell>());
        c.id = id;
        c.column = buildColumn;
        c.row = buildRow++;
        c.label.setText (name, juce::dontSendNotification);
        c.label.setColour (juce::Label::textColourId, theme::textDim);
        c.label.setTooltip (tip);
        addAndMakeVisible (c.label);
        return c;
    }

    Cell* find (const juce::String& id)
    {
        for (auto& c : cells)
            if (c->id == id)
                return c.get();
        return nullptr;
    }

    juce::AudioProcessorValueTreeState& state;
    int columns;
    std::vector<std::unique_ptr<Cell>> cells;
    int buildColumn = 0, buildRow = 0;
};

} // namespace gt
