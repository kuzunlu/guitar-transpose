#pragma once

#include "ControlGrid.h"
#include "PluginProcessor.h"
#include "SectionTools.h"

// The Tremolo's view (PLAN 21.1). Left: one cycle of the wave as a volume curve (Harmonic: the lows and the highs;
// Pan: the left side), with a dot for each side where it is now. Right: the volume of the last 3 seconds (left side
// yellow, right side blue) and a tick at every pick heard. It only measures and draws while it shows and its View
// switch is on.
class TremoloDisplay final : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    explicit TremoloDisplay (TransposeProcessor& p);
    ~TremoloDisplay() override;

    void setViewOn (bool on);
    void paint (juce::Graphics& g) override;
    void resized() override;
    void visibilityChanged() override;
    void parentHierarchyChanged() override { updateRunning(); }

private:
    struct Column
    {
        float left = -1.0f, right = -1.0f;   // the lowest volume in the column; -1 = nothing
        bool pick = false;
    };

    void timerCallback() override;
    void updateRunning();

    TremoloSection& trem;
    bool viewOn = true;
    juce::Rectangle<int> waveArea, historyArea;
    static constexpr double historySeconds = 3.0;
    std::vector<Column> columns;
    int next = 0;
    double columnFill = 0.0;
    Column building;
    float dotCycles = 0.0f;
    bool live = false;
    int quietTicks = 100;
};

// The Tremolo tab: a header row (on/off, Type, section presets, view on/off, the section meter), the view, and the
// controls. The Harmonic settings show only with Type Harmonic; controls that do nothing with the current settings
// are dimmed.
class TremoloPage final : public juce::Component, private juce::AsyncUpdater
{
public:
    explicit TremoloPage (TransposeProcessor& p);

    void paint (juce::Graphics& g) override;
    void resized() override;
    void visibilityChanged() override;
    gt::ControlGrid& controls() { return grid; }   // for the tests

private:
    void updateUsed();
    void handleAsyncUpdate() override { updateUsed(); }

    TransposeProcessor& proc;
    TremoloDisplay display;
    gt::ControlGrid grid;
    gt::PowerButton tremOn { "Tremolo" };
    juce::ToggleButton viewOn { "View" };
    juce::ComboBox type;
    juce::TextButton sectionPresets { "Presets" };
    gt::SectionMeter meter;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> onAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> typeAttachment;
    std::unique_ptr<juce::ParameterAttachment> viewAttachment;
    std::vector<std::unique_ptr<juce::ParameterAttachment>> watchers;   // settings that change which controls are used
    juce::Rectangle<int> header;
};
