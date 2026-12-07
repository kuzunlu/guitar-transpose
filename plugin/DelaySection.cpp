#include "DelaySection.h"

namespace
{
constexpr double smoothingSeconds = 0.02;
constexpr int controlBlock = 16;   // samples per modulation step
constexpr int version = 5;         // parameters added in 0.3.0
const juce::Identifier modType { "DelayMod" };

const juce::StringArray noteTypes { "Straight", "Dotted", "Triplet" };
constexpr double noteFactor[] = { 1.0, 1.5, 2.0 / 3.0 };
const juce::StringArray slopeNames { "6", "12", "24", "48" };
constexpr int slopeValues[] = { 6, 12, 24, 48 };
const juce::StringArray lfoSyncNames { "Free", "16 bars", "8 bars", "4 bars", "2 bars", "1 bar", "1/2", "1/4", "1/8", "1/16", "1/32", "1/64" };
constexpr double lfoSyncBeats[] = { 0.0, 64.0, 32.0, 16.0, 8.0, 4.0, 2.0, 1.0, 0.5, 0.25, 0.125, 0.0625 };
constexpr float filterFreqs[] = { 100.0f, 300.0f, 800.0f, 2000.0f, 5000.0f, 10000.0f };

using juce::AudioParameterFloat;
using juce::NormalisableRange;

std::unique_ptr<AudioParameterFloat> number (const juce::String& id, const juce::String& name, float lo, float hi, float def,
                                             const juce::String& unit, float centre = 0.0f, float step = -1.0f)
{
    if (step < 0.0f)
        step = unit == "Hz" ? 1.0f : unit.isEmpty() ? 0.01f : 0.1f;   // what the value box shows
    NormalisableRange<float> range (lo, hi, step);
    if (centre > lo && centre < hi)
        range.setSkewForCentre (centre);
    return std::make_unique<AudioParameterFloat> (juce::ParameterID { id, version }, name, range, def,
                                                  juce::AudioParameterFloatAttributes().withLabel (unit));
}

std::unique_ptr<juce::AudioParameterChoice> choice (const juce::String& id, const juce::String& name, const juce::StringArray& items, int def,
                                                    bool automatable = true)
{
    return std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { id, version }, name, items, def,
                                                         juce::AudioParameterChoiceAttributes().withAutomatable (automatable));
}

std::unique_ptr<juce::AudioParameterBool> toggle (const juce::String& id, const juce::String& name, bool def, bool automatable = true)
{
    return std::make_unique<juce::AudioParameterBool> (juce::ParameterID { id, version }, name, def,
                                                       juce::AudioParameterBoolAttributes().withAutomatable (automatable));
}

juce::String sid (const char* prefix, int i, const char* field)
{
    return juce::String (prefix) + juce::String (i + 1) + field;
}

juce::String stepKey (char kind, int lfo, int step)
{
    return "l" + juce::String (lfo) + juce::String::charToString (kind) + juce::String (step);
}
} // namespace

const juce::StringArray& DelaySection::syncNames()
{
    static const juce::StringArray names { "Off", "1/64", "1/32", "1/16", "1/8", "1/4", "1/2", "1/1", "2/1" };
    return names;
}

double DelaySection::syncBeats (int index)
{
    constexpr double beats[] = { 0.0, 0.0625, 0.125, 0.25, 0.5, 1.0, 2.0, 4.0, 8.0 };
    return beats[juce::jlimit (0, 8, index)];
}

juce::String DelaySection::tapId (int tap, const char* field)
{
    return sid ("dlTap", tap, field);
}

juce::String DelaySection::filterId (int band, const char* field)
{
    return sid ("dlFlt", band, field);
}

