#pragma once

#include "DoublerView.h"
#include "PluginProcessor.h"
#include "ReverbPage.h"
#include "Theme.h"
#include "Toolbar.h"

// Tabs, in the order the sound goes through the sections. Tab 1: Transpose and Doubler, with the doubler's picture.
// Tab 2: Reverb.
class GuitarToolsEditor final : public juce::AudioProcessorEditor, public juce::FileDragAndDropTarget, private juce::ChangeListener
{
public:
    explicit GuitarToolsEditor (TransposeProcessor& p);
    ~GuitarToolsEditor() override;

    void paint (juce::Graphics& g) override;
    void resized() override;
    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int, int) override;

private:
    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;

    // A label, a horizontal slider with its value on the right, and the link to the parameter.
    struct Row
    {
        juce::Label label;
        juce::Slider slider { juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight };
        std::unique_ptr<SliderAttachment> attachment;
    };

    Row& addRow (std::vector<std::unique_ptr<Row>>& rows, const juce::String& id, const juce::String& name, const juce::String& tip);
    static void layoutRows (std::vector<std::unique_ptr<Row>>& rows, int first, int count, juce::Rectangle<int> area, int columns);
    void newTakes();
    void showTab (int tab);
    void changeListenerCallback (juce::ChangeBroadcaster*) override;

    TransposeProcessor& proc;
    gt::theme::LookAndFeel lnf;
    gt::theme::DelayedTooltipWindow tooltips { this };

    juce::ToggleButton transposeOn { "Transpose (beta)" };
    juce::ToggleButton doublerOn { "Doubler" };
    juce::Label modeLabel, takesLabel;
    juce::ComboBox mode, takes;
    juce::TextButton newTakesButton { "New takes" };
    juce::ToggleButton doublerViewOn { "View" };
    std::unique_ptr<juce::ParameterAttachment> doublerViewAttachment;
    std::vector<std::unique_ptr<Row>> transposeRows, doublerRows;

    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> transposeOnAttachment, doublerOnAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> modeAttachment, takesAttachment;

    DoublerView view;
    juce::Rectangle<int> transposePanel, doublerPanel;

    juce::TabbedButtonBar tabs { juce::TabbedButtonBar::TabsAtTop };
    ReverbPage reverbPage;
    Toolbar toolbar;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GuitarToolsEditor)
};
