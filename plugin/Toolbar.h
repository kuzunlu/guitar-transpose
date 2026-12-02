#pragma once

#include "PluginProcessor.h"

// The bar in the window's header: presets (previous, browser, next), Undo/Redo, A/B/Copy, MIDI Learn, Bypass and
// the Size menu. It refreshes itself a few times a second (the history and MIDI state live in the processor).
class Toolbar final : public juce::Component, private juce::Timer
{
public:
    explicit Toolbar (TransposeProcessor& p);
    ~Toolbar() override;

    void resized() override;
    void importIr (const juce::File& file);   // also used by drag and drop on the window
    void chooseIr();                          // file chooser, then importIr
    void openOther();                         // file chooser, then load that preset
    void chooseFolder();                      // file chooser, then use that preset folder
    void saveAs();                            // name, tags, author and description, then save

    // set by the editor: the window size, fit to screen, and the output meter
    std::function<void (float)> onScale;
    std::function<void()> onFitScreen;
    std::function<void (bool)> onMeter;
    std::function<bool()> meterShown;

private:
    void timerCallback() override;
    void showBrowser();
    void showMidiMenu();
    void showSizeMenu();

    TransposeProcessor& proc;
    juce::TextButton prev { "<" }, presetButton, next { ">" }, undo { "Undo" }, redo { "Redo" }, a { "A" }, b { "B" },
        copy { "Copy" }, midi { "MIDI" }, bypass { "Bypass" }, size { "Size" };
    std::unique_ptr<juce::ButtonParameterAttachment> bypassAttachment;
    std::unique_ptr<juce::FileChooser> chooser;   // here, not in the browser: the browser closes when the chooser opens
};

// The preset list, shown in a call-out under the preset name: search, favourites, folders, tags, the details of a
// preset (author, description, tags: editable for your own presets), save, delete, IR import and the options menu.
// Keys: up/down choose, Enter loads and closes, Right loads and stays, [ and ] previous/next, Esc closes; typing
// goes into the search box (Type To Search).
class PresetBrowser final : public juce::Component, private juce::ListBoxModel
{
public:
    PresetBrowser (TransposeProcessor& p, Toolbar& toolbar);

    void resized() override;
    void paint (juce::Graphics& g) override;
    bool keyPressed (const juce::KeyPress& key) override;
    void visibilityChanged() override;

private:
    int getNumRows() override { return (int) entries.size(); }
    void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected) override;
    void listBoxItemClicked (int row, const juce::MouseEvent& e) override;
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override;
    void selectedRowsChanged (int row) override;
    void refresh();
    void close();
    void showOptions();
    void saveDetails();

    TransposeProcessor& proc;
    Toolbar& toolbar;
    juce::TextEditor search;
    juce::ToggleButton favouritesOnly { "Favourites" };
    juce::ListBox list;
    juce::TextButton save { "Save" }, saveAs { "Save as..." }, remove { "Delete" }, importIr { "Import IR..." }, options { "Options" };
    juce::Label detailsTitle;
    juce::TextEditor author, description, tags;
    std::vector<Presets::Entry> entries;
    std::vector<int> programs;   // MIDI program number of each row (its place in the full list)
};

// The output level of the plugin, left and right, with a peak hold. Updated 30 times a second while it shows.
class OutputMeter final : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    explicit OutputMeter (TransposeProcessor& p);
    void paint (juce::Graphics& g) override;
    void visibilityChanged() override;

private:
    void timerCallback() override;

    TransposeProcessor& proc;
    std::array<float, 2> level { -90.0f, -90.0f }, hold { -90.0f, -90.0f };
    std::array<int, 2> holdFrames {};
    int limitFrames = 0;
};
