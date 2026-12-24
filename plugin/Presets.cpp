#include "Presets.h"

#include "OutputEqParams.h"

namespace
{
const juce::String extension = ".gtpreset";
const juce::Identifier presetTag { "GuitarToolsPreset" }, nameProperty { "presetName" };

juce::PropertiesFile::Options settingsOptions()
{
    juce::PropertiesFile::Options o;
    o.applicationName = "Guitar Tools";
    o.folderName = "Kursat";
    o.filenameSuffix = ".settings";
    o.osxLibrarySubFolder = "Application Support";
    return o;
}

struct Factory
{
    const char* name;
    const char* tags;
    std::vector<std::pair<const char*, float>> values;   // parameter ID, value in its own units
};

const std::vector<Factory>& factoryPresets()
{
    static const std::vector<Factory> presets {
        { "Init", "start default", {} },
        { "Tight Double", "doubler double tight rhythm", { { "doubler", 1 }, { "timing", 5 }, { "timingJitter", 50 }, { "pitch", 4 }, { "levelSpread", 0.8f } } },
        { "Loose Double", "doubler double loose", { { "doubler", 1 }, { "timing", 14 }, { "timingJitter", 75 }, { "pitch", 9 }, { "wander", 2 } } },
        { "Quad Wall (beta)", "doubler quad wide", { { "doubler", 1 }, { "takes", 2 }, { "timing", 9 }, { "pitch", 6 }, { "decorr", 100 } } },
        { "Studio Double", "doubler double studio", { { "doubler", 1 }, { "mode", 1 }, { "timing", 8 } } },
        { "Room Double", "doubler reverb room", { { "doubler", 1 }, { "reverbOn", 1 }, { "rvSpace", 32 }, { "rvMix", 18 }, { "rvDistance", 25 }, { "rvPredelay", 8 } } },
        { "Plate Lead", "reverb plate lead", { { "reverbOn", 1 }, { "rvStyle", 2 }, { "rvSpace", 55 }, { "rvMix", 25 }, { "rvPredelay", 30 }, { "rvDucking", 40 }, { "rvBrightness", 70 } } },
        { "Vintage Hall", "reverb vintage hall", { { "reverbOn", 1 }, { "rvStyle", 1 }, { "rvSpace", 78 }, { "rvMix", 30 }, { "rvCharacter", 55 }, { "rvPredelay", 20 } } },
        { "Gated Room", "reverb gate tight", { { "reverbOn", 1 }, { "rvSpace", 40 }, { "rvMix", 30 }, { "rvGate", 1 }, { "rvGateHold", 180 }, { "rvThickness", 80 } } },
        { "Dark Old Hall", "reverb vintage hall dark grain clean", { { "reverbOn", 1 }, { "rvStyle", 1 }, { "rvEra", 0 }, { "rvMovement", 1 }, { "rvSpace", 68 }, { "rvMix", 32 }, { "rvCharacter", 40 }, { "rvPredelay", 30 } } },
        { "Digital Plate Lead", "reverb vintage plate lead bright 80s", { { "reverbOn", 1 }, { "rvStyle", 1 }, { "rvVintageType", 1 }, { "rvSpace", 55 }, { "rvMix", 28 }, { "rvCharacter", 35 }, { "rvPredelay", 35 }, { "rvDucking", 35 } } },
        { "Grainy Room", "reverb vintage room dark rhythm", { { "reverbOn", 1 }, { "rvStyle", 1 }, { "rvVintageType", 2 }, { "rvEra", 0 }, { "rvSpace", 35 }, { "rvMix", 28 }, { "rvCharacter", 25 } } },
        { "Studio Chamber", "reverb chamber room", { { "reverbOn", 1 }, { "rvStyle", 3 }, { "rvSpace", 45 }, { "rvMix", 22 }, { "rvPredelay", 15 } } },
        { "Amp Spring", "reverb spring amp surf", { { "reverbOn", 1 }, { "rvStyle", 4 }, { "rvSpace", 40 }, { "rvMix", 30 }, { "rvDistance", 15 }, { "rvBrightness", 55 } } },
        { "Shimmer Pad", "reverb shimmer ambient pad", { { "reverbOn", 1 }, { "rvStyle", 5 }, { "rvSpace", 85 }, { "rvMix", 45 }, { "rvShimmer", 60 }, { "rvCharacter", 40 }, { "rvPredelay", 40 } } },
        { "Cloud Swell", "reverb cloud ambient pad swell", { { "reverbOn", 1 }, { "rvStyle", 6 }, { "rvSpace", 60 }, { "rvMix", 45 }, { "rvBrightness", 50 }, { "rvDucking", 25 } } },
        { "Reverse Swell", "reverb reverse swell lead", { { "reverbOn", 1 }, { "rvStyle", 7 }, { "rvSpace", 55 }, { "rvMix", 50 } } },
        { "Fuzz in Reverse", "fuzz reverb reverse wall", { { "fuzzOn", 1 }, { "fzWarmth", 60 }, { "fzTone", 3800 }, { "fzClarity", 60 }, { "reverbOn", 1 }, { "rvStyle", 7 }, { "rvSpace", 45 }, { "rvMix", 65 }, { "rvBrightness", 50 } } },
        { "Ambient Freeze","reverb ambient freeze pad", { { "reverbOn", 1 }, { "rvSpace", 96 }, { "rvDecay", 200 }, { "rvMix", 55 }, { "rvCharacter", 75 }, { "rvDistance", 70 } } },
        { "Drop D (-2 st)", "transpose tuning", { { "transpose", -2 } } },
        // the Compressor (PLAN 19); none of them changes the latency (no Max lookahead, no oversampling)
        { "Gentle Glue", "compressor glue gentle", { { "compOn", 1 }, { "cpStyle", 2 }, { "cpThreshold", -24 }, { "cpRatio", 2 }, { "cpKnee", 12 }, { "cpAttack", 30 }, { "cpRelease", 300 }, { "cpAutoGain", 2 } } },
        { "Country Squash", "compressor squash pedal country funk", { { "compOn", 1 }, { "cpStyle", 15 }, { "cpThreshold", -32 }, { "cpRatio", 6 }, { "cpAttack", 4 }, { "cpRelease", 150 }, { "cpAutoGain", 2 } } },
        { "Lead Sustain", "compressor sustain lead upward", { { "compOn", 1 }, { "cpStyle", 9 }, { "cpThreshold", -30 }, { "cpRatio", 4 }, { "cpUpThreshold", -50 }, { "cpUpRatio", 2 }, { "cpAttack", 10 }, { "cpRelease", 250 }, { "cpAutoGain", 2 } } },
        { "Quiet Between Notes", "compressor expander noise hum gate", { { "compOn", 1 }, { "cpStyle", 14 }, { "cpThreshold", -55 }, { "cpRatio", 3 }, { "cpAttack", 1 }, { "cpRelease", 120 }, { "cpHold", 40 } } },
        { "Tempo Pump", "compressor pump tempo sidechain", { { "compOn", 1 }, { "cpStyle", 13 }, { "cpSource", 2 }, { "cpThreshold", -30 }, { "cpRatio", 8 }, { "cpRange", 12 }, { "cpAttack", 1 }, { "cpRelease", 180 }, { "cpTempoLength", 20 } } },
        // the Tremolo and the Envelope filter (PLAN 21); tmSync / efLfoSync: 3 = 1/2, 6 = 1/4, 12 = 1/16
        { "Classic Tremolo", "tremolo amp vintage", { { "tremOn", 1 }, { "tmDepth", 60 }, { "tmRate", 5.5f } } },
        { "Harmonic Tremolo", "tremolo harmonic vintage swirl", { { "tremOn", 1 }, { "tmType", 3 }, { "tmDepth", 85 }, { "tmRate", 4.5f }, { "tmCrossover", 650 } } },
        { "Opto Throb", "tremolo optical throb", { { "tremOn", 1 }, { "tmType", 1 }, { "tmShape", 2 }, { "tmSmooth", 30 }, { "tmDepth", 70 }, { "tmRate", 3.5f } } },
        { "Stereo Pan", "tremolo pan stereo tempo", { { "tremOn", 1 }, { "tmType", 4 }, { "tmDepth", 70 }, { "tmSync", 6 } } },
        { "Stutter 1/16", "tremolo stutter chop tempo", { { "tremOn", 1 }, { "tmShape", 2 }, { "tmSmooth", 5 }, { "tmDepth", 100 }, { "tmSync", 12 } } },
        { "Funk Quack", "filter envelope funk quack", { { "envFilterOn", 1 }, { "efResonance", 70 }, { "efFrom", 300 }, { "efTo", 2500 }, { "efAttack", 3 }, { "efRelease", 120 }, { "efSens", 6 } } },
        { "Auto Wah", "filter wah auto lfo tempo", { { "envFilterOn", 1 }, { "efControl", 1 }, { "efType", 0 }, { "efFrom", 450 }, { "efTo", 1800 }, { "efLfoSync", 3 } } },
        { "Wah Pedal", "filter wah pedal midi expression", { { "envFilterOn", 1 }, { "efControl", 2 }, { "efType", 0 }, { "efFrom", 400 }, { "efTo", 2200 }, { "efResonance", 65 } } },
        // added in 0.6.1: the half-dry vocal quack, a synth-like envelope, and random steps (efLfoShape 5 = Random)
        { "Duck Quack", "filter envelope quack duck vowel wah", { { "envFilterOn", 1 }, { "efType", 0 }, { "efResonance", 70 }, { "efFrom", 300 }, { "efTo", 2000 }, { "efAttack", 2 }, { "efRelease", 200 }, { "efSens", 6 }, { "efMix", 50 } } },
        { "Synth Talk", "filter envelope synth talk", { { "envFilterOn", 1 }, { "efSlope", 1 }, { "efResonance", 80 }, { "efFrom", 200 }, { "efTo", 2500 }, { "efDrive", 6 }, { "efAttack", 3 }, { "efRelease", 250 }, { "efSens", 6 } } },
        { "Robot Steps", "filter random robot steps tempo lfo", { { "envFilterOn", 1 }, { "efControl", 1 }, { "efSlope", 1 }, { "efResonance", 80 }, { "efFrom", 300 }, { "efTo", 3000 }, { "efLfoShape", 5 }, { "efLfoSmooth", 0 }, { "efLfoSync", 12 } } },
        // the Fuzz (PLAN 22), added in 0.7.0; fzVoice: 0 Velvet, 1 Wool, 2 Rasp, 3 Octave
        { "Warm Fuzz", "fuzz warm velvet smooth", { { "fuzzOn", 1 }, { "fzWarmth", 60 }, { "fzLoad", 45 }, { "fzTone", 3800 } } },
        { "Blooming Lead", "fuzz lead sustain bloom warm", { { "fuzzOn", 1 }, { "fzFuzz", 80 }, { "fzWarmth", 20 }, { "fzBloom", 90 }, { "fzBloomTime", 900 }, { "fzTouch", 0 }, { "fzMids", 3 } } },
        { "Wool Wall", "fuzz thick chords rhythm wool", { { "fuzzOn", 1 }, { "fzVoice", 1 }, { "fzFuzz", 75 }, { "fzClarity", 80 }, { "fzBody", 40 }, { "fzTone", 4000 } } },
        { "Tight Rasp", "fuzz riff tight palm mute rasp", { { "fuzzOn", 1 }, { "fzVoice", 2 }, { "fzTight", 160 }, { "fzBody", 45 }, { "fzClarity", 60 }, { "fzWarmth", 30 }, { "fzTouch", 0 } } },
        { "Octave Fuzz", "fuzz octave lead", { { "fuzzOn", 1 }, { "fzVoice", 3 }, { "fzFuzz", 75 }, { "fzLoad", 50 }, { "fzClarity", 0 } } },
        { "Dying Battery", "fuzz starve sputter gate lofi", { { "fuzzOn", 1 }, { "fzStarve", 75 }, { "fzFuzz", 70 }, { "fzBody", 0 }, { "fzTouch", 0 } } },
        { "Clean-up Fuzz", "fuzz touch dynamic volume clean", { { "fuzzOn", 1 }, { "fzTouch", 100 }, { "fzFuzz", 55 }, { "fzWarmth", 55 } } },
    };
    return presets;
}
} // namespace

