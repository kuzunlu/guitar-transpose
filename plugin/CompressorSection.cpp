#include "CompressorSection.h"

namespace
{
constexpr double smoothingSeconds = 0.02;
constexpr int version = 7;   // parameters added in 0.5.0
constexpr float infiniteRatio = 100.0f;   // the top of the Ratio controls is infinity:1
constexpr double maxLookaheads[] = { 0.0, 1.0, 2.0, 5.0, 10.0, 20.0 };
constexpr double tempoBeats[] = { 0.125, 0.25, 0.5, 1.0, 2.0, 4.0, 8.0 };
constexpr float bandFreqs[] = { 80.0f, 250.0f, 800.0f, 2500.0f, 6000.0f, 12000.0f };
const juce::StringArray slopeChoices { "6", "12", "18", "24", "30", "36", "48", "72", "96" };
constexpr int slopes[] = { 6, 12, 18, 24, 30, 36, 48, 72, 96 };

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

// A ratio: 1 ... 100, where 100 is infinity:1.
std::unique_ptr<AudioParameterFloat> ratioNumber (const juce::String& id, const juce::String& name, float def)
{
    NormalisableRange<float> range (1.0f, infiniteRatio, 0.01f);
    range.setSkewForCentre (4.0f);
    const auto attributes = juce::AudioParameterFloatAttributes()
                                .withStringFromValueFunction ([] (float v, int)
                                                              { return v >= infiniteRatio ? juce::String ("inf") : juce::String (v, 2) + ":1"; })
                                .withValueFromStringFunction ([] (const juce::String& s)
                                                              { return s.startsWithIgnoreCase ("inf") ? infiniteRatio : s.getFloatValue(); });
    return std::make_unique<AudioParameterFloat> (juce::ParameterID { id, version }, name, range, def, attributes);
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

juce::StringArray styleNames()
{
    juce::StringArray names;
    for (int s = 0; s < tp::CompressorParams::styleCount; ++s)
        names.add (tp::CompressorEngine::styleName (s));
    return names;
}
} // namespace

juce::String CompressorSection::bandId (int band, const char* field)
{
    return "cpSc" + juce::String (band + 1) + field;
}

const juce::StringArray& CompressorSection::tempoNames()
{
    static const juce::StringArray names { "1/32", "1/16", "1/8", "1/4", "1/2", "1/1", "2/1" };
    return names;
}

void CompressorSection::addParameters (juce::AudioProcessorValueTreeState::ParameterLayout& layout)
{
    // IDs are saved in Ableton projects. Never rename them; add new ones instead. New choices go at the end: saved
    // projects store the index.
    layout.add (toggle ("compOn", "Compressor On", false),
                choice ("cpStyle", "Compressor Style", styleNames(), tp::CompressorParams::clean),
                number ("cpThreshold", "Compressor Threshold", -60.0f, 0.0f, -18.0f, "dB"),
                ratioNumber ("cpRatio", "Compressor Ratio", 4.0f),
                number ("cpKnee", "Compressor Knee", 0.0f, 72.0f, 6.0f, "dB", 12.0f),
                number ("cpRange", "Compressor Range", 0.0f, 60.0f, 24.0f, "dB"),
                number ("cpUpThreshold", "Compressor Up Threshold", -80.0f, 0.0f, -40.0f, "dB"),
                ratioNumber ("cpUpRatio", "Compressor Up Ratio", 1.0f),
                // added in 0.5.3 (ID version 8); projects and presets saved before it open with it off (-100)
                std::make_unique<AudioParameterFloat> (juce::ParameterID { "cpFloor", 8 }, "Compressor Floor",
                                                       NormalisableRange<float> (-100.0f, -20.0f, 0.1f), -60.0f,
                                                       juce::AudioParameterFloatAttributes().withLabel ("dB")),
                number ("cpAttack", "Compressor Attack", 0.005f, 250.0f, 10.0f, "ms", 10.0f, 0.001f),
                number ("cpRelease", "Compressor Release", 5.0f, 5000.0f, 100.0f, "ms", 100.0f),
                toggle ("cpAutoRelease", "Compressor Auto Release", false),
                number ("cpHold", "Compressor Hold", 0.0f, 500.0f, 0.0f, "ms", 50.0f),
                number ("cpLookahead", "Compressor Lookahead", 0.0f, 20.0f, 0.0f, "ms", 0.0f, 0.01f),
                // sets the latency: not for automation
                choice ("cpMaxLookahead", "Compressor Max Lookahead", { "Off", "1 ms", "2 ms", "5 ms", "10 ms", "20 ms" }, 0, false),
                choice ("cpCharacter", "Compressor Character", { "Off", "Tube", "Diode", "Bright", "Tape" }, 0),
                number ("cpDrive", "Compressor Drive", 0.0f, 24.0f, 0.0f, "dB"),
                toggle ("cpCharacterPre", "Compressor Character Pre", false),
                choice ("cpSource", "Compressor Side Chain Source", { "Internal", "External", "Tempo", "MIDI" }, 0),
                choice ("cpTempoSync", "Compressor Tempo Note", tempoNames(), 3),
                number ("cpTempoOffset", "Compressor Tempo Offset", 50.0f, 200.0f, 100.0f, "%", 100.0f),
                number ("cpTempoLength", "Compressor Tempo Pulse Length", 1.0f, 100.0f, 25.0f, "%"),
                number ("cpScLevel", "Compressor Side Chain Level", -36.0f, 36.0f, 0.0f, "dB"),
                toggle ("cpAudition", "Compressor Audition", false, false),
                number ("cpLink", "Compressor Stereo Link", 0.0f, 100.0f, 100.0f, "%"),
                choice ("cpChannels", "Compressor Channels", { "Stereo", "Mid", "Side", "Mid > Side", "Side > Mid", "Mid/Side" }, 0),
                number ("cpGain", "Compressor Gain", -36.0f, 36.0f, 0.0f, "dB"),
                choice ("cpAutoGain", "Compressor Auto Gain", { "Off", "Static", "Dynamic" }, 0),
                number ("cpDry", "Compressor Dry Level", -100.0f, 36.0f, -100.0f, "dB", -12.0f),
                number ("cpMix", "Compressor Mix", 0.0f, 200.0f, 100.0f, "%", 100.0f),
                toggle ("cpDelta", "Compressor Delta", false, false),
                toggle ("cpAutoThreshold", "Compressor Auto Threshold", false),
                number ("cpInput", "Compressor Input Level", -36.0f, 36.0f, 0.0f, "dB"),
                number ("cpInputPan", "Compressor Input Pan", -100.0f, 100.0f, 0.0f, "%"),
                number ("cpOutput", "Compressor Output Level", -36.0f, 36.0f, 0.0f, "dB"),
                number ("cpOutputPan", "Compressor Output Pan", -100.0f, 100.0f, 0.0f, "%"),
                // sets the latency: not for automation
                choice ("cpOversampling", "Compressor Oversampling", { "Off", "2x", "4x", "8x", "16x", "32x" }, 0, false),
                toggle ("cpView", "Compressor View", true, false));

    for (int b = 0; b < tp::CompressorParams::bands; ++b)
    {
        const juce::String n = "Compressor SC EQ " + juce::String (b + 1) + " ";
        layout.add (toggle (bandId (b, "On"), n + "On", false),
                    choice (bandId (b, "Type"), n + "Type",
                            { "Bell", "Low Shelf", "High Shelf", "Low Cut", "High Cut", "Notch", "Band Pass", "Tilt Shelf", "All Pass",
                              "Brickwall Low Cut", "Brickwall High Cut" },
                            b == 0 ? tp::CompressorBand::lowCut : b == 5 ? tp::CompressorBand::highCut : tp::CompressorBand::bell),
                    number (bandId (b, "Freq"), n + "Frequency", 20.0f, 20000.0f, bandFreqs[b], "Hz", 1000.0f),
                    number (bandId (b, "Gain"), n + "Gain", -30.0f, 30.0f, 0.0f, "dB"),
                    // 0.001 steps: the default 0.7071 stays a plain Butterworth cut
                    number (bandId (b, "Q"), n + "Q", 0.1f, 10.0f, 0.7071f, "", 1.0f, 0.001f),
                    choice (bandId (b, "Slope"), n + "Slope", slopeChoices, 1),
                    choice (bandId (b, "Place"), n + "Placement", { "Stereo", "Left", "Right", "Mid", "Side" }, 0),
                    toggle (bandId (b, "Byp"), n + "Bypass", false));
    }
}

CompressorSection::CompressorSection (juce::AudioProcessorValueTreeState& s) : state (s)
{
    auto get = [this] (const juce::String& id) { return state.getRawParameterValue (id); };
    on = get ("compOn");
    style = get ("cpStyle");
    threshold = get ("cpThreshold");
    ratio = get ("cpRatio");
    knee = get ("cpKnee");
    range = get ("cpRange");
    upThreshold = get ("cpUpThreshold");
    upRatio = get ("cpUpRatio");
    attack = get ("cpAttack");
    release = get ("cpRelease");
    autoRelease = get ("cpAutoRelease");
    hold = get ("cpHold");
    lookahead = get ("cpLookahead");
    maxLookahead = get ("cpMaxLookahead");
    character = get ("cpCharacter");
    drive = get ("cpDrive");
    characterPre = get ("cpCharacterPre");
    source = get ("cpSource");
    tempoSync = get ("cpTempoSync");
    tempoOffset = get ("cpTempoOffset");
    tempoLength = get ("cpTempoLength");
    sideChainDb = get ("cpScLevel");
    audition = get ("cpAudition");
    link = get ("cpLink");
    channelMode = get ("cpChannels");
    gain = get ("cpGain");
    autoGain = get ("cpAutoGain");
    dryDb = get ("cpDry");
    mix = get ("cpMix");
    delta = get ("cpDelta");
    autoThreshold = get ("cpAutoThreshold");
    noiseFloor = get ("cpFloor");
    inputDb = get ("cpInput");
    inputPan = get ("cpInputPan");
    outputDb = get ("cpOutput");
    outputPan = get ("cpOutputPan");
    oversampling = get ("cpOversampling");
    for (int b = 0; b < tp::CompressorParams::bands; ++b)
        bands[(size_t) b] = { get (bandId (b, "On")), get (bandId (b, "Type")), get (bandId (b, "Freq")), get (bandId (b, "Gain")),
                              get (bandId (b, "Q")), get (bandId (b, "Slope")), get (bandId (b, "Place")), get (bandId (b, "Byp")) };
}

void CompressorSection::prepare (double sampleRate, int maxBlockSize, int channels)
{
    fs = sampleRate;
    channels = juce::jlimit (1, 2, channels);
    engine.prepare (sampleRate, maxBlockSize, channels, maxLookaheads[juce::jlimit (0, 5, (int) maxLookahead->load())],
                    1 << juce::jlimit (0, 5, (int) oversampling->load()));
    loudness.prepare (sampleRate, channels);
    wet.setSize (2, maxBlockSize, false, false, true);
    dry.setSize (2, maxBlockSize, false, false, true);
    gate.assign ((size_t) maxBlockSize, 0.0f);
    amount.reset (sampleRate, smoothingSeconds);
    amount.setCurrentAndTargetValue (0.0f);
    running = false;
    warmup = 0;
    held.fill (false);
    heldCount = 0;
    freeBeat = 0.0;
    viewSampleRate = sampleRate;
}

void CompressorSection::reset()
{
    engine.reset();
    loudness.reset();
}

void CompressorSection::updateLatency()
{
    const int factor = engine.oversampling(), latency = engine.latencySamples();
    engine.setMaxLookahead (maxLookaheads[juce::jlimit (0, 5, (int) maxLookahead->load())]);
    engine.setOversampling (1 << juce::jlimit (0, 5, (int) oversampling->load()));
    if (running && (engine.oversampling() != factor || engine.latencySamples() != latency))
    {
        // the engine was cleared: play the dry sound until its output is real again, then fade back in
        warmup = engine.latencySamples();
        amount.setCurrentAndTargetValue (0.0f);
    }
}

tp::CompressorParams CompressorSection::currentParams() const
{
    auto ratioOf = [] (const std::atomic<float>* raw)
    {
        const float r = raw->load();
        return r >= infiniteRatio ? tp::CompressorParams::infinity : r;
    };
    tp::CompressorParams p;
    p.style = juce::jlimit (0, tp::CompressorParams::styleCount - 1, (int) style->load());
    p.thresholdDb = threshold->load();
    p.ratio = ratioOf (ratio);
    p.kneeDb = knee->load();
    p.rangeDb = range->load();
    p.upThresholdDb = upThreshold->load();
    p.upRatio = ratioOf (upRatio);
    p.attackMs = attack->load();
    p.releaseMs = release->load();
    p.autoRelease = autoRelease->load() > 0.5f;
    p.holdMs = hold->load();
    p.lookaheadMs = juce::jmin (lookahead->load(), (float) maxLookaheads[juce::jlimit (0, 5, (int) maxLookahead->load())]);
    p.character = (int) character->load();
    p.driveDb = drive->load();
    p.characterPre = characterPre->load() > 0.5f;
    const int src = (int) source->load();
    p.source = src == 0 ? tp::CompressorParams::internal : src == 1 ? tp::CompressorParams::external : tp::CompressorParams::trigger;
    p.sideChainDb = sideChainDb->load();
    p.audition = audition->load() > 0.5f;
    p.stereoLink = link->load() / 100.0f;
    p.channels = (int) channelMode->load();
    for (size_t b = 0; b < bands.size(); ++b)
    {
        const auto& e = bands[b];
        p.sideChainEq[b] = { e.on->load() > 0.5f && e.byp->load() < 0.5f, (int) e.type->load(), e.freq->load(), e.gain->load(),
                             e.q->load(), slopes[juce::jlimit (0, 8, (int) e.slope->load())], (int) e.place->load() };
    }
    p.wetDb = gain->load();
    p.autoGain = (int) autoGain->load();
    p.dryDb = dryDb->load();
    p.mix = mix->load() / 100.0f;
    p.delta = delta->load() > 0.5f;
    p.autoThreshold = autoThreshold->load() > 0.5f;
    p.noiseFloorDb = noiseFloor->load();
    p.inputDb = inputDb->load();
    p.inputPan = inputPan->load() / 100.0f;
    p.outputDb = outputDb->load();
    p.outputPan = outputPan->load() / 100.0f;
    return p;
}

// Notes held, on any MIDI channel, make the MIDI source 1. The notes are followed even while they are not needed, so a
// note held while the source is switched counts. fill: write this block's gate.
void CompressorSection::midiGate (const juce::MidiBuffer& midi, int numSamples, bool fill)
{
    int pos = 0;
    auto until = [&] (int end)
    {
        const float g = heldCount > 0 ? 1.0f : 0.0f;
        for (; fill && pos < end; ++pos)
            gate[(size_t) pos] = g;
    };
    for (const auto m : midi)
    {
        const auto& msg = m.getMessage();
        until (juce::jlimit (0, numSamples, m.samplePosition));
        if (msg.isNoteOn() || msg.isNoteOff())
        {
            auto& h = held[(size_t) ((msg.getChannel() - 1) * 128 + msg.getNoteNumber())];
            if (msg.isNoteOn() != h)
            {
                h = msg.isNoteOn();
                heldCount += h ? 1 : -1;
            }
        }
        else if (msg.isAllNotesOff() || msg.isAllSoundOff())
        {
            held.fill (false);
            heldCount = 0;
        }
    }
    until (numSamples);
}

void CompressorSection::process (juce::AudioBuffer<float>& buffer, int channels, int numSamples, const juce::AudioBuffer<float>* sideChain,
                                 const Transport& transport, const juce::MidiBuffer& midi, bool bypassed)
{
    channels = juce::jlimit (1, 2, channels);
    const bool wantOn = isOn() && ! bypassed;
    const int src = (int) source->load();

    // Tempo source: the song position while the song plays; while it is stopped the pulses run on at the tempo
    const double bpm = transport.bpm > 0.0 ? transport.bpm : 120.0;
    const double beat = transport.playing ? transport.beats : freeBeat;
    freeBeat = beat + numSamples * bpm / 60.0 / fs;

    if (wet.getNumSamples() < numSamples || (int) gate.size() < numSamples)
    {
        wet.setSize (2, numSamples, false, false, true);   // only if the host breaks its promise
        dry.setSize (2, numSamples, false, false, true);
        gate.resize ((size_t) numSamples);
    }
    midiGate (midi, numSamples, (running || wantOn) && src == 3);

    if (learning.load())   // Learn hears the section's input, on or off
    {
        const int window = juce::roundToInt (learnWindowSeconds * fs);
        for (int i = 0; i < numSamples; ++i)
        {
            for (int ch = 0; ch < channels; ++ch)
                learnPeak = juce::jmax (learnPeak, std::abs (buffer.getSample (ch, i)));
            if (++learnCount >= window)
            {
                const auto scope = learnFifo.write (1);   // a full FIFO drops levels: nobody is reading
                if (scope.blockSize1 > 0)
                    learnLevels[(size_t) scope.startIndex1] = juce::Decibels::gainToDecibels (learnPeak, -200.0f);
                learnPeak = 0.0f;
                learnCount = 0;
            }
        }
    }

    if (scViewWanted.load() && src <= 1)   // Tempo and MIDI are a 0 / 1 gate: nothing to show
    {
        const auto* from = src == 0 ? &buffer : sideChain;
        const int fromChannels = from == nullptr ? 0 : src == 0 ? channels : juce::jmin (2, from->getNumChannels());
        const auto scope = scFifo.write (numSamples);   // a full FIFO drops samples: nobody is reading
        auto put = [&] (int start, int size, int offset)
        {
            for (int k = 0; k < size; ++k)
            {
                float v = 0.0f;
                for (int ch = 0; ch < fromChannels; ++ch)
                    v += from->getSample (ch, offset + k);
                scSamples[(size_t) (start + k)] = fromChannels > 0 ? v / (float) fromChannels : 0.0f;
            }
        };
        put (scope.startIndex1, scope.blockSize1, 0);
        put (scope.startIndex2, scope.blockSize2, scope.blockSize1);
    }

    if (wantOn && ! running)
    {
        engine.reset();   // on again: an empty side chain and no gain change
        running = true;
        warmup = engine.latencySamples();
    }
    amount.setTargetValue (wantOn && warmup <= 0 ? 1.0f : 0.0f);

    // the dry sound is not delayed: off, the section adds no latency (a fade crossfades the two time lines)
    const bool view = viewWanted.load();
    if (! running)
    {
        if (view)
            pushView (buffer, buffer, channels, numSamples);
        return;   // off: no CPU for the engine
    }
    for (int ch = 0; ch < channels; ++ch)
        dry.copyFrom (ch, 0, buffer, ch, 0, numSamples);

    const float* sc[2] = { nullptr, nullptr };
    int scChannels = 0;
    if (src == 1 && sideChain != nullptr && sideChain->getNumChannels() > 0)
    {
        scChannels = juce::jmin (2, sideChain->getNumChannels());
        for (int ch = 0; ch < scChannels; ++ch)
            sc[ch] = sideChain->getReadPointer (ch);
    }
    else if (src == 2 || src == 3)
    {
        if (src == 2)
            tp::CompressorEngine::tempoGate (gate.data(), numSamples, fs, bpm, beat,
                                             tempoBeats[juce::jlimit (0, 6, (int) tempoSync->load())] * tempoOffset->load() / 100.0,
                                             tempoLength->load() / 100.0);
        sc[0] = sc[1] = gate.data();
        scChannels = 1;
    }

    engine.setParams (currentParams());
    engine.process (buffer.getArrayOfReadPointers(), wet.getArrayOfWritePointers(), numSamples, scChannels > 0 ? sc : nullptr, scChannels);
    const int realAt = wantOn && warmup > 0 && warmup < numSamples ? warmup : -1;   // the output gets real in this block
    warmup -= numSamples;
    autoGainDb = engine.autoGainNowDb();

    for (int i = 0; i < numSamples; ++i)
    {
        if (i == realAt)
            amount.setTargetValue (1.0f);   // the fade starts on the very sample, whatever the block size
        const float a = amount.getNextValue();
        for (int ch = 0; ch < channels; ++ch)
            buffer.setSample (ch, i, a * wet.getSample (ch, i) + (1.0f - a) * dry.getSample (ch, i));
    }
    if (view)
        pushView (dry, buffer, channels, numSamples);

    if (! wantOn && ! amount.isSmoothing())
        running = false;   // faded out: stop running next block
}

CompressorSection::Learned CompressorSection::learn (tp::CompressorParams p, std::vector<float> levels, double reductionDb)
{
    Learned r;
    if (p.style == tp::CompressorParams::upward || p.style == tp::CompressorParams::expander)
    {
        r.message = "Learn works with the styles that turn loud notes down (not Upward or Expander).";
        return r;
    }
    if (p.ratio < 1.01f)
    {
        r.message = "The Ratio is 1:1, so nothing would be turned down. Raise the Ratio first.";
        return r;
    }
    levels.erase (std::remove_if (levels.begin(), levels.end(), [] (float l) { return l < -60.0f; }), levels.end());
    if (levels.size() < 100)   // one second of playing
    {
        r.message = "Not enough playing was heard. Play for the whole 10 seconds.";
        return r;
    }
    for (auto& l : levels)
        l += p.inputDb;   // the engine hears the input after its Input level
    std::sort (levels.begin(), levels.end());
    const double loud = levels[(size_t) (0.95 * (double) (levels.size() - 1))];

    // the change at `loud` grows as the threshold falls, so halving the interval finds it
    p.autoThreshold = false;
    auto reductionAt = [&p, loud] (double t)
    {
        p.thresholdDb = (float) t;
        return loud - tp::CompressorEngine::staticCurve (p, loud);
    };
    double lo = -60.0, hi = 0.0;
    if (reductionAt (lo) <= reductionDb)
        hi = lo;   // even the lowest threshold cannot take that much off: use it
    else if (reductionAt (hi) >= reductionDb)
        lo = hi;
    for (int i = 0; i < 60 && hi - lo > 1e-6; ++i)
    {
        const double mid = 0.5 * (lo + hi);
        (reductionAt (mid) > reductionDb ? lo : hi) = mid;
    }
    r.thresholdDb = (float) std::round (5.0 * (lo + hi)) / 10.0f;   // to 0.1 dB, as the control shows it

    p.thresholdDb = r.thresholdDb;
    double change = 0.0;
    for (float l : levels)
        change += tp::CompressorEngine::staticCurve (p, l) - l;
    r.gainDb = juce::jlimit (-36.0f, 36.0f, (float) std::round (-10.0 * change / (double) levels.size()) / 10.0f);
    r.ok = true;
    r.message = "Threshold " + juce::String (r.thresholdDb, 1) + " dB, Gain " + juce::String (r.gainDb, 1) + " dB";
    return r;
}

// The level history and the loudness, measured on the section's input (the dry path, in step with the output) and output.
void CompressorSection::pushView (const juce::AudioBuffer<float>& in, const juce::AudioBuffer<float>& out, int channels, int numSamples)
{
    if (resetLoudness.exchange (false))
        loudness.reset();
    loudness.process (out.getArrayOfReadPointers(), numSamples);
    momentary = (float) loudness.momentary();
    shortTerm = (float) loudness.shortTerm();
    integrated = (float) loudness.integrated();
    truePeak = (float) loudness.truePeak();

    const float* g = running ? engine.gainDb() : nullptr;
    for (int start = 0; start < numSamples; start += 256)
    {
        Frame f;
        f.samples = juce::jmin (256, numSamples - start);
        float pin = 0.0f, pout = 0.0f;
        for (int ch = 0; ch < channels; ++ch)
        {
            pin = juce::jmax (pin, in.getMagnitude (ch, start, f.samples));
            pout = juce::jmax (pout, out.getMagnitude (ch, start, f.samples));
        }
        f.input = juce::Decibels::gainToDecibels (pin, -200.0f);
        f.output = juce::Decibels::gainToDecibels (pout, -200.0f);
        for (int i = 0; g != nullptr && i < f.samples; ++i)
            if (std::abs (g[start + i]) > std::abs (f.gain))
                f.gain = g[start + i];
        f.sideChain = running ? engine.sideChainLevelDb() : -200.0f;
        const auto scope = frameFifo.write (1);   // a full FIFO drops frames: nobody is reading
        if (scope.blockSize1 > 0)
            frames[(size_t) scope.startIndex1] = f;
    }
}
