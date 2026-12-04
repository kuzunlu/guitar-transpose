#pragma once

#include "Controls.h"
#include "PluginProcessor.h"
#include "ReverbDisplay.h"
#include "SectionTools.h"

// The Reverb tab: a header row (on/off, style, freeze, gate, lock mix, which EQ to edit, view options), the display,
// and every knob as a labelled slider in four columns.
class ReverbPage final : public juce::Component
{
public:
    explicit ReverbPage (TransposeProcessor& p);
    ~ReverbPage() override;

    void paint (juce::Graphics& g) override;
    void resized() override;
    void visibilityChanged() override;   // JUCE tells only this page, not its views, when the tab is shown
    void mouseDown (const juce::MouseEvent& e) override;   // from Freeze and the Space label
    void mouseUp (const juce::MouseEvent& e) override;

private:
    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;
    using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;

    struct Row
    {
        juce::Label label;
        gt::FineSlider slider { juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight };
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
    void showSpaceMenu();

    TransposeProcessor& proc;
    ReverbDisplay display;

    juce::ToggleButton reverbOn { "Reverb" }, freeze { "Freeze" }, gate { "Auto Gate" }, lockMix { "Lock Mix" }, viewOn { "View" },
        piano { "Piano" }, trails { "Trails" };
    juce::TextButton sectionPresets { "Presets" };
    gt::SectionMeter meter;
    Overlay overlay { *this };
    juce::ComboBox style;
    std::unique_ptr<ComboAttachment> styleComboAttachment;
    Row* shimmerRow = nullptr;
    Row* pitchRow = nullptr;
    juce::TextButton editDecay { "Decay EQ" }, editPost { "Post EQ" };
    juce::ComboBox range, analyzer;
    std::unique_ptr<juce::ParameterAttachment> analyzerAttachment;
    std::vector<std::unique_ptr<ButtonAttachment>> buttonAttachments;
    std::unique_ptr<juce::ParameterAttachment> styleAttachment, viewAttachment;
    std::vector<std::unique_ptr<Row>> rows;
    juce::Rectangle<int> header;
    juce::Label* spaceLabel = nullptr;
    juce::uint32 freezePressed = 0;
    bool freezeWasOn = false, linking = false;
    std::pair<double, double> linkStart;
};
