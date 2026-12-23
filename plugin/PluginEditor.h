#pragma once

#include "Controls.h"
#include "KnobLayout.h"
#include "CompressorPage.h"
#include "SectionTools.h"
#include "DelayPage.h"
#include "DoublerView.h"
#include "EnvelopeFilterPage.h"
#include "FuzzPage.h"
#include "PluginProcessor.h"
#include "ReverbPage.h"
#include "StudioPage.h"
#include "Theme.h"
#include "Toolbar.h"
#include "TremoloPage.h"

// The plugin's window at its normal size (1080 x 740). Tabs, in the order the sound goes through the sections.
// Tab 1: Compressor. Tab 2: Envelope Filter. Tab 3: Transpose and Doubler, with the doubler's picture. Tab 4: Fuzz
// (its sound goes between Transpose and Doubler). Tab 5: Tremolo. Tab 6: Delay. Tab 7: Reverb. Tab 8: Studio render. The window opens on Transpose and Doubler.
// Learn (Tone match): listens to about 20 s of playing, sets Pickup and Resonance once, then stops listening.
class LearnButton final : public juce::TextButton, private juce::Timer
{
public:
    explicit LearnButton (TransposeProcessor& p);

private:
    void clicked() override;
    void timerCallback() override;
    TransposeProcessor& proc;
};

class MainView final : public juce::Component, public juce::FileDragAndDropTarget, private juce::ChangeListener,
                       private juce::ComponentMovementWatcher
{
public:
    static constexpr int width = 1080, height = 740;
    static constexpr int tabCompressor = 0, tabFilter = 1, tabTranspose = 2, tabFuzz = 3, tabTremolo = 4, tabDelay = 5,
                         tabReverb = 6, tabStudio = 7;

    explicit MainView (TransposeProcessor& p);
    ~MainView() override;

    Toolbar& getToolbar() { return toolbar; }
    void setMeterVisible (bool on);

    void paint (juce::Graphics& g) override;
    void resized() override;
    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int, int) override;

private:
    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;

    // A label, a knob with its value below (made a knob in addRow), and the link to the parameter.
    struct Row
    {
        juce::Label label;
        gt::FineSlider slider { juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow };
        std::unique_ptr<SliderAttachment> attachment;
    };

    Row& addRow (std::vector<std::unique_ptr<Row>>& rows, const juce::String& id, const juce::String& name, const juce::String& tip);
    static std::vector<gt::knobs::Item> knobItems (std::vector<std::unique_ptr<Row>>& rows, std::initializer_list<int> groupOf);
    void newTakes();
    void showTab (int tab);
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void componentVisibilityChanged() override;
    void componentMovedOrResized (bool, bool) override {}
    void componentPeerChanged() override {}

    TransposeProcessor& proc;
    gt::theme::LookAndFeel lnf;
    gt::theme::DelayedTooltipWindow tooltips { this };

    gt::PowerButton transposeOn { "Transpose (beta)" };
    gt::PowerButton doublerOn { "Doubler" };
    juce::Label modeLabel, takesLabel;
    juce::ComboBox mode, takes;
    juce::TextButton newTakesButton { "New takes" };
    LearnButton learnButton { proc };
    juce::ToggleButton doublerViewOn { "View" };
    std::unique_ptr<juce::ParameterAttachment> doublerViewAttachment;
    std::vector<std::unique_ptr<Row>> transposeRows, doublerRows;

    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> transposeOnAttachment, doublerOnAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> modeAttachment, takesAttachment;

    DoublerView view;
    gt::SectionMeter transposeMeter, doublerMeter;
    juce::Rectangle<int> transposePanel, doublerPanel;

    juce::TabbedButtonBar tabs { juce::TabbedButtonBar::TabsAtTop };
    CompressorPage compressorPage;
    EnvelopeFilterPage filterPage;
    FuzzPage fuzzPage;
    TremoloPage tremoloPage;
    ReverbPage reverbPage;
    DelayPage delayPage;
    StudioPage studioPage;
    Toolbar toolbar;
    OutputMeter meter;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainView)
};

// The editor the host shows: the MainView, scaled to any size (drag the corner; the shape stays). The Size menu in
// the header picks 75 ... 200 % or fits the screen (Escape goes back). New instances start at the last size.
class GuitarToolsEditor final : public juce::AudioProcessorEditor
{
public:
    explicit GuitarToolsEditor (TransposeProcessor& p);

    void resized() override;
    bool keyPressed (const juce::KeyPress& key) override;

private:
    void setScale (float scale);
    void toggleFitScreen();

    MainView main;
    juce::PropertiesFile settings;
    float scaleBeforeFit = 0.0f;   // 0: not fitted to the screen
    bool opened = false;           // the constructor has finished

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GuitarToolsEditor)
};
