#pragma once

#include "PluginProcessor.h"

// The bar in the window's header: presets (previous, browser, next), Undo/Redo, A/B/Copy and MIDI Learn.
// It refreshes itself a few times a second (the history and MIDI state live in the processor).
class Toolbar final : public juce::Component, private juce::Timer
{
public:
    explicit Toolbar (TransposeProcessor& p);

    void resized() override;
    void importIr (const juce::File& file);   // also used by drag and drop on the window
    void chooseIr();                          // file chooser, then importIr
    void saveAs();                            // name and tags, then save

private:
    void timerCallback() override;
    void showBrowser();
    void showMidiMenu();

    TransposeProcessor& proc;
    juce::TextButton prev { "<" }, presetButton, next { ">" }, undo { "Undo" }, redo { "Redo" }, a { "A" }, b { "B" },
        copy { "Copy" }, midi { "MIDI" };
    std::unique_ptr<juce::FileChooser> chooser;   // here, not in the browser: the browser closes when the chooser opens
};

// The preset list, shown in a call-out under the preset name: search, favourites, tags, save, delete, IR import.
class PresetBrowser final : public juce::Component, private juce::ListBoxModel
{
public:
    PresetBrowser (TransposeProcessor& p, Toolbar& toolbar);

    void resized() override;
    void paint (juce::Graphics& g) override;

private:
    int getNumRows() override { return (int) entries.size(); }
    void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected) override;
    void listBoxItemClicked (int row, const juce::MouseEvent& e) override;
    void refresh();
    void close();

    TransposeProcessor& proc;
    Toolbar& toolbar;
    juce::TextEditor search;
    juce::ToggleButton favouritesOnly { "Favourites" };
    juce::ListBox list;
    juce::TextButton save { "Save..." }, remove { "Delete" }, importIr { "Import IR..." }, openFolder { "Open folder" };
    std::vector<Presets::Entry> entries;
};
