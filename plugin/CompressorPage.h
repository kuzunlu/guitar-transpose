#pragma once

#include "CompressorDisplay.h"
#include "Controls.h"
#include "PluginProcessor.h"
#include "SectionTools.h"

// Learn (PLAN 19.1): pick how much to turn the loudest notes down, play for 10 seconds, and it sets Threshold and Gain
// once. Click again while it listens to stop.
class CompressorLearnButton final : public juce::TextButton, private juce::Timer
{
public:
    explicit CompressorLearnButton (TransposeProcessor& p);
    ~CompressorLearnButton() override;

    void start (double reductionDb);   // also used by the tests
    void finish();                     // uses what was heard so far
    bool tellUser = true;              // show the result in a message box (the tests read lastMessage instead)
    juce::String lastMessage;

private:
    void clicked() override;
    void timerCallback() override;
    void drain();

    TransposeProcessor& proc;
    CompressorSection& comp;
    std::vector<float> levels;
    double reduction = 6.0;
};

// The Compressor tab (PLAN 19): a header row (on/off, style, Learn, section presets, Lock Mix, view on/off, the
// section meter, Max lookahead and Oversampling), the display, and the controls on three small tabs: Compression,
// Side chain (with the side-chain EQ view) and Output.
class CompressorPage final : public juce::Component
{
public:
    explicit CompressorPage (TransposeProcessor& p);

    void paint (juce::Graphics& g) override;
    void resized() override;
    void visibilityChanged() override;   // JUCE tells only this page, not its views, when the tab is shown or hidden
    void showTab (int tab);

private:
    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;
    using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;

    struct Cell
    {
        int tab = 0, column = 0, row = 0;
        juce::Label label;
        std::unique_ptr<gt::FineSlider> slider;
        std::unique_ptr<juce::ComboBox> combo;
        std::unique_ptr<juce::ToggleButton> toggle;
        std::unique_ptr<SliderAttachment> sliderAttachment;
        std::unique_ptr<ComboAttachment> comboAttachment;
        std::unique_ptr<ButtonAttachment> buttonAttachment;
        juce::Component* control() const;
    };

    void addTab (const juce::String& name, const juce::String& tip);
    void nextColumn();
    Cell& add (const juce::String& name, const juce::String& tip);
    Cell& addSlider (const juce::String& id, const juce::String& name, const juce::String& tip);
    Cell& addCombo (const juce::String& id, const juce::String& name, const juce::String& tip);
    Cell& addToggle (const juce::String& id, const juce::String& name, const juce::String& tip);
    void headerCombo (juce::ComboBox& box, std::unique_ptr<ComboAttachment>& attachment, const juce::String& id, const juce::String& tip);

    TransposeProcessor& proc;
    CompressorDisplay display;
    CompressorEqView eqView;
    juce::ToggleButton compOn { "Compressor" }, lockMix { "Lock Mix" }, viewOn { "View" };
    juce::ComboBox style, maxLookahead, oversampling;
    juce::Label maxLookaheadLabel, oversamplingLabel;
    CompressorLearnButton learn { proc };
    juce::TextButton sectionPresets { "Presets" };
    gt::SectionMeter meter;
    std::unique_ptr<ButtonAttachment> onAttachment, lockMixAttachment;
    std::unique_ptr<ComboAttachment> styleAttachment, maxLookaheadAttachment, oversamplingAttachment;
    std::unique_ptr<juce::ParameterAttachment> viewAttachment;

    std::vector<std::unique_ptr<juce::TextButton>> tabButtons;
    std::vector<std::unique_ptr<Cell>> cells;
    int buildTab = 0, buildColumn = 0, buildRow = 0, currentTab = 0;
    static constexpr int rowsPerColumn = 5;
    juce::Rectangle<int> header;
};
