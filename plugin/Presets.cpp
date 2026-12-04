#include "Presets.h"

namespace
{
const juce::String extension = ".gtpreset";
const juce::Identifier presetTag { "GuitarToolsPreset" }, nameProperty { "presetName" };
const char* keptIds[] = { "rvLockMix", "rvView", "dbView", "dlLockMix", "dlView", "cpLockMix", "cpView" };   // settings of the window, not of the sound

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
        { "Studio Chamber", "reverb chamber room", { { "reverbOn", 1 }, { "rvStyle", 3 }, { "rvSpace", 45 }, { "rvMix", 22 }, { "rvPredelay", 15 } } },
        { "Amp Spring", "reverb spring amp surf", { { "reverbOn", 1 }, { "rvStyle", 4 }, { "rvSpace", 40 }, { "rvMix", 30 }, { "rvDistance", 15 }, { "rvBrightness", 55 } } },
        { "Shimmer Pad", "reverb shimmer ambient pad", { { "reverbOn", 1 }, { "rvStyle", 5 }, { "rvSpace", 85 }, { "rvMix", 45 }, { "rvShimmer", 60 }, { "rvCharacter", 40 }, { "rvPredelay", 40 } } },
        { "Ambient Freeze","reverb ambient freeze pad", { { "reverbOn", 1 }, { "rvSpace", 96 }, { "rvDecay", 200 }, { "rvMix", 55 }, { "rvCharacter", 75 }, { "rvDistance", 70 } } },
        { "Drop D (-2 st)", "transpose tuning", { { "transpose", -2 } } },
        // the Compressor (PLAN 19); none of them changes the latency (no Max lookahead, no oversampling)
        { "Gentle Glue", "compressor glue gentle", { { "compOn", 1 }, { "cpStyle", 2 }, { "cpThreshold", -24 }, { "cpRatio", 2 }, { "cpKnee", 12 }, { "cpAttack", 30 }, { "cpRelease", 300 }, { "cpAutoGain", 2 } } },
        { "Country Squash", "compressor squash pedal country funk", { { "compOn", 1 }, { "cpStyle", 15 }, { "cpThreshold", -32 }, { "cpRatio", 6 }, { "cpAttack", 4 }, { "cpRelease", 150 }, { "cpAutoGain", 2 } } },
        { "Lead Sustain", "compressor sustain lead upward", { { "compOn", 1 }, { "cpStyle", 9 }, { "cpThreshold", -30 }, { "cpRatio", 4 }, { "cpUpThreshold", -50 }, { "cpUpRatio", 2 }, { "cpAttack", 10 }, { "cpRelease", 250 }, { "cpAutoGain", 2 } } },
        { "Quiet Between Notes", "compressor expander noise hum gate", { { "compOn", 1 }, { "cpStyle", 14 }, { "cpThreshold", -55 }, { "cpRatio", 3 }, { "cpAttack", 1 }, { "cpRelease", 120 }, { "cpHold", 40 } } },
        { "Tempo Pump", "compressor pump tempo sidechain", { { "compOn", 1 }, { "cpStyle", 13 }, { "cpSource", 2 }, { "cpThreshold", -30 }, { "cpRatio", 8 }, { "cpRange", 12 }, { "cpAttack", 1 }, { "cpRelease", 180 }, { "cpTempoLength", 20 } } },
    };
    return presets;
}

void setValue (juce::ValueTree& tree, const juce::String& id, const juce::var& value)
{
    auto child = tree.getChildWithProperty ("id", id);
    if (child.isValid())
        child.setProperty ("value", value, nullptr);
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

    auto keep = [&] (const char* id)
    {
        if (auto* p = state.getParameter (id))
            setValue (tree, id, p->convertFrom0to1 (p->getValue()));
    };
    for (const char* id : keptIds)
        keep (id);
    if (state.getRawParameterValue ("rvLockMix")->load() > 0.5f)
        keep ("rvMix");
    if (state.getRawParameterValue ("dlLockMix")->load() > 0.5f)
        keep ("dlMix");
    if (state.getRawParameterValue ("cpLockMix")->load() > 0.5f)
        keep ("cpMix");

    if (! tree.getChildWithProperty ("id", "toneMatch").isValid())   // saved before Tone match: keep its sound
    {
        juce::ValueTree off ("PARAM");
        off.setProperty ("id", "toneMatch", nullptr).setProperty ("value", 0.0f, nullptr);
        tree.appendChild (off, nullptr);
    }
    tree.setProperty (nameProperty, xml->getStringAttribute ("name", file.getFileNameWithoutExtension()), nullptr);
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
    if (auto* lock = state.getParameter ("rvLockMix"))
        lock->setValueNotifyingHost (settings.getBoolValue ("lockMixDefault", false) ? 1.0f : 0.0f);
    if (auto* lock = state.getParameter ("dlLockMix"))
        lock->setValueNotifyingHost (settings.getBoolValue ("delayLockMixDefault", false) ? 1.0f : 0.0f);
}

void Presets::setLockMixDefault (bool on)
{
    setSetting ("lockMixDefault", on);
}

bool Presets::inSection (const juce::String& section, const juce::String& id)
{
    const juce::String prefix = section == "Delay" ? "dl" : section == "Compressor" ? "cp" : "rv";
    // the view switches and Lock Mix belong to the window, not to the sound
    return id.startsWith (prefix) && ! id.endsWith ("LockMix") && ! id.endsWith ("View") && ! id.endsWith ("Analyzer");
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
// plugin stays. Lock Mix keeps the section's Mix.
bool Presets::loadSection (const juce::File& file)
{
    const auto xml = juce::XmlDocument::parse (file);
    if (xml == nullptr || ! xml->hasTagName ("GuitarToolsSection"))
        return false;
    const auto section = xml->getStringAttribute ("section");
    const juce::String prefix = section == "Delay" ? "dl" : section == "Compressor" ? "cp" : "rv";
    const bool lockMix = state.getRawParameterValue (prefix + "LockMix")->load() > 0.5f;
    for (auto* p : state.processor.getParameters())
    {
        auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p);
        if (ranged == nullptr || ! inSection (section, ranged->getParameterID()))
            continue;
        const auto id = ranged->getParameterID();
        if (lockMix && id == prefix + "Mix")
            continue;
        float value = ranged->convertFrom0to1 (ranged->getDefaultValue());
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

void Presets::setDelayLockMixDefault (bool on)
{
    setSetting ("delayLockMixDefault", on);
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
