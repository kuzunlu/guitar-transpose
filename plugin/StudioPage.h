#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

class TransposeProcessor;

// The Studio render tab (PLAN 5.8): drop a recorded DI file, render it with the best-quality transpose (not real
// time), then drag the new file back into Ableton. The shift and Tone match come from the Transpose settings.
class StudioPage final : public juce::Component, private juce::Timer
{
public:
    explicit StudioPage (TransposeProcessor& p);
    ~StudioPage() override;

    void setSource (const juce::File& file);   // a file dropped on the window while this tab shows

    void paint (juce::Graphics& g) override;
    void resized() override;
    void mouseUp (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;

private:
    void timerCallback() override;
    void chooseFile();
    void chooseFolder();
    void update();
    double semitones() const;

    TransposeProcessor& proc;
    juce::File source;
    juce::TextButton chooseButton { "Choose file..." }, renderButton { "Render" }, showButton { "Show in folder" },
        folderButton { "Change..." };
    double progress = 0.0;
    juce::ProgressBar progressBar { progress };
    juce::Label info, status, folderLabel;
    juce::Rectangle<int> dropArea, resultArea;
    std::unique_ptr<juce::FileChooser> chooser;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StudioPage)
};
