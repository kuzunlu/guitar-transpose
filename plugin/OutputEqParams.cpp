#include "OutputEqParams.h"

#include "tp/ReverbEngine.h"

namespace outeq
{
namespace
{
constexpr int version = 8;   // parameters added in 0.5.2
constexpr float bandFreqs[] = { 60.0f, 150.0f, 400.0f, 1000.0f, 2500.0f, 5000.0f, 9000.0f, 15000.0f };
constexpr int slopes[] = { 6, 12, 18, 24, 30, 36, 48, 72, 96 };
} // namespace

juce::String id (const juce::String& prefix, int band, const char* field)
{
    return prefix + "Oq" + juce::String (band + 1) + field;
}

juce::String upgradeId (const juce::String& id)
{
    return id.startsWith ("rvEq") ? "rvOq" + id.substring (4) : id;
}

void upgradeState (juce::ValueTree& state)
{
    bool hasNew = false, hasOld = false;
    for (const auto& child : state)
    {
        const auto pid = child.getProperty ("id").toString();
        hasNew = hasNew || pid.startsWith ("rvOq");
        hasOld = hasOld || pid.startsWith ("rvEq");
    }
    if (hasOld && ! hasNew)
    {
        for (auto child : state)
            if (const auto pid = child.getProperty ("id").toString(); pid.startsWith ("rvEq"))
                child.setProperty ("id", upgradeId (pid), nullptr);
        // the Post EQ's cuts ignored Q (always plain Butterworth); here Q lifts a cut's corner
        for (int b = 0; b < 6; ++b)
        {
            const auto type = state.getChildWithProperty ("id", id ("rv", b, "Type"));
            const int t = type.isValid() ? (int) type.getProperty ("value") : 0;
            if (auto q = state.getChildWithProperty ("id", id ("rv", b, "Q")); q.isValid()
                && (t == tp::OutputEqBand::lowCut || t == tp::OutputEqBand::highCut))
                q.setProperty ("value", 0.7071f, nullptr);
        }
    }
    // Until 0.5.1 the Delay's six filters could work once on the way out ("Filters after"), which is the EQ's job now:
    // such filters move into the Delay's EQ (the filter styles and the L/R frequency pan cannot come along) and stop
    // working in the loop. Per-channel routing put filters 1, 3, 5 on the left and 2, 4, 6 on the right.
    auto value = [&state] (const juce::String& pid, float fallback)
    {
        const auto child = state.getChildWithProperty ("id", pid);
        return child.isValid() ? (float) child.getProperty ("value") : fallback;
    };
    auto setValue = [&state] (const juce::String& pid, float v)
    {
        auto child = state.getChildWithProperty ("id", pid);
        if (! child.isValid())
        {
            child = juce::ValueTree ("PARAM");
            child.setProperty ("id", pid, nullptr);
            state.appendChild (child, nullptr);
        }
        child.setProperty ("value", v, nullptr);
    };
    bool hasDelayEq = false;
    for (const auto& child : state)
        hasDelayEq = hasDelayEq || child.getProperty ("id").toString().startsWith ("dlOq");
    if (value ("dlFiltersPost", 0.0f) > 0.5f && ! hasDelayEq)
    {
        // filter shapes: low pass, high pass, band pass, bell, low shelf, high shelf, notch; slopes 6, 12, 24, 48
        constexpr int types[] = { tp::OutputEqBand::highCut, tp::OutputEqBand::lowCut, tp::OutputEqBand::bandPass, tp::OutputEqBand::bell,
                                  tp::OutputEqBand::lowShelf, tp::OutputEqBand::highShelf, tp::OutputEqBand::notch };
        constexpr int slopeIndex[] = { 0, 1, 3, 6 };   // in the EQ's 6, 12, 18, 24, 30, 36, 48, 72, 96
        const bool perChannel = (int) value ("dlRouting", 0.0f) == 2;
        for (int f = 0; f < 6; ++f)
        {
            const juce::String filter = "dlFlt" + juce::String (f + 1);
            if (value (filter + "On", 0.0f) < 0.5f)
                continue;
            setValue (id ("dl", f, "On"), 1.0f);
            setValue (id ("dl", f, "Type"), (float) types[juce::jlimit (0, 6, (int) value (filter + "Shape", 0.0f))]);
            setValue (id ("dl", f, "Freq"), juce::jlimit (20.0f, 20000.0f, value (filter + "Freq", 1000.0f)));
            setValue (id ("dl", f, "Gain"), value (filter + "Gain", 0.0f));
            setValue (id ("dl", f, "Q"), juce::jlimit (0.1f, 10.0f, value (filter + "Q", 0.7071f)));
            setValue (id ("dl", f, "Slope"), (float) slopeIndex[juce::jlimit (0, 3, (int) value (filter + "Slope", 1.0f))]);
            setValue (id ("dl", f, "Place"), perChannel ? (f % 2 == 0 ? (float) tp::OutputEqBand::left : (float) tp::OutputEqBand::right)
                                                        : (float) tp::OutputEqBand::stereo);
            setValue (id ("dl", f, "Byp"), value (filter + "Byp", 0.0f));
            setValue (filter + "On", 0.0f);
        }
    }

    // Until 0.8.0 the Vintage style had one type and no Era: it keeps its sound
    if ((int) value ("rvStyle", 0.0f) == tp::ReverbParams::vintage && ! state.getChildWithProperty ("id", "rvVintageType").isValid())
    {
        setValue ("rvVintageType", (float) tp::ReverbParams::vintageClassic);
        setValue ("rvEra", (float) tp::ReverbParams::cleanEra);
        setValue ("rvMovement", (float) tp::ReverbParams::chorus);
    }

    // the Delay tab's modulation slots name their targets
    if (auto mod = state.getChildWithName ("DelayMod"); mod.isValid())
        for (int i = 0; i < mod.getNumProperties(); ++i)
        {
            const auto name = mod.getPropertyName (i);
            if (const auto target = mod.getProperty (name).toString(); name.toString().endsWith ("dst") && target.startsWith ("rvEq"))
                mod.setProperty (name, upgradeId (target), nullptr);
        }
}

void upgradeSection (juce::XmlElement& sectionPreset)
{
    juce::ValueTree s ("Section");
    for (auto* e : sectionPreset.getChildWithTagNameIterator ("Param"))
    {
        juce::ValueTree param ("PARAM");
        param.setProperty ("id", e->getStringAttribute ("id"), nullptr).setProperty ("value", e->getDoubleAttribute ("value"), nullptr);
        s.appendChild (param, nullptr);
    }
    auto* mod = sectionPreset.getChildByName ("DelayMod");
    if (mod != nullptr)
        s.appendChild (juce::ValueTree::fromXml (*mod), nullptr);
    upgradeState (s);
    int i = 0;
    for (auto* e : sectionPreset.getChildWithTagNameIterator ("Param"))
    {
        const auto param = s.getChild (i++);
        e->setAttribute ("id", param.getProperty ("id").toString());
        e->setAttribute ("value", (double) param.getProperty ("value"));
    }
    for (int k = i; k < s.getNumChildren(); ++k)   // settings upgradeState added (the Delay's EQ bands)
        if (const auto param = s.getChild (k); param.hasType ("PARAM"))
        {
            auto* e = sectionPreset.createNewChildElement ("Param");
            e->setAttribute ("id", param.getProperty ("id").toString());
            e->setAttribute ("value", (double) param.getProperty ("value"));
        }
    if (mod != nullptr)
        sectionPreset.replaceChildElement (mod, s.getChildWithName ("DelayMod").createXml().release());
}

void addParameters (juce::AudioProcessorValueTreeState::ParameterLayout& layout, const juce::String& prefix,
                    const juce::String& sectionName)
{
    using juce::NormalisableRange;
    auto number = [] (const juce::String& pid, const juce::String& name, float lo, float hi, float def, const juce::String& unit,
                      float centre, float step)
    {
        NormalisableRange<float> range (lo, hi, step);
        if (centre > lo && centre < hi)
            range.setSkewForCentre (centre);
        return std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { pid, version }, name, range, def,
                                                            juce::AudioParameterFloatAttributes().withLabel (unit));
    };
    auto choice = [] (const juce::String& pid, const juce::String& name, const juce::StringArray& items, int def)
    { return std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { pid, version }, name, items, def); };
    auto toggle = [] (const juce::String& pid, const juce::String& name)
    { return std::make_unique<juce::AudioParameterBool> (juce::ParameterID { pid, version }, name, false); };

    for (int b = 0; b < tp::OutputEq::bands; ++b)
    {
        const juce::String n = sectionName + " Output EQ " + juce::String (b + 1) + " ";
        layout.add (toggle (id (prefix, b, "On"), n + "On"),
                    choice (id (prefix, b, "Type"), n + "Type",
                            { "Bell", "Low Shelf", "High Shelf", "Low Cut", "High Cut", "Notch", "Band Pass", "Tilt Shelf", "All Pass",
                              "Brickwall Low Cut", "Brickwall High Cut" },
                            b == 0 ? tp::OutputEqBand::lowCut : b == tp::OutputEq::bands - 1 ? tp::OutputEqBand::highCut
                                                                                              : tp::OutputEqBand::bell),
                    number (id (prefix, b, "Freq"), n + "Frequency", 20.0f, 20000.0f, bandFreqs[b], "Hz", 1000.0f, 1.0f),
                    number (id (prefix, b, "Gain"), n + "Gain", -30.0f, 30.0f, 0.0f, "dB", 0.0f, 0.1f),
                    // 0.001 steps: the default 0.7071 stays a plain Butterworth cut
                    number (id (prefix, b, "Q"), n + "Q", 0.1f, 10.0f, 0.7071f, "", 1.0f, 0.001f),
                    choice (id (prefix, b, "Slope"), n + "Slope", { "6", "12", "18", "24", "30", "36", "48", "72", "96" }, 1),
                    choice (id (prefix, b, "Place"), n + "Placement", { "Stereo", "Left", "Right", "Mid", "Side" }, 0),
                    toggle (id (prefix, b, "Byp"), n + "Bypass"));
    }
    // added in 0.6.2: the whole EQ on or off, its bands kept; on, so old projects sound the same
    layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { onId (prefix), 11 }, sectionName + " Output EQ On", true));
}

