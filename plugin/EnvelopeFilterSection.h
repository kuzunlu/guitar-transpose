#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "tp/EnvelopeFilterEngine.h"

#include <array>

// The Envelope filter section of the plugin (PLAN.md section 21.2), after the Compressor and before Transpose: its
// parameters, its engine, on/off and what its view needs. No latency. When it is off and has faded out, the engine
// is not run at all (no CPU). Switching crossfades with the untouched sound, so it never clicks. Works on mono tracks.
class EnvelopeFilterSection
{
public:
    static void addParameters (juce::AudioProcessorValueTreeState::ParameterLayout& layout);

    explicit EnvelopeFilterSection (juce::AudioProcessorValueTreeState& state);

    void prepare (double sampleRate, int maxBlockSize, int channels);
    void reset();

    void process (juce::AudioBuffer<float>& buffer, int channels, int numSamples,
                  const tp::EnvelopeFilterEngine::Transport& transport, bool bypassed = false);

    tp::EnvelopeFilterParams currentParams() const;
    bool isOn() const { return on->load() > 0.5f; }
    bool isRunning() const { return running; }

    // ---- what the view shows, only sent while it asks for it
    std::atomic<bool> viewWanted { false };
    struct Frame   // one piece of up to 128 samples
    {
        float input = -200.0f;                          // peak, dBFS
        float freqLeft = 1000.0f, freqRight = 1000.0f;  // Hz
        float envelope = 0.0f;                          // 0 ... 1
        int samples = 0;
    };
    juce::AbstractFifo frameFifo { 2048 };
    std::array<Frame, 2048> frames {};
    std::atomic<double> viewSampleRate { 48000.0 };

private:
    juce::AudioProcessorValueTreeState& state;
    tp::EnvelopeFilterEngine engine;
    juce::AudioBuffer<float> dry;
    juce::SmoothedValue<float> amount;
    bool running = false;
    double fs = 48000.0;

    std::atomic<float>*on = nullptr, *control = nullptr, *type = nullptr, *slope = nullptr, *from = nullptr, *to = nullptr,
                       *resonance = nullptr, *drive = nullptr, *sensitivity = nullptr, *attack = nullptr, *release = nullptr,
                       *direction = nullptr, *lfoShape = nullptr, *lfoSmooth = nullptr, *lfoRate = nullptr, *lfoSync = nullptr, *lfoPhase = nullptr,
                       *stereo = nullptr, *pedal = nullptr, *mix = nullptr, *output = nullptr;
};
