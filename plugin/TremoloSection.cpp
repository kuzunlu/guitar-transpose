#include "TremoloSection.h"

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

void TremoloSection::addParameters (juce::AudioProcessorValueTreeState::ParameterLayout& layout)
{
    // IDs are saved in Ableton projects. Never rename them; add new ones instead. New choices go at the end: saved
    // projects store the index.
    const juce::StringArray shapes { "Sine", "Triangle", "Square", "Ramp up", "Ramp down", "Random" };
    layout.add (toggle ("tremOn", "Tremolo On", false),
                choice ("tmType", "Tremolo Type", { "Standard", "Optical", "Bias", "Harmonic", "Pan" }, 0),
                choice ("tmShape", "Tremolo Shape", shapes, 0),
                number ("tmRate", "Tremolo Rate", 0.1f, 20.0f, 5.0f, "Hz", 4.0f),
                choice ("tmSync", "Tremolo Sync", syncNames(), 0),
                number ("tmDepth", "Tremolo Depth", 0.0f, 100.0f, 50.0f, "%"),
                number ("tmSmooth", "Tremolo Smooth", 0.0f, 100.0f, 20.0f, "%"),
                number ("tmSymmetry", "Tremolo Symmetry", -100.0f, 100.0f, 0.0f, "%"),
                number ("tmPhase", "Tremolo Phase", 0.0f, 360.0f, 0.0f, "deg"),
                number ("tmStereo", "Tremolo Stereo Phase", 0.0f, 180.0f, 0.0f, "deg"),
                number ("tmCrossover", "Tremolo Crossover", 100.0f, 3000.0f, 700.0f, "Hz", 700.0f),
                choice ("tmSplit", "Tremolo Split", { "Vintage", "Clean" }, 0),
                number ("tmBalance", "Tremolo Balance", -100.0f, 100.0f, 0.0f, "%"),
                toggle ("tmRestart", "Tremolo Restart On Pick", false),
                number ("tmRise", "Tremolo Rise", 0.0f, 2000.0f, 0.0f, "ms", 300.0f),
                number ("tmSens", "Tremolo Sensitivity", -24.0f, 24.0f, 0.0f, "dB"),
                number ("tmEnvDepth", "Tremolo Dynamics To Depth", -100.0f, 100.0f, 0.0f, "%"),
                number ("tmEnvRate", "Tremolo Dynamics To Rate", -100.0f, 100.0f, 0.0f, "%"),
                number ("tmOutput", "Tremolo Output Level", -24.0f, 24.0f, 0.0f, "dB"),
                toggle ("tmView", "Tremolo View", true, false));
}

TremoloSection::TremoloSection (juce::AudioProcessorValueTreeState& s) : state (s)
{
    auto get = [this] (const juce::String& id) { return state.getRawParameterValue (id); };
    on = get ("tremOn");
    type = get ("tmType");
    shape = get ("tmShape");
    rate = get ("tmRate");
    sync = get ("tmSync");
    depth = get ("tmDepth");
    smooth = get ("tmSmooth");
    symmetry = get ("tmSymmetry");
    phase = get ("tmPhase");
    stereo = get ("tmStereo");
    crossover = get ("tmCrossover");
    split = get ("tmSplit");
    balance = get ("tmBalance");
    restart = get ("tmRestart");
    rise = get ("tmRise");
    sensitivity = get ("tmSens");
    envDepth = get ("tmEnvDepth");
    envRate = get ("tmEnvRate");
    output = get ("tmOutput");
}

void TremoloSection::prepare (double sampleRate, int maxBlockSize, int channels)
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

void TremoloSection::reset()
{
    engine.reset();
}

tp::TremoloParams TremoloSection::currentParams() const
{
    tp::TremoloParams p;
    p.type = juce::jlimit (0, tp::TremoloParams::typeCount - 1, (int) type->load());
    p.shape = juce::jlimit (0, tp::lfo::shapeCount - 1, (int) shape->load());
    p.rateHz = rate->load();
    p.syncBeats = tp::lfo::syncBeats ((int) sync->load());
    p.depth = depth->load() / 100.0f;
    p.smooth = smooth->load() / 100.0f;
    p.symmetry = symmetry->load() / 100.0f;
    p.phase = phase->load() / 360.0f;
    p.stereoPhase = stereo->load() / 360.0f;
    p.crossoverHz = crossover->load();
    p.vintageSplit = split->load() < 0.5f;
    p.balance = balance->load() / 100.0f;
    p.restartOnPick = restart->load() > 0.5f;
    p.riseMs = rise->load();
    p.sensitivityDb = sensitivity->load();
    p.envToDepth = envDepth->load() / 100.0f;
    p.envToRate = envRate->load() / 100.0f;
    p.outputDb = output->load();
    return p;
}

void TremoloSection::process (juce::AudioBuffer<float>& buffer, int channels, int numSamples, const tp::TremoloEngine::Transport& transport,
                              bool bypassed)
{
    channels = juce::jlimit (1, 2, channels);
    const bool wantOn = isOn() && ! bypassed;
    if (wantOn && ! running)
    {
        engine.setParams (currentParams());
        engine.reset();   // on again: the wave starts from its top
        running = true;
    }
    amount.setTargetValue (wantOn ? 1.0f : 0.0f);
    if (! running)
        return;   // off: no CPU

    if (dry.getNumSamples() < numSamples)
        dry.setSize (2, numSamples, false, false, true);   // only if the host breaks its promise
    for (int ch = 0; ch < channels; ++ch)
        dry.copyFrom (ch, 0, buffer, ch, 0, numSamples);

    // in short pieces, so the view sees the wave move even at 20 Hz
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
            float pin = 0.0f, pout = 0.0f;
            for (int ch = 0; ch < channels; ++ch)
            {
                pin = juce::jmax (pin, dry.getMagnitude (ch, start, n));
                pout = juce::jmax (pout, buffer.getMagnitude (ch, start, n));
            }
            f.input = juce::Decibels::gainToDecibels (pin, -200.0f);
            f.output = juce::Decibels::gainToDecibels (pout, -200.0f);
            f.gainLeft = engine.gainNow (0);
            f.gainRight = engine.gainNow (1);
            const double c = engine.cyclesNow();
            f.cycles = (float) (c - std::floor (c));
            f.pick = engine.pickInBlock();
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