void DelaySection::addParameters (juce::AudioProcessorValueTreeState::ParameterLayout& layout)
{
    // IDs are saved in Ableton projects. Never rename them; add new ones instead (new choices go at the end).
    const auto& style = tp::DelayEngine::style (2);   // the parameters start as Studio Tape
    juce::StringArray styleNames;
    for (int i = 0; i < tp::DelayEngine::styleCount; ++i)
        styleNames.add (tp::DelayEngine::style (i).name);
    juce::StringArray lengths;
    for (int b = 1; b <= 8; ++b)
        lengths.add (juce::String (b) + (b == 1 ? " beat" : " beats"));

    layout.add (toggle ("delayOn", "Delay On", false),
                choice ("fxOrder", "Effects Order", { "Delay, then Reverb", "Reverb, then Delay" }, 0),
                choice ("dlMode", "Delay Mode", { "Single", "Dual", "Ping-Pong", "Rhythm" }, 0),
                choice ("dlChannels", "Delay Channels", { "Left/Right", "Mid/Side" }, 0),
                number ("dlTime", "Delay Time", 1.0f, 4000.0f, 375.0f, "ms", 300.0f),
                choice ("dlSync", "Delay Sync", syncNames(), 0),
                choice ("dlNote", "Delay Note", noteTypes, 0),
                number ("dlSyncOffset", "Delay Sync Offset", 50.0f, 200.0f, 100.0f, "%", 100.0f),
                number ("dlTime2", "Delay Time 2", 1.0f, 4000.0f, 375.0f, "ms", 300.0f),
                choice ("dlSync2", "Delay Sync 2", syncNames(), 0),
                choice ("dlNote2", "Delay Note 2", noteTypes, 0),
                toggle ("dlLink", "Delay Link Times", true),
                number ("dlLROffset", "Delay L/R Offset", -50.0f, 50.0f, 0.0f, "ms"),
                choice ("dlTimeChange", "Delay Time Change", { "Tape", "Fade" }, 0),
                number ("dlGlide", "Delay Glide", 1.0f, 2000.0f, 200.0f, "ms", 200.0f),
                toggle ("dlStartRight", "Delay Ping-Pong Start Right", false),
                choice ("dlLength", "Delay Pattern Length", lengths, 1),
                choice ("dlGrid", "Delay Rhythm Grid", { "1/4", "1/8", "1/16", "1/32", "1/64" }, 2, false),
                number ("dlFeedback", "Delay Feedback", 0.0f, 100.0f, 40.0f, "%"),
                number ("dlCross", "Delay Cross Feedback", 0.0f, 100.0f, 0.0f, "%"),
                number ("dlFbBalance", "Delay Feedback Balance", -100.0f, 100.0f, 0.0f, "%"),
                toggle ("dlInvertL", "Delay Invert Left", false),
                toggle ("dlInvertR", "Delay Invert Right", false),
                number ("dlGroove", "Delay Groove", -100.0f, 100.0f, 0.0f, "%"),
                number ("dlFeel", "Delay Feel", -50.0f, 50.0f, 0.0f, "ms"),
                number ("dlAccent", "Delay Accent", -100.0f, 100.0f, 0.0f, "%"),
                toggle ("dlPrime", "Delay Prime Numbers", false),
                toggle ("dlFreeze", "Delay Freeze", false),
                toggle ("dlReverse", "Delay Reverse", false),
                toggle ("dlMainOn", "Delay Main Tap On", true),
                number ("dlMainLevel", "Delay Main Tap Level", -60.0f, 6.0f, 0.0f, "dB", -12.0f),
                number ("dlMainPan", "Delay Main Tap Pan", -100.0f, 100.0f, 0.0f, "%"),
                choice ("dlShape", "Delay Tap Shape", { "Off", "Decay", "Rise", "Swell", "Dip", "Cluster" }, 0),
                number ("dlShapeAmount", "Delay Tap Shape Amount", 0.0f, 100.0f, 100.0f, "%"),
                number ("dlWarp", "Delay Tap Warp", -100.0f, 100.0f, 0.0f, "%"),
                choice ("dlStyle", "Delay Style", styleNames, 2, false),
                choice ("dlSatType", "Delay Saturation Type",
                        { "Clean", "Tape", "Warm", "Pump", "Dirt", "Hard Limit", "Soft Limit", "Warm Limit", "Bright Limit" }, style.saturation),
                number ("dlLoopSat", "Delay Loop Saturation", 0.0f, 100.0f, 100.0f * style.loopSaturation, "%"),
                number ("dlOutSat", "Delay Output Saturation", 0.0f, 100.0f, 100.0f * style.outSaturation, "%"),
                number ("dlDrive", "Delay Drive", -12.0f, 24.0f, 0.0f, "dB"),
                choice ("dlOversampling", "Delay Oversampling", { "Off", "2x", "4x", "8x" }, 1),
                number ("dlLowCut", "Delay Low Cut", 20.0f, 2000.0f, style.lowCutHz, "Hz", 200.0f),
                number ("dlHighCut", "Delay High Cut", 1000.0f, 20000.0f, style.highCutHz, "Hz", 6000.0f),
                number ("dlLowFreq", "Delay Tone Low Frequency", 20.0f, 1000.0f, style.toneLow.freq, "Hz", 150.0f),
                number ("dlLowGain", "Delay Tone Low Gain", -12.0f, 12.0f, style.toneLow.gainDb, "dB"),
                number ("dlLowDecay", "Delay Tone Low Decay", -6.0f, 6.0f, style.toneLow.decayDb, "dB"),
                number ("dlMidFreq", "Delay Tone Mid Frequency", 200.0f, 8000.0f, style.toneMid.freq, "Hz", 1000.0f),
                number ("dlMidGain", "Delay Tone Mid Gain", -12.0f, 12.0f, style.toneMid.gainDb, "dB"),
                number ("dlMidDecay", "Delay Tone Mid Decay", -6.0f, 6.0f, style.toneMid.decayDb, "dB"),
                number ("dlMidQ", "Delay Tone Mid Q", 0.1f, 10.0f, style.toneMid.q, "", 1.0f),
                number ("dlHighFreq", "Delay Tone High Frequency", 1000.0f, 20000.0f, style.toneHigh.freq, "Hz", 5000.0f),
                number ("dlHighGain", "Delay Tone High Gain", -12.0f, 12.0f, style.toneHigh.gainDb, "dB"),
                number ("dlHighDecay", "Delay Tone High Decay", -6.0f, 6.0f, style.toneHigh.decayDb, "dB"),
                number ("dlWobble", "Delay Wobble", 0.0f, 100.0f, 100.0f * style.wobbleDepth, "%"),
                number ("dlWobbleRate", "Delay Wobble Rate", 0.05f, 20.0f, style.wobbleRateHz, "Hz", 1.0f, 0.01f),
                choice ("dlWobbleShape", "Delay Wobble Shape", { "Triangle", "Sine", "Square", "Random Walk", "Random Step" }, style.wobbleShape),
                number ("dlWobbleSpread", "Delay Wobble Spread", -100.0f, 100.0f, 100.0f * style.wobbleSpread, "%"),
                toggle ("dlWobbleLoop", "Delay Wobble On Feedback", style.wobbleLoop),
                toggle ("dlWobbleOut", "Delay Wobble On Output", style.wobbleOut),
                number ("dlFlutter", "Delay Flutter", 0.0f, 100.0f, 100.0f * style.flutter, "%"),
                number ("dlDiffusion", "Delay Diffusion", 0.0f, 100.0f, 100.0f * style.diffusion, "%"),
                number ("dlDiffSize", "Delay Diffusion Size", 0.0f, 100.0f, 100.0f * style.diffusionSize, "%"),
                toggle ("dlDiffPost", "Delay Diffusion After", style.diffusionPost),
                number ("dlNoise", "Delay Noise", 0.0f, 100.0f, 100.0f * style.noise, "%"),
                number ("dlLofi", "Delay Lo-Fi", 0.0f, 100.0f, 100.0f * style.lofi, "%"),
                number ("dlDynamics", "Delay Dynamics", -100.0f, 100.0f, 0.0f, "%"),
                number ("dlPitch", "Delay Pitch", -12.0f, 12.0f, 0.0f, "st", 0.0f, 0.01f),
                toggle ("dlPitchMirror", "Delay Pitch Mirror", false),
                toggle ("dlPitchPost", "Delay Pitch After", false),
                number ("dlDucking", "Delay Ducking", 0.0f, 100.0f, 0.0f, "%"),
                number ("dlDuckRelease", "Delay Duck Release", 20.0f, 2000.0f, 300.0f, "ms", 300.0f),
                choice ("dlRouting", "Delay Filter Routing", { "Serial", "Parallel", "Per Channel" }, 0),
                toggle ("dlAutoMute", "Delay Auto Mute Self-Oscillation", true),
                number ("dlMix", "Delay Mix", 0.0f, 100.0f, 30.0f, "%"),
                number ("dlWet", "Delay Wet Level", -36.0f, 12.0f, 0.0f, "dB"),
                number ("dlWidth", "Delay Width", 0.0f, 200.0f, 100.0f, "%", 100.0f),
                number ("dlBalance", "Delay Balance", -100.0f, 100.0f, 0.0f, "%"),
                number ("dlInput", "Delay Input Level", -36.0f, 36.0f, 0.0f, "dB"),
                number ("dlInputPan", "Delay Input Pan", -100.0f, 100.0f, 0.0f, "%"),
                number ("dlOutput", "Delay Output Level", -36.0f, 36.0f, 0.0f, "dB"),
                number ("dlOutputPan", "Delay Output Pan", -100.0f, 100.0f, 0.0f, "%"),
                toggle ("dlView", "Delay View", true, false),
                toggle ("dlTrails", "Delay Trails", false, false),
                choice ("dlAnalyzer", "Delay Analyzer", { "Post", "Pre+Post", "Off" }, 0, false));

    for (int t = 0; t < tp::DelayParams::maxTaps; ++t)
    {
        const juce::String n = "Delay Tap " + juce::String (t + 1) + " ";
        layout.add (toggle (tapId (t, "On"), n + "On", false),
                    number (tapId (t, "Pos"), n + "Position", 0.0f, 100.0f, 100.0f * (float) (t + 1) / 17.0f, "%"),
                    number (tapId (t, "Level"), n + "Level", -60.0f, 6.0f, 0.0f, "dB", -12.0f),
                    number (tapId (t, "Pan"), n + "Pan", -100.0f, 100.0f, 0.0f, "%"));
    }
    for (int f = 0; f < tp::DelayParams::maxFilters; ++f)
    {
        const juce::String n = "Delay Filter " + juce::String (f + 1) + " ";
        layout.add (toggle (filterId (f, "On"), n + "On", false),
                    choice (filterId (f, "Shape"), n + "Shape", { "Low Pass", "High Pass", "Band Pass", "Bell", "Low Shelf", "High Shelf", "Notch" },
                            f == 0 ? 1 : f == 5 ? 0 : 3),
                    choice (filterId (f, "Style"), n + "Style", { "Clean", "Smooth", "Warm", "Raw", "Crunch" }, 1),
                    number (filterId (f, "Freq"), n + "Frequency", 10.0f, 20000.0f, filterFreqs[f], "Hz", 1000.0f),
                    number (filterId (f, "Gain"), n + "Gain", -30.0f, 30.0f, 0.0f, "dB"),
                    number (filterId (f, "Q"), n + "Q", 0.1f, 20.0f, 0.7071f, "", 1.0f),
                    choice (filterId (f, "Slope"), n + "Slope", slopeNames, 1),
                    number (filterId (f, "Pan"), n + "Pan", -100.0f, 100.0f, 0.0f, "%"),
                    toggle (filterId (f, "Byp"), n + "Bypass", false));
    }

    // modulation sources and slots
    for (int i = 0; i < tp::mod::xlfos; ++i)
    {
        const juce::String n = "Delay XLFO " + juce::String (i + 1) + " ";
        layout.add (toggle (sid ("dlLfo", i, "On"), n + "On", false),
                    number (sid ("dlLfo", i, "Rate"), n + "Rate", 0.02f, 500.0f, 1.0f, "Hz", 2.0f, 0.01f),
                    choice (sid ("dlLfo", i, "Sync"), n + "Sync", lfoSyncNames, 0),
                    number (sid ("dlLfo", i, "Offset"), n + "Offset", 0.5f, 2.0f, 1.0f, "x", 1.0f, 0.01f),
                    number (sid ("dlLfo", i, "Balance"), n + "Balance", -100.0f, 100.0f, 0.0f, "%"),
                    number (sid ("dlLfo", i, "Phase"), n + "Phase", 0.0f, 100.0f, 0.0f, "%"),
                    number (sid ("dlLfo", i, "Glide"), n + "Glide", -100.0f, 100.0f, 0.0f, "%"),
                    choice (sid ("dlLfo", i, "Midi"), n + "MIDI Sync", { "Off", "Retrigger", "Legato" }, 0),
                    toggle (sid ("dlLfo", i, "Snap"), n + "Snap", false),
                    number (sid ("dlLfo", i, "Steps"), n + "Steps", 1.0f, 16.0f, 2.0f, "", 0.0f, 1.0f));
    }
    for (int i = 0; i < tp::mod::egs; ++i)
    {
        const juce::String n = "Delay EG " + juce::String (i + 1) + " ";
        layout.add (toggle (sid ("dlEg", i, "On"), n + "On", false),
                    choice (sid ("dlEg", i, "Trigger"), n + "Trigger", { "Input", "MIDI" }, 0),
                    number (sid ("dlEg", i, "Threshold"), n + "Threshold", -60.0f, 0.0f, -30.0f, "dB"),
                    number (sid ("dlEg", i, "Delay"), n + "Delay", 0.0f, 5000.0f, 0.0f, "ms", 300.0f),
                    number (sid ("dlEg", i, "Attack"), n + "Attack", 0.0f, 5000.0f, 10.0f, "ms", 300.0f),
                    number (sid ("dlEg", i, "Decay"), n + "Decay", 0.0f, 5000.0f, 200.0f, "ms", 300.0f),
                    number (sid ("dlEg", i, "Sustain"), n + "Sustain", 0.0f, 100.0f, 60.0f, "%"),
                    number (sid ("dlEg", i, "Hold"), n + "Hold", 0.0f, 5000.0f, 0.0f, "ms", 300.0f),
                    number (sid ("dlEg", i, "Release"), n + "Release", 0.0f, 10000.0f, 300.0f, "ms", 500.0f),
                    number (sid ("dlEg", i, "ASlope"), n + "Attack Slope", -100.0f, 100.0f, 0.0f, "%"),
                    number (sid ("dlEg", i, "DSlope"), n + "Decay Slope", -100.0f, 100.0f, 0.0f, "%"),
                    number (sid ("dlEg", i, "RSlope"), n + "Release Slope", -100.0f, 100.0f, 0.0f, "%"),
                    toggle (sid ("dlEg", i, "Neutral"), n + "Neutral Sustain", false));
    }
    for (int i = 0; i < tp::mod::efs; ++i)
    {
        const juce::String n = "Delay EF " + juce::String (i + 1) + " ";
        layout.add (toggle (sid ("dlEf", i, "On"), n + "On", false),
                    number (sid ("dlEf", i, "Attack"), n + "Attack", 0.1f, 1000.0f, 10.0f, "ms", 30.0f),
                    number (sid ("dlEf", i, "Release"), n + "Release", 1.0f, 5000.0f, 150.0f, "ms", 300.0f),
                    choice (sid ("dlEf", i, "Mode"), n + "Mode", { "Envelope", "Transient" }, 0),
                    number (sid ("dlEf", i, "Gain"), n + "Gain", -24.0f, 24.0f, 0.0f, "dB"));
    }
    for (int i = 0; i < tp::mod::midis; ++i)
    {
        const juce::String n = "Delay MIDI " + juce::String (i + 1) + " ";
        layout.add (toggle (sid ("dlMidi", i, "On"), n + "On", false),
                    choice (sid ("dlMidi", i, "Input"), n + "Input", { "Velocity", "Pitch Bend", "Mod Wheel", "Aftertouch", "Controller", "Note Number" }, 0),
                    number (sid ("dlMidi", i, "CC"), n + "Controller", 0.0f, 127.0f, 1.0f, "", 0.0f, 1.0f),
                    choice (sid ("dlMidi", i, "Response"), n + "Response",
                            { "Linear", "Exponential", "Logarithmic", "Square", "Square Root", "Sine" }, 0));
    }
    for (int i = 0; i < tp::mod::xys; ++i)
    {
        const juce::String n = "Delay XY " + juce::String (i + 1) + " ";
        layout.add (toggle (sid ("dlXy", i, "On"), n + "On", false),
                    choice (sid ("dlXy", i, "Mode"), n + "Mode", { "XY", "Slider" }, 0),
                    choice (sid ("dlXy", i, "Range"), n + "Range", { "Unipolar", "Bipolar" }, 0),
                    number (sid ("dlXy", i, "X"), n + "X", 0.0f, 100.0f, 50.0f, "%"),
                    number (sid ("dlXy", i, "Y"), n + "Y", 0.0f, 100.0f, 50.0f, "%"));
    }
    for (int k = 0; k < tp::mod::slotCount; ++k)
    {
        const juce::String n = "Delay Mod Slot " + juce::String (k + 1) + " ";
        layout.add (number (sid ("dlSlot", k, "Amount"), n + "Amount", -100.0f, 100.0f, 50.0f, "%"),
                    toggle (sid ("dlSlot", k, "On"), n + "On", true));
    }
    outeq::addParameters (layout, "dl", "Delay");
}

