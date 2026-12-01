#include "PluginProcessor.h"

#include <cmath>

namespace
{
constexpr double smoothingSeconds = 0.02;
}

TransposeProcessor::TransposeProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      params (*this, nullptr, "TransposeState", createParameters())
{
    transposeParam = params.getRawParameterValue ("transpose");
    fineParam = params.getRawParameterValue ("fine");
    modeParam = params.getRawParameterValue ("mode");
    mixParam = params.getRawParameterValue ("mix");
    outputParam = params.getRawParameterValue ("output");
    transposeOnParam = params.getRawParameterValue ("transposeOn");

    doublerOnParam = params.getRawParameterValue ("doubler");
    takesParam = params.getRawParameterValue ("takes");
    timingParam = params.getRawParameterValue ("timing");
    timingJitterParam = params.getRawParameterValue ("timingJitter");
    timingDriftParam = params.getRawParameterValue ("timingDrift");
    pitchParam = params.getRawParameterValue ("pitch");
    pitchJitterParam = params.getRawParameterValue ("pitchJitter");
    wanderParam = params.getRawParameterValue ("wander");
    levelSpreadParam = params.getRawParameterValue ("levelSpread");
    toneSpreadParam = params.getRawParameterValue ("toneSpread");
    decorrParam = params.getRawParameterValue ("decorr");
    widthParam = params.getRawParameterValue ("width");
    copiesParam = params.getRawParameterValue ("copies");
    seedParam = params.getRawParameterValue ("seed");
}

juce::AudioProcessorValueTreeState::ParameterLayout TransposeProcessor::createParameters()
{
    using namespace juce;

    // IDs are saved in Ableton projects. Never rename them; add new ones instead.
    return {
        std::make_unique<AudioParameterInt> (ParameterID { "transpose", 1 }, "Transpose", -12, 12, 0,
                                             AudioParameterIntAttributes().withLabel ("st")),
        std::make_unique<AudioParameterInt> (ParameterID { "fine", 1 }, "Fine", -50, 50, 0,
                                             AudioParameterIntAttributes().withLabel ("cents")),
        std::make_unique<AudioParameterChoice> (ParameterID { "mode", 1 }, "Mode", StringArray { "Live", "Studio" }, live),
        std::make_unique<AudioParameterFloat> (ParameterID { "mix", 1 }, "Mix", NormalisableRange<float> (0.0f, 100.0f, 0.1f), 100.0f,
                                               AudioParameterFloatAttributes().withLabel ("%")),
        std::make_unique<AudioParameterFloat> (ParameterID { "output", 1 }, "Output", NormalisableRange<float> (-24.0f, 12.0f, 0.1f), 0.0f,
                                               AudioParameterFloatAttributes().withLabel ("dB")),

        // Doubler (PLAN 16.3). Ranges are wide on purpose.
        std::make_unique<AudioParameterBool> (ParameterID { "transposeOn", 2 }, "Transpose On", true),
        std::make_unique<AudioParameterBool> (ParameterID { "doubler", 2 }, "Doubler On", false),
        std::make_unique<AudioParameterChoice> (ParameterID { "takes", 2 }, "Takes", StringArray { "2 (double)", "3", "4 (quad, beta)" }, 0),
        std::make_unique<AudioParameterFloat> (ParameterID { "timing", 2 }, "Timing Spread",
                                               NormalisableRange<float> (0.0f, 40.0f, 0.1f, 0.43f), 8.0f,   // 8 ms in the middle
                                               AudioParameterFloatAttributes().withLabel ("ms")),
        percent ("timingJitter", "Timing Jitter", 60.0f),
        percent ("timingDrift", "Timing Drift", 30.0f),
        std::make_unique<AudioParameterFloat> (ParameterID { "pitch", 2 }, "Pitch Spread", NormalisableRange<float> (0.0f, 30.0f, 0.1f), 6.0f,
                                               AudioParameterFloatAttributes().withLabel ("cents")),
        percent ("pitchJitter", "Pitch Jitter", 60.0f),
        std::make_unique<AudioParameterFloat> (ParameterID { "wander", 2 }, "Pitch Wander", NormalisableRange<float> (0.0f, 10.0f, 0.1f), 1.0f,
                                               AudioParameterFloatAttributes().withLabel ("cents")),
        std::make_unique<AudioParameterFloat> (ParameterID { "levelSpread", 2 }, "Level Spread", NormalisableRange<float> (0.0f, 6.0f, 0.1f), 1.0f,
                                               AudioParameterFloatAttributes().withLabel ("dB")),
        percent ("toneSpread", "Tone Spread", 30.0f),
        percent ("decorr", "Decorrelation", 100.0f),
        percent ("width", "Width", 100.0f),
        std::make_unique<AudioParameterFloat> (ParameterID { "copies", 2 }, "Copies Level", NormalisableRange<float> (-24.0f, 6.0f, 0.1f), 0.0f,
                                               AudioParameterFloatAttributes().withLabel ("dB")),
        std::make_unique<AudioParameterInt> (ParameterID { "seed", 2 }, "New Takes", 1, 100, 1),
    };
}

