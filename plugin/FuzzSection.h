#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "tp/FuzzEngine.h"

#include <array>

// The Fuzz section of the plugin (PLAN.md section 22), after Transpose (which needs the clean guitar to follow the
// notes) and before the Doubler: its parameters, its engine, on/off and what its view needs. No latency. When it is
// off and has faded out, the engine is not run at all (no CPU). Switching crossfades with the untouched sound, so it
// never clicks. Works on mono tracks.
class FuzzSection
{
public:
    static void addParameters (juce::AudioProcessorValueTreeState::ParameterLayout& layout);

    explicit FuzzSection (juce::AudioProcessorValueTreeState& state);

    void prepare (double sampleRate, int maxBlockSize, int channels);
    void reset();

    // The first `channels` channels of the buffer, in place. bypassed: the plugin's bypass is on, so the section fades
    // out as if switched off.
    void process (juce::AudioBuffer<float>& buffer, int channels, int numSamples, bool bypassed = false);

    tp::FuzzParams currentParams() const;
    bool isOn() const { return on->load() > 0.5f; }
    bool isRunning() const { return running; }   // audio thread (and tests): still processing (on or fading)

    // ---- what the view shows, only sent while it asks for it
    std::atomic<bool> viewWanted { false };
    struct Frame   // one piece of up to 64 samples
    {
        float input = -200.0f, output = -200.0f;   // peak, dBFS
        float warmth = 0.0f, gate = 0.0f;          // FuzzEngine::warmthNow, gateNow
        int samples = 0;
        std::array<float, 64> in {}, out {};       // the left side's waves
    };
    juce::AbstractFifo frameFifo { 256 };   // a third of a second at 48 kHz
    std::array<Frame, 256> frames {};
    std::atomic<double> viewSampleRate { 48000.0 };

private:
    juce::AudioProcessorValueTreeState& state;
    std::atomic<float>*on = nullptr, *voice = nullptr, *fuzz = nullptr, *warmth = nullptr, *bloom = nullptr, *bloomTime = nullptr,
                       *touch = nullptr, *starve = nullptr, *clarity = nullptr, *tight = nullptr, *body = nullptr, *load = nullptr,
                       *tone = nullptr, *mids = nullptr, *speaker = nullptr, *input = nullptr, *gate = nullptr, *mix = nullptr,
                       *output = nullptr;

    tp::FuzzEngine engine;
    juce::AudioBuffer<float> dry;
    juce::SmoothedValue<float> amount;   // 1 = the section's sound, 0 = the untouched input
    bool running = false;
};
