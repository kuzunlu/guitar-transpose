#include "EnvelopeFilterSection.h"

namespace
{
constexpr double smoothingSeconds = 0.02;
constexpr int version = 9;   // parameters added in 0.6.0
constexpr int viewPiece = 128;

using juce::AudioParameterFloat;
using juce::NormalisableRange;

std::unique_ptr<AudioParameterFloat> number (const juce::String& id, const juce::String& name, float lo, float hi, float def,
                                             const juce::String& unit, float centre = 0.0f)
{
    NormalisableRange<float> range (lo, hi, unit == "Hz" && hi > 100.0f ? 1.0f : unit == "Hz" ? 0.01f : 0.1f);
    if (centre > lo && centre < hi)
        range.setSkewForCentre (centre);
    return std::make_unique<AudioParameterFloat> (juce::ParameterID { id, version }, name, range, def,
                                                  juce::AudioParameterFloatAttributes().withLabel (unit));
}

std::unique_ptr<juce::AudioParameterChoice> choice (const juce::String& id, const juce::String& name, const juce::StringArray& items, int def)
{
    return std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { id, version }, name, items, def);
}

std::unique_ptr<juce::AudioParameterBool> toggle (const juce::String& id, const juce::String& name, bool def, bool automatable = true)
{
    return std::make_unique<juce::AudioParameterBool> (juce::ParameterID { id, version }, name, def,
                                                       juce::AudioParameterBoolAttributes().withAutomatable (automatable));
}

juce::StringArray syncNames()
{
    juce::StringArray names;
    for (int i = 0; i < tp::lfo::syncCount; ++i)
        names.add (tp::lfo::syncName (i));
    return names;
}
} // namespace

void EnvelopeFilterSection::addParameters (juce::AudioProcessorValueTreeState::ParameterLayout& layout)
{
    // IDs are saved in Ableton projects. Never rename them; add new ones instead. New choices go at the end: saved
    // projects store the index.
    layout.add (toggle ("envFilterOn", "Envelope Filter On", false),
                choice ("efControl", "Envelope Filter Control", { "Envelope", "LFO", "Pedal" }, 0),
                choice ("efType", "Envelope Filter Type", { "Wah", "Low pass", "Band pass", "High pass", "Peak", "Notch" }, 1),
                choice ("efSlope", "Envelope Filter Slope", { "12 dB", "24 dB" }, 0),
                number ("efFrom", "Envelope Filter From", 20.0f, 10000.0f, 250.0f, "Hz", 800.0f),
                number ("efTo", "Envelope Filter To", 20.0f, 10000.0f, 2500.0f, "Hz", 800.0f),
                number ("efResonance", "Envelope Filter Resonance", 0.0f, 100.0f, 60.0f, "%"),
                number ("efDrive", "Envelope Filter Drive", 0.0f, 24.0f, 0.0f, "dB"),
                number ("efSens", "Envelope Filter Sensitivity", -24.0f, 24.0f, 0.0f, "dB"),
                number ("efAttack", "Envelope Filter Attack", 0.5f, 200.0f, 5.0f, "ms", 20.0f),
                number ("efRelease", "Envelope Filter Release", 10.0f, 2000.0f, 150.0f, "ms", 200.0f),
                choice ("efDirection", "Envelope Filter Direction", { "Up", "Down" }, 0),
                choice ("efLfoShape", "Envelope Filter LFO Shape", { "Sine", "Triangle", "Square", "Ramp up", "Ramp down", "Random" }, 0),
                number ("efLfoRate", "Envelope Filter LFO Rate", 0.05f, 20.0f, 1.0f, "Hz", 2.0f),
                choice ("efLfoSync", "Envelope Filter LFO Sync", syncNames(), 0),
                number ("efLfoPhase", "Envelope Filter LFO Phase", 0.0f, 360.0f, 0.0f, "deg"),
                number ("efStereo", "Envelope Filter Stereo Phase", 0.0f, 180.0f, 0.0f, "deg"),
                number ("efPedal", "Envelope Filter Pedal", 0.0f, 100.0f, 50.0f, "%"),
                number ("efMix", "Envelope Filter Mix", 0.0f, 100.0f, 100.0f, "%"),
                number ("efOutput", "Envelope Filter Output Level", -24.0f, 24.0f, 0.0f, "dB"),
                toggle ("efView", "Envelope Filter View", true, false),
                // added in 0.6.1; the default is the fixed rounding 0.6.0 had, so old projects sound the same
                std::make_unique<AudioParameterFloat> (juce::ParameterID { "efLfoSmooth", 10 }, "Envelope Filter LFO Smooth",
                                                       NormalisableRange<float> (0.0f, 100.0f, 0.1f), 15.0f,
                                                       juce::AudioParameterFloatAttributes().withLabel ("%")));
}

