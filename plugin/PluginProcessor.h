#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "tp/DelayLine.h"
#include "tp/DoublerEngine.h"
#include "tp/SignalsmithEngine.h"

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
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

private:
    enum Mode { live = 0, studio = 1 };

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameters();
    static std::unique_ptr<juce::AudioParameterFloat> percent (const juce::String& id, const juce::String& name, float defaultValue);
    tp::DoublerParams doublerParams() const;
    tp::Engine& engineFor (int mode);
    void updateLatency();

    juce::AudioProcessorValueTreeState params;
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

    tp::SignalsmithEngine liveEngine { tp::SignalsmithEngine::Preset::LowLatency };
    tp::SignalsmithEngine studioEngine { tp::SignalsmithEngine::Preset::Studio };
    int currentMode = live;

    tp::DelayLine dryDelay;
    juce::AudioBuffer<float> dryBuffer;

    // 1 = output the engine, 0 = output the delayed dry signal
    juce::SmoothedValue<float> wetAmount;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> outputGain;

    // The doubler always runs, so switching it on or off is a short crossfade, not a click.
    // When it is off, the signal is delayed by the doubler's latency, so the latency never changes.
    tp::DoublerEngine doubler;
    tp::DelayLine doublerBypass;
    juce::AudioBuffer<float> doublerBuffer;
    juce::SmoothedValue<float> doublerAmount;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TransposeProcessor)
};
