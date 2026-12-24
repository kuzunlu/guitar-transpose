#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
constexpr double smoothingSeconds = 0.02;
}

TransposeProcessor::TransposeProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)
                          .withInput ("Sidechain", juce::AudioChannelSet::stereo(), true)),   // the Compressor's External source
      params (*this, nullptr, "TransposeState", createParameters()),
      reverb (params),
      delay (params),
      compressor (params),
      envFilter (params),
      tremolo (params),
      fuzz (params)
{
    transposeParam = params.getRawParameterValue ("transpose");
    fineParam = params.getRawParameterValue ("fine");
    modeParam = params.getRawParameterValue ("mode");
    mixParam = params.getRawParameterValue ("mix");
    outputParam = params.getRawParameterValue ("output");
    transposeOnParam = params.getRawParameterValue ("transposeOn");
    toneMatchParam = params.getRawParameterValue ("toneMatch");
    pickupFreqParam = params.getRawParameterValue ("pickupFreq");
    pickupResParam = params.getRawParameterValue ("pickupRes");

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
    bypassValue = params.getRawParameterValue ("bypass");
    bypassParam = params.getParameter ("bypass");
    orderParam = params.getRawParameterValue ("fxOrder");
    limiterParam = params.getRawParameterValue ("safetyLimiter");
    reverb.modulate = [this] (const std::atomic<float>* raw, float value) { return delay.applyModulation (raw, value); };

    presetStore.onLoaded = [this] { undoHistory.snapshot(); };
    midi.onProgramChange = [this] (int number)
    {
        if (presetStore.programChangesEnabled())
            presetStore.loadProgram (number);
    };
    presetStore.loadStartup();   // the saved Default preset and the Lock Mix default, if the user made them
    undoHistory.clear();
}

juce::AudioProcessorValueTreeState::ParameterLayout TransposeProcessor::createParameters()
{
    using namespace juce;

    // IDs are saved in Ableton projects. Never rename them; add new ones instead.
    AudioProcessorValueTreeState::ParameterLayout layout {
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
        std::make_unique<AudioParameterBool> (ParameterID { "dbView", 3 }, "Doubler View", true,
                                              AudioParameterBoolAttributes().withAutomatable (false)),
        std::make_unique<AudioParameterBool> (ParameterID { "bypass", 4 }, "Bypass", false),
        std::make_unique<AudioParameterBool> (ParameterID { "safetyLimiter", 5 }, "Safety Limiter", true,
                                              AudioParameterBoolAttributes().withAutomatable (false)),

        // Tone match (PLAN 6): puts back the pickup's peak that the shift moved. Projects and presets saved before
        // it existed load with it at 0 (setStateInformation, Presets::load), so they keep their sound.
        std::make_unique<AudioParameterFloat> (ParameterID { "toneMatch", 6 }, "Tone Match", NormalisableRange<float> (0.0f, 100.0f, 0.1f), 100.0f,
                                               AudioParameterFloatAttributes().withLabel ("%")),
        std::make_unique<AudioParameterFloat> (ParameterID { "pickupFreq", 6 }, "Pickup Freq",
                                               NormalisableRange<float> (1000.0f, 9000.0f, 1.0f, 0.5f), 3500.0f,
                                               AudioParameterFloatAttributes().withLabel ("Hz")),
        std::make_unique<AudioParameterFloat> (ParameterID { "pickupRes", 6 }, "Pickup Resonance",
                                               NormalisableRange<float> (0.4f, 6.0f, 0.01f, 0.5f), 1.2f),
    };
    ReverbSection::addParameters (layout);
    DelaySection::addParameters (layout);
    CompressorSection::addParameters (layout);
    EnvelopeFilterSection::addParameters (layout);
    TremoloSection::addParameters (layout);
    FuzzSection::addParameters (layout);
    return layout;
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
    p.studio = static_cast<int> (modeParam->load()) == studio;   // Doubler only
    return p;
}

void TransposeProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    const int channels = getTotalNumOutputChannels();

    liveEngine.prepare (sampleRate, samplesPerBlock, channels);

    // room for the engine's up-shift latency (7 ms at every rate)
    dryDelay.prepare (channels, std::max (liveEngine.latencySamples(), (int) std::ceil (0.01 * sampleRate)));
    dryBuffer.setSize (channels, samplesPerBlock, false, false, true);
    transposeBuffer.setSize (channels, samplesPerBlock, false, false, true);

    wetAmount.reset (sampleRate, smoothingSeconds);
    wetAmount.setCurrentAndTargetValue (mixParam->load() / 100.0f);
    transposeAmount.reset (sampleRate, smoothingSeconds);
    transposeAmount.setCurrentAndTargetValue (0.0f);
    outputGain.reset (sampleRate, smoothingSeconds);
    outputGain.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (outputParam->load()));

    doubler.prepare (sampleRate, samplesPerBlock, channels);
    toneMatch.prepare (sampleRate, channels);
    learner.prepare (sampleRate);
    doubler.setParams (doublerParams());
    doublerBuffer.setSize (2, samplesPerBlock, false, false, true);
    doublerAmount.reset (sampleRate, smoothingSeconds);
    doublerAmount.setCurrentAndTargetValue (0.0f);
    stereoTrack = channels == 2;
    viewSampleRate = sampleRate;
    sumLL = sumRR = sumLR = 0.0;

    reverb.prepare (sampleRate, samplesPerBlock);
    delay.prepare (sampleRate, samplesPerBlock);
    compressor.prepare (sampleRate, samplesPerBlock, channels);
    envFilter.prepare (sampleRate, samplesPerBlock, channels);
    tremolo.prepare (sampleRate, samplesPerBlock, channels);
    fuzz.prepare (sampleRate, samplesPerBlock, channels);
    limiter.prepare (sampleRate);
    transposeRunning = doublerRunning = false;

    currentMode = static_cast<int> (modeParam->load());
    updateLatency();
}

void TransposeProcessor::releaseResources()
{
    liveEngine.reset();
    dryDelay.reset();
    doubler.reset();
    reverb.reset();
    delay.reset();
    compressor.reset();
    envFilter.reset();
    tremolo.reset();
    fuzz.reset();
}

bool TransposeProcessor::transposeWanted() const
{
    const bool unshifted = static_cast<int> (transposeParam->load()) == 0 && static_cast<int> (fineParam->load()) == 0;
    return transposeOnParam->load() > 0.5f && ! unshifted && bypassValue->load() < 0.5f;
}

bool TransposeProcessor::doublerWanted() const
{
    return doublerOnParam->load() > 0.5f && getTotalNumOutputChannels() == 2 && bypassValue->load() < 0.5f;
}

void TransposeProcessor::updateLatency()
{
    const int transposeLatency = liveEngine.latencySamples();
    dryDelay.setDelay (transposeLatency);

    compressor.updateLatency();   // applies Max lookahead and Oversampling
    const int latency = compressor.latencySamples (bypassValue->load() > 0.5f) + (transposeWanted() ? transposeLatency : 0)
                        + (doublerWanted() ? doubler.latencySamples() : 0);
    if (latency != getLatencySamples())
        setLatencySamples (latency);
}

bool TransposeProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    // mono in -> mono out, or stereo in -> stereo out
    const auto out = layouts.getMainOutputChannelSet();

    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;

    // the side chain: off, mono or stereo, whatever the track is
    if (layouts.inputBuses.size() > 1)
    {
        const auto sc = layouts.getChannelSet (true, 1);
        if (! sc.isDisabled() && sc != juce::AudioChannelSet::mono() && sc != juce::AudioChannelSet::stereo())
            return false;
    }

    return layouts.getMainInputChannelSet() == out;
}

void TransposeProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    juce::ScopedNoDenormals noDenormals;
    midi.process (midiMessages);

    const int numSamples = buffer.getNumSamples();
    const int channels = getTotalNumOutputChannels();

    // (the buffer also holds the side-chain input's channels, after the main ones)
    for (auto ch = getMainBusNumInputChannels(); ch < channels; ++ch)
        buffer.clear (ch, 0, numSamples);
    if (learner.listening())   // Learn (Tone match) listens to the guitar as it comes in, before the compressor
        learner.push (buffer.getArrayOfReadPointers(), getMainBusNumInputChannels(), numSamples);

    // The Mode switch picks the Doubler's engine and changes the latency. It may click; it is not a playing control.
    // (Transpose always uses its Live engine: the old Studio engine, Signalsmith, was out of tune on low notes. The
    // best-quality transpose is the Studio render tab.)
    const int mode = static_cast<int> (modeParam->load());
    if (mode != currentMode)
    {
        currentMode = mode;
        updateLatency();
    }

    const int semitones = static_cast<int> (transposeParam->load());
    const int cents = static_cast<int> (fineParam->load());
    const double ratio = std::pow (2.0, (semitones + cents / 100.0) / 12.0);

    auto& engine = liveEngine;
    engine.setRatio (ratio);
    doubler.setParams (doublerParams()); // before updateLatency: the doubler's latency follows the Mode too
    updateLatency(); // some engines need more delay for up-shifts

    DelaySection::Transport transport;
    if (auto* head = getPlayHead())
        if (auto position = head->getPosition())
        {
            transport.bpm = position->getBpm().orFallback (0.0);
            transport.beats = position->getPpqPosition().orFallback (0.0);
            transport.playing = position->getIsPlaying();
        }
    const bool bypassed = bypassValue->load() > 0.5f;   // every section fades out, as if switched off

    // Compressor (PLAN 19), first in the chain. It works on mono tracks too.
    peak (sectionLevels[levelCompressor].in, buffer, numSamples);
    {
        const bool sideChainOn = getBusCount (true) > 1 && getChannelCountOfBus (true, 1) > 0;
        const auto sideChain = sideChainOn ? getBusBuffer (buffer, true, 1) : juce::AudioBuffer<float>();
        compressor.process (buffer, channels, numSamples, sideChainOn ? &sideChain : nullptr,
                            { transport.bpm, transport.beats, transport.playing }, midiMessages, bypassed);
    }
    peak (sectionLevels[levelCompressor].out, buffer, numSamples);

    // Envelope filter (PLAN 21.2), after the Compressor. No latency; it works on mono tracks too.
    peak (sectionLevels[levelFilter].in, buffer, numSamples);
    envFilter.process (buffer, channels, numSamples, { transport.bpm, transport.beats, transport.playing }, bypassed);
    peak (sectionLevels[levelFilter].out, buffer, numSamples);
    peak (sectionLevels[levelTranspose].in, buffer, numSamples);

    // Off, or at 0 st / 0 cents, the plugin outputs the input undelayed: the section adds no latency then.
    // The engine only runs while it is wanted (no CPU when off). Switched on again, it starts empty and fades in
    // once its output is real, after its latency. The fade crossfades the undelayed input and the section's output
    // (the engine and Mix's dry part, delayed to stay in line with it), so switching never clicks.
    const bool transposeOn = transposeWanted();
    if (transposeOn && ! transposeRunning)
    {
        engine.reset();
        toneMatch.reset();
        transposeRunning = true;
        transposeWarmup = engine.latencySamples();
    }
    transposeAmount.setTargetValue (transposeOn && transposeWarmup <= 0 ? 1.0f : 0.0f);
    wetAmount.setTargetValue (mixParam->load() / 100.0f);
    outputGain.setTargetValue (juce::Decibels::decibelsToGain (outputParam->load()));

    if (dryBuffer.getNumSamples() < numSamples)
    {
        dryBuffer.setSize (channels, numSamples, false, false, true); // only if the host breaks its promise
        transposeBuffer.setSize (channels, numSamples, false, false, true);
    }

    dryDelay.process (buffer.getArrayOfReadPointers(), dryBuffer.getArrayOfWritePointers(), numSamples);
    if (transposeRunning)
    {
        engine.process (buffer.getArrayOfReadPointers(), transposeBuffer.getArrayOfWritePointers(), numSamples);
        toneMatch.setParams (ratio, toneMatchParam->load() / 100.0, pickupFreqParam->load(), pickupResParam->load());
        toneMatch.process (transposeBuffer.getArrayOfWritePointers(), numSamples);
        transposeWarmup -= numSamples;
    }

    for (int i = 0; i < numSamples; ++i)
    {
        const float wet = wetAmount.getNextValue();
        const float on = transposeAmount.getNextValue();
        const float gain = outputGain.getNextValue();

        for (int ch = 0; ch < channels; ++ch)
        {
            auto* out = buffer.getWritePointer (ch);
            if (on > 0.0f)   // not running: its buffers hold nothing to mix
            {
                // like the Delay: up to 50 % the dry stays whole and the shifted sound comes up; above, the dry fades out
                const float section = juce::jmin (1.0f, 2.0f * wet) * transposeBuffer.getSample (ch, i)
                                      + juce::jmin (1.0f, 2.0f * (1.0f - wet)) * dryBuffer.getSample (ch, i);
                out[i] = on * section + (1.0f - on) * out[i];
            }
            out[i] *= gain;
        }
    }

    if (transposeRunning && ! transposeOn && ! transposeAmount.isSmoothing())
        transposeRunning = false;   // faded out: stop running
    peak (sectionLevels[levelTranspose].out, buffer, numSamples);

    // Fuzz (PLAN 22), after Transpose: the pitch follower needs the clean guitar, and a real guitar in a lower tuning
    // goes into the pedal already tuned down. No latency; it works on mono tracks too.
    peak (sectionLevels[levelFuzz].in, buffer, numSamples);
    fuzz.process (buffer, channels, numSamples, bypassed);
    peak (sectionLevels[levelFuzz].out, buffer, numSamples);
    peak (sectionLevels[levelDoubler].in, buffer, numSamples);

    // Doubler (PLAN 16), after the transpose section. It needs a stereo output; on a mono track it stays off.
    // Like Transpose it only runs while wanted, fades in once its output is real, and off it adds no latency.
    const bool doublerOn = doublerWanted();
    if (doublerOn && ! doublerRunning)
    {
        doubler.reset();
        lastPickCount = 0;
        doublerRunning = true;
        doublerWarmup = doubler.latencySamples();
    }
    doublerAmount.setTargetValue (doublerOn && doublerWarmup <= 0 ? 1.0f : 0.0f);

    if (doublerBuffer.getNumSamples() < numSamples)
        doublerBuffer.setSize (2, numSamples, false, false, true); // only if the host breaks its promise

    if (doublerRunning)
    {
        doubler.process (buffer.getArrayOfReadPointers(), doublerBuffer.getArrayOfWritePointers(), numSamples);
        doublerWarmup -= numSamples;
    }

    if (channels != 2)
    {
        doublerAmount.skip (numSamples);
        peak (sectionLevels[levelDoubler].out, buffer, numSamples);
        if (limiterParam->load() > 0.5f && ! bypassed)
            limiterGain = juce::jmin (limiterGain.load(), limiter.process (buffer.getWritePointer (0), buffer.getWritePointer (0), numSamples));
        updateMeter (buffer, numSamples);
        return;
    }

    for (int i = 0; doublerRunning && i < numSamples; ++i) // not running: its buffer holds nothing to mix
    {
        const float amount = doublerAmount.getNextValue();

        for (int ch = 0; ch < 2; ++ch)
        {
            auto* out = buffer.getWritePointer (ch);
            out[i] = amount * doublerBuffer.getSample (ch, i) + (1.0f - amount) * out[i];
        }
    }
    if (doublerRunning && ! doublerOn && ! doublerAmount.isSmoothing())
        doublerRunning = false;   // faded out: stop running
    peak (sectionLevels[levelDoubler].out, buffer, numSamples);

    // Tremolo (PLAN 21.1), after the doubler and before the echoes, so the echoes repeat the pulsing. No latency.
    peak (sectionLevels[levelTremolo].in, buffer, numSamples);
    tremolo.process (buffer, channels, numSamples, { transport.bpm, transport.beats, transport.playing }, bypassed);
    peak (sectionLevels[levelTremolo].out, buffer, numSamples);

    // Delay (PLAN 18) and Reverb (PLAN 17), after the doubler, in the order the switch sets.
    auto runDelay = [&]
    {
        peak (sectionLevels[levelDelay].in, buffer, numSamples);
        delay.process (buffer, numSamples, transport, midiMessages, bypassed);
        peak (sectionLevels[levelDelay].out, buffer, numSamples);
    };
    auto runReverb = [&]
    {
        peak (sectionLevels[levelReverb].in, buffer, numSamples);
        reverb.process (buffer, numSamples, transport.bpm, bypassed);
        peak (sectionLevels[levelReverb].out, buffer, numSamples);
    };
    if (orderParam->load() < 0.5f)
    {
        runDelay();
        runReverb();
    }
    else
    {
        runReverb();
        runDelay();
    }

    // last: nothing above -0.3 dBFS reaches the speakers (high feedback, self-oscillating filters)
    if (limiterParam->load() > 0.5f && ! bypassed)
        limiterGain = juce::jmin (limiterGain.load(), limiter.process (buffer.getWritePointer (0), buffer.getWritePointer (1), numSamples));

    pushViewFrame (buffer, numSamples);
    updateMeter (buffer, numSamples);
}

