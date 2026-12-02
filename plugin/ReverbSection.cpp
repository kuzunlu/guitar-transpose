#include "ReverbSection.h"

namespace
{
constexpr double smoothingSeconds = 0.02;
const juce::StringArray syncChoices { "Off", "1/4", "1/8", "1/16", "1/32" };
constexpr double syncBeats[] = { 0.0, 1.0, 0.5, 0.25, 0.125 };
constexpr float decayFreqs[] = { 100.0f, 250.0f, 600.0f, 1500.0f, 4000.0f, 10000.0f };
constexpr float postFreqs[] = { 80.0f, 250.0f, 800.0f, 2500.0f, 6000.0f, 12000.0f };
const juce::StringArray slopeChoices { "6", "12", "18", "24", "30", "36", "48", "72", "96" };
constexpr int slopes[] = { 6, 12, 18, 24, 30, 36, 48, 72, 96 };
const juce::StringArray pitchChoices { "-12", "-5", "+5", "+7", "+12", "+19", "+24" };
constexpr float pitches[] = { -12.0f, -5.0f, 5.0f, 7.0f, 12.0f, 19.0f, 24.0f };

using juce::AudioParameterFloat;
using juce::NormalisableRange;

std::unique_ptr<AudioParameterFloat> number (const juce::String& id, const juce::String& name, float lo, float hi, float def,
                                             const juce::String& unit, float centre = 0.0f, int version = 3)
{
    const float step = unit == "Hz" ? 1.0f : unit.isEmpty() ? 0.01f : 0.1f;   // what the value box shows
    NormalisableRange<float> range (lo, hi, step);
    if (centre > lo && centre < hi)
        range.setSkewForCentre (centre);
    return std::make_unique<AudioParameterFloat> (juce::ParameterID { id, version }, name, range, def,
                                                  juce::AudioParameterFloatAttributes().withLabel (unit));
}

std::unique_ptr<juce::AudioParameterChoice> choice (const juce::String& id, const juce::String& name, const juce::StringArray& items, int def,
                                                    int version = 3)
{
    return std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { id, version }, name, items, def);
}

std::unique_ptr<juce::AudioParameterBool> toggle (const juce::String& id, const juce::String& name, bool def, bool automatable = true,
                                                  int version = 3)
{
    return std::make_unique<juce::AudioParameterBool> (juce::ParameterID { id, version }, name, def,
                                                       juce::AudioParameterBoolAttributes().withAutomatable (automatable));
}
} // namespace

juce::String ReverbSection::decayId (int band, const char* field)
{
    return "rvDk" + juce::String (band + 1) + field;
}

juce::String ReverbSection::postId (int band, const char* field)
{
    return "rvEq" + juce::String (band + 1) + field;
}

