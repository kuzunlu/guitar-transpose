#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

// Presets for all the plugin's settings (PLAN 17.2, Extras). Files in Documents/Kursat/Guitar Tools/Presets; the
// factory presets are written into its "Factory" folder. Each preset has a name and tags; favourites are remembered
// in the settings file. Loading keeps the reverb Mix when Lock Mix is on, and never changes the view switches.
class Presets
{
public:
    explicit Presets (juce::AudioProcessorValueTreeState& state);

    struct Entry
    {
        juce::File file;
        juce::String name, tags, folder;
        bool factory = false, favourite = false;
    };

    // All presets whose name, tags or folder contain `search` (any case), sorted by folder then name.
    std::vector<Entry> list (const juce::String& search = {}, bool favouritesOnly = false) const;

    bool load (const juce::File& file);
    bool save (const juce::String& name, const juce::String& tags);   // as a user preset; overwrites one of that name
    bool remove (const juce::File& file);                             // user presets only
    void step (int direction);                                         // the next or previous preset in the list
    void setFavourite (const juce::File& file, bool on);

    juce::String currentName() const;
    juce::File folder() const;

    std::function<void()> onLoaded;   // the processor stores an undo step

private:
    void writeFactory() const;
    juce::File userFolder() const { return folder().getChildFile ("User"); }

    juce::AudioProcessorValueTreeState& state;
    mutable juce::PropertiesFile settings;
    mutable bool factoryWritten = false;
};