DelaySection::P DelaySection::bind (const juce::String& id, bool target)
{
    P p;
    p.raw = state.getRawParameterValue (id);
    p.parameter = state.getParameter (id);
    jassert (p.raw != nullptr && p.parameter != nullptr);
    if (target)
    {
        p.index = (int) targetList.size();
        targetList.push_back ({ id, p.parameter, p.raw });
    }
    return p;
}

DelaySection::DelaySection (juce::AudioProcessorValueTreeState& s) : state (s), outputEq (s, "dl")
{
    // continuous controls can be modulated; switches and lists cannot (except Freeze and Reverse)
    auto t = [this] (const char* id) { return bind (id, true); };
    auto f = [this] (const char* id) { return bind (id, false); };
    on = f ("delayOn");
    mode = f ("dlMode");
    channels = f ("dlChannels");
    time = t ("dlTime");
    sync = f ("dlSync");
    note = f ("dlNote");
    syncOffset = t ("dlSyncOffset");
    time2 = t ("dlTime2");
    sync2 = f ("dlSync2");
    note2 = f ("dlNote2");
    link = f ("dlLink");
    lrOffset = t ("dlLROffset");
    timeChange = f ("dlTimeChange");
    glide = t ("dlGlide");
    startRight = f ("dlStartRight");
    length = f ("dlLength");
    feedback = t ("dlFeedback");
    cross = t ("dlCross");
    fbBalance = t ("dlFbBalance");
    invertL = f ("dlInvertL");
    invertR = f ("dlInvertR");
    groove = t ("dlGroove");
    feel = t ("dlFeel");
    accent = t ("dlAccent");
    prime = f ("dlPrime");
    freeze = t ("dlFreeze");
    reverse = t ("dlReverse");
    mainOn = f ("dlMainOn");
    mainLevel = t ("dlMainLevel");
    mainPan = t ("dlMainPan");
    shape = f ("dlShape");
    shapeAmount = t ("dlShapeAmount");
    warp = t ("dlWarp");
    satType = f ("dlSatType");
    loopSat = t ("dlLoopSat");
    outSat = t ("dlOutSat");
    drive = t ("dlDrive");
    oversampling = f ("dlOversampling");
    lowCut = t ("dlLowCut");
    highCut = t ("dlHighCut");
    lowFreq = t ("dlLowFreq");
    lowGain = t ("dlLowGain");
    lowDecay = t ("dlLowDecay");
    midFreq = t ("dlMidFreq");
    midGain = t ("dlMidGain");
    midDecay = t ("dlMidDecay");
    midQ = t ("dlMidQ");
    highFreq = t ("dlHighFreq");
    highGain = t ("dlHighGain");
    highDecay = t ("dlHighDecay");
    wobble = t ("dlWobble");
    wobbleRate = t ("dlWobbleRate");
    wobbleShape = f ("dlWobbleShape");
    wobbleSpread = t ("dlWobbleSpread");
    wobbleLoop = f ("dlWobbleLoop");
    wobbleOut = f ("dlWobbleOut");
    flutter = t ("dlFlutter");
    diffusion = t ("dlDiffusion");
    diffSize = t ("dlDiffSize");
    diffPost = f ("dlDiffPost");
    noise = t ("dlNoise");
    lofi = t ("dlLofi");
    dynamics = t ("dlDynamics");
    pitch = t ("dlPitch");
    pitchMirror = f ("dlPitchMirror");
    pitchPost = f ("dlPitchPost");
    ducking = t ("dlDucking");
    duckRelease = t ("dlDuckRelease");
    routing = f ("dlRouting");
    autoMute = f ("dlAutoMute");
    mix = t ("dlMix");
    wetLevel = t ("dlWet");
    width = t ("dlWidth");
    balance = t ("dlBalance");
    input = t ("dlInput");
    inputPan = t ("dlInputPan");
    output = t ("dlOutput");
    outputPan = t ("dlOutputPan");
    trails = f ("dlTrails");
    for (int i = 0; i < tp::DelayParams::maxTaps; ++i)
        taps[(size_t) i] = { bind (tapId (i, "On"), false), bind (tapId (i, "Pos")), bind (tapId (i, "Level")), bind (tapId (i, "Pan")) };
    for (int i = 0; i < tp::DelayParams::maxFilters; ++i)
        filters[(size_t) i] = { bind (filterId (i, "On"), false), bind (filterId (i, "Shape"), false), bind (filterId (i, "Style"), false),
                                bind (filterId (i, "Freq")), bind (filterId (i, "Gain")), bind (filterId (i, "Q")),
                                bind (filterId (i, "Slope"), false), bind (filterId (i, "Pan")), bind (filterId (i, "Byp"), false) };
    for (int i = 0; i < tp::mod::xlfos; ++i)
        lfos[(size_t) i] = { bind (sid ("dlLfo", i, "On"), false), bind (sid ("dlLfo", i, "Rate")), bind (sid ("dlLfo", i, "Sync"), false),
                             bind (sid ("dlLfo", i, "Offset")), bind (sid ("dlLfo", i, "Balance")), bind (sid ("dlLfo", i, "Phase")),
                             bind (sid ("dlLfo", i, "Glide")), bind (sid ("dlLfo", i, "Midi"), false), bind (sid ("dlLfo", i, "Snap"), false),
                             bind (sid ("dlLfo", i, "Steps"), false) };
    for (int i = 0; i < tp::mod::egs; ++i)
        egs[(size_t) i] = { bind (sid ("dlEg", i, "On"), false), bind (sid ("dlEg", i, "Trigger"), false), bind (sid ("dlEg", i, "Threshold")),
                            bind (sid ("dlEg", i, "Delay"), false), bind (sid ("dlEg", i, "Attack"), false), bind (sid ("dlEg", i, "Decay"), false),
                            bind (sid ("dlEg", i, "Sustain"), false), bind (sid ("dlEg", i, "Hold"), false), bind (sid ("dlEg", i, "Release"), false),
                            bind (sid ("dlEg", i, "ASlope"), false), bind (sid ("dlEg", i, "DSlope"), false), bind (sid ("dlEg", i, "RSlope"), false),
                            bind (sid ("dlEg", i, "Neutral"), false) };
    for (int i = 0; i < tp::mod::efs; ++i)
        efs[(size_t) i] = { bind (sid ("dlEf", i, "On"), false), bind (sid ("dlEf", i, "Attack"), false), bind (sid ("dlEf", i, "Release"), false),
                            bind (sid ("dlEf", i, "Mode"), false), bind (sid ("dlEf", i, "Gain"), false) };
    for (int i = 0; i < tp::mod::midis; ++i)
        midis[(size_t) i] = { bind (sid ("dlMidi", i, "On"), false), bind (sid ("dlMidi", i, "Input"), false), bind (sid ("dlMidi", i, "CC"), false),
                              bind (sid ("dlMidi", i, "Response"), false) };
    for (int i = 0; i < tp::mod::xys; ++i)
        xys[(size_t) i] = { bind (sid ("dlXy", i, "On"), false), bind (sid ("dlXy", i, "Mode"), false), bind (sid ("dlXy", i, "Range"), false),
                            bind (sid ("dlXy", i, "X"), false), bind (sid ("dlXy", i, "Y"), false) };
    for (int k = 0; k < tp::mod::slotCount; ++k)
        slots[(size_t) k] = { bind (sid ("dlSlot", k, "Amount"), false), bind (sid ("dlSlot", k, "On"), false) };
    // the Reverb's continuous controls can be modulated from here too
    for (const char* id : { "rvSpace", "rvDecay", "rvPredelay", "rvPredelayOffset", "rvCharacter", "rvThickness", "rvDistance",
                            "rvBrightness", "rvWidth", "rvMix", "rvFreeze", "rvDucking", "rvGateHold", "rvInput", "rvInputPan",
                            "rvOutput", "rvOutputPan", "rvShimmer" })
        bind (id);
    for (int b = 0; b < 6; ++b)
        for (const char* field : { "Freq", "Factor", "Q" })
            bind ("rvDk" + juce::String (b + 1) + field);
    for (int b = 0; b < tp::OutputEq::bands; ++b)
        for (const char* field : { "Freq", "Gain", "Q" })
            bind (outeq::id ("rv", b, field));
    for (size_t i = 0; i < targetList.size(); ++i)
        rawTarget[targetList[i].raw] = (int) i;
    jassert (targetList.size() + tp::mod::slotCount <= modulatedValue.size());

    offsets.assign (targetList.size(), 0.0f);
    slotList.resize ((size_t) tp::mod::slotCount);
    events.reserve (1024);
    state.state.addListener (this);
    readModTree();
}

