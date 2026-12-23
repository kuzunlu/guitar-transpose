#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "tp/DelayLine.h"
#include "tp/DoublerEngine.h"
#include "tp/LiveEngine.h"
#include "tp/SafetyLimiter.h"
#include "tp/ToneMatch.h"

#include "History.h"
#include "MidiLearn.h"
#include "Presets.h"
#include "CompressorSection.h"
#include "DelaySection.h"
#include "EnvelopeFilterSection.h"
#include "FuzzSection.h"
#include "ReverbSection.h"
#include "StudioRender.h"
#include "TremoloSection.h"

class TransposeProcessor final : public juce::AudioProcessor
{
public:
    TransposeProcessor();

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;

    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; } // MIDI Learn
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override;   // the reverb's decay and the delay's repeats, when they are on

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    // The host's bypass switch moves this parameter: every section fades out softly, and the plugin reports no latency.
    juce::AudioProcessorParameter* getBypassParameter() const override { return bypassParam; }

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState& state() { return params; }
    ReverbSection& reverbSection() { return reverb; }
    DelaySection& delaySection() { return delay; }
    CompressorSection& compressorSection() { return compressor; }
    EnvelopeFilterSection& envelopeFilterSection() { return envFilter; }
    TremoloSection& tremoloSection() { return tremolo; }
    FuzzSection& fuzzSection() { return fuzz; }
    History& history() { return undoHistory; }
    tp::ToneLearner& toneLearner() { return learner; }
    StudioRender& studioRender() { return render; }
    MidiLearn& midiLearn() { return midi; }
    Presets& presets() { return presetStore; }

    // What the doubler did in one audio block, for the Stage and Takes view.
    // The audio thread writes frames; the editor reads them at 30 Hz. Old frames are dropped when nobody reads.
    struct ViewFrame
    {
        int samples = 0;
        bool pick = false;
        std::array<float, tp::DoublerEngine::maxTakes> peak {}, lateMs {}, cents {};
    };
    juce::AbstractFifo viewFifo { 1024 };
    std::array<ViewFrame, 1024> viewFrames;

    // Mono safety of the doubler's output, smoothed over about 0.3 s.
    std::atomic<float> correlation { 1.0f };   // -1 ... 1
    std::atomic<float> monoSumDb { 0.0f };     // level of L+R against L and R apart: 0 = same signal, -3 = unrelated
    std::atomic<bool> stereoTrack { true };
    std::atomic<bool> doublerViewWanted { false };   // set by the doubler's view while it shows
    std::atomic<double> viewSampleRate { 48000.0 };

    // The output meter: the highest sample per channel since the window last read it (the window resets it).
    std::array<std::atomic<float>, 2> outputPeak { 0.0f, 0.0f };
    std::atomic<float> limiterGain { 1.0f };   // the safety limiter's lowest gain since the window last read it

    // The section meters: the highest sample going into and out of each section since the window last read them.
    static constexpr int levelTranspose = 0, levelDoubler = 1, levelDelay = 2, levelReverb = 3, levelCompressor = 4, levelFilter = 5,
                         levelTremolo = 6, levelFuzz = 7;
    struct SectionLevel
    {
        std::atomic<float> in { 0.0f }, out { 0.0f };
    };
    std::array<SectionLevel, 8> sectionLevels;

private:
    enum Mode { live = 0, studio = 1 };

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameters();
    static std::unique_ptr<juce::AudioParameterFloat> percent (const juce::String& id, const juce::String& name, float defaultValue);
    tp::DoublerParams doublerParams() const;
    // A section adds its latency only while it is wanted (user 2026-12-04): off, bypassed or doing nothing, none.
    bool transposeWanted() const;   // on, shifting, not bypassed
    bool doublerWanted() const;     // on, on a stereo track, not bypassed
    void updateLatency();

    juce::AudioProcessorValueTreeState params;
    ReverbSection reverb; // after params: it reads them
    DelaySection delay;
    CompressorSection compressor;
    EnvelopeFilterSection envFilter;
    TremoloSection tremolo;
    FuzzSection fuzz;
    History undoHistory { params };
    MidiLearn midi { params };
    Presets presetStore { params };
    std::atomic<float>* transposeParam = nullptr;
    std::atomic<float>* fineParam = nullptr;
    std::atomic<float>* modeParam = nullptr;
    std::atomic<float>* mixParam = nullptr;
    std::atomic<float>* outputParam = nullptr;
    std::atomic<float>* transposeOnParam = nullptr;

    std::atomic<float>* doublerOnParam = nullptr;
    std::atomic<float>* takesParam = nullptr;
    std::atomic<float>* timingParam = nullptr;
    std::atomic<float>* timingJitterParam = nullptr;
    std::atomic<float>* timingDriftParam = nullptr;
    std::atomic<float>* pitchParam = nullptr;
    std::atomic<float>* pitchJitterParam = nullptr;
    std::atomic<float>* wanderParam = nullptr;
    std::atomic<float>* levelSpreadParam = nullptr;
    std::atomic<float>* toneSpreadParam = nullptr;
    std::atomic<float>* decorrParam = nullptr;
    std::atomic<float>* widthParam = nullptr;
    std::atomic<float>* copiesParam = nullptr;
    std::atomic<float>* seedParam = nullptr;
    std::atomic<float>* bypassValue = nullptr;
    std::atomic<float>* orderParam = nullptr;
    std::atomic<float>* limiterParam = nullptr;
    tp::SafetyLimiter limiter;
    juce::AudioProcessorParameter* bypassParam = nullptr;

    tp::LiveEngine liveEngine;
    int currentMode = live;

    tp::ToneMatch toneMatch;      // after the transpose engine (PLAN 6)
    tp::ToneLearner learner;
    StudioRender render;          // Studio render tab (PLAN 5.8)
    std::atomic<float>* toneMatchParam = nullptr;
    std::atomic<float>* pickupFreqParam = nullptr;
    std::atomic<float>* pickupResParam = nullptr;

    tp::DelayLine dryDelay;   // the dry part of Transpose's Mix, in line with the engine's output
    juce::AudioBuffer<float> dryBuffer, transposeBuffer;

    // Transpose's Mix (1 = the engine only) and on/off: 1 = the section's output, 0 = the undelayed input
    juce::SmoothedValue<float> wetAmount, transposeAmount;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> outputGain;

    // Switching the doubler on or off is a short crossfade between its output and the undelayed input, not a click.
    tp::DoublerEngine doubler;
    juce::AudioBuffer<float> doublerBuffer;
    juce::SmoothedValue<float> doublerAmount;

    // A section that is off and faded out is not run at all (no CPU).
    bool transposeRunning = false, doublerRunning = false;
    int transposeWarmup = 0, doublerWarmup = 0; // samples until a restarted engine's output is real
    int64_t lastPickCount = 0;
    double sumLL = 0.0, sumRR = 0.0, sumLR = 0.0;

    void pushViewFrame (const juce::AudioBuffer<float>& out, int numSamples);
    void updateMeter (const juce::AudioBuffer<float>& out, int numSamples);
    void peak (std::atomic<float>& to, const juce::AudioBuffer<float>& b, int numSamples) const;   // the main output's channels

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TransposeProcessor)
};