Presets::Presets (juce::AudioProcessorValueTreeState& s) : state (s), settings (settingsOptions()) {}

juce::File Presets::folder() const
{
    if (folderOverride != juce::File())
        return folderOverride;
    const juce::File chosen (settings.getValue ("presetFolder"));
    if (settings.getValue ("presetFolder").isNotEmpty() && chosen.isDirectory())
        return chosen;
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Kursat/Guitar Tools/Presets");
}

// Another instance (or MIDI Learn) may have written the shared settings file since we read it: read it again first.
void Presets::setSetting (const juce::String& key, const juce::var& value)
{
    settings.reload();
    settings.setValue (key, value);
    settings.saveIfNeeded();
}

// The factory presets are written (again) the first time the list is read, so they always match this version.
// Not earlier: a host scanning plugins should not write files.
void Presets::writeFactory() const
{
    if (factoryWritten)
        return;
    factoryWritten = true;
    const auto dir = folder().getChildFile ("Factory");
    if (! dir.createDirectory())
        return;
    for (const auto& f : factoryPresets())
    {
        juce::ValueTree tree (state.state.getType());
        for (auto* p : state.processor.getParameters())
            if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (p))
            {
                float value = r->convertFrom0to1 (r->getDefaultValue());
                for (const auto& [id, v] : f.values)
                    if (r->paramID == id)
                        value = v;
                juce::ValueTree param ("PARAM");
                param.setProperty ("id", r->paramID, nullptr);
                param.setProperty ("value", value, nullptr);
                tree.appendChild (param, nullptr);
            }
        juce::XmlElement root (presetTag);
        root.setAttribute ("name", f.name);
        root.setAttribute ("tags", f.tags);
        root.addChildElement (tree.createXml().release());
        root.writeTo (dir.getChildFile (juce::File::createLegalFileName (f.name) + extension));
    }
}

