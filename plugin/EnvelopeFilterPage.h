#pragma once

#include "ControlGrid.h"
#include "PluginProcessor.h"
#include "SectionTools.h"

// The Envelope filter's view (PLAN 21.2). Main area: the filter's curve right now (left side yellow, right side
// blue when they differ), the sweep range between From and To (shaded) and a line where the filter sits. Under it:
// where the filter was over the last 3 seconds. Right: the envelope bar (how hard you play, after Sensitivity).
// It only measures and draws while it shows and its View switch is on.
class EnvelopeFilterDisplay final : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    explicit EnvelopeFilterDisplay (TransposeProcessor& p);
    ~EnvelopeFilterDisplay() override;

    void setViewOn (bool on);
    void paint (juce::Graphics& g) override;
    void resized() override;
    void visibilityChanged() override;
    void parentHierarchyChanged() override { updateRunning(); }

private:
    struct Column
    {
        float left = 0.0f, right = 0.0f;   // Hz; 0 = nothing
    };

    void timerCallback() override;
    void updateRunning();
    float xOf (double freq) const;

    EnvelopeFilterSection& filter;
    bool viewOn = true;
    juce::Rectangle<int> curveArea, historyArea, envelopeArea;
    static constexpr double historySeconds = 3.0;
    std::vector<Column> columns;
    int next = 0;
    double columnFill = 0.0;
    Column building;
    float freqLeft = 1000.0f, freqRight = 1000.0f, envelope = 0.0f;
    bool live = false;
    int quietTicks = 100;
};

// The Envelope filter tab: a header row (on/off, Control, section presets, view on/off, the section meter), the
// view, and the controls. Controls that do nothing with the current Control are dimmed.
class EnvelopeFilterPage final : public juce::Component, private juce::AsyncUpdater
{
public:
    explicit EnvelopeFilterPage (TransposeProcessor& p);

    void paint (juce::Graphics& g) override;
    void resized() override;
    void visibilityChanged() override;
    gt::ControlGrid& controls() { return grid; }   // for the tests

private:
    void updateUsed();
    void handleAsyncUpdate() override { updateUsed(); }

    TransposeProcessor& proc;
    EnvelopeFilterDisplay display;
    gt::ControlGrid grid;
    gt::PowerButton filterOn { "Envelope Filter" };
    juce::ToggleButton viewOn { "View" };
    juce::ComboBox control;
    juce::TextButton sectionPresets { "Presets" };
    gt::SectionMeter meter;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> onAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> controlAttachment;
    std::unique_ptr<juce::ParameterAttachment> viewAttachment;
    std::vector<std::unique_ptr<juce::ParameterAttachment>> watchers;
    juce::Rectangle<int> header;
};