DelaySection::~DelaySection()
{
    state.state.removeListener (this);
}

int DelaySection::targetIndex (const juce::String& id) const
{
    for (size_t i = 0; i < targetList.size(); ++i)
        if (targetList[i].id == id)
            return (int) i;
    for (int k = 0; k < tp::mod::slotCount; ++k)
        if (id == sid ("dlSlot", k, "Amount"))
            return slotTarget (k);
    return -1;
}

// ---------------------------------------------------------------- the data part of the modulation

juce::ValueTree DelaySection::modTree()
{
    auto tree = state.state.getChildWithName (modType);
    if (! tree.isValid())
    {
        tree = juce::ValueTree (modType);
        state.state.appendChild (tree, nullptr);
    }
    return tree;
}

void DelaySection::readModTree()
{
    const auto tree = state.state.getChildWithName (modType);
    const tp::mod::Xlfo defaults;
    for (int l = 0; l < tp::mod::xlfos; ++l)
        for (int s = 0; s < tp::mod::maxSteps; ++s)
        {
            const auto& d = defaults.step[(size_t) s];
            stepValue[(size_t) l][(size_t) s] = (float) tree.getProperty (stepKey ('v', l, s), d.value);
            stepCurve[(size_t) l][(size_t) s] = (int) tree.getProperty (stepKey ('c', l, s), d.curve);
            stepGlide[(size_t) l][(size_t) s] = (float) tree.getProperty (stepKey ('g', l, s), d.glide);
            stepRandom[(size_t) l][(size_t) s] = (bool) tree.getProperty (stepKey ('r', l, s), d.random);
        }
    for (int k = 0; k < tp::mod::slotCount; ++k)
    {
        slotSourceIndex[(size_t) k] = (int) tree.getProperty ("s" + juce::String (k) + "src", 0);
        const auto id = tree.getProperty ("s" + juce::String (k) + "dst").toString();
        slotTargetIndex[(size_t) k] = id.isEmpty() ? -1 : targetIndex (id);
    }
}