EnvelopeFilterSection::EnvelopeFilterSection (juce::AudioProcessorValueTreeState& s) : state (s)
{
    auto get = [this] (const juce::String& id) { return state.getRawParameterValue (id); };
    on = get ("envFilterOn");
    control = get ("efControl");
    type = get ("efType");
    slope = get ("efSlope");
    from = get ("efFrom");
    to = get ("efTo");
    resonance = get ("efResonance");
    drive = get ("efDrive");
    sensitivity = get ("efSens");
    attack = get ("efAttack");
    release = get ("efRelease");
    direction = get ("efDirection");
    lfoShape = get ("efLfoShape");
    lfoSmooth = get ("efLfoSmooth");
    lfoRate = get ("efLfoRate");
    lfoSync = get ("efLfoSync");
    lfoPhase = get ("efLfoPhase");
    stereo = get ("efStereo");
    pedal = get ("efPedal");
    mix = get ("efMix");
    output = get ("efOutput");
}

void EnvelopeFilterSection::prepare (double sampleRate, int maxBlockSize, int channels)
{
    fs = sampleRate;
    engine.setParams (currentParams());
    engine.prepare (sampleRate, juce::jlimit (1, 2, channels));
    dry.setSize (2, maxBlockSize, false, false, true);
    amount.reset (sampleRate, smoothingSeconds);
    amount.setCurrentAndTargetValue (0.0f);
    running = false;
    viewSampleRate = sampleRate;
}

void EnvelopeFilterSection::reset()
{
    engine.reset();
}

tp::EnvelopeFilterParams EnvelopeFilterSection::currentParams() const
{
    tp::EnvelopeFilterParams p;
    p.control = juce::jlimit (0, tp::EnvelopeFilterParams::controlCount - 1, (int) control->load());
    p.type = juce::jlimit (0, tp::EnvelopeFilterParams::typeCount - 1, (int) type->load());
    p.steep = slope->load() > 0.5f;
    p.fromHz = from->load();
    p.toHz = to->load();
    p.resonance = resonance->load() / 100.0f;
    p.driveDb = drive->load();
    p.sensitivityDb = sensitivity->load();
    p.attackMs = attack->load();
    p.releaseMs = release->load();
    p.down = direction->load() > 0.5f;
    p.lfoShape = juce::jlimit (0, tp::lfo::shapeCount - 1, (int) lfoShape->load());
    p.lfoSmooth = lfoSmooth->load() / 100.0f;
    p.lfoRateHz = lfoRate->load();
    p.lfoSyncBeats = tp::lfo::syncBeats ((int) lfoSync->load());
    p.lfoPhase = lfoPhase->load() / 360.0f;
    p.stereoPhase = stereo->load() / 360.0f;
    p.pedalPosition = pedal->load() / 100.0f;
    p.mix = mix->load() / 100.0f;
    p.outputDb = output->load();
    return p;
}

void EnvelopeFilterSection::process (juce::AudioBuffer<float>& buffer, int channels, int numSamples,
                                     const tp::EnvelopeFilterEngine::Transport& transport, bool bypassed)
{
    channels = juce::jlimit (1, 2, channels);
    const bool wantOn = isOn() && ! bypassed;
    if (wantOn && ! running)
    {
        engine.setParams (currentParams());
        engine.reset();   // on again: an empty filter, the pedal where it is now
        running = true;
    }
    amount.setTargetValue (wantOn ? 1.0f : 0.0f);
    if (! running)
        return;   // off: no CPU

    if (dry.getNumSamples() < numSamples)
        dry.setSize (2, numSamples, false, false, true);   // only if the host breaks its promise
    for (int ch = 0; ch < channels; ++ch)
        dry.copyFrom (ch, 0, buffer, ch, 0, numSamples);

    engine.setParams (currentParams());
    const bool view = viewWanted.load();
    auto t = transport;
    for (int start = 0; start < numSamples; start += viewPiece)
    {
        const int n = juce::jmin (viewPiece, numSamples - start);
        const float* in[2] = { buffer.getReadPointer (0, start), buffer.getReadPointer (channels > 1 ? 1 : 0, start) };
        float* out[2] = { buffer.getWritePointer (0, start), buffer.getWritePointer (channels > 1 ? 1 : 0, start) };
        engine.process (in, out, n, t);
        t.beats += n * (t.bpm > 0.0 ? t.bpm : 120.0) / 60.0 / fs;
        if (view)
        {
            Frame f;
            f.samples = n;
            float pin = 0.0f;
            for (int ch = 0; ch < channels; ++ch)
                pin = juce::jmax (pin, dry.getMagnitude (ch, start, n));
            f.input = juce::Decibels::gainToDecibels (pin, -200.0f);
            f.freqLeft = engine.frequencyNow (0);
            f.freqRight = engine.frequencyNow (1);
            f.envelope = engine.envelopeNow();
            const auto scope = frameFifo.write (1);   // a full FIFO drops frames: nobody is reading
            if (scope.blockSize1 > 0)
                frames[(size_t) scope.startIndex1] = f;
        }
    }

    if (amount.isSmoothing() || amount.getCurrentValue() < 1.0f)
        for (int i = 0; i < numSamples; ++i)
        {
            const float a = amount.getNextValue();
            for (int ch = 0; ch < channels; ++ch)
                buffer.setSample (ch, i, a * buffer.getSample (ch, i) + (1.0f - a) * dry.getSample (ch, i));
        }
    if (! wantOn && ! amount.isSmoothing())
        running = false;   // faded out: stop running next block
}
