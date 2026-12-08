#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "tp/TremoloEngine.h"

#include <array>

// The Tremolo section of the plugin (PLAN.md section 21.1), after the Doubler and before the Delay and Reverb: its
// parameters, its engine, on/off and what its view needs. No latency. When it is off and has faded out, the engine
// is not run at all (no CPU). Switching crossfades with the untouched sound, so it never clicks. Works on mono tracks.
class TremoloSection
{
public:
    static void addParameters (juce::AudioProcessorValueTreeState::ParameterLayout& layout);

    explicit TremoloSection (juce::AudioProcessorValueTreeState& state);

    void prepare (double sampleRate, int maxBlockSize, int channels);
    void reset();

    // The first `channels` channels of the buffer, in place. bypassed: the plugin's bypass is on, so the section fades
    // out as if switched off.
    void process (juce::AudioBuffer<float>& buffer, int channels, int numSamples, const tp::TremoloEngine::Transport& transport,
                  bool bypassed = false);

    tp::TremoloParams currentParams() const;
    bool isOn() const { return on->load() > 0.5f; }
    bool isRunning() const { return running; }   // audio thread (and tests): still processing (on or fading)

    // ---- what the view shows, only sent while it asks for it
    std::atomic<bool> viewWanted { false };
    struct Frame   // one piece of up to 128 samples
    {
        float input = -200.0f, output = -200.0f;   // peak, dBFS
        float gainLeft = 1.0f, gainRight = 1.0f;   // the volume of each side (Harmonic: the lows')
        float cycles = 0.0f;                       // the place in the wave: the fraction of a cycle
        bool pick = false;
        int samples = 0;
    };
    juce::AbstractFifo frameFifo { 2048 };
    std::array<Frame, 2048> frames {};
    std::atomic<double> viewSampleRate { 48000.0 };

private:
    juce::AudioProcessorValueTreeState& state;
    tp::TremoloEngine engine;
    juce::AudioBuffer<float> dry;
    juce::SmoothedValue<float> amount;
    bool running = false;
    double fs = 48000.0;

    std::atomic<float>*on = nullptr, *type = nullptr, *shape = nullptr, *rate = nullptr, *sync = nullptr, *depth = nullptr,
                       *smooth = nullptr, *symmetry = nullptr, *phase = nullptr, *stereo = nullptr, *crossover = nullptr,
                       *split = nullptr, *balance = nullptr, *restart = nullptr, *rise = nullptr, *sensitivity = nullptr,
                       *envDepth = nullptr, *envRate = nullptr, *output = nullptr;
};