void ReverbSection::addParameters (juce::AudioProcessorValueTreeState::ParameterLayout& layout)
{
    // IDs are saved in Ableton projects. Never rename them; add new ones instead.
    layout.add (toggle ("reverbOn", "Reverb On", false),
                // new styles go at the end: saved projects store the index
                choice ("rvStyle", "Reverb Style", { "Modern", "Vintage", "Plate", "Chamber", "Spring", "Shimmer" }, 0),
                number ("rvSpace", "Reverb Space", 0.0f, 100.0f, 50.0f, "%"),
                number ("rvDecay", "Reverb Decay Rate", 25.0f, 400.0f, 100.0f, "%", 100.0f),
                number ("rvPredelay", "Reverb Predelay", 0.0f, 500.0f, 0.0f, "ms", 60.0f),
                choice ("rvPredelaySync", "Reverb Predelay Sync", syncChoices, 0),
                number ("rvPredelayOffset", "Reverb Predelay Offset", 50.0f, 200.0f, 100.0f, "%", 100.0f),
                number ("rvCharacter", "Reverb Character", 0.0f, 100.0f, 20.0f, "%"),
                number ("rvThickness", "Reverb Thickness", 0.0f, 100.0f, 50.0f, "%"),
                number ("rvDistance", "Reverb Distance", 0.0f, 100.0f, 30.0f, "%"),
                number ("rvBrightness", "Reverb Brightness", 0.0f, 100.0f, 60.0f, "%"),
                number ("rvWidth", "Reverb Stereo Width", 0.0f, 200.0f, 100.0f, "%", 100.0f),
                number ("rvMix", "Reverb Mix", 0.0f, 100.0f, 25.0f, "%"),
                toggle ("rvLockMix", "Reverb Lock Mix", false, false),
                toggle ("rvView", "Reverb View", true, false),
                choice ("rvAnalyzer", "Reverb Analyzer", { "Post", "Pre+Post", "Off" }, 0),
                toggle ("rvFreeze", "Reverb Freeze", false),
                number ("rvDucking", "Reverb Ducking", 0.0f, 100.0f, 0.0f, "%"),
                toggle ("rvGate", "Reverb Auto Gate", false),
                number ("rvGateHold", "Reverb Gate Hold", 10.0f, 2000.0f, 300.0f, "ms", 300.0f),
                choice ("rvGateSync", "Reverb Gate Sync", syncChoices, 0),
                number ("rvInput", "Reverb Input Level", -24.0f, 24.0f, 0.0f, "dB"),
                number ("rvInputPan", "Reverb Input Pan", -100.0f, 100.0f, 0.0f, "%"),
                number ("rvOutput", "Reverb Output Level", -24.0f, 24.0f, 0.0f, "dB"),
                number ("rvOutputPan", "Reverb Output Pan", -100.0f, 100.0f, 0.0f, "%"),
                number ("rvShimmer", "Reverb Shimmer", 0.0f, 100.0f, 50.0f, "%", 0.0f, 4),
                choice ("rvShimmerPitch", "Reverb Shimmer Pitch", pitchChoices, 4, 4),
                toggle ("rvTrails", "Reverb Trails", false, false, 5));

    for (int b = 0; b < tp::ReverbParams::decayBands; ++b)
    {
        const juce::String n = "Reverb Decay EQ " + juce::String (b + 1) + " ";
        layout.add (toggle (decayId (b, "On"), n + "On", false),
                    choice (decayId (b, "Type"), n + "Type", { "Bell", "Low Shelf", "High Shelf", "Notch" }, b == 0 ? 1 : b == 5 ? 2 : 0),
                    number (decayId (b, "Freq"), n + "Frequency", 20.0f, 20000.0f, decayFreqs[b], "Hz", 1000.0f),
                    number (decayId (b, "Factor"), n + "Decay", 25.0f, 400.0f, 100.0f, "%", 100.0f),
                    number (decayId (b, "Q"), n + "Q", 0.1f, 10.0f, 1.0f, "", 1.0f),
                    toggle (decayId (b, "Byp"), n + "Bypass", false, true, 4));
    }
    for (int b = 0; b < tp::ReverbParams::postBands; ++b)
    {
        const juce::String n = "Reverb Post EQ " + juce::String (b + 1) + " ";
        layout.add (toggle (postId (b, "On"), n + "On", false),
                    choice (postId (b, "Type"), n + "Type", { "Bell", "Low Shelf", "High Shelf", "Low Cut", "High Cut" }, b == 0 ? 3 : b == 5 ? 4 : 0),
                    number (postId (b, "Freq"), n + "Frequency", 20.0f, 20000.0f, postFreqs[b], "Hz", 1000.0f),
                    number (postId (b, "Gain"), n + "Gain", -30.0f, 30.0f, 0.0f, "dB"),
                    number (postId (b, "Q"), n + "Q", 0.1f, 10.0f, 0.7071f, "", 1.0f),
                    choice (postId (b, "Slope"), n + "Slope", slopeChoices, 1),
                    choice (postId (b, "Place"), n + "Placement", { "Stereo", "Left", "Right", "Mid", "Side" }, 0),
                    toggle (postId (b, "Byp"), n + "Bypass", false, true, 4));
    }
}

