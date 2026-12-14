#pragma once

#include "Controls.h"
#include "OutputEqView.h"
#include "PluginProcessor.h"
#include "ReverbDisplay.h"
#include "SectionTools.h"

// The Reverb tab: a header row (on/off, style, freeze, gate, the EQ button, view options), the display (or the EQ),
// and every knob as a labelled slider in four columns.
class ReverbPage final : public juce::Component
{
public:
    explicit ReverbPage (TransposeProcessor& p);
    ~ReverbPage() override;

    void paint (juce::Graphics& g) override;
    void resized() override;
    void visibilityChanged() override;   // JUCE tells only this page, not its views, when the tab is shown
    void mouseDown (const juce::MouseEvent& e) override;   // from the controls' names

private:
    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;
    using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;

    struct Row
    {
        juce::Label label;
        gt::FineSlider slider { juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow };
        juce::ComboBox combo;
        std::unique_ptr<SliderAttachment> sliderAttachment;
        std::unique_ptr<ComboAttachment> comboAttachment;
        bool isCombo = false;
        juce::String id;
    };

    // The marks of modulation over the controls; it takes no mouse clicks.
    class Overlay final : public juce::Component, private juce::Timer
    {
    public:
        explicit Overlay (ReverbPage& p) : page (p) { setInterceptsMouseClicks (false, false); startTimerHz (15); }
        void paint (juce::Graphics& g) override;
        void timerCallback() override
        {
            if (isShowing())
                repaint();
        }
        ReverbPage& page;
    };

    Row& addSlider (const juce::String& id, const juce::String& name, const juce::String& tip);
    Row& addCombo (const juce::String& id, const juce::String& name, const juce::StringArray& items, const juce::String& tip);
    juce::ToggleButton& addToggle (juce::ToggleButton& b, const juce::String& id, const juce::String& tip);
    void updateStyleButtons();
    void link (juce::Slider& moved, const juce::String& otherId);

    TransposeProcessor& proc;
    ReverbDisplay display;
    OutputEqView outputEq;   // in place of the display while the EQ button is on

    gt::PowerButton reverbOn { "Reverb" };
    juce::ToggleButton freeze { "Freeze" }, gate { "Auto Gate" }, viewOn { "View" },
        piano { "Piano" }, trails { "Trails" };
    juce::TextButton sectionPresets { "Presets" };
    gt::SectionMeter meter;
    Overlay overlay { *this };
    juce::ComboBox style;
    std::unique_ptr<ComboAttachment> styleComboAttachment;
    Row* shimmerRow = nullptr;
    Row* pitchRow = nullptr;
    juce::TextButton eqButton { "EQ" };
    gt::PowerButton eqPower { "" };   // the whole EQ on or off, beside the EQ button
    void showOutputEq (bool show);
    juce::ComboBox analyzer;
    std::unique_ptr<juce::ParameterAttachment> analyzerAttachment;
    std::vector<std::unique_ptr<ButtonAttachment>> buttonAttachments;
    std::unique_ptr<juce::ParameterAttachment> styleAttachment, viewAttachment;
    std::vector<std::unique_ptr<Row>> rows;
    juce::Rectangle<int> header;
    bool linking = false;
    std::pair<double, double> linkStart;
};