std::vector<Presets::Entry> Presets::list (const juce::String& search, bool favouritesOnly) const
{
    writeFactory();
    const auto favourites = juce::StringArray::fromTokens (settings.getValue ("favourites"), "|", "");
    std::vector<Entry> out;
    for (const auto& file : folder().findChildFiles (juce::File::findFiles, true, "*" + extension))
    {
        auto xml = juce::XmlDocument::parse (file);
        if (xml == nullptr || ! xml->hasTagName (presetTag))
            continue;
        Entry e;
        e.file = file;
        e.name = xml->getStringAttribute ("name", file.getFileNameWithoutExtension());
        e.tags = xml->getStringAttribute ("tags");
        e.author = xml->getStringAttribute ("author");
        e.description = xml->getStringAttribute ("description");
        e.folder = file.getParentDirectory().getFileName();
        e.factory = e.folder == "Factory";
        e.favourite = favourites.contains (file.getRelativePathFrom (folder()));
        if (favouritesOnly && ! e.favourite)
            continue;
        if (search.isNotEmpty() && ! (e.name + " " + e.tags + " " + e.folder).containsIgnoreCase (search))
            continue;
        out.push_back (e);
    }
    std::sort (out.begin(), out.end(), [] (const Entry& a, const Entry& b)
               { return a.folder != b.folder ? a.folder < b.folder : a.name.compareIgnoreCase (b.name) < 0; });
    return out;
}

