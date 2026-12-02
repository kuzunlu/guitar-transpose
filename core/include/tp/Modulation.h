#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace tp
{

// The modulation system of the Delay (PLAN.md 18.1): sources that move controls through slots.
// Sources: 4 XLFOs (LFO or step sequencer), 2 envelope generators, 2 envelope followers, 2 MIDI sources and
// 6 XY pads / sliders (12 outputs). Everything runs at control rate, once per short block.
namespace mod
{
constexpr int xlfos = 4, egs = 2, efs = 2, midis = 2, xys = 6, maxSteps = 16, slotCount = 24;
// source outputs, in this order (slot source 0 = none, 1 ... outputs)
constexpr int outputs = xlfos + egs + efs + midis + 2 * xys;
constexpr int firstEg = xlfos, firstEf = firstEg + egs, firstMidi = firstEf + efs, firstXy = firstMidi + midis;

enum Curve { linear = 0, square, squareRoot, sine };
enum MidiSync { free = 0, retrigger, legato };
enum MidiInput { velocity = 0, pitchBend, modWheel, aftertouch, controller, noteNumber };
enum Response { respLinear = 0, respExponential, respLogarithmic, respSquare, respSquareRoot, respSine };

struct Step
{
    float value = 0.0f;   // -1 ... 1
    int curve = sine;     // the shape of the glide to the next step
    float glide = 1.0f;   // 0 ... 1: how much of the step is spent gliding
    bool random = false;  // a new random value every time the step comes round

    bool operator==(const Step&) const = default;
};

struct Xlfo
{
    bool on = false;
    float rateHz = 1.0f;      // free running: 0.02 ... 500
    double syncBeats = 0.0;   // > 0: one cycle lasts this many beats (16 bars ... 1/64), locked to the song
    float offset = 1.0f;      // synced: 0.5 ... 2 x the cycle length
    float balance = 0.0f;     // -1 ... 1: the first half of the steps shorter (negative) or longer
    float phase = 0.0f;       // 0 ... 1: where the cycle starts
    float glide = 0.0f;       // -1 ... 1, added to every step's glide
    int midiSync = free;
    bool snap = false;        // step values on semitones (1/24 of the range): an arpeggiator on a pitch target
    int steps = 2;            // 1 ... 16
    std::array<Step, maxSteps> step { Step { 1.0f }, Step { -1.0f } };   // two steps with sine glides: a smooth wave

    bool operator==(const Xlfo&) const = default;
};

struct Eg
{
    bool on = false;
    bool midiTrigger = false;    // false: the input's level opens it
    float thresholdDb = -30.0f;
    float delayMs = 0.0f, attackMs = 10.0f, decayMs = 200.0f, sustain = 0.6f, holdMs = 0.0f, releaseMs = 300.0f;
    float attackSlope = 0.0f, decaySlope = 0.0f, releaseSlope = 0.0f;   // -1 ... 1: logarithmic ... exponential
    bool neutral = false;        // output 0 at the sustain level (attack above it, release below)

    bool operator==(const Eg&) const = default;
};

struct Ef
{
    bool on = false;
    float attackMs = 10.0f, releaseMs = 150.0f;
    bool transient = false;      // only short bursts (picks, drum hits)
    float gainDb = 0.0f;         // -24 ... 24 before the level is read

    bool operator==(const Ef&) const = default;
};

struct Midi
{
    bool on = false;
    int input = velocity;
    int controller = 1;
    int response = respLinear;

    bool operator==(const Midi&) const = default;
};

struct Xy
{
    bool on = false;
    bool slider = false;   // one output (Y) instead of two
    bool bipolar = false;  // -1 ... 1 instead of 0 ... 1
    float x = 0.5f, y = 0.5f;

    bool operator==(const Xy&) const = default;
};

struct Settings
{
    std::array<Xlfo, xlfos> xlfo {};
    std::array<Eg, egs> eg {};
    std::array<Ef, efs> ef {};
    std::array<Midi, midis> midi {};
    std::array<Xy, xys> xy {};

    bool operator==(const Settings&) const = default;
};

// A MIDI event at a sample position in the block.
struct Event
{
    enum Type { noteOn, noteOff, controller, pitchBend, aftertouch };
    int type = noteOn;
    int position = 0;
    int number = 0;      // note or controller number
    float value = 0.0f;  // velocity, controller value, aftertouch: 0 ... 1; pitch bend -1 ... 1
};

// Where the song is, for synced XLFOs.
struct Transport
{
    double bpm = 120.0;
    double beats = 0.0;   // song position in quarter notes at the start of the block
    bool playing = false;
};

class Sources
{
public:
    void prepare(double sampleRate);
    void reset();

    // Moves every source on by n samples. level: the input's peak in that time. events: only those inside it.
    void advance(const Settings& settings, int n, float level, const Transport& transport, const Event* events, int eventCount);

    float output(int index) const { return out[static_cast<size_t>(index)]; }   // index 0 ... outputs - 1
    double xlfoPhase(int index) const { return phase[static_cast<size_t>(index)]; }   // 0 ... 1, before its Phase
    static bool bipolar(const Settings& settings, int index);
    static float response(int curve, float x);   // a MIDI response curve on 0 ... 1
    // An XLFO's value at a position in its cycle (0 ... 1), without random steps: for drawing and tests.
    static float xlfoShape(const Xlfo& x, double position);

private:
    struct EgState
    {
        int stage = 0;   // 0 idle, 1 delay, 2 attack, 3 decay, 4 sustain, 5 hold, 6 release
        double time = 0.0;
        float value = 0.0f, from = 0.0f;
        bool gate = false;
    };
    double fs = 48000.0;
    std::array<float, outputs> out {};
    std::array<double, xlfos> phase {};
    std::array<int, xlfos> lastStep {};
    std::array<std::array<float, maxSteps>, xlfos> randomValue {};
    std::array<EgState, egs> egState {};
    std::array<float, efs> efEnv {}, efSlow {};
    int notesHeld = 0;
    float velocityValue = 0.0f, bendValue = 0.0f, touchValue = 0.0f, noteValue = 0.0f;
    std::array<float, 128> ccValue {};
    uint32_t seed = 22222;
};

// One slot: a source moves a target by an amount. target: an index into the caller's list; a target at or above
// `firstSlotTarget` is another slot's amount (nested modulation).
struct Slot
{
    int source = 0;      // 0 = none, else 1 + output index
    int target = -1;
    float amount = 0.5f; // -1 ... 1
    bool on = true;
};

// Adds every slot's movement into offsets[target] (normalized 0 ... 1 units). Slots that move other slots' amounts
// are applied first.
void applySlots(const Sources& sources, const Settings& settings, const std::vector<Slot>& slots, int firstSlotTarget,
                std::vector<float>& offsets);

} // namespace mod
} // namespace tp