std::unique_ptr<juce::AudioParameterFloat> TransposeProcessor::percent (const juce::String& id, const juce::String& name, float defaultValue)
{
    return std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { id, 2 }, name, juce::NormalisableRange<float> (0.0f, 100.0f, 0.1f),
                                                        defaultValue, juce::AudioParameterFloatAttributes().withLabel ("%"));
}

tp::DoublerParams TransposeProcessor::doublerParams() const
{
    tp::DoublerParams p;
    p.takes = 2 + static_cast<int> (takesParam->load());
    p.timingMs = timingParam->load();
    p.timingJitter = timingJitterParam->load() / 100.0f;
    p.timingDrift = timingDriftParam->load() / 100.0f;
    p.pitchCents = pitchParam->load();
    p.pitchJitter = pitchJitterParam->load() / 100.0f;
    p.wanderCents = wanderParam->load();
    p.levelDb = levelSpreadParam->load();
    p.tone = toneSpreadParam->load() / 100.0f;
    p.decorr = decorrParam->load() / 100.0f;
    p.width = widthParam->load() / 100.0f;
    p.copiesDb = copiesParam->load();
    p.seed = static_cast<uint32_t> (seedParam->load());
    return p;
}

tp::Engine& TransposeProcessor::engineFor (int mode)
{
    return mode == studio ? static_cast<tp::Engine&> (studioEngine) : static_cast<tp::Engine&> (liveEngine);
}

void TransposeProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    const int channels = getTotalNumOutputChannels();

    liveEngine.prepare (sampleRate, samplesPerBlock, channels);
    studioEngine.prepare (sampleRate, samplesPerBlock, channels);

    // room for the slowest engine
    dryDelay.prepare (channels, std::max (liveEngine.latencySamples(), studioEngine.latencySamples()));
    dryBuffer.setSize (channels, samplesPerBlock, false, false, true);

    wetAmount.reset (sampleRate, smoothingSeconds);
    outputGain.reset (sampleRate, smoothingSeconds);
    outputGain.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (outputParam->load()));

    doubler.prepare (sampleRate, samplesPerBlock, channels);
    doubler.setParams (doublerParams());
    doublerBypass.prepare (channels, doubler.latencySamples());
    doublerBypass.setDelay (doubler.latencySamples());
    doublerBuffer.setSize (2, samplesPerBlock, false, false, true);
    doublerAmount.reset (sampleRate, smoothingSeconds);
    doublerAmount.setCurrentAndTargetValue (doublerOnParam->load() > 0.5f && channels == 2 ? 1.0f : 0.0f);

    currentMode = static_cast<int> (modeParam->load());
    updateLatency();
}

void TransposeProcessor::releaseResources()
{
    liveEngine.reset();
    studioEngine.reset();
    dryDelay.reset();
    doubler.reset();
    doublerBypass.reset();
}

void TransposeProcessor::updateLatency()
{
    const int transposeLatency = engineFor (currentMode).latencySamples();
    dryDelay.setDelay (transposeLatency);

    const int latency = transposeLatency + doubler.latencySamples();
    if (latency != getLatencySamples())
        setLatencySamples (latency);
}

