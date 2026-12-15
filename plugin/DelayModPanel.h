#pragma once

#include "Controls.h"
#include "PluginProcessor.h"

// The Delay's modulation panel (PLAN 18.1): sources on the left, the selected source's editor in the middle, its
// slots on the right.
//   - "+" adds a source (4 XLFOs, 2 envelope generators, 2 envelope followers, 2 MIDI sources, 6 XY pads/sliders).
//   - Drag a source's dot onto any control of the Delay page to modulate it (a new slot). Right-click a source:
//     rename, reset, remove. "XY only" hides the other sources.
//   - Every slot: target, amount (-100 ... 100 %), invert, on/off, remove. A slot can target another slot's amount.
namespace delayui
{
juce::Colour sourceColour (int source);   // 1 ... outputs
juce::String targetName (DelaySection& delay, const juce::String& id);
// A menu of every target, grouped. Item ids: 1 + index into delay.targets(); slots: 10000 + slot.
juce::PopupMenu targetMenu (DelaySection& delay);
juce::String targetIdFromMenu (DelaySection& delay, int itemId);
// The slots given, as a list of rows (target, amount, invert, on, remove) for a pop-up.
std::unique_ptr<juce::Component> slotList (TransposeProcessor& proc, const std::vector<int>& slots);
// For a control on any page: the slots that move it, a menu to add or remove them, and its marks (a dot per slot by
// its name, and a line where modulation moves it).
std::vector<int> slotsOf (DelaySection& delay, const juce::String& id);
void modulationMenu (TransposeProcessor& proc, juce::Component& near, const juce::String& id);
void paintMarks (juce::Graphics& g, DelaySection& delay, const juce::String& id, juce::Rectangle<int> label, juce::Slider* slider);
}

class DelayModPanel final : public juce::Component, private juce::Timer
{
public:
    explicit DelayModPanel (TransposeProcessor& p);
    ~DelayModPanel() override;

    void paint (juce::Graphics& g) override;
    void resized() override;
    void select (int source);   // 1 ... outputs (an XY's X or Y both select the pad)
    void refresh();             // after slots or sources changed elsewhere

private:
    void timerCallback() override;
    void rebuildSources();
    void rebuildEditor();
    void rebuildSlots();
    void showAddMenu();
    int kindOf (int source) const;   // 0 XLFO, 1 EG, 2 EF, 3 MIDI, 4 XY
    juce::String onId (int source) const;

    TransposeProcessor& proc;
    DelaySection& delay;
    int selected = 0;
    bool xyOnly = false;
    juce::TextButton addButton { "+" }, xyOnlyButton { "XY only" }, allSlots { "All slots" }, addSlot { "+ Slot" };
    juce::Label title, slotTitle;
    juce::Component sourceList;
    juce::Viewport sourceView;
    std::vector<std::unique_ptr<juce::Component>> sourceRows;
    std::unique_ptr<juce::Component> editor;
    juce::Viewport slotView;
    juce::Component slotList;
    std::vector<std::unique_ptr<juce::Component>> slotRows;
    std::vector<int> shownSlots;
    unsigned int lastSignature = 0;
    unsigned int signature();   // changes when the sources or slots change, so the panel rebuilds
};