void DelaySection::setSlotRouting (int slot, int source, const juce::String& targetId)
{
    auto tree = modTree();
    tree.setProperty ("s" + juce::String (slot) + "src", source, nullptr);
    tree.setProperty ("s" + juce::String (slot) + "dst", targetId, nullptr);
}

int DelaySection::slotSource (int slot)
{
    return (int) modTree().getProperty ("s" + juce::String (slot) + "src", 0);
}

juce::String DelaySection::slotTargetId (int slot)
{
    return modTree().getProperty ("s" + juce::String (slot) + "dst").toString();
}

int DelaySection::freeSlot()
{
    for (int k = 0; k < tp::mod::slotCount; ++k)
        if (slotSource (k) == 0 || slotTargetId (k).isEmpty())
            return k;
    return -1;
}

tp::mod::Step DelaySection::step (int lfo, int index)
{
    return { stepValue[(size_t) lfo][(size_t) index].load(), stepCurve[(size_t) lfo][(size_t) index].load(),
             stepGlide[(size_t) lfo][(size_t) index].load(), stepRandom[(size_t) lfo][(size_t) index].load() };
}

void DelaySection::setStep (int lfo, int index, const tp::mod::Step& s)
{
    auto tree = modTree();
    tree.setProperty (stepKey ('v', lfo, index), s.value, nullptr);
    tree.setProperty (stepKey ('c', lfo, index), s.curve, nullptr);
    tree.setProperty (stepKey ('g', lfo, index), s.glide, nullptr);
    tree.setProperty (stepKey ('r', lfo, index), s.random, nullptr);
}