bool TransposeProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    // mono in -> mono out, or stereo in -> stereo out
    const auto out = layouts.getMainOutputChannelSet();

    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;

    return layouts.getMainInputChannelSet() == out;
}

void TransposeProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int numSamples = buffer.getNumSamples();
    const int channels = getTotalNumOutputChannels();

    for (auto ch = getTotalNumInputChannels(); ch < channels; ++ch)
        buffer.clear (ch, 0, numSamples);

    // A mode change swaps engines and changes the latency. It may click; it is not a playing control.
    const int mode = static_cast<int> (modeParam->load());
    if (mode != currentMode)
    {
        currentMode = mode;
        engineFor (currentMode).reset();
        updateLatency();
    }

    const int semitones = static_cast<int> (transposeParam->load());
    const int cents = static_cast<int> (fineParam->load());
    const double ratio = std::pow (2.0, (semitones + cents / 100.0) / 12.0);

    auto& engine = engineFor (currentMode);
    engine.setRatio (ratio);
    updateLatency(); // some engines need more delay for up-shifts

    // At 0 st / 0 cents the plugin outputs the dry signal, delayed by the same latency,
    // so switching to 0 does not move the track in time.
    const bool unshifted = semitones == 0 && cents == 0;
    const bool transposeOn = transposeOnParam->load() > 0.5f;
    wetAmount.setTargetValue (unshifted || ! transposeOn ? 0.0f : mixParam->load() / 100.0f);
    outputGain.setTargetValue (juce::Decibels::decibelsToGain (outputParam->load()));

    if (dryBuffer.getNumSamples() < numSamples)
        dryBuffer.setSize (channels, numSamples, false, false, true); // only if the host breaks its promise

    dryDelay.process (buffer.getArrayOfReadPointers(), dryBuffer.getArrayOfWritePointers(), numSamples);
    engine.process (buffer.getArrayOfReadPointers(), buffer.getArrayOfWritePointers(), numSamples);

    for (int i = 0; i < numSamples; ++i)
    {
        const float wet = wetAmount.getNextValue();
        const float gain = outputGain.getNextValue();

        for (int ch = 0; ch < channels; ++ch)
        {
            auto* out = buffer.getWritePointer (ch);
            const auto* dry = dryBuffer.getReadPointer (ch);
            out[i] = (wet * out[i] + (1.0f - wet) * dry[i]) * gain;
        }
    }

    // Doubler (PLAN 16), after the transpose section. It needs a stereo output; on a mono track it stays off.
    doubler.setParams (doublerParams());
    doublerAmount.setTargetValue (doublerOnParam->load() > 0.5f && channels == 2 ? 1.0f : 0.0f);

    if (doublerBuffer.getNumSamples() < numSamples)
        doublerBuffer.setSize (2, numSamples, false, false, true); // only if the host breaks its promise

    if (channels == 2)
        doubler.process (buffer.getArrayOfReadPointers(), doublerBuffer.getArrayOfWritePointers(), numSamples);
    doublerBypass.process (buffer.getArrayOfReadPointers(), buffer.getArrayOfWritePointers(), numSamples);

    if (channels != 2)
    {
        doublerAmount.skip (numSamples);
        return;
    }

    for (int i = 0; i < numSamples; ++i)
    {
        const float amount = doublerAmount.getNextValue();

        for (int ch = 0; ch < 2; ++ch)
        {
            auto* out = buffer.getWritePointer (ch);
            out[i] = amount * doublerBuffer.getSample (ch, i) + (1.0f - amount) * out[i];
        }
    }
}

void TransposeProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (auto xml = params.copyState().createXml())
        copyXmlToBinary (*xml, destData);
}

void TransposeProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (params.state.getType()))
            params.replaceState (juce::ValueTree::fromXml (*xml));
}

juce::AudioProcessorEditor* TransposeProcessor::createEditor()
{
    return new juce::GenericAudioProcessorEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new TransposeProcessor();
}
