#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

// Presets for all the plugin's settings (PLAN 17.2, Extras). Files in Documents/Kursat/Guitar Tools/Presets (the
// folder can be changed); the factory presets are written into its "Factory" folder. Each preset has a name, tags,
// an author and a description; favourites are remembered in the settings file. Loading keeps the reverb Mix when
// Lock Mix is on, and never changes the view switches. "Default.gtpreset" in the folder is loaded by new instances.
class Presets
{
public:
    explicit Presets (juce::AudioProcessorValueTreeState& state);

    struct Entry
    {
        juce::File file;
        juce::String name, tags, folder, author, description;
        bool factory = false, favourite = false;
    };

    // All presets whose name, tags or folder contain `search` (any case), sorted by folder then name.
    std::vector<Entry> list (const juce::String& search = {}, bool favouritesOnly = false) const;

    bool load (const juce::File& file);
    // as a user preset; overwrites one of that name
    bool save (const juce::String& name, const juce::String& tags, const juce::String& author = {}, const juce::String& description = {});
    bool saveCurrent();                                                // overwrites the loaded user preset (false: none loaded)
    bool canSaveCurrent() const;
    bool setDetails (const juce::File& file, const juce::String& tags, const juce::String& author, const juce::String& description);
    bool remove (const juce::File& file);                             // user presets only
    void step (int direction);                                         // the next or previous preset in the list
    void setFavourite (const juce::File& file, bool on);

    void saveAsDefault();                     // the current settings become the start of new instances
    void loadStartup();                       // new instance: the Default preset and the Lock Mix default
    void setLockMixDefault (bool on);
    void setDelayLockMixDefault (bool on);
    void restoreFactory();                    // writes the factory presets again
    void setFolder (const juce::File& dir);   // an empty File: back to the standard folder

    // MIDI program changes load presets: bank * 128 + program is the index in the full list.
    bool programChangesEnabled() const;
    void setProgramChangesEnabled (bool on);
    void loadProgram (int number);
    bool typeToSearch() const;
    void setTypeToSearch (bool on);

    juce::String currentName() const;
    juce::File folder() const;

    // Section presets ("Delay", "Reverb"): only that section's settings, in Sections/<section> in the preset folder.
    juce::File sectionFolder (const juce::String& section) const { return folder().getChildFile ("Sections").getChildFile (section); }
    juce::Array<juce::File> sectionPresets (const juce::String& section) const;
    bool saveSection (const juce::String& section, const juce::String& name);
    bool loadSection (const juce::File& file);
    static bool inSection (const juce::String& section, const juce::String& id);

    std::function<void()> onLoaded;   // the processor stores an undo step
    juce::File folderOverride;        // the plugin tests: use this folder instead (never saved)

private:
    void writeFactory() const;
    void setSetting (const juce::String& key, const juce::var& value);
    bool write (const juce::File& file, const juce::ValueTree& tree, const juce::String& name, const juce::String& tags,
                const juce::String& author, const juce::String& description) const;
    juce::File userFolder() const { return folder().getChildFile ("User"); }

    juce::AudioProcessorValueTreeState& state;
    mutable juce::PropertiesFile settings;
    mutable bool factoryWritten = false;
    juce::File currentFile;   // the preset loaded or saved last
};
