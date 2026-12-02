#pragma once

#include "PluginProcessor.h"

#include <juce_dsp/juce_dsp.h>

// The Reverb's view (PLAN 17.2, 17.4a): what the reverb does, live.
//   - the analyzer: Post = the output spectrum (thin white line), Pre+Post = also the input (dim, filled), Off = none;
//     the audio thread sends samples only while the view is on and the analyzer is not Off
//   - the decay time per frequency (soft filled shape)
//   - the Decay Rate EQ curve (blue, left scale in %) and the Post EQ curve (yellow, right scale in dB)
//   - dots for every band: drag = frequency and amount (Shift fine, Alt one axis, Ctrl Q), mouse wheel = Q,
//     double-click or Ctrl+click on empty space or dragging the curve = new band in the EQ being edited,
//     double-click a dot = typed values, Alt+click = bypass, Ctrl+Alt+click = shape, Alt+Shift+click = slope,
//     Ctrl+click / Shift+click / a rectangle = select several (drag together, Delete removes), right-click = menu
//   - an optional piano strip; while it shows, dragged bands snap to notes and the values show the note
// When the view is switched off it draws nothing, runs no timer and the audio side stops sending samples.
class ReverbDisplay final : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    explicit ReverbDisplay (TransposeProcessor& p);
    ~ReverbDisplay() override;

    void setViewOn (bool on);
    void setEditingPost (bool post) { editingPost = post; repaint(); }
    void setPiano (bool on) { piano = on; repaint(); }
    void setGainRange (float db) { gainRange = db; repaint(); }
    void setAnalyzer (int mode);   // 0 Post, 1 Pre+Post, 2 Off

    void paint (juce::Graphics& g) override;
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent& e) override;
    void mouseDoubleClick (const juce::MouseEvent& e) override;
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    bool keyPressed (const juce::KeyPress& key) override;
    void visibilityChanged() override;

private:
    struct Hit
    {
        bool post = false;
        int band = -1;
    };

    void timerCallback() override;
    void updateRunning();
    juce::Rectangle<float> plot() const;
    float xOf (double freq) const;
    double freqAt (float x) const;
    float yOfFactor (double factor) const;
    double factorAt (float y) const;
    float yOfGain (double db) const;
    double gainAt (float y) const;
    juce::Point<float> dotOf (const tp::ReverbParams& p, Hit h) const;
    Hit hitTest (juce::Point<float> pos) const;
    juce::RangedAudioParameter* param (Hit h, const char* field) const;
    void setParam (juce::RangedAudioParameter* p, float value);
    juce::String describe (const tp::ReverbParams& p, Hit h) const;
    static int bit (Hit h);   // the band's bit in `selection`
    void startDrag (Hit primary, juce::Point<float> from);
    Hit addBand (juce::Point<float> at, int type, bool takeValue = true);
    bool nearCurve (juce::Point<float> at) const;
    void showMenu (Hit h);
    void deleteSelected();
    void editValues (Hit h);

    TransposeProcessor& proc;
    ReverbSection& reverb;
    bool viewOn = true, editingPost = false, piano = false;
    int analyzer = 0;
    float gainRange = 18.0f;
    Hit dragging, hover, lastClicked;
    int selection = 0, rectangleBase = 0;   // bits 0-5: Decay EQ bands, 6-11: Post EQ bands
    struct DragStart
    {
        Hit h;
        double freq, value, q;   // value: gain in dB (Post) or log2 of the decay factor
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
