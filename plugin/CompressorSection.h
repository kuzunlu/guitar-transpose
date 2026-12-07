#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "tp/CompressorEngine.h"
#include "tp/LoudnessMeter.h"

#include <array>

// The Compressor section of the plugin (PLAN.md section 19), first in the chain: its parameters, its engine, on/off
// and what its view needs. When the section is off and has faded out, the engine is not run at all (no CPU).
// Its latency (the Max lookahead plus the oversampling filters) only counts while it is on: off or bypassed it adds
// none (user 2026-12-04). Switching crossfades between its output and the undelayed sound, so it never clicks.
// Unlike the Delay and the Reverb it also works on a mono track.
class CompressorSection
{
public:
    static void addParameters (juce::AudioProcessorValueTreeState::ParameterLayout& layout);
    static juce::String bandId (int band, const char* field);   // "cpSc1Freq" ...
    static const juce::StringArray& tempoNames();               // note values of the Tempo source

    explicit CompressorSection (juce::AudioProcessorValueTreeState& state);

    void prepare (double sampleRate, int maxBlockSize, int channels);
    void reset();

    // Audio thread, before each block: applies Max lookahead and Oversampling, the two settings that set the latency.
    // A change clears the engine (it may click; these are not playing controls).
    void updateLatency();
    int engineLatency() const { return engine.latencySamples(); }
    // What the section adds to the plugin's latency: the engine's while it is on, none while off or bypassed.
    int latencySamples (bool bypassed) const { return isOn() && ! bypassed ? engine.latencySamples() : 0; }

    struct Transport
    {
        double bpm = 0.0;     // 0 = unknown: 120
        double beats = 0.0;   // song position in quarter notes
        bool playing = false;
    };
    // The first `channels` channels of the buffer, in place. sideChain: the host's side-chain input (nullptr or no
    // channels: none, so External hears silence). midi: notes held drive the MIDI source. bypassed: the plugin's
    // bypass is on, so the section fades out as if switched off.
    void process (juce::AudioBuffer<float>& buffer, int channels, int numSamples, const juce::AudioBuffer<float>* sideChain,
                  const Transport& transport, const juce::MidiBuffer& midi, bool bypassed = false);

    // The settings as the engine gets them (the view draws the curve from these). Source Tempo and MIDI are the
    // engine's trigger source.
    tp::CompressorParams currentParams() const;
    bool isOn() const { return on->load() > 0.5f; }
    bool isRunning() const { return running; }   // audio thread (and tests): still processing (on or fading)

    // ---- what the view shows, only measured while it asks for it
    std::atomic<bool> viewWanted { false };
    struct Frame   // one piece of up to 256 samples
    {
        float input = -200.0f, output = -200.0f;   // peak, dBFS
        float gain = 0.0f;                         // the largest gain change, dB (a reduction is negative)
        float sideChain = -200.0f;                 // the detector's level, dB
        int samples = 0;
    };
    juce::AbstractFifo frameFifo { 1024 };
    std::array<Frame, 1024> frames {};
    // Loudness of the section's output (EBU R128). The view sets resetLoudness to start Integrated again.
    std::atomic<float> momentary { (float) tp::LoudnessMeter::silence }, shortTerm { (float) tp::LoudnessMeter::silence },
        integrated { (float) tp::LoudnessMeter::silence }, truePeak { (float) tp::LoudnessMeter::silence };
    std::atomic<bool> resetLoudness { false };
    std::atomic<float> autoGainDb { 0.0f };   // what Auto gain adds now
    std::atomic<double> viewSampleRate { 48000.0 };
    // The side-chain EQ view's spectrum: what the compressor listens to, before its EQ (mono; Internal and External
    // only), sent only while that view shows.
    std::atomic<bool> scViewWanted { false };
    static constexpr int scViewSize = 16384;
    juce::AbstractFifo scFifo { scViewSize };
    std::array<float, scViewSize> scSamples {};

    // ---- Learn (PLAN 19.1): while `learning` is set, the audio thread sends the section input's peak of every
    // 10 ms (dBFS). The window collects 10 s of them and calls learn().
    static constexpr double learnWindowSeconds = 0.01, learnSeconds = 10.0;
    std::atomic<bool> learning { false };
    juce::AbstractFifo learnFifo { 4096 };
    std::array<float, 4096> learnLevels {};
    struct Learned
    {
        bool ok = false;
        float thresholdDb = 0.0f, gainDb = 0.0f;
        juce::String message;   // what was set, or why nothing was
    };
    // Threshold: the loudest notes (the 95th percentile of the 10 ms peaks that are not silence, under -60 dBFS) are
    // turned down by reductionDb on the steady curve. Gain: minus the average gain change over all the played peaks,
    // so the level stays about the same. Downward styles only.
    static Learned learn (tp::CompressorParams params, std::vector<float> levels, double reductionDb);

private:
    void midiGate (const juce::MidiBuffer& midi, int numSamples, bool fill);
    void pushView (const juce::AudioBuffer<float>& in, const juce::AudioBuffer<float>& out, int channels, int numSamples);

    juce::AudioProcessorValueTreeState& state;
    tp::CompressorEngine engine;
    tp::LoudnessMeter loudness;
    juce::AudioBuffer<float> wet, dry;
    std::vector<float> gate;            // the Tempo or MIDI source, 0 / 1
    juce::SmoothedValue<float> amount;
    bool running = false;
    int warmup = 0;                     // samples until a restarted engine's output is real
    std::array<bool, 128 * 16> held {}; // MIDI notes held, per channel
    int heldCount = 0;
    double freeBeat = 0.0;              // the Tempo source's position while the song is stopped
    float learnPeak = 0.0f;
    int learnCount = 0;
    double fs = 48000.0;

    std::atomic<float>*on = nullptr, *style = nullptr, *threshold = nullptr, *ratio = nullptr, *knee = nullptr, *range = nullptr,
                       *upThreshold = nullptr, *upRatio = nullptr, *attack = nullptr, *release = nullptr, *autoRelease = nullptr,
                       *hold = nullptr, *lookahead = nullptr, *maxLookahead = nullptr, *character = nullptr, *drive = nullptr,
                       *characterPre = nullptr, *source = nullptr, *tempoSync = nullptr, *tempoOffset = nullptr,
                       *tempoLength = nullptr, *sideChainDb = nullptr, *audition = nullptr, *link = nullptr, *channelMode = nullptr,
                       *gain = nullptr, *autoGain = nullptr, *dryDb = nullptr, *mix = nullptr, *delta = nullptr,
                       *autoThreshold = nullptr, *noiseFloor = nullptr, *inputDb = nullptr, *inputPan = nullptr, *outputDb = nullptr, *outputPan = nullptr,
                       *oversampling = nullptr;
    struct BandPtrs { std::atomic<float>*on, *type, *freq, *gain, *q, *slope, *place, *byp; };
    std::array<BandPtrs, tp::CompressorParams::bands> bands {};
};
