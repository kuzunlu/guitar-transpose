#pragma once

#include "OutputEqParams.h"
#include "PluginProcessor.h"

#include <juce_dsp/juce_dsp.h>

// The Output EQ of the Delay or the Reverb: one curve per placement over the spectrum of the wet sound (after the
// EQ), with a dot per band (dim while the whole EQ is off: the power button beside the page's EQ button). Click empty
// space: a new band (near the edges: a low or high cut). Click a dot: its band on/off (bypass). Double-click a dot: remove it. Drag a dot: frequency and gain
// (Shift: finer). Mouse wheel on a dot: Q. Right-click: type, slope, placement, remove.
// It only measures while it shows; the audio side sends nothing otherwise.
class OutputEqView final : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    OutputEqView (TransposeProcessor& p, const juce::String& prefix, outeq::Tap& tap, const juce::String& tooltip);
    ~OutputEqView() override;

    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent& e) override;
    void mouseDoubleClick (const juce::MouseEvent& e) override;
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    void visibilityChanged() override;
    void parentHierarchyChanged() override { visibilityChanged(); }   // the window opened or closed

    int bandAt (juce::Point<float> pos) const;   // -1: none
    juce::Point<float> dotOf (int band) const;
    int addBand (juce::Point<float> at);         // the band used, -1 if all are in use

private:
    void timerCallback() override;
    juce::Rectangle<float> plot() const;
    float xOf (double freq) const;
    double freqAt (float x) const;
    float yOf (double db) const;
    double gainAt (float y) const;
    juce::RangedAudioParameter* param (int band, const char* field) const;
    float value (int band, const char* field) const;
    void set (int band, const char* field, float v);
    static bool usesGain (int type);
    void showMenu (int band);
    void toggleBypass (int band);

    TransposeProcessor& proc;
    const juce::String prefix;
    outeq::Tap& tap;
    outeq::Bound bound;
    std::atomic<float>* eqOn = nullptr;   // the whole EQ on or off
    int dragging = -1;
    int justAdded = -1;     // the band the last click made: the second click of a double-click must not remove it
    int toggledByClick = -1; // the band the last click switched: a double-click switches it back before removing it
    juce::Point<float> dragFrom;
    float startFreq = 0.0f, startGain = 0.0f;
    tp::OutputEq::Bands drawn {};               // what the curves were made from
    std::array<std::vector<float>, 5> curves;   // per placement, dB per pixel
    std::array<bool, tp::OutputEq::bands> drawnOn {};
    double drawnRate = 0.0;
    int drawnWidth = 0;

    static constexpr int fftOrder = 12, fftSize = 1 << fftOrder;
    juce::dsp::FFT fft { fftOrder };
    std::vector<float> history, fftData, spectrum, window;   // spectrum: dBFS per bin
    int historyWrite = 0;
};