void TransposeProcessor::peak (std::atomic<float>& to, const juce::AudioBuffer<float>& b, int numSamples) const
{
    float m = 0.0f;
    for (int ch = 0; ch < getMainBusNumOutputChannels() && ch < 2; ++ch)
        m = juce::jmax (m, b.getMagnitude (ch, 0, numSamples));
    if (m > to.load())
        to = m;
}

// How long the plugin keeps sounding after the input stops: hosts use it when they render or stop a silent track.
double TransposeProcessor::getTailLengthSeconds() const
{
    constexpr double longest = 60.0;   // freeze and feedback of 100 % or more ring forever: report a minute
    double tail = 0.0;
    if (reverb.isOn())
    {
        const auto p = reverb.currentParams (reverb.lastBpm.load());
        if (p.freeze)
            return longest;
        double decay = 0.0;
        for (double f : { 63.0, 125.0, 250.0, 500.0, 1000.0, 2000.0, 4000.0, 8000.0 })
            decay = juce::jmax (decay, tp::ReverbEngine::targetDecay (p, f));
        tail += decay + p.predelayMs / 1000.0 + tp::ReverbEngine::swellSeconds (p);
    }
    if (delay.isOn())
    {
        const auto p = delay.currentParams (delay.lastBpm.load());
        if (p.freeze || p.feedback >= 0.999f)
            return longest;
        const double time = juce::jmax (p.timeMs, p.time2Ms) / 1000.0 * 1.34;   // groove can stretch a time by a third
        const double repeats = p.feedback > 0.001f ? std::log (0.001) / std::log ((double) p.feedback) : 0.0;   // to -60 dB
        tail += time * (repeats + 1.0);
    }
    return juce::jmin (tail, longest);
}

