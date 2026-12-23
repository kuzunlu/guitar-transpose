#pragma once

#include "ControlGrid.h"
#include "PluginProcessor.h"
#include "SectionTools.h"

// The Fuzz's view (PLAN 22). Left: the last few cycles of the guitar (blue) and of what comes out (yellow), standing
// still on the note, each drawn at full height so the shapes can be compared. Right: the last 3 seconds: how loud the
// guitar is (blue area) and the 2nd harmonic's share (yellow line: Warmth, Bloom and Starve together); dark where the
// gate is closed. It only draws while it shows and its View switch is on.
class FuzzDisplay final : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    explicit FuzzDisplay (TransposeProcessor& p);
    ~FuzzDisplay() override;

    void setViewOn (bool on);
    void paint (juce::Graphics& g) override;
    void resized() override;
    void visibilityChanged() override;
    void parentHierarchyChanged() override { updateRunning(); }

private:
    struct Column
    {
        float input = -200.0f, warmth = 0.0f, gate = -1.0f;   // gate -1 = nothing yet
    };

    void timerCallback() override;
    void updateRunning();

    FuzzSection& fuzz;
    bool viewOn = true;
    juce::Rectangle<int> waveArea, historyArea;
    static constexpr double historySeconds = 3.0, waveSeconds = 0.025;
    std::vector<Column> columns;
    int next = 0;
    double columnFill = 0.0;
    Column building;
    float shownLevel = -200.0f;
    std::vector<float> ringIn, ringOut;   // the newest waves
    size_t ringPos = 0;
    std::vector<float> shownIn, shownOut; // the piece on the screen
};

// The Fuzz tab: a header row (on/off, Voice, section presets, view on/off, the section meter), the view and the
// controls.
class FuzzPage final : public juce::Component, private juce::AsyncUpdater
{
public:
    explicit FuzzPage (TransposeProcessor& p);

    void paint (juce::Graphics& g) override;
    void resized() override;
    void visibilityChanged() override;
    gt::ControlGrid& controls() { return grid; }   // for the tests

private:
    void updateUsed();
    void handleAsyncUpdate() override { updateUsed(); }

    TransposeProcessor& proc;
    FuzzDisplay display;
    gt::ControlGrid grid;
    gt::PowerButton fuzzOn { "Fuzz" };
    juce::ToggleButton viewOn { "View" };
    juce::ComboBox voice;
    juce::TextButton sectionPresets { "Presets" };
    gt::SectionMeter meter;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> onAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> voiceAttachment;
    std::unique_ptr<juce::ParameterAttachment> viewAttachment;
    std::vector<std::unique_ptr<juce::ParameterAttachment>> watchers;   // settings that change which controls are used
    juce::Rectangle<int> header;
};
