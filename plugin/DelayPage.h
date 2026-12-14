#pragma once

#include "Controls.h"
#include "DelayEchoView.h"
#include "DelayFilterView.h"
#include "DelayModPanel.h"
#include "OutputEqView.h"
#include "PluginProcessor.h"
#include "SectionTools.h"

// The Delay tab (PLAN 18): a header row (on/off, mode, style, freeze, reverse, tap tempo, the order of
// Delay and Reverb, the analyzer, the EQ button, view on/off), the echo view and the filter view (or the EQ in their
// place), the controls on six small tabs,
// and the modulation panel at the bottom.
// Modulation: drag a source's dot from the panel onto any control (a new slot). A modulated control shows a dot in
// its source's colour by its name and a mark where modulation moves it; click the name to see its slots,
// right-click it to add or remove modulation.
class DelayPage final : public juce::Component, public juce::DragAndDropContainer, public juce::DragAndDropTarget, private juce::Timer
{
public:
    explicit DelayPage (TransposeProcessor& p);
    ~DelayPage() override;

    void paint (juce::Graphics& g) override;
    void resized() override;
    void visibilityChanged() override;   // JUCE tells only this page, not its views, when the tab is shown
    void mouseDown (const juce::MouseEvent& e) override;   // from the controls' names

    bool isInterestedInDragSource (const SourceDetails& details) override;
    void itemDragEnter (const SourceDetails& details) override;
    void itemDragMove (const SourceDetails& details) override;
    void itemDragExit (const SourceDetails& details) override;
    void itemDropped (const SourceDetails& details) override;

private:
    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;
    using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;

    struct Cell
    {
        juce::String id;
        int tab = 0, column = 0, row = 0, target = -1;
        juce::Label label;
        std::unique_ptr<gt::FineSlider> slider;
        std::unique_ptr<juce::ComboBox> combo;
        std::unique_ptr<juce::ToggleButton> toggle;
        std::unique_ptr<SliderAttachment> sliderAttachment;
        std::unique_ptr<ComboAttachment> comboAttachment;
        std::unique_ptr<ButtonAttachment> buttonAttachment;
        juce::Component* control() const;
    };

    // The marks of modulation over the controls; it takes no mouse clicks.
    class Overlay final : public juce::Component
    {
    public:
        explicit Overlay (DelayPage& p) : page (p) { setInterceptsMouseClicks (false, false); }
        void paint (juce::Graphics& g) override;
        DelayPage& page;
    };

    Cell& addSlider (const juce::String& id, const juce::String& name, const juce::String& tip);
    Cell& addCombo (const juce::String& id, const juce::String& name, const juce::String& tip);
    Cell& addToggle (const juce::String& id, const juce::String& name, const juce::String& tip);
    Cell& add (const juce::String& id, const juce::String& name, const juce::String& tip);
    void nextColumn();
    void addTab (const juce::String& name, const juce::String& tip);
    void showTab (int tab);
    void timerCallback() override;
    void updateEnabled();
    Cell* cellAt (juce::Point<int> pos);
    std::vector<int> slotsOf (const juce::String& id);
    void modulationMenu (Cell& cell);
    void addSlot (int source, const juce::String& id);
    void applyStyle (int index);
    void tapTempo();
    juce::ToggleButton& addHeaderToggle (juce::ToggleButton& b, const juce::String& id, const juce::String& tip);

    TransposeProcessor& proc;
    DelaySection& delay;
    DelayEchoView echoView;
    DelayFilterView filterView;
    DelayModPanel modPanel;
    OutputEqView outputEq;   // in place of the echo and filter views while the EQ button is on
    Overlay overlay { *this };

    gt::PowerButton delayOn { "Delay" };
    juce::ToggleButton freeze { "Freeze" }, reverse { "Reverse" }, viewOn { "View" };
    juce::ComboBox mode, style, order, analyzer;
    juce::TextButton tapButton { "Tap" }, tapsMode { "Taps" }, patterns { "Pattern" }, sectionPresets { "Delay presets" }, eqButton { "EQ" };
    gt::PowerButton eqPower { "" };   // the whole EQ on or off, beside the EQ button
    void showEq (bool show);
    gt::SectionMeter meter;
    std::unique_ptr<ComboAttachment> modeAttachment, orderAttachment;
    std::vector<std::unique_ptr<ButtonAttachment>> buttonAttachments;
    std::unique_ptr<juce::ParameterAttachment> styleAttachment, viewAttachment, analyzerAttachment;

    std::vector<std::unique_ptr<Cell>> cells;
    std::vector<std::unique_ptr<juce::TextButton>> tabButtons;
    int currentTab = 0, buildTab = 0, buildColumn = 0, buildRow = 0;
    static constexpr int rowsPerColumn = 5, columns = 5;

    juce::Rectangle<int> header, controlsArea;
    bool dragActive = false;
    Cell* dragHover = nullptr;
    std::vector<double> taps;   // tap tempo: the times of the last clicks
    int enabledSignature = -1;
};
