#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "tp/OutputEq.h"

#include <array>
#include <vector>

// The Output EQ's parameters, the same for the Delay ("dlOq1Freq" ...) and the Reverb ("rvOq1Freq" ...), and the
// wet sound its view shows.
namespace outeq
{
juce::String id (const juce::String& prefix, int band, const char* field);   // prefix "dl" or "rv"
juce::String onId (const juce::String& prefix);                             // the whole EQ on/off: "dlOqOn"

// Until 0.5.1 the Reverb had a Post EQ ("rvEq3Gain"); it became the Reverb's EQ ("rvOq3Gain"), with the same types,
// ranges and placements in the same order. upgradeId renames one ID (others come back as they are); upgradeState
// renames a saved state's settings, slot targets and modulation, and gives the old cuts the plain-cut Q they had.
// upgradeState also moves the Delay's filters into its EQ when "Filters after" (gone in 0.5.2) was on, and gives a
// Vintage reverb from before 0.8.0 the settings that keep its sound.
juce::String upgradeId (const juce::String& id);
void upgradeState (juce::ValueTree& state);
void upgradeSection (juce::XmlElement& sectionPreset);   // the same for a section preset file (Param elements)
void addParameters (juce::AudioProcessorValueTreeState::ParameterLayout& layout, const juce::String& prefix,
                    const juce::String& sectionName);

// The parameters' values, for the audio thread and the view.
class Bound
{
public:
    Bound (juce::AudioProcessorValueTreeState& state, const juce::String& prefix);
    // A bypassed band, or any band while the whole EQ is off, is not enabled. value: how to read a parameter (the
    // Reverb's modulation), or plain.
    tp::OutputEq::Bands read (const std::function<float (const std::atomic<float>*)>& value = {}) const;

private:
    struct Ptrs { std::atomic<float>*on, *type, *freq, *gain, *q, *slope, *place, *byp; };
    std::array<Ptrs, tp::OutputEq::bands> ptrs {};
    std::atomic<float>* eqOn = nullptr;
};

// The section's wet sound (mono) for the view's spectrum, only written while the view shows.
struct Tap
{
    static constexpr int size = 16384;
    std::atomic<bool> wanted { false };
    juce::AbstractFifo fifo { size };
    std::array<float, size> samples {};
    std::atomic<double> sampleRate { 48000.0 };

    void prepare (double rate, int maxBlockSize);
    float* block();         // audio thread: where the engine writes this block, nullptr while nobody looks
    void push (int count);  // audio thread: the block into the FIFO
private:
    std::vector<float> scratch;
    bool writing = false;
};
} // namespace outeq
