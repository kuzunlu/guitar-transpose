#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

// Undo/Redo and A/B for all the plugin's settings (PLAN 17.2, Extras).
// A step is stored when a control is let go (the end of a gesture: a drag, a click, a menu choice) or after a preset
// loads. Host automation and MIDI do not make steps, because they do not use gestures. Lives in the processor, so the
// history survives closing the window. Message thread only; the window reads canUndo() etc. on its timer.
class History final : private juce::AudioProcessorParameter::Listener, private juce::AsyncUpdater
{
public:
    explicit History (juce::AudioProcessorValueTreeState& state);
    ~History() override;

    void snapshot();   // store the current settings as a step (if they changed)
    void clear();      // forget everything; the current settings become the only step (after a project loads)

    bool canUndo() const { return position > 0; }
    bool canRedo() const { return position + 1 < (int) steps.size(); }
    void undo();
    void redo();

    // A/B: two complete settings. The current one is saved into its slot before switching.
    int active() const { return slot; }
    void switchTo (int which);
    void copyToOther();   // the active settings into the other slot
    bool canCopy() const { return copyAllowed; }

private:
    void parameterValueChanged (int, float) override {}
    void parameterGestureChanged (int, bool starting) override;
    void handleAsyncUpdate() override { snapshot(); }
    void restore (const juce::ValueTree& tree);

    juce::AudioProcessorValueTreeState& state;
    std::vector<juce::ValueTree> steps;
    int position = -1;
    std::array<juce::ValueTree, 2> slots;
    int slot = 0;
    bool copyAllowed = true;
    static constexpr int maxSteps = 100;
};
