#pragma once

#include "PluginProcessor.h"

// The Delay's echo view (PLAN 18.1). Two modes:
//   - Echoes: the input (left bar) and every repeat at its time, left line above the middle, right line below,
//     height = its level. Each bar lights up when the sound it repeats passes. Drag left/right = delay time (synced:
//     the offset), up/down = feedback.
//   - Taps: the 16 taps and the main tap inside one line time (0 ... 100 %). Double-click = a new tap; drag = position
//     and level (snaps to the grid; Shift: free); Ctrl+drag left/right = pan; Alt+click = delete; Ctrl/Shift+click or a
//     rectangle = select several, Delete removes them; right-click a tap or the background for every option (patterns,
//     random, space evenly, ramps, pan shapes, repeats, load and save pattern files).
// When the view is switched off it draws nothing, runs no timer and the audio side stops measuring.
class DelayEchoView final : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    explicit DelayEchoView (TransposeProcessor& p);
    ~DelayEchoView() override;

    void setViewOn (bool on);
    void setTapMode (bool on);
    bool isTapMode() const { return tapMode; }
    void showPatternMenu();   // the pattern menu (also from the page's button)

    void paint (juce::Graphics& g) override;
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent& e) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent& e) override;
    void mouseDoubleClick (const juce::MouseEvent& e) override;
    bool keyPressed (const juce::KeyPress& key) override;
    void visibilityChanged() override;

    // One echo the settings make: when, on which side, how loud (linear), and whether it is a tap.
    struct Echo
    {
        double ms;
        int side;
        double gain;
        bool tap;
    };
    static std::vector<Echo> echoesOf (const tp::DelayParams& p, double untilMs);

private:
    void timerCallback() override;
    void updateRunning();
    juce::Rectangle<float> plot() const;
    juce::RangedAudioParameter* param (const juce::String& id) const;
    float get (const juce::String& id) const;
    void set (const juce::String& id, float value, bool gesture = true);
    double spanMs (const tp::DelayParams& p) const;
    double gridStep() const;   // the tap grid as a part of the line (0 ... 1)

    // tap mode
    int tapAt (juce::Point<float> pos) const;   // 0 ... 15, 16 = the main tap, -1 none
    juce::Point<float> tapPoint (int tap) const;
    float xOfPosition (double position) const;
    double positionAt (float x) const;
    float yOfLevel (double db) const;
    double levelAt (float y) const;
    int addTap (double position, double levelDb);
    void deleteSelected();
    void tapMenu (int tap);
    void applyPattern (const std::vector<std::array<float, 3>>& taps);   // position 0 ... 1, level dB, pan -1 ... 1
    void setPans (int shape);
    void savePattern();
    void loadPattern();

    TransposeProcessor& proc;
    DelaySection& delay;
    bool viewOn = true, tapMode = false;

    // the input level over the last seconds, for lighting up the bars
    std::vector<float> inputHistory;   // one value per 1/120 s
    int historyWrite = 0;
    double historySamples = 0.0;
    float liveInput = 0.0f, liveEcho[2] = { 0.0f, 0.0f };
    float inputAt (double msAgo) const;

    // dragging
    enum class Drag { none, timeFeedback, taps, select, main };
    Drag drag = Drag::none;
    juce::Point<float> dragFrom;
    double startTime = 0.0, startFeedback = 0.0;
    struct TapStart
    {
        int tap;
        double position, level, pan;
    };
    std::vector<TapStart> dragTaps;
    int selection = 0, hover = -1, lastClicked = -1;
    juce::Rectangle<float> selectRect;
    std::unique_ptr<juce::FileChooser> chooser;
};