juce::String onId (const juce::String& prefix)
{
    return prefix + "OqOn";
}

Bound::Bound (juce::AudioProcessorValueTreeState& state, const juce::String& prefix)
{
    auto get = [&] (int b, const char* field) { return state.getRawParameterValue (id (prefix, b, field)); };
    for (int b = 0; b < tp::OutputEq::bands; ++b)
        ptrs[(size_t) b] = { get (b, "On"), get (b, "Type"), get (b, "Freq"), get (b, "Gain"),
                             get (b, "Q"), get (b, "Slope"), get (b, "Place"), get (b, "Byp") };
    eqOn = state.getRawParameterValue (onId (prefix));
}

tp::OutputEq::Bands Bound::read (const std::function<float (const std::atomic<float>*)>& value) const
{
    auto v = [&value] (const std::atomic<float>* raw) { return value ? value (raw) : raw->load(); };
    tp::OutputEq::Bands bands {};
    const bool all = eqOn->load() > 0.5f;
    for (int b = 0; b < tp::OutputEq::bands; ++b)
    {
        const auto& p = ptrs[(size_t) b];
        bands[(size_t) b] = { all && v (p.on) > 0.5f && v (p.byp) < 0.5f, (int) v (p.type), v (p.freq), v (p.gain),
                              v (p.q), slopes[juce::jlimit (0, 8, (int) v (p.slope))], (int) v (p.place) };
    }
    return bands;
}

void Tap::prepare (double rate, int maxBlockSize)
{
    sampleRate = rate;
    scratch.assign ((size_t) maxBlockSize, 0.0f);
}

float* Tap::block()
{
    writing = wanted.load() && ! scratch.empty();
    return writing ? scratch.data() : nullptr;
}

void Tap::push (int count)
{
    if (! writing)
        return;
    const auto scope = fifo.write (juce::jmin (count, (int) scratch.size()));   // a full FIFO drops samples: nobody is reading
    for (int k = 0; k < scope.blockSize1; ++k)
        samples[(size_t) (scope.startIndex1 + k)] = scratch[(size_t) k];
    for (int k = 0; k < scope.blockSize2; ++k)
        samples[(size_t) (scope.startIndex2 + k)] = scratch[(size_t) (scope.blockSize1 + k)];
}
} // namespace outeq
