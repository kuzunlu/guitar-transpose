#include "MidiLearn.h"

#include "OutputEqParams.h"

namespace
{
juce::PropertiesFile::Options settingsOptions()
{
    juce::PropertiesFile::Options o;
    o.applicationName = "Guitar Tools";
    o.folderName = "Kursat";
    o.filenameSuffix = ".settings";
    o.osxLibrarySubFolder = "Application Support";
    return o;
}
} // namespace

MidiLearn::MidiLearn (juce::AudioProcessorValueTreeState& s) : state (s), parameters (s.processor.getParameters()), settings (settingsOptions())
{
    for (auto& m : map)
        m = -1;
    for (auto& p : pending)
        p = -1;
    for (auto* p : parameters)
        p->addListener (this);
    revert();   // new instances start with the saved links
    startTimerHz (30);
}

MidiLearn::~MidiLearn()
{
    stopTimer();
    for (auto* p : parameters)
        p->removeListener (this);
}

void MidiLearn::process (const juce::MidiBuffer& midi)
{
    for (const auto m : midi)
    {
        const auto msg = m.getMessage();
        if (msg.isProgramChange())
        {
            program = bank.load() * 128 + msg.getProgramChangeNumber();
            continue;
        }
        if (! msg.isController())
            continue;
        if (msg.getControllerNumber() == 0)   // bank select, for the program change after it
            bank = msg.getControllerValue();
        const int cc = juce::jlimit (0, 127, msg.getControllerNumber());
        if (learning.load())
        {
            const int t = target.exchange (-1);
            if (t >= 0)
                map[(size_t) cc] = t;
        }
        pending[(size_t) cc] = msg.getControllerValue();
    }
}

void MidiLearn::parameterGestureChanged (int index, bool starting)
{
    if (starting && learning.load())
        target = index;
}

void MidiLearn::timerCallback()
{
    if (const int p = program.exchange (-1); p >= 0 && onProgramChange)
        onProgramChange (p);
    for (size_t cc = 0; cc < 128; ++cc)
    {
        const int value = pending[cc].exchange (-1);
        const int index = map[cc].load();
        if (value < 0 || index < 0 || index >= parameters.size() || ! enabled.load())
            continue;
        parameters[index]->setValueNotifyingHost ((float) value / 127.0f);
    }
}

void MidiLearn::setLearning (bool on)
{
    learning = on;
    target = -1;
}

juce::String MidiLearn::learnTargetName() const
{
    const int t = target.load();
    return t >= 0 && t < parameters.size() ? parameters[t]->getName (64) : juce::String();
}

std::vector<MidiLearn::Link> MidiLearn::links() const
{
    std::vector<Link> out;
    for (int cc = 0; cc < 128; ++cc)
    {
        const int index = map[(size_t) cc].load();
        if (index >= 0 && index < parameters.size())
            out.push_back ({ cc, parameters[index]->getName (64) });
    }
    return out;
}

void MidiLearn::clear (int cc)
{
    for (int c = 0; c < 128; ++c)
        if (cc < 0 || c == cc)
            map[(size_t) c] = -1;
}

// "cc:parameterID;cc:parameterID"
juce::String MidiLearn::toText() const
{
    juce::StringArray parts;
    for (int cc = 0; cc < 128; ++cc)
    {
        const int index = map[(size_t) cc].load();
        if (auto* p = dynamic_cast<juce::AudioProcessorParameterWithID*> (index >= 0 && index < parameters.size() ? parameters[index] : nullptr))
            parts.add (juce::String (cc) + ":" + p->paramID);
    }
    return parts.joinIntoString (";");
}

void MidiLearn::fromText (const juce::String& text)
{
    clear (-1);
    for (const auto& part : juce::StringArray::fromTokens (text, ";", ""))
    {
        const int cc = part.upToFirstOccurrenceOf (":", false, false).getIntValue();
        const auto id = outeq::upgradeId (part.fromFirstOccurrenceOf (":", false, false));   // the Post EQ became the EQ
        for (int i = 0; i < parameters.size(); ++i)
            if (auto* p = dynamic_cast<juce::AudioProcessorParameterWithID*> (parameters[i]); p != nullptr && p->paramID == id)
                map[(size_t) juce::jlimit (0, 127, cc)] = i;
    }
}

void MidiLearn::save()
{
    settings.reload();   // Presets writes the same file
    settings.setValue ("midiLinks", toText());
    settings.setValue ("midiEnabled", enabled.load());
    settings.saveIfNeeded();
}

void MidiLearn::revert()
{
    settings.reload();
    fromText (settings.getValue ("midiLinks"));
    enabled = settings.getBoolValue ("midiEnabled", true);
}

juce::ValueTree MidiLearn::toTree() const
{
    juce::ValueTree tree ("MIDI");
    tree.setProperty ("links", toText(), nullptr);
    tree.setProperty ("enabled", enabled.load(), nullptr);
    return tree;
}

void MidiLearn::fromTree (const juce::ValueTree& tree)
{
    if (! tree.isValid())
        return;
    fromText (tree.getProperty ("links").toString());
    enabled = (bool) tree.getProperty ("enabled", true);
}