void TransposeProcessor::updateMeter (const juce::AudioBuffer<float>& out, int numSamples)
{
    for (int ch = 0; ch < 2; ++ch)
    {
        const float peak = out.getMagnitude (juce::jmin (ch, getMainBusNumOutputChannels() - 1), 0, numSamples);
        auto& p = outputPeak[(size_t) ch];
        if (peak > p.load())
            p = peak;
    }
}

void TransposeProcessor::pushViewFrame (const juce::AudioBuffer<float>& out, int numSamples)
{
    if (numSamples <= 0 || ! doublerViewWanted.load())
        return;   // nobody looks: no measuring

    const auto* l = out.getReadPointer (0);
    const auto* r = out.getReadPointer (1);
    double ll = 0.0, rr = 0.0, lr = 0.0;
    for (int i = 0; i < numSamples; ++i)
    {
        ll += (double) l[i] * l[i];
        rr += (double) r[i] * r[i];
        lr += (double) l[i] * r[i];
    }
    const double a = 1.0 - std::exp (-numSamples / (0.3 * getSampleRate()));
    sumLL += a * (ll / numSamples - sumLL);
    sumRR += a * (rr / numSamples - sumRR);
    sumLR += a * (lr / numSamples - sumLR);
    if (sumLL + sumRR > 1e-9)
    {
        correlation = (float) (sumLR / std::sqrt (sumLL * sumRR + 1e-20));
        monoSumDb = (float) (10.0 * std::log10 (std::max (sumLL + sumRR + 2.0 * sumLR, 1e-20) / (2.0 * (sumLL + sumRR))));
    }

    ViewFrame f;
    f.samples = numSamples;
    const bool on = doublerAmount.getCurrentValue() > 0.0f;
    f.pick = on && doubler.pickCount() != lastPickCount;
    lastPickCount = doubler.pickCount();
    for (int t = 0; t < tp::DoublerEngine::maxTakes; ++t)
    {
        f.peak[(size_t) t] = on ? doubler.takePeak (t) : 0.0f;
        f.lateMs[(size_t) t] = (float) (doubler.takeLate (t) * 1000.0 / getSampleRate());
        f.cents[(size_t) t] = (float) doubler.takeCents (t);
    }

    const auto scope = viewFifo.write (1);
    if (scope.blockSize1 > 0)
        viewFrames[(size_t) scope.startIndex1] = f;
}

// The project keeps the settings and, beside them, the MIDI Learn links (not part of presets or Undo).
void TransposeProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto tree = params.copyState();
    tree.appendChild (midi.toTree(), nullptr);
    if (auto xml = tree.createXml())
        copyXmlToBinary (*xml, destData);
}

void TransposeProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (params.state.getType()))
        {
            auto tree = juce::ValueTree::fromXml (*xml);
            const auto links = tree.getChildWithName ("MIDI");
            midi.fromTree (links);
            tree.removeChild (links, nullptr);
            if (! tree.getChildWithProperty ("id", "toneMatch").isValid())   // saved before Tone match: keep its sound
            {
                juce::ValueTree off ("PARAM");
                off.setProperty ("id", "toneMatch", nullptr).setProperty ("value", 0.0f, nullptr);
                tree.appendChild (off, nullptr);
            }
            if (! tree.getChildWithProperty ("id", "cpFloor").isValid())   // saved before the Compressor's Floor
            {
                juce::ValueTree off ("PARAM");
                off.setProperty ("id", "cpFloor", nullptr).setProperty ("value", -100.0f, nullptr);
                tree.appendChild (off, nullptr);
            }
            outeq::upgradeState (tree);   // the Reverb's Post EQ became its EQ (0.5.2)
            params.replaceState (tree);
            undoHistory.clear();
        }
}

juce::AudioProcessorEditor* TransposeProcessor::createEditor()
{
    return new GuitarToolsEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new TransposeProcessor();
}
