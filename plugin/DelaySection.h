#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "OutputEqParams.h"
#include "tp/DelayEngine.h"
#include "tp/Modulation.h"

#include <array>
#include <unordered_map>

// The Delay section of the plugin (PLAN.md section 18): its parameters, its engine, the modulation system, on/off and
// what its view needs. When the section is off and has faded out, the engine is not run at all (no CPU). No latency.
//
// Modulation: the sources' settings are parameters; the step values of the XLFOs and every slot's source and target
// are data in a child of the state ("DelayMod"), so they travel with presets, Undo and A/B, but are not host
// parameters. The audio thread reads copies of them in atomics.
class DelaySection final : private juce::ValueTree::Listener
{
public:
    static void addParameters (juce::AudioProcessorValueTreeState::ParameterLayout& layout);
    static juce::String tapId (int tap, const char* field);      // "dlTap1Pos" ...
    static juce::String filterId (int band, const char* field);  // "dlFlt1Freq" ...
    static const juce::StringArray& syncNames();                 // note values of the time sync
    static double syncBeats (int index);                         // 0 = off

    explicit DelaySection (juce::AudioProcessorValueTreeState& state);
    ~DelaySection() override;

    void prepare (double sampleRate, int maxBlockSize);
    void reset();

    struct Transport
    {
        double bpm = 0.0;     // 0 = unknown: 120
        double beats = 0.0;   // song position in quarter notes
        bool playing = false;
    };
    // A stereo buffer, in place. bypassed: the plugin's bypass is on, so the section fades out as if switched off.
    void process (juce::AudioBuffer<float>& buffer, int numSamples, const Transport& transport, const juce::MidiBuffer& midi,
                  bool bypassed = false);

    // The settings as the engine gets them, without modulation (the view draws from these).
    tp::DelayParams currentParams (double bpm) const;
    bool isOn() const { return on.raw->load() > 0.5f; }
    bool isRunning() const { return running; }   // audio thread (and tests): still processing (on, fading or trailing)
    bool filterBypassed (int band) const { return filters[(size_t) band].byp.raw->load() > 0.5f; }

    // ---- modulation
    struct Target
    {
        juce::String id;
        juce::RangedAudioParameter* parameter = nullptr;
        std::atomic<float>* raw = nullptr;
    };
    const std::vector<Target>& targets() const { return targetList; }   // then the 24 slot amounts follow
    int targetIndex (const juce::String& id) const;                       // -1 if it cannot be modulated
    int slotTarget (int slot) const { return (int) targetList.size() + slot; }
    // A control's value moved by this block's modulation (audio thread). The Reverb's controls are targets too.
    float applyModulation (const std::atomic<float>* raw, float value) const;

    // Message thread: the data part of the modulation (undo steps are the caller's job).
    juce::ValueTree modTree();
    void setSlotRouting (int slot, int source, const juce::String& targetId);   // source 0 = none, targetId "" = none
    int slotSource (int slot);
    juce::String slotTargetId (int slot);
    int freeSlot();   // -1 if all are used
    tp::mod::Step step (int lfo, int index);
    void setStep (int lfo, int index, const tp::mod::Step& s);
    juce::String sourceName (int source);   // 1 ... outputs; a renamed source shows its own name
    void setSourceName (int source, const juce::String& name);

    // What the view shows: every source's output and every target's modulated position (0 ... 1), live.
    std::array<std::atomic<float>, tp::mod::outputs> sourceValue {};
    std::array<std::atomic<float>, 512> modulatedValue {};
    std::array<std::atomic<bool>, 512> modulated {};
    std::array<std::atomic<double>, tp::mod::xlfos> lfoPosition {};   // where each XLFO is in its cycle, 0 ... 1