ReverbSection::ReverbSection (juce::AudioProcessorValueTreeState& s) : state (s)
{
    auto get = [this] (const juce::String& id) { return state.getRawParameterValue (id); };
    on = get ("reverbOn");
    style = get ("rvStyle");
    space = get ("rvSpace");
    decay = get ("rvDecay");
    predelay = get ("rvPredelay");
    predelaySync = get ("rvPredelaySync");
    predelayOffset = get ("rvPredelayOffset");
    character = get ("rvCharacter");
    thickness = get ("rvThickness");
    distance = get ("rvDistance");
    brightness = get ("rvBrightness");
    width = get ("rvWidth");
    mix = get ("rvMix");
    freeze = get ("rvFreeze");
    ducking = get ("rvDucking");
    gate = get ("rvGate");
    gateHold = get ("rvGateHold");
    gateSync = get ("rvGateSync");
    inputDb = get ("rvInput");
    inputPan = get ("rvInputPan");
    outputDb = get ("rvOutput");
    outputPan = get ("rvOutputPan");
    shimmer = get ("rvShimmer");
    shimmerPitch = get ("rvShimmerPitch");
    trails = get ("rvTrails");
    for (int b = 0; b < tp::ReverbParams::decayBands; ++b)
        decayBands[(size_t) b] = { get (decayId (b, "On")), get (decayId (b, "Type")), get (decayId (b, "Freq")),
                                   get (decayId (b, "Factor")), get (decayId (b, "Q")), get (decayId (b, "Byp")) };
    for (int b = 0; b < tp::ReverbParams::postBands; ++b)
        postBands[(size_t) b] = { get (postId (b, "On")), get (postId (b, "Type")), get (postId (b, "Freq")), get (postId (b, "Gain")),
                                  get (postId (b, "Q")), get (postId (b, "Slope")), get (postId (b, "Place")), get (postId (b, "Byp")) };
}

void ReverbSection::prepare (double sampleRate, int maxBlockSize)
{
    engine.prepare (sampleRate, maxBlockSize);
    wet.setSize (2, maxBlockSize, false, false, true);
    input.setSize (2, maxBlockSize, false, false, true);
    fade.assign ((size_t) maxBlockSize, 0.0f);
    amount.reset (sampleRate, smoothingSeconds);
    amount.setCurrentAndTargetValue (0.0f);
    running = false;
    viewSampleRate = sampleRate;
}

void ReverbSection::reset()
{
    engine.reset();
}

ReverbSection::BandState ReverbSection::bandState (bool post, int band) const
{
    if (post)
        return { postBands[(size_t) band].on->load() > 0.5f, postBands[(size_t) band].byp->load() > 0.5f };
    return { decayBands[(size_t) band].on->load() > 0.5f, decayBands[(size_t) band].byp->load() > 0.5f };
}

tp::ReverbParams ReverbSection::currentParams (double bpm, bool modulated) const
{
    auto v = [this, modulated] (const std::atomic<float>* raw)
    {
        const float x = raw->load();
        return modulated && modulate ? modulate (raw, x) : x;
    };
    const double beatMs = 60000.0 / (bpm > 0.0 ? bpm : 120.0);
    auto synced = [beatMs, &v] (std::atomic<float>* sync, double ms, double scale)
    {
        const int i = juce::jlimit (0, 4, (int) v (sync));
        return i == 0 ? ms : syncBeats[i] * beatMs * scale;
    };

    tp::ReverbParams p;
    p.style = (int) v (style);
    p.space = v (space) / 100.0f;
    p.decayRate = v (decay) / 100.0f;
    p.predelayMs = (float) juce::jlimit (0.0, 500.0, synced (predelaySync, v (predelay), v (predelayOffset) / 100.0));
    p.character = v (character) / 100.0f;
    p.thickness = v (thickness) / 100.0f;
    p.distance = v (distance) / 100.0f;
    p.brightness = v (brightness) / 100.0f;
    p.width = v (width) / 100.0f;
    p.mix = v (mix) / 100.0f;
    p.freeze = v (freeze) > 0.5f;
    p.ducking = v (ducking) / 100.0f;
    p.gate = v (gate) > 0.5f;
    p.gateHoldMs = (float) synced (gateSync, v (gateHold), 1.0);
    p.inputDb = v (inputDb);
    p.inputPan = v (inputPan) / 100.0f;
    p.outputDb = v (outputDb);
    p.outputPan = v (outputPan) / 100.0f;
    p.shimmerAmount = v (shimmer) / 100.0f;
    p.shimmerPitch = pitches[juce::jlimit (0, 6, (int) v (shimmerPitch))];
    for (size_t b = 0; b < decayBands.size(); ++b)
    {
        const auto& d = decayBands[b];
        p.decayEq[b] = { v (d.on) > 0.5f && v (d.byp) < 0.5f, (int) v (d.type), v (d.freq), v (d.factor) / 100.0f,
                         v (d.q) };
    }
    for (size_t b = 0; b < postBands.size(); ++b)
    {
        const auto& e = postBands[b];
        p.postEq[b] = { v (e.on) > 0.5f && v (e.byp) < 0.5f, (int) v (e.type), v (e.freq), v (e.gain), v (e.q),
                        slopes[juce::jlimit (0, 8, (int) v (e.slope))], (int) v (e.place) };
    }
    return p;
}

