#pragma once

#include "PluginProcessor.h"

#include <juce_dsp/juce_dsp.h>

// The Delay's filter view (PLAN 18.1): the six filters of the loop, live.
//   - the analyzer: Post = the output spectrum (thin white line), Pre+Post = also the input (dim, filled), Off = none
//   - the filter curve for the left (or mid) line; a dashed second curve when the right (side) line differs (pan, per
//     channel routing); a thin moving curve while modulation moves the filters
//   - dots: drag = frequency and gain (bell, shelves) or resonance (low/high/band pass, notch); Shift fine, Alt one
//     axis, Ctrl: up/down = Q, left/right = pan. Mouse wheel = slope (low/high pass) or Q; Ctrl+wheel = gain.
//     Double-click or Ctrl+click on empty space or dragging the curve = a new filter (near the left edge a high pass,
//     the right edge a low pass, the bottom a notch). Double-click a dot = typed values. Alt+click = bypass,
//     Ctrl+Alt+click = next shape, Alt+Shift+click = next slope, Ctrl/Shift+click or a rectangle = select several,
//     Delete removes, right-click = every option.
class DelayFilterView final : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    explicit DelayFilterView (TransposeProcessor& p);
    ~DelayFilterView() override;

    void setViewOn (bool on);
    void setAnalyzer (int mode);   // 0 Post, 1 Pre+Post, 2 Off

    void paint (juce::Graphics& g) override;
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent& e) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent& e) override;
    void mouseDoubleClick (const juce::MouseEvent& e) override;
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    bool keyPressed (const juce::KeyPress& key) override;
    void visibilityChanged() override;

private:
    void timerCallback() override;
    void updateRunning();
    juce::Rectangle<float> plot() const;
    float xOf (double freq) const;
    double freqAt (float x) const;
    float yOfGain (double db) const;
    double gainAt (float y) const;
    static bool resonant (int shape);   // low/high/band pass and notch: the dot's height is the resonance
    juce::Point<float> dotOf (const tp::DelayParams& p, int band) const;
    int hitTest (juce::Point<float> pos) const;
    juce::RangedAudioParameter* param (int band, const char* field) const;
    float get (int band, const char* field) const;
    void setParam (juce::RangedAudioParameter* p, float value);
    juce::String describe (const tp::DelayParams& p, int band) const;
    tp::DelayParams modulatedParams (const tp::DelayParams& p, bool& moving) const;
    void startDrag (int primary, juce::Point<float> from);
    int addFilter (juce::Point<float> at, int shape, bool takeValue = true);
    bool nearCurve (juce::Point<float> at) const;
    void showMenu (int band);
    void deleteSelected();
    void editValues (int band);

    TransposeProcessor& proc;
    DelaySection& delay;
    bool viewOn = true;
    int analyzer = 0;
    float gainRange = 24.0f;
    int dragging = -1, hover = -1, lastClicked = -1;
    int selection = 0, rectangleBase = 0;   // a bit per filter
    struct DragStart
    {
        int band;
        double freq, value, q, pan;   // value: gain in dB, or the resonance in dB for the resonant shapes
    };
    std::vector<DragStart> dragBands;
    juce::Point<float> dragFrom, selectFrom;
    juce::Rectangle<float> selectRect;
    bool selecting = false;

    static constexpr int fftOrder = 12, fftSize = 1 << fftOrder;
    juce::dsp::FFT fft { fftOrder };
    std::vector<float> history, historyPre, fftData, spectrum, spectrumPre, window;
    void analyse (const std::vector<float>& samples, std::vector<float>& result);
    int historyWrite = 0;
};