bool Presets::load (const juce::File& file)
{
    auto xml = juce::XmlDocument::parse (file);
    if (xml == nullptr || ! xml->hasTagName (presetTag) || xml->getFirstChildElement() == nullptr)
        return false;
    auto tree = juce::ValueTree::fromXml (*xml->getFirstChildElement());
    if (! tree.hasType (state.state.getType()))
        return false;

    if (! tree.getChildWithProperty ("id", "toneMatch").isValid())   // saved before Tone match: keep its sound
    {
        juce::ValueTree off ("PARAM");
        off.setProperty ("id", "toneMatch", nullptr).setProperty ("value", 0.0f, nullptr);
        tree.appendChild (off, nullptr);
    }
    if (! tree.getChildWithProperty ("id", "cpFloor").isValid())   // saved before the Compressor's Floor: keep its sound
    {
        juce::ValueTree off ("PARAM");
        off.setProperty ("id", "cpFloor", nullptr).setProperty ("value", -100.0f, nullptr);
        tree.appendChild (off, nullptr);
    }
    tree.setProperty (nameProperty, xml->getStringAttribute ("name", file.getFileNameWithoutExtension()), nullptr);
    outeq::upgradeState (tree);   // the Reverb's Post EQ became its EQ (0.5.2)
    state.replaceState (tree);
    currentFile = file;
    if (onLoaded)
        onLoaded();
    return true;
}