void ReverbSection::process (juce::AudioBuffer<float>& buffer, int numSamples, double bpm, bool bypassed)
{
    lastBpm = bpm > 0.0 ? bpm : 120.0;
    const bool wantOn = isOn() && ! bypassed;
    const bool trailsOn = trails->load() > 0.5f;
    amount.setTargetValue (wantOn ? 1.0f : 0.0f);
    if (! running)
    {
        if (! wantOn)
            return;   // off: no CPU at all
        engine.reset();   // on again: an empty room
        running = true;
        quietSamples = 0;
    }

    if (wet.getNumSamples() < numSamples || (int) fade.size() < numSamples)
    {
        wet.setSize (2, numSamples, false, false, true); // only if the host breaks its promise
        input.setSize (2, numSamples, false, false, true);
        fade.resize ((size_t) numSamples);
    }

    // Without Trails the reverb's output fades out. With Trails only its input fades: the room rings on.
    for (int i = 0; i < numSamples; ++i)
        fade[(size_t) i] = amount.getNextValue();
    const float* const* in = buffer.getArrayOfReadPointers();
    if (trailsOn)
    {
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < numSamples; ++i)
                input.setSample (ch, i, buffer.getSample (ch, i) * fade[(size_t) i]);
        in = input.getArrayOfReadPointers();
    }

    engine.setParams (currentParams (bpm, true));
    engine.process (in, wet.getArrayOfWritePointers(), numSamples);

    const bool view = viewWanted.load();
    float mono[512], pre[512];
    int filled = 0;
    for (int i = 0; i < numSamples; ++i)
    {
        const float a = fade[(size_t) i];
        if (view)
            pre[filled] = 0.5f * (buffer.getSample (0, i) + buffer.getSample (1, i));
        for (int ch = 0; ch < 2; ++ch)
        {
            const float dry = buffer.getSample (ch, i);
            buffer.setSample (ch, i, trailsOn ? wet.getSample (ch, i) + (1.0f - a) * dry : a * wet.getSample (ch, i) + (1.0f - a) * dry);
        }
        if (view)
        {
            mono[filled] = 0.5f * (buffer.getSample (0, i) + buffer.getSample (1, i));
            if (++filled == 512 || i == numSamples - 1)
            {
                const auto scope = viewFifo.write (filled);   // a full FIFO drops samples: nobody is reading
                for (int k = 0; k < scope.blockSize1; ++k)
                {
                    viewSamples[(size_t) (scope.startIndex1 + k)] = mono[k];
                    viewInput[(size_t) (scope.startIndex1 + k)] = pre[k];
                }
                for (int k = 0; k < scope.blockSize2; ++k)
                {
                    viewSamples[(size_t) (scope.startIndex2 + k)] = mono[scope.blockSize1 + k];
                    viewInput[(size_t) (scope.startIndex2 + k)] = pre[scope.blockSize1 + k];
                }
                filled = 0;
            }
        }
    }

    if (! wantOn && ! amount.isSmoothing())
    {
        // faded out: stop running next block; with Trails only once the tail is silent (-100 dB for half a second)
        const float tail = juce::jmax (wet.getMagnitude (0, 0, numSamples), wet.getMagnitude (1, 0, numSamples));
        quietSamples = tail < 1e-5f ? quietSamples + numSamples : 0;
        if (! trailsOn || quietSamples > (int) (0.5 * viewSampleRate.load()))
            running = false;
    }
}
