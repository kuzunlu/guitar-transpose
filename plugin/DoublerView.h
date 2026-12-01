#pragma once

#include "PluginProcessor.h"

#include <deque>

// The doubler's picture (PLAN 16.1):
//   Stage: one glowing speaker per take at its pan spot, with how late it plays now (ms) and its pitch (cents).
//   Takes: a scrolling lane per take (the last 3 seconds); each pick is marked where the take played it,
//          blue when that take came early on the note, orange when late.
//   Mono:  how alike left and right are, and how loud the track stays when summed to mono.
class DoublerView final : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    explicit DoublerView (TransposeProcessor& p);
    ~DoublerView() override;

    void setViewOn (bool on);
    void paint (juce::Graphics& g) override;
    void visibilityChanged() override;

private:
    void timerCallback() override;
    void updateRunning();
    bool viewOn = true;
    void paintStage (juce::Graphics& g, juce::Rectangle<float> r, int takes, float width);
    void paintTakes (juce::Graphics& g, juce::Rectangle<float> r, int takes);
    void paintMono (juce::Graphics& g, juce::Rectangle<float> r);

    TransposeProcessor& proc;
    std::deque<TransposeProcessor::ViewFrame> history;   // newest last
    TransposeProcessor::ViewFrame latest;
    std::array<float, tp::DoublerEngine::maxTakes> glow {};
};