juce::String DelaySection::sourceName (int source)
{
    const auto own = modTree().getProperty ("name" + juce::String (source)).toString();
    if (own.isNotEmpty())
        return own;
    const int i = source - 1;
    using namespace tp::mod;
    if (i < firstEg)
        return "XLFO " + juce::String (i + 1);
    if (i < firstEf)
        return "EG " + juce::String (i - firstEg + 1);
    if (i < firstMidi)
        return "EF " + juce::String (i - firstEf + 1);
    if (i < firstXy)
        return "MIDI " + juce::String (i - firstMidi + 1);
    return "XY " + juce::String ((i - firstXy) / 2 + 1) + ((i - firstXy) % 2 == 0 ? " X" : " Y");
}

void DelaySection::setSourceName (int source, const juce::String& name)
{
    modTree().setProperty ("name" + juce::String (source), name.trim(), nullptr);
}

// ---------------------------------------------------------------- settings

float DelaySection::applyModulation (const std::atomic<float>* raw, float v) const
{
    const auto it = rawTarget.find (raw);
    if (it == rawTarget.end() || offsets[(size_t) it->second] == 0.0f)
        return v;
    const auto* p = targetList[(size_t) it->second].parameter;
    return p->convertFrom0to1 (juce::jlimit (0.0f, 1.0f, p->convertTo0to1 (v) + offsets[(size_t) it->second]));
}

float DelaySection::value (const P& p, const float* off) const
{
    const float raw = p.raw->load();
    if (off == nullptr || p.index < 0 || (size_t) p.index >= offsets.size() || off[p.index] == 0.0f)
        return raw;
    const float norm = juce::jlimit (0.0f, 1.0f, p.parameter->convertTo0to1 (raw) + off[p.index]);
    return p.parameter->convertFrom0to1 (norm);
}

tp::DelayParams DelaySection::currentParams (double bpm) const
{
    return build (bpm, nullptr);
}

tp::DelayParams DelaySection::build (double bpm, const float* off) const
{
    auto v = [this, off] (const P& p) { return value (p, off); };
    const double beatMs = 60000.0 / (bpm > 0.0 ? bpm : 120.0);
    const double offset = v (syncOffset) / 100.0;
    auto timeOf = [&] (const P& t, const P& s, const P& n)
    {
        const int index = (int) v (s);
        if (index == 0)
            return (double) v (t);
        return syncBeats (index) * noteFactor[juce::jlimit (0, 2, (int) v (n))] * beatMs * offset;
    };
    const auto clampTime = [] (double ms) { return (float) juce::jlimit (1.0, (double) tp::DelayParams::maxTimeMs, ms); };

    tp::DelayParams p;
    p.mode = (int) v (mode);
    p.channels = (int) v (channels);
    p.timeMs = clampTime (timeOf (time, sync, note));
    p.time2Ms = v (link) > 0.5f ? p.timeMs : clampTime (timeOf (time2, sync2, note2));
    if (p.mode == tp::DelayParams::rhythm && (int) v (sync) != 0)   // synced: the pattern is 1 ... 8 beats long
        p.timeMs = clampTime ((1 + (int) v (length)) * noteFactor[juce::jlimit (0, 2, (int) v (note))] * beatMs * offset);
    p.offsetMs = v (lrOffset);
    p.timeChange = (int) v (timeChange);
    p.glideMs = v (glide);
    p.startRight = v (startRight) > 0.5f;
    p.feedback = v (feedback) / 100.0f;
    p.cross = v (cross) / 100.0f;
    p.feedbackBalance = v (fbBalance) / 100.0f;
    p.invertLeft = v (invertL) > 0.5f;
    p.invertRight = v (invertR) > 0.5f;
    p.groove = v (groove) / 100.0f;
    p.feelMs = v (feel);
    p.accent = v (accent) / 100.0f;
    p.primeNumbers = v (prime) > 0.5f;
    p.freeze = v (freeze) > 0.5f;
    p.reverse = v (reverse) > 0.5f;
    for (size_t i = 0; i < taps.size(); ++i)
        p.taps[i] = { v (taps[i].on) > 0.5f, v (taps[i].pos) / 100.0f, v (taps[i].level), v (taps[i].pan) / 100.0f };
    p.mainTap = v (mainOn) > 0.5f;
    p.mainLevelDb = v (mainLevel);
    p.mainPan = v (mainPan) / 100.0f;
    p.tapShape = (int) v (shape);
    p.shapeAmount = v (shapeAmount) / 100.0f;
    p.warp = v (warp) / 100.0f;
    p.driveDb = v (drive);
    p.saturation = (int) v (satType);
    p.loopSaturation = v (loopSat) / 100.0f;
    p.outSaturation = v (outSat) / 100.0f;
    p.oversampling = 1 << juce::jlimit (0, 3, (int) v (oversampling));
    p.lowCutHz = v (lowCut);
    p.highCutHz = v (highCut);
    p.toneLow = { v (lowFreq), v (lowGain), v (lowDecay), 0.7071f };
    p.toneMid = { v (midFreq), v (midGain), v (midDecay), v (midQ) };
    p.toneHigh = { v (highFreq), v (highGain), v (highDecay), 0.7071f };
    p.wobbleDepth = v (wobble) / 100.0f;
    p.wobbleRateHz = v (wobbleRate);
    p.wobbleShape = (int) v (wobbleShape);
    p.wobbleSpread = v (wobbleSpread) / 100.0f;
    p.wobbleLoop = v (wobbleLoop) > 0.5f;
    p.wobbleOut = v (wobbleOut) > 0.5f;
    p.flutter = v (flutter) / 100.0f;
    p.diffusion = v (diffusion) / 100.0f;
    p.diffusionSize = v (diffSize) / 100.0f;
    p.diffusionPost = v (diffPost) > 0.5f;
    p.noise = v (noise) / 100.0f;
    p.lofi = v (lofi) / 100.0f;
    p.dynamics = v (dynamics) / 100.0f;
    p.pitch = v (pitch);
    p.pitchMirror = v (pitchMirror) > 0.5f;
    p.pitchPost = v (pitchPost) > 0.5f;
    p.ducking = v (ducking) / 100.0f;
    p.duckReleaseMs = v (duckRelease);
    for (size_t i = 0; i < filters.size(); ++i)
    {
        const auto& fp = filters[i];
        p.filters[i] = { v (fp.on) > 0.5f && v (fp.byp) < 0.5f, (int) v (fp.shape), (int) v (fp.style), v (fp.freq),
                         v (fp.gain), v (fp.q), slopeValues[juce::jlimit (0, 3, (int) v (fp.slope))], v (fp.pan) / 100.0f };
    }
    p.routing = (int) v (routing);
    p.autoMute = v (autoMute) > 0.5f;
    p.mix = v (mix) / 100.0f;
    p.wetDb = v (wetLevel);
    p.width = v (width) / 100.0f;
    p.balance = v (balance) / 100.0f;
    p.inputDb = v (input);
    p.inputPan = v (inputPan) / 100.0f;
    p.outputDb = v (output);
    p.outputPan = v (outputPan) / 100.0f;
    p.outputEq = outputEq.read();
    return p;
}

