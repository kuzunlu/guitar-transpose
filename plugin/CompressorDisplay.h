#pragma once

#include "PluginProcessor.h"

#include <juce_dsp/juce_dsp.h>

// The Compressor's views (PLAN 19.1).
//
// CompressorDisplay, from left to right:
//   - the level history of the last 6 seconds: the input (dim, filled), the output (bright line), the gain change
//     (red, from the top; a lift from Upward is green) and the threshold (dashed)
//   - the knee display: the steady curve of the current settings, the 1:1 line, and a live dot where the sound is
//   - meters: input, output and gain change, and loudness (EBU R128: momentary, short-term, integrated, true peak;
//     click the loudness to start Integrated and True peak again)
// It only measures and draws while it shows and its View switch is on; the audio side sends nothing otherwise.
class CompressorDisplay final : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    explicit CompressorDisplay (TransposeProcessor& p);
    ~CompressorDisplay() override;

    void setViewOn (bool on);
    void paint (juce::Graphics& g) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent& e) override;
    void visibilityChanged() override;
    void parentHierarchyChanged() override { updateRunning(); }   // the window opened or closed

private:
    struct Column
    {
        float input = -200.0f, output = -200.0f, reduction = 0.0f, lift = 0.0f;   // dB; reduction <= 0 <= lift
    };

    void timerCallback() override;
    void updateRunning();
    void drawHistory (juce::Graphics& g, juce::Rectangle<float> r, const tp::CompressorParams& p);
    void drawKnee (juce::Graphics& g, juce::Rectangle<float> r, const tp::CompressorParams& p);
    void drawMeters (juce::Graphics& g, juce::Rectangle<float> r);

    TransposeProcessor& proc;
    CompressorSection& comp;
    bool viewOn = true;
    juce::Rectangle<int> historyArea, kneeArea, meterArea, loudnessArea;

    static constexpr double historySeconds = 6.0;
    std::vector<Column> columns;   // one per pixel of the history, oldest first after `next`
    int next = 0;
    double columnFill = 0.0;       // seconds already in the newest column
    Column building;
    float meterIn = -200.0f, meterOut = -200.0f, meterGain = 0.0f;   // with a fall of 20 dB per second
    float dotLevel = -200.0f, dotGain = 0.0f;
    bool dotLive = false;
};

// The side-chain EQ (PLAN 19.1): the spectrum of what the compressor listens to (before the EQ; Internal and External
// sources), the curves of the bands (one per placement used: Stereo, Left, Right, Mid, Side) and a dot for every band.
// The spectrum is only measured while the view shows.
//   - double-click on empty space: a new band there (near the left or right edge a low or high cut, else a bell)
//   - drag a dot: frequency and gain (Shift: 10 times finer); mouse wheel on a dot: Q (Shift: finer)
//   - Alt+click a dot: bypass; right-click a dot: type, slope, placement, bypass, remove
class CompressorEqView final : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    explicit CompressorEqView (TransposeProcessor& p);
    ~CompressorEqView() override;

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
    int addBand (juce::Point<float> at);         // the band used, -1 if all six are in use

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

    TransposeProcessor& proc;
    CompressorSection& comp;
    int dragging = -1;
    juce::Point<float> dragFrom;
    float startFreq = 0.0f, startGain = 0.0f;
    std::array<tp::CompressorBand, tp::CompressorParams::bands> drawn {};   // what the curves were made from
    std::array<std::vector<float>, 5> curves;                               // per placement, dB per pixel
    std::array<bool, tp::CompressorParams::bands> drawnOn {}, drawnByp {};
    double drawnRate = 0.0;
    int drawnWidth = 0;

    static constexpr int fftOrder = 12, fftSize = 1 << fftOrder;
    juce::dsp::FFT fft { fftOrder };
    std::vector<float> history, fftData, spectrum, window;   // spectrum: dBFS per bin
    int historyWrite = 0;
};
