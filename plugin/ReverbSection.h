#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "tp/ReverbEngine.h"

#include <array>

// The Reverb section of the plugin (PLAN.md section 17): its parameters, its engine, on/off and what its view needs.
// When the section is off and has faded out, the engine is not run at all (no CPU). Switching it on starts with an
// empty room. The reverb has no latency, so on/off never moves the track in time.
class ReverbSection
{
public:
    static void addParameters (juce::AudioProcessorValueTreeState::ParameterLayout& layout);
    static juce::String decayId (int band, const char* field);   // "rvDk1Freq" ...
    static juce::String postId (int band, const char* field);    // "rvEq1Gain" ...

    explicit ReverbSection (juce::AudioProcessorValueTreeState& state);

    void prepare (double sampleRate, int maxBlockSize);
    void reset();

    // A stereo buffer, in place. bpm: the host tempo for the synced predelay and gate hold (0 = unknown: 120).
    // bypassed: the plugin's bypass is on, so the section fades out as if switched off.
    void process (juce::AudioBuffer<float>& buffer, int numSamples, double bpm, bool bypassed = false);

    // The current settings, as the engine gets them (the view draws its curves from these). A bypassed band is
    // not enabled here. modulated: with the Delay tab's modulation (the audio thread only).
    tp::ReverbParams currentParams (double bpm, bool modulated = false) const;

    // Set by the processor: moves a control's value by the modulation (its raw value pointer identifies it).
    std::function<float (const std::atomic<float>*, float)> modulate;
    struct BandState
    {
        bool on, bypassed;   // on: the band exists (it has a dot); bypassed: it is kept but does nothing
    };
    BandState bandState (bool post, int band) const;
    bool isOn() const { return on->load() > 0.5f; }
    bool isRunning() const { return running; }   // audio thread (and tests): still processing (on, fading or trailing)

    // The view's spectrum: the section's mono output and input, only written while the view asks for them.
    static constexpr int viewSize = 16384;
    std::atomic<bool> viewWanted { false };
    juce::AbstractFifo viewFifo { viewSize };
    std::array<float, viewSize> viewSamples {};   // after the section (Post)
    std::array<float, viewSize> viewInput {};     // before it (Pre), same positions
    std::atomic<double> viewSampleRate { 48000.0 };
    std::atomic<double> lastBpm { 120.0 };

private:
    juce::AudioProcessorValueTreeState& state;
    tp::ReverbEngine engine;
    juce::AudioBuffer<float> wet, input;
    std::vector<float> fade;
    juce::SmoothedValue<float> amount;
    bool running = false;
    int quietSamples = 0;   // Trails: how long the tail has been silent

    std::atomic<float>* on = nullptr;
    std::atomic<float>*style = nullptr, *space = nullptr, *decay = nullptr, *predelay = nullptr, *predelaySync = nullptr,
                       *predelayOffset = nullptr, *character = nullptr, *thickness = nullptr, *distance = nullptr,
                       *brightness = nullptr, *width = nullptr, *mix = nullptr, *freeze = nullptr, *ducking = nullptr,
                       *gate = nullptr, *gateHold = nullptr, *gateSync = nullptr, *inputDb = nullptr, *inputPan = nullptr,
                       *outputDb = nullptr, *outputPan = nullptr, *shimmer = nullptr, *shimmerPitch = nullptr, *trails = nullptr;
    struct DecayPtrs { std::atomic<float>*on, *type, *freq, *factor, *q, *byp; };
    struct PostPtrs { std::atomic<float>*on, *type, *freq, *gain, *q, *slope, *place, *byp; };
    std::array<DecayPtrs, tp::ReverbParams::decayBands> decayBands {};
    std::array<PostPtrs, tp::ReverbParams::postBands> postBands {};
};
