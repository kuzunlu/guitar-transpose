#include "FuzzSection.h"

namespace
{
constexpr double smoothingSeconds = 0.02;
constexpr int version = 12;   // parameters added in 0.7.0
constexpr int viewPiece = 64;

using juce::AudioParameterFloat;
using juce::NormalisableRange;

std::unique_ptr<AudioParameterFloat> number (const juce::String& id, const juce::String& name, float lo, float hi, float def,
                                             const juce::String& unit, float centre = 0.0f)
{
    NormalisableRange<float> range (lo, hi, unit == "Hz" ? 1.0f : 0.1f);
    if (centre > lo && centre < hi)
        range.setSkewForCentre (centre);
    return std::make_unique<AudioParameterFloat> (juce::ParameterID { id, version }, name, range, def,
                                                  juce::AudioParameterFloatAttributes().withLabel (unit));
}

std::unique_ptr<juce::AudioParameterBool> toggle (const juce::String& id, const juce::String& name, bool def, bool automatable = true)
{
    return std::make_unique<juce::AudioParameterBool> (juce::ParameterID { id, version }, name, def,
                                                       juce::AudioParameterBoolAttributes().withAutomatable (automatable));
}
} // namespace

void FuzzSection::addParameters (juce::AudioProcessorValueTreeState::ParameterLayout& layout)
{
    // IDs are saved in Ableton projects. Never rename them; add new ones instead. New choices go at the end: saved
    // projects store the index.
    layout.add (toggle ("fuzzOn", "Fuzz On", false),
                std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { "fzVoice", version }, "Fuzz Voice",
                                                              juce::StringArray { "Velvet", "Wool", "Rasp", "Octave" }, 0),
                number ("fzFuzz", "Fuzz Amount", 0.0f, 100.0f, 60.0f, "%"),
                number ("fzWarmth", "Fuzz Warmth", 0.0f, 100.0f, 45.0f, "%"),
                number ("fzBloom", "Fuzz Bloom", 0.0f, 100.0f, 30.0f, "%"),
                number ("fzBloomTime", "Fuzz Bloom Time", 50.0f, 3000.0f, 700.0f, "ms", 600.0f),
                number ("fzTouch", "Fuzz Touch", 0.0f, 100.0f, 30.0f, "%"),
                number ("fzStarve", "Fuzz Starve", 0.0f, 100.0f, 0.0f, "%"),
                number ("fzClarity", "Fuzz Clarity", 0.0f, 100.0f, 40.0f, "%"),
                number ("fzTight", "Fuzz Tight", 20.0f, 500.0f, 60.0f, "Hz", 100.0f),
                number ("fzBody", "Fuzz Body", 0.0f, 100.0f, 20.0f, "%"),
                number ("fzLoad", "Fuzz Pickup Load", 0.0f, 100.0f, 30.0f, "%"),
                number ("fzTone", "Fuzz Tone", 500.0f, 12000.0f, 4500.0f, "Hz", 3000.0f),
                number ("fzMids", "Fuzz Mids", -12.0f, 12.0f, 0.0f, "dB"),
                toggle ("fzSpeaker", "Fuzz Speaker", true),
                number ("fzInput", "Fuzz Input Level", -24.0f, 24.0f, 0.0f, "dB"),
                number ("fzGate", "Fuzz Gate", -100.0f, -20.0f, -60.0f, "dB"),
                number ("fzMix", "Fuzz Mix", 0.0f, 100.0f, 100.0f, "%"),
                number ("fzOutput", "Fuzz Output Level", -24.0f, 24.0f, 0.0f, "dB"),
                toggle ("fzView", "Fuzz View", true, false));
}

FuzzSection::FuzzSection (juce::AudioProcessorValueTreeState& s) : state (s)
{
    auto get = [this] (const juce::String& id) { return state.getRawParameterValue (id); };
    on = get ("fuzzOn");
    voice = get ("fzVoice");
    fuzz = get ("fzFuzz");
    warmth = get ("fzWarmth");
    bloom = get ("fzBloom");
    bloomTime = get ("fzBloomTime");
    touch = get ("fzTouch");
    starve = get ("fzStarve");
    clarity = get ("fzClarity");
    tight = get ("fzTight");
    body = get ("fzBody");
    load = get ("fzLoad");
    tone = get ("fzTone");
    mids = get ("fzMids");
    speaker = get ("fzSpeaker");
    input = get ("fzInput");
    gate = get ("fzGate");
    mix = get ("fzMix");
    output = get ("fzOutput");
}

void FuzzSection::prepare (double sampleRate, int maxBlockSize, int channels)
{
    engine.setParams (currentParams());
    engine.prepare (sampleRate, juce::jlimit (1, 2, channels));
    dry.setSize (2, maxBlockSize, false, false, true);
    amount.reset (sampleRate, smoothingSeconds);
    amount.setCurrentAndTargetValue (0.0f);
    running = false;
    viewSampleRate = sampleRate;
}

void FuzzSection::reset()
{
    engine.reset();
}

tp::FuzzParams FuzzSection::currentParams() const
{
    tp::FuzzParams p;
    p.voice = juce::jlimit (0, tp::FuzzParams::voiceCount - 1, (int) voice->load());
    p.fuzz = fuzz->load() / 100.0f;
    p.warmth = warmth->load() / 100.0f;
    p.bloom = bloom->load() / 100.0f;
    p.bloomMs = bloomTime->load();
    p.touch = touch->load() / 100.0f;
    p.starve = starve->load() / 100.0f;
    p.clarity = clarity->load() / 100.0f;
    p.tightHz = tight->load();
    p.body = body->load() / 100.0f;
    p.load = load->load() / 100.0f;
    p.toneHz = tone->load();
    p.midsDb = mids->load();
    p.speaker = speaker->load() > 0.5f;
    p.inputDb = input->load();
    p.gateDb = gate->load();
    p.mix = mix->load() / 100.0f;
    p.outputDb = output->load();
    return p;
}

void FuzzSection::process (juce::AudioBuffer<float>& buffer, int channels, int numSamples, bool bypassed)
{
    channels = juce::jlimit (1, 2, channels);
    const bool wantOn = isOn() && ! bypassed;
    if (wantOn && ! running)
    {
        engine.setParams (currentParams());
        engine.reset();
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
    for (int start = 0; start < numSamples; start += viewPiece)
    {
        const int n = juce::jmin (viewPiece, numSamples - start);
        const float* in[2] = { dry.getReadPointer (0, start), dry.getReadPointer (channels > 1 ? 1 : 0, start) };
        float* out[2] = { buffer.getWritePointer (0, start), buffer.getWritePointer (channels > 1 ? 1 : 0, start) };
        engine.process (in, out, n);
        if (! view)
            continue;
        const auto scope = frameFifo.write (1);   // a full FIFO drops frames: nobody is reading
        if (scope.blockSize1 <= 0)
            continue;
        auto& f = frames[(size_t) scope.startIndex1];
        f.samples = n;
        float pin = 0.0f, pout = 0.0f;
        for (int ch = 0; ch < channels; ++ch)
        {
            pin = juce::jmax (pin, dry.getMagnitude (ch, start, n));
            pout = juce::jmax (pout, buffer.getMagnitude (ch, start, n));
        }
        f.input = juce::Decibels::gainToDecibels (pin, -200.0f);
        f.output = juce::Decibels::gainToDecibels (pout, -200.0f);
        f.warmth = engine.warmthNow();
        f.gate = engine.gateNow();
        for (int i = 0; i < n; ++i)
        {
            f.in[(size_t) i] = in[0][i];
            f.out[(size_t) i] = out[0][i];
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
