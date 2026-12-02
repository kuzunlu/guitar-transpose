#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

// MIDI Learn (PLAN 17.2, Extras): a MIDI controller (CC) moves a control of the plugin.
// Learning: the control touched last becomes the target; the next CC that comes in is linked to it.
// The audio thread only stores the newest value per CC; a timer applies it on the message thread, without gestures,
// so MIDI moves make no undo steps (as host automation).
// The links are saved with the project. Save stores them as the start for new instances; Revert goes back to that.
class MidiLearn final : private juce::AudioProcessorParameter::Listener, private juce::Timer
{
public:
    explicit MidiLearn (juce::AudioProcessorValueTreeState& state);
    ~MidiLearn() override;

    void process (const juce::MidiBuffer& midi);   // audio thread

    void setLearning (bool on);
    bool isLearning() const { return learning.load(); }
    void setEnabled (bool on) { enabled = on; }
    bool isEnabled() const { return enabled.load(); }
    juce::String learnTargetName() const;

    struct Link
    {
        int cc;
        juce::String parameterName;
    };
    std::vector<Link> links() const;
    void clear (int cc);   // -1: all
    void save();
    void revert();

    juce::ValueTree toTree() const;
    void fromTree (const juce::ValueTree& tree);

    // A MIDI program change (with the bank select before it), on the message thread: bank * 128 + program.
    std::function<void (int)> onProgramChange;

private:
    void parameterValueChanged (int, float) override {}
    void parameterGestureChanged (int index, bool starting) override;
    void timerCallback() override;
    juce::String toText() const;
    void fromText (const juce::String& text);

    juce::AudioProcessorValueTreeState& state;
    juce::Array<juce::AudioProcessorParameter*> parameters;
    std::array<std::atomic<int>, 128> map;       // parameter index per CC, -1 = none
    std::array<std::atomic<int>, 128> pending;   // newest value per CC (0 ... 127), -1 = none
    std::atomic<int> target { -1 }, program { -1 }, bank { 0 };
    std::atomic<bool> learning { false }, enabled { true };
    juce::PropertiesFile settings;
};
