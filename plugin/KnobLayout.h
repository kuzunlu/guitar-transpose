#pragma once

#include "Theme.h"

#include <vector>

// The rows of controls under a section's view. Every slider is a knob with its name above and its value below (big
// targets, easy to hit with a touchpad). The controls come in groups (what used to be one column of sliders): a
// group's knobs sit side by side, and its choice boxes and switches stack in a column between them. Groups fill a
// row from the left; a group that does not fit starts the next row.
namespace gt::knobs
{
constexpr int knobWidth = 78, comboWidth = 118, columnGap = 4, groupGap = 18;
constexpr int labelHeight = 15, comboHeight = 40, toggleHeight = 26, valueHeight = 18, rowGap = 5;
constexpr int minRowHeight = 80, maxRowHeight = 96;

struct Item
{
    enum Kind { knob, combo, toggle };
    juce::Label* label = nullptr;   // none for a switch: it shows its own name
    juce::Component* control = nullptr;
    Kind kind = knob;
    int group = 0;
};

// A slider as a knob with its value box below it.
inline void makeKnob (juce::Slider& s)
{
    s.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    s.setTextBoxStyle (juce::Slider::TextBoxBelow, false, knobWidth - 10, valueHeight);
}

// Where modulation moves a knob right now: an accent dot on its arc. g draws in the knob's parent's coordinates.
inline void paintModulation (juce::Graphics& g, juce::Slider& knob, double value)
{
    const auto area = knob.getLookAndFeel().getSliderLayout (knob).sliderBounds.toFloat() + knob.getPosition().toFloat();
    const auto rotary = knob.getRotaryParameters();
    const float angle = rotary.startAngleRadians
                        + (float) knob.valueToProportionOfLength (value) * (rotary.endAngleRadians - rotary.startAngleRadians);
    const float outer = juce::jmin (area.getWidth(), area.getHeight()) * 0.5f - 3.0f;   // as in theme::LookAndFeel
    const auto at = area.getCentre().getPointOnCircumference (outer >= 16.0f ? outer - 5.0f : outer, angle);
    g.setColour (theme::accent);
    g.fillEllipse (juce::Rectangle<float> (8.0f, 8.0f).withCentre (at));
    g.setColour (theme::background);
    g.drawEllipse (juce::Rectangle<float> (8.0f, 8.0f).withCentre (at), 1.0f);
}

namespace detail
{
    struct Column
    {
        std::vector<const Item*> items;
        int width = 0, height = 0;
        bool stack = false;
    };

    inline int heightOf (const Item& item) { return item.kind == Item::combo ? comboHeight : toggleHeight; }

    inline int widthOf (const Item& item)
    {
        if (item.kind == Item::knob)
            return knobWidth;
        if (item.kind == Item::combo)
            return comboWidth;
        auto* b = dynamic_cast<juce::Button*> (item.control);
        const auto text = b != nullptr ? b->getButtonText() : juce::String();
        return juce::jmax (comboWidth, juce::GlyphArrangement::getStringWidthInt (juce::Font (juce::FontOptions (14.0f)), text) + 34);
    }

    // The columns of each group, in order.
    inline std::vector<std::vector<Column>> groups (const std::vector<Item>& items, int rowHeight)
    {
        std::vector<std::vector<Column>> out;
        int lastGroup = -1;
        for (const auto& item : items)
        {
            if (out.empty() || item.group != lastGroup)
                out.emplace_back();
            lastGroup = item.group;
            auto& columns = out.back();
            if (item.kind != Item::knob && ! columns.empty() && columns.back().stack
                && columns.back().height + heightOf (item) <= rowHeight)
            {
                auto& c = columns.back();
                c.items.push_back (&item);
                c.width = juce::jmax (c.width, widthOf (item));
                c.height += heightOf (item);
                continue;
            }
            Column c;
            c.items.push_back (&item);
            c.stack = item.kind != Item::knob;
            c.width = widthOf (item);
            c.height = c.stack ? heightOf (item) : rowHeight;
            columns.push_back (c);
        }
        return out;
    }

    inline int widthOf (const std::vector<Column>& group)
    {
        int w = 0;
        for (const auto& c : group)
            w += c.width + columnGap;
        return w - columnGap;
    }

    // Which row each group goes on; returns the number of rows.
    inline int rows (const std::vector<std::vector<Column>>& groups, int width, std::vector<int>& rowOf)
    {
        int row = 0, x = 0;
        for (const auto& g : groups)
        {
            const int w = widthOf (g);
            if (x > 0 && x + w > width)
            {
                ++row;
                x = 0;
            }
            rowOf.push_back (row);
            x += w + groupGap;
        }
        return groups.empty() ? 0 : row + 1;
    }
} // namespace detail

// The height the items need in this width.
inline int heightFor (const std::vector<Item>& items, int width)
{
    std::vector<int> rowOf;
    return detail::rows (detail::groups (items, minRowHeight), width, rowOf) * minRowHeight;
}

// Places the items in the area. The rows share its height (between minRowHeight and maxRowHeight each).
inline void layout (const std::vector<Item>& items, juce::Rectangle<int> area)
{
    std::vector<int> rowOf;
    const int rowCount = detail::rows (detail::groups (items, minRowHeight), area.getWidth(), rowOf);
    if (rowCount == 0)
        return;
    const int rowHeight = juce::jlimit (minRowHeight, maxRowHeight, area.getHeight() / rowCount);
    const auto groups = detail::groups (items, rowHeight);
    rowOf.clear();
    detail::rows (groups, area.getWidth(), rowOf);
    int x = area.getX(), row = 0;
    for (size_t g = 0; g < groups.size(); ++g)
    {
        if (rowOf[g] != row)
        {
            row = rowOf[g];
            x = area.getX();
        }
        const int y = area.getY() + row * rowHeight;
        for (const auto& column : groups[g])
        {
            if (! column.stack)
            {
                const auto& item = *column.items.front();
                auto cell = juce::Rectangle<int> (x, y, column.width, rowHeight - rowGap);
                if (item.label != nullptr)
                {
                    item.label->setJustificationType (juce::Justification::centred);
                    item.label->setBounds (cell.removeFromTop (labelHeight));
                }
                item.control->setBounds (cell);
            }
            else
            {
                int top = y + (rowHeight - column.height) / 2;
                for (const auto* item : column.items)
                {
                    auto cell = juce::Rectangle<int> (x, top, column.width, detail::heightOf (*item));
                    top += cell.getHeight();
                    if (item->kind == Item::combo)
                    {
                        if (item->label != nullptr)
                        {
                            item->label->setJustificationType (juce::Justification::centredLeft);
                            item->label->setBounds (cell.removeFromTop (labelHeight));
                        }
                        item->control->setBounds (cell.removeFromTop (24));
                    }
                    else
                    {
                        if (item->label != nullptr)
                            item->label->setBounds ({});
                        item->control->setBounds (cell);
                    }
                }
            }
            x += column.width + columnGap;
        }
        x += groupGap - columnGap;
    }
}
} // namespace gt::knobs