bool Presets::write (const juce::File& file, const juce::ValueTree& tree, const juce::String& name, const juce::String& tags,
                     const juce::String& author, const juce::String& description) const
{
    juce::XmlElement root (presetTag);
    root.setAttribute ("name", name.trim());
    root.setAttribute ("tags", tags.trim());
    root.setAttribute ("author", author.trim());
    root.setAttribute ("description", description.trim());
    root.addChildElement (tree.createXml().release());
    return root.writeTo (file);
}

bool Presets::save (const juce::String& name, const juce::String& tags, const juce::String& author, const juce::String& description)
{
    if (name.trim().isEmpty() || ! userFolder().createDirectory())
        return false;
    auto tree = state.copyState();
    tree.setProperty (nameProperty, name.trim(), nullptr);
    const auto file = userFolder().getChildFile (juce::File::createLegalFileName (name.trim()) + extension);
    if (! write (file, tree, name, tags, author, description))
        return false;
    state.state.setProperty (nameProperty, name.trim(), nullptr);
    currentFile = file;
    return true;
}

bool Presets::canSaveCurrent() const
{
    return currentFile.existsAsFile() && currentFile.isAChildOf (folder()) && ! currentFile.isAChildOf (folder().getChildFile ("Factory"));
}

bool Presets::saveCurrent()
{
    if (! canSaveCurrent())
        return false;
    auto xml = juce::XmlDocument::parse (currentFile);
    if (xml == nullptr)
        return false;
    auto tree = state.copyState();
    return write (currentFile, tree, xml->getStringAttribute ("name", currentName()), xml->getStringAttribute ("tags"),
                  xml->getStringAttribute ("author"), xml->getStringAttribute ("description"));
}

// Changes the tags, author and description of a user preset; its settings stay.
bool Presets::setDetails (const juce::File& file, const juce::String& tags, const juce::String& author, const juce::String& description)
{
    auto xml = juce::XmlDocument::parse (file);
    if (xml == nullptr || ! xml->hasTagName (presetTag) || file.isAChildOf (folder().getChildFile ("Factory")))
        return false;
    xml->setAttribute ("tags", tags.trim());
    xml->setAttribute ("author", author.trim());
    xml->setAttribute ("description", description.trim());
    return xml->writeTo (file);
}

void Presets::saveAsDefault()
{
    if (folder().createDirectory())
        write (folder().getChildFile ("Default" + extension), state.copyState(), "Default", "default start", {}, "Loaded by new instances.");
}

void Presets::loadStartup()
{
    const auto file = folder().getChildFile ("Default" + extension);
    if (file.existsAsFile())
        load (file);
}

bool Presets::inSection (const juce::String& section, const juce::String& id)
{
    const juce::String prefix = section == "Delay" ? "dl" : section == "Compressor" ? "cp" : section == "Tremolo" ? "tm" : section == "Fuzz" ? "fz"
                              : section == "Envelope Filter" ? "ef" : "rv";
    return id.startsWith (prefix);
}

juce::Array<juce::File> Presets::sectionPresets (const juce::String& section) const
{
    auto files = sectionFolder (section).findChildFiles (juce::File::findFiles, false, "*.gtsection");
    files.sort();
    return files;
}

