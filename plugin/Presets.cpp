#include "Presets.h"

namespace
{
const juce::String extension = ".gtpreset";
const juce::Identifier presetTag { "GuitarToolsPreset" }, nameProperty { "presetName" };
const char* keptIds[] = { "rvLockMix", "rvView", "dbView" };   // settings of the window, not of the sound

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
        { "Ambient Freeze", "reverb ambient freeze pad", { { "reverbOn", 1 }, { "rvSpace", 96 }, { "rvDecay", 200 }, { "rvMix", 55 }, { "rvCharacter", 75 }, { "rvDistance", 70 } } },
        { "Drop D (-2 st)", "transpose tuning", { { "transpose", -2 } } },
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
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Kursat/Guitar Tools/Presets");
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

    tree.setProperty (nameProperty, xml->getStringAttribute ("name", file.getFileNameWithoutExtension()), nullptr);
    state.replaceState (tree);
    if (onLoaded)
        onLoaded();
    return true;
}

bool Presets::save (const juce::String& name, const juce::String& tags)
{
    if (name.trim().isEmpty() || ! userFolder().createDirectory())
        return false;
    auto tree = state.copyState();
    tree.setProperty (nameProperty, name.trim(), nullptr);
    juce::XmlElement root (presetTag);
    root.setAttribute ("name", name.trim());
    root.setAttribute ("tags", tags.trim());
    root.addChildElement (tree.createXml().release());
    if (! root.writeTo (userFolder().getChildFile (juce::File::createLegalFileName (name.trim()) + extension)))
        return false;
    state.state.setProperty (nameProperty, name.trim(), nullptr);
    return true;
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
    auto favourites = juce::StringArray::fromTokens (settings.getValue ("favourites"), "|", "");
    const auto key = file.getRelativePathFrom (folder());
    if (on)
        favourites.addIfNotAlreadyThere (key);
    else
        favourites.removeString (key);
    settings.setValue ("favourites", favourites.joinIntoString ("|"));
    settings.saveIfNeeded();
}

juce::String Presets::currentName() const
{
    return state.state.getProperty (nameProperty, "Init").toString();
}