    // The view's echo meters and spectrum, only written while the view asks for them.
    std::atomic<bool> viewWanted { false };
    struct Frame
    {
        float input = 0.0f, echo[2] = { 0.0f, 0.0f };
        int samples = 0;
    };
    juce::AbstractFifo frameFifo { 256 };
    std::array<Frame, 256> frames {};
    static constexpr int viewSize = 16384;
    juce::AbstractFifo viewFifo { viewSize };
    std::array<float, viewSize> viewSamples {};   // after the section (Post)
    std::array<float, viewSize> viewInput {};     // before it (Pre)
    std::atomic<double> viewSampleRate { 48000.0 }, lastBpm { 120.0 };
    outeq::Tap eqTap;   // the echoes alone, for the Output EQ's view

private:
    struct P
    {
        std::atomic<float>* raw = nullptr;
        juce::RangedAudioParameter* parameter = nullptr;
        int index = -1;   // in the target list, -1 = not a target
    };
    P bind (const juce::String& id, bool target = true);
    float value (const P& p, const float* off) const;   // off: this block's modulation, or nullptr
    void readModTree();
    void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override { readModTree(); }
    void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override { readModTree(); }
    void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree&, int) override { readModTree(); }
    void valueTreeRedirected (juce::ValueTree&) override { readModTree(); }
    tp::DelayParams build (double bpm, const float* off) const;
    tp::mod::Settings modSettings (const float* off) const;
    void pushView (const juce::AudioBuffer<float>& in, const juce::AudioBuffer<float>& out, int numSamples);
    void publishModulation();

    juce::AudioProcessorValueTreeState& state;
    outeq::Bound outputEq;
    std::vector<Target> targetList;
    tp::DelayEngine engine;
    tp::mod::Sources sources;
    juce::AudioBuffer<float> wet, dry, scaled;
    std::vector<float> fade;
    juce::SmoothedValue<float> amount;
    bool running = false;
    int quietSamples = 0;   // Trails: how long the echoes have been silent
    std::unordered_map<const std::atomic<float>*, int> rawTarget;   // a control's raw value -> its target
    std::vector<float> offsets;   // this block's modulation per target (normalized units)
    std::vector<tp::mod::Slot> slotList;
    std::vector<tp::mod::Event> events;

    // the data part, copied for the audio thread
    std::array<std::array<std::atomic<float>, tp::mod::maxSteps>, tp::mod::xlfos> stepValue {}, stepGlide {};
    std::array<std::array<std::atomic<int>, tp::mod::maxSteps>, tp::mod::xlfos> stepCurve {};
    std::array<std::array<std::atomic<bool>, tp::mod::maxSteps>, tp::mod::xlfos> stepRandom {};
    std::array<std::atomic<int>, tp::mod::slotCount> slotSourceIndex {}, slotTargetIndex {};

    P on, mode, channels, time, sync, note, syncOffset, time2, sync2, note2, link, lrOffset, timeChange, glide, startRight, length,
        feedback, cross, fbBalance, invertL, invertR, groove, feel, accent, prime, freeze, reverse, mainOn, mainLevel, mainPan,
        shape, shapeAmount, warp, satType, loopSat, outSat, drive, lowCut, highCut, lowFreq, lowGain, lowDecay, midFreq, midGain,
        midDecay, midQ, highFreq, highGain, highDecay, wobble, wobbleRate, wobbleShape, wobbleSpread, wobbleLoop, wobbleOut, flutter,
        diffusion, diffSize, diffPost, noise, lofi, dynamics, pitch, pitchMirror, pitchPost, ducking, duckRelease, routing,
        autoMute, mix, wetLevel, width, balance, input, inputPan, output, outputPan, trails, oversampling;
    struct TapPtrs { P on, pos, level, pan; };
    struct FilterPtrs { P on, shape, style, freq, gain, q, slope, pan, byp; };
    struct LfoPtrs { P on, rate, sync, offset, balance, phase, glide, midi, snap, steps; };
    struct EgPtrs { P on, trigger, threshold, delay, attack, decay, sustain, hold, release, aSlope, dSlope, rSlope, neutral; };
    struct EfPtrs { P on, attack, release, mode, gain; };
    struct MidiPtrs { P on, input, cc, response; };
    struct XyPtrs { P on, mode, range, x, y; };
    struct SlotPtrs { P amount, on; };
    std::array<TapPtrs, tp::DelayParams::maxTaps> taps {};
    std::array<FilterPtrs, tp::DelayParams::maxFilters> filters {};
    std::array<LfoPtrs, tp::mod::xlfos> lfos {};
    std::array<EgPtrs, tp::mod::egs> egs {};
    std::array<EfPtrs, tp::mod::efs> efs {};
    std::array<MidiPtrs, tp::mod::midis> midis {};
    std::array<XyPtrs, tp::mod::xys> xys {};
    std::array<SlotPtrs, tp::mod::slotCount> slots {};
};