bool Presets::saveSection (const juce::String& section, const juce::String& name)
{
    if (name.trim().isEmpty() || ! sectionFolder (section).createDirectory())
        return false;
    juce::XmlElement root ("GuitarToolsSection");
    root.setAttribute ("section", section);
    root.setAttribute ("name", name.trim());
    for (auto* p : state.processor.getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p); ranged != nullptr && inSection (section, ranged->getParameterID()))
        {
            auto* e = root.createNewChildElement ("Param");
            e->setAttribute ("id", ranged->getParameterID());
            e->setAttribute ("value", ranged->convertFrom0to1 (ranged->getValue()));
        }
    if (section == "Delay")   // the modulation's steps and slot routing
        if (const auto mod = state.state.getChildWithName ("DelayMod"); mod.isValid())
            root.addChildElement (mod.createXml().release());
    return root.writeTo (sectionFolder (section).getChildFile (juce::File::createLegalFileName (name.trim()) + ".gtsection"));
}

// Every setting of the section from the file (settings it does not have go back to their defaults); the rest of the
// plugin stays.
bool Presets::loadSection (const juce::File& file)
{
    const auto xml = juce::XmlDocument::parse (file);
    if (xml == nullptr || ! xml->hasTagName ("GuitarToolsSection"))
        return false;
    outeq::upgradeSection (*xml);   // the Reverb's Post EQ became its EQ (0.5.2)
    const auto section = xml->getStringAttribute ("section");
    for (auto* p : state.processor.getParameters())
    {
        auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p);
        if (ranged == nullptr || ! inSection (section, ranged->getParameterID()))
            continue;
        const auto id = ranged->getParameterID();
        float value = ranged->convertFrom0to1 (ranged->getDefaultValue());
        if (id == "cpFloor")
            value = -100.0f;   // a file saved before the Floor: off, so it keeps its sound
        for (auto* e : xml->getChildWithTagNameIterator ("Param"))
            if (e->getStringAttribute ("id") == id)
                value = (float) e->getDoubleAttribute ("value");
        ranged->beginChangeGesture();
        ranged->setValueNotifyingHost (ranged->convertTo0to1 (value));
        ranged->endChangeGesture();
    }
    if (section == "Delay")
    {
        state.state.removeChild (state.state.getChildWithName ("DelayMod"), nullptr);
        if (auto* mod = xml->getChildByName ("DelayMod"))
            state.state.appendChild (juce::ValueTree::fromXml (*mod), nullptr);
    }
    if (onLoaded)
        onLoaded();
    return true;
}

void Presets::restoreFactory()
{
    factoryWritten = false;
    writeFactory();
}

void Presets::setFolder (const juce::File& dir)
{
    setSetting ("presetFolder", dir.getFullPathName());
    factoryWritten = false;
}

bool Presets::programChangesEnabled() const
{
    return settings.getBoolValue ("programChanges", false);
}

void Presets::setProgramChangesEnabled (bool on)
{
    setSetting ("programChanges", on);
}

void Presets::loadProgram (int number)
{
    const auto all = list();
    if (number >= 0 && number < (int) all.size())
        load (all[(size_t) number].file);
}

bool Presets::typeToSearch() const
{
    return settings.getBoolValue ("typeToSearch", true);
}

void Presets::setTypeToSearch (bool on)
{
    setSetting ("typeToSearch", on);
}

bool Presets::remove (const juce::File& file)
{
    return file.isAChildOf (userFolder()) && file.deleteFile();
}

void Presets::step (int direction)
{
    const auto all = list();
    if (all.empty())
        return;
    int index = -1;
    for (int i = 0; i < (int) all.size(); ++i)
        if (all[(size_t) i].name == currentName())
            index = i;
    index = index < 0 ? 0 : (index + direction + (int) all.size()) % (int) all.size();
    load (all[(size_t) index].file);
}

void Presets::setFavourite (const juce::File& file, bool on)
{
    settings.reload();
    auto favourites = juce::StringArray::fromTokens (settings.getValue ("favourites"), "|", "");
    const auto key = file.getRelativePathFrom (folder());
    if (on)
        favourites.addIfNotAlreadyThere (key);
    else
        favourites.removeString (key);
    setSetting ("favourites", favourites.joinIntoString ("|"));
}

juce::String Presets::currentName() const
{
    return state.state.getProperty (nameProperty, "Init").toString();
}