tp::mod::Settings DelaySection::modSettings (const float* off) const
{
    auto v = [this, off] (const P& p) { return value (p, off); };
    tp::mod::Settings s;
    for (int i = 0; i < tp::mod::xlfos; ++i)
    {
        const auto& l = lfos[(size_t) i];
        auto& x = s.xlfo[(size_t) i];
        x.on = v (l.on) > 0.5f;
        x.rateHz = v (l.rate);
        x.syncBeats = lfoSyncBeats[juce::jlimit (0, 11, (int) v (l.sync))];
        x.offset = v (l.offset);
        x.balance = v (l.balance) / 100.0f;
        x.phase = v (l.phase) / 100.0f;
        x.glide = v (l.glide) / 100.0f;
        x.midiSync = (int) v (l.midi);
        x.snap = v (l.snap) > 0.5f;
        x.steps = juce::jlimit (1, tp::mod::maxSteps, (int) v (l.steps));
        for (int k = 0; k < tp::mod::maxSteps; ++k)
            x.step[(size_t) k] = { stepValue[(size_t) i][(size_t) k].load(), stepCurve[(size_t) i][(size_t) k].load(),
                                   stepGlide[(size_t) i][(size_t) k].load(), stepRandom[(size_t) i][(size_t) k].load() };
    }
    for (int i = 0; i < tp::mod::egs; ++i)
    {
        const auto& e = egs[(size_t) i];
        s.eg[(size_t) i] = { v (e.on) > 0.5f, (int) v (e.trigger) == 1, v (e.threshold), v (e.delay), v (e.attack),
                             v (e.decay), v (e.sustain) / 100.0f, v (e.hold), v (e.release), v (e.aSlope) / 100.0f,
                             v (e.dSlope) / 100.0f, v (e.rSlope) / 100.0f, v (e.neutral) > 0.5f };
    }
    for (int i = 0; i < tp::mod::efs; ++i)
    {
        const auto& e = efs[(size_t) i];
        s.ef[(size_t) i] = { v (e.on) > 0.5f, v (e.attack), v (e.release), (int) v (e.mode) == 1, v (e.gain) };
    }
    for (int i = 0; i < tp::mod::midis; ++i)
    {
        const auto& m = midis[(size_t) i];
        s.midi[(size_t) i] = { v (m.on) > 0.5f, (int) v (m.input), (int) v (m.cc), (int) v (m.response) };
    }
    for (int i = 0; i < tp::mod::xys; ++i)
    {
        const auto& x = xys[(size_t) i];
        s.xy[(size_t) i] = { v (x.on) > 0.5f, (int) v (x.mode) == 1, (int) v (x.range) == 1, v (x.x) / 100.0f, v (x.y) / 100.0f };
    }
    return s;
}

// ---------------------------------------------------------------- audio

void DelaySection::prepare (double sampleRate, int maxBlockSize)
{
    engine.prepare (sampleRate, maxBlockSize);
    eqTap.prepare (sampleRate, maxBlockSize);
    sources.prepare (sampleRate);
    wet.setSize (2, maxBlockSize, false, false, true);
    dry.setSize (2, maxBlockSize, false, false, true);
    scaled.setSize (2, maxBlockSize, false, false, true);
    fade.assign ((size_t) maxBlockSize, 0.0f);
    amount.reset (sampleRate, smoothingSeconds);
    amount.setCurrentAndTargetValue (0.0f);
    running = false;
    viewSampleRate = sampleRate;
}

void DelaySection::reset()
{
    engine.reset();
    sources.reset();
}

void DelaySection::process (juce::AudioBuffer<float>& buffer, int numSamples, const Transport& transport, const juce::MidiBuffer& midi,
                            bool bypassed)
{
    const double bpm = transport.bpm > 0.0 ? transport.bpm : 120.0;
    lastBpm = bpm;
    const bool wantOn = isOn() && ! bypassed;
    const bool trailsOn = trails.raw->load() > 0.5f;
    amount.setTargetValue (wantOn ? 1.0f : 0.0f);

    // MIDI for the modulation sources
    events.clear();
    for (const auto m : midi)
    {
        if (events.size() == events.capacity())
            break;
        const auto& msg = m.getMessage();
        tp::mod::Event e;
        if (msg.isNoteOn())
            e = { tp::mod::Event::noteOn, m.samplePosition, msg.getNoteNumber(), msg.getFloatVelocity() };
        else if (msg.isNoteOff())
            e = { tp::mod::Event::noteOff, m.samplePosition, msg.getNoteNumber(), 0.0f };
        else if (msg.isController())
            e = { tp::mod::Event::controller, m.samplePosition, msg.getControllerNumber(), (float) msg.getControllerValue() / 127.0f };
        else if (msg.isPitchWheel())
            e = { tp::mod::Event::pitchBend, m.samplePosition, 0, (float) (msg.getPitchWheelValue() - 8192) / 8192.0f };
        else if (msg.isChannelPressure())
            e = { tp::mod::Event::aftertouch, m.samplePosition, 0, (float) msg.getChannelPressureValue() / 127.0f };
        else
            continue;
        events.push_back (e);
    }

    // the slots that do something
    bool routed = false;
    for (int k = 0; k < tp::mod::slotCount; ++k)
    {
        auto& s = slotList[(size_t) k];
        s.source = slotSourceIndex[(size_t) k].load();
        s.target = slotTargetIndex[(size_t) k].load();
        s.amount = slots[(size_t) k].amount.raw->load() / 100.0f;
        s.on = slots[(size_t) k].on.raw->load() > 0.5f;
        routed = routed || (s.on && s.source > 0 && s.target >= 0);
    }
    const auto settings = modSettings (offsets.data());   // the sources' own controls, moved by the last block's slots
    bool anySource = false;
    for (const auto& x : settings.xlfo)
        anySource = anySource || x.on;
    for (const auto& e : settings.eg)
        anySource = anySource || e.on;
    for (const auto& e : settings.ef)
        anySource = anySource || e.on;
    for (const auto& m : settings.midi)
        anySource = anySource || m.on;
    for (const auto& x : settings.xy)
        anySource = anySource || x.on;
    const double fs = viewSampleRate.load();

    if (! running && ! wantOn)
    {
        // off: no echoes, but the modulation may still move the Reverb
        if (routed || anySource)
        {
            const float level = juce::jmax (buffer.getMagnitude (0, 0, numSamples), buffer.getMagnitude (1, 0, numSamples));
            sources.advance (settings, numSamples, level, { bpm, transport.beats, transport.playing }, events.data(), (int) events.size());
            std::fill (offsets.begin(), offsets.end(), 0.0f);
            if (routed)
                tp::mod::applySlots (sources, settings, slotList, (int) targetList.size(), offsets);
            publishModulation();
        }
        return;
    }
    if (! running)
    {
        engine.reset();   // on again: empty tapes
        running = true;
        quietSamples = 0;
    }
    if (wet.getNumSamples() < numSamples || (int) fade.size() < numSamples)
    {
        wet.setSize (2, numSamples, false, false, true);   // only if the host breaks its promise
        dry.setSize (2, numSamples, false, false, true);
        scaled.setSize (2, numSamples, false, false, true);
        fade.resize ((size_t) numSamples);
    }
    for (int ch = 0; ch < 2; ++ch)
        dry.copyFrom (ch, 0, buffer, ch, 0, numSamples);

    // Without Trails the echoes fade out. With Trails only the input fades: the echoes ring on.
    for (int i = 0; i < numSamples; ++i)
        fade[(size_t) i] = amount.getNextValue();
    const float* in[] = { buffer.getReadPointer (0), buffer.getReadPointer (1) };
    if (trailsOn)
    {
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < numSamples; ++i)
                scaled.setSample (ch, i, buffer.getSample (ch, i) * fade[(size_t) i]);
        in[0] = scaled.getReadPointer (0);
        in[1] = scaled.getReadPointer (1);
    }
    float* outp[] = { wet.getWritePointer (0), wet.getWritePointer (1) };
    size_t nextEvent = 0;
    const int step = routed ? controlBlock : numSamples;
    float* const tap = eqTap.block();
    for (int start = 0; start < numSamples; start += step)
    {
        const int len = juce::jmin (step, numSamples - start);
        if (anySource || routed)
        {
            const float level = juce::jmax (buffer.getMagnitude (0, start, len), buffer.getMagnitude (1, start, len));
            const size_t first = nextEvent;
            while (nextEvent < events.size() && events[nextEvent].position < start + len)
                ++nextEvent;
            const tp::mod::Transport t { bpm, transport.beats + start / fs * bpm / 60.0, transport.playing };
            sources.advance (settings, len, level, t, events.data() + first, (int) (nextEvent - first));
        }
        std::fill (offsets.begin(), offsets.end(), 0.0f);
        if (routed)
            tp::mod::applySlots (sources, settings, slotList, (int) targetList.size(), offsets);
        auto params = build (bpm, offsets.data());
        if (! wantOn)
            params.noise = 0.0f;   // switched off: no new hiss, so a trailing tail can die away and the section stop
        engine.setParams (params);
        const float* i2[] = { in[0] + start, in[1] + start };
        float* o2[] = { outp[0] + start, outp[1] + start };
        engine.setWetTap (tap != nullptr ? tap + start : nullptr);
        engine.process (i2, o2, len);
    }
    eqTap.push (numSamples);
    publishModulation();

    for (int i = 0; i < numSamples; ++i)
    {
        const float a = fade[(size_t) i];
        for (int ch = 0; ch < 2; ++ch)
            buffer.setSample (ch, i, trailsOn ? wet.getSample (ch, i) + (1.0f - a) * dry.getSample (ch, i)
                                              : a * wet.getSample (ch, i) + (1.0f - a) * dry.getSample (ch, i));
    }
    pushView (dry, buffer, numSamples);

    if (! wantOn && ! amount.isSmoothing())
    {
        // faded out: stop running next block; with Trails only once the echoes are silent (-100 dB for half a second)
        const float tail = juce::jmax (wet.getMagnitude (0, 0, numSamples), wet.getMagnitude (1, 0, numSamples));
        quietSamples = tail < 1e-5f ? quietSamples + numSamples : 0;
        if (! trailsOn || quietSamples > (int) (0.5 * fs))
            running = false;
    }
}

// What the view shows of the modulation.
void DelaySection::publishModulation()
{
    for (int o = 0; o < tp::mod::outputs; ++o)
        sourceValue[(size_t) o] = sources.output (o);
    for (int l = 0; l < tp::mod::xlfos; ++l)
        lfoPosition[(size_t) l] = sources.xlfoPhase (l);
    for (size_t t = 0; t < targetList.size(); ++t)
    {
        modulated[t] = offsets[t] != 0.0f;
        if (offsets[t] != 0.0f)
            modulatedValue[t] = juce::jlimit (0.0f, 1.0f, targetList[t].parameter->convertTo0to1 (targetList[t].raw->load()) + offsets[t]);
    }
}

void DelaySection::pushView (const juce::AudioBuffer<float>& in, const juce::AudioBuffer<float>& out, int numSamples)
{
    const auto levels = engine.takeLevels();
    if (! viewWanted.load())
        return;   // nobody looks: no measuring

    const auto scope = frameFifo.write (1);
    if (scope.blockSize1 > 0)
        frames[(size_t) scope.startIndex1] = { levels.input, { levels.echo[0], levels.echo[1] }, numSamples };

    float mono[512], pre[512];
    for (int start = 0; start < numSamples; start += 512)
    {
        const int n = juce::jmin (512, numSamples - start);
        for (int i = 0; i < n; ++i)
        {
            mono[i] = 0.5f * (out.getSample (0, start + i) + out.getSample (1, start + i));
            pre[i] = 0.5f * (in.getSample (0, start + i) + in.getSample (1, start + i));
        }
        const auto w = viewFifo.write (n);   // a full FIFO drops samples: nobody is reading
        for (int k = 0; k < w.blockSize1; ++k)
        {
            viewSamples[(size_t) (w.startIndex1 + k)] = mono[k];
            viewInput[(size_t) (w.startIndex1 + k)] = pre[k];
        }
        for (int k = 0; k < w.blockSize2; ++k)
        {
            viewSamples[(size_t) (w.startIndex2 + k)] = mono[w.blockSize1 + k];
            viewInput[(size_t) (w.startIndex2 + k)] = pre[w.blockSize1 + k];
        }
    }
}
