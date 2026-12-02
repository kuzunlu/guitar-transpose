#include "tp/Modulation.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace tp::mod;

namespace
{
constexpr double fs = 48000.0;
constexpr int block = 32;

// Runs the sources for a time and returns one output's value at the end.
float runFor(Sources& s, const Settings& settings, double seconds, int output, float level = 0.0f, Transport t = {})
{
    for (int n = 0; n < static_cast<int>(seconds * fs / block); ++n)
    {
        s.advance(settings, block, level, t, nullptr, 0);
        t.beats += block / fs * t.bpm / 60.0;
    }
    return s.output(output);
}
} // namespace

TEST_CASE("Modulation: the default XLFO is a smooth wave at its rate")
{
    Settings st;
    st.xlfo[0].on = true;
    st.xlfo[0].rateHz = 2.0f;
    CHECK(std::abs(Sources::xlfoShape(st.xlfo[0], 0.0) - 1.0f) < 1e-6f);
    CHECK(std::abs(Sources::xlfoShape(st.xlfo[0], 0.25)) < 1e-6f);
    CHECK(std::abs(Sources::xlfoShape(st.xlfo[0], 0.5) + 1.0f) < 1e-6f);
    Sources s;
    s.prepare(fs);
    // a quarter of a cycle after the start (125 ms at 2 Hz) it is in the middle
    CHECK(std::abs(runFor(s, st, 0.125, 0)) < 0.02f);
    CHECK(std::abs(runFor(s, st, 0.125, 0) + 1.0f) < 0.02f);
}

TEST_CASE("Modulation: steps, glide, balance and snap")
{
    Xlfo x;
    x.steps = 4;
    x.step[0] = { 0.5f, linear, 0.0f, false };
    x.step[1] = { -0.5f, linear, 0.5f, false };
    x.step[2] = { 0.1f, linear, 0.0f, false };
    x.step[3] = { 0.9f, linear, 0.0f, false };
    CHECK(Sources::xlfoShape(x, 0.1) == 0.5f);                          // step 1 holds (no glide)
    CHECK(std::abs(Sources::xlfoShape(x, 0.3) - -0.5f) < 1e-6f);        // step 2, first half holds
    CHECK(std::abs(Sources::xlfoShape(x, 0.4375) - -0.2f) < 1e-5f);     // halfway through its glide to 0.1
    x.balance = 1.0f;   // the first two steps take 95 % of the cycle
    CHECK(Sources::xlfoShape(x, 0.9) < 0.0f);   // still in step 2, gliding
    CHECK(std::abs(Sources::xlfoShape(x, 0.97) - 0.1f) < 1e-6f);
    x.balance = 0.0f;
    x.snap = true;
    x.step[0].value = 0.51f;
    CHECK(std::abs(Sources::xlfoShape(x, 0.1) - 12.0f / 24.0f) < 1e-6f);
}

TEST_CASE("Modulation: a synced XLFO follows the song position")
{
    Settings st;
    st.xlfo[1].on = true;
    st.xlfo[1].syncBeats = 4.0;   // one bar
    Sources s;
    s.prepare(fs);
    Transport t;
    t.bpm = 120.0;
    t.playing = true;
    t.beats = 2.0;   // half a bar in
    s.advance(st, block, 0.0f, t, nullptr, 0);
    CHECK(std::abs(s.output(1) + 1.0f) < 0.01f);
    // MIDI retrigger starts the cycle again at a note
    st.xlfo[1].midiSync = retrigger;
    Event on { Event::noteOn, 0, 60, 0.8f };
    s.advance(st, 1, 0.0f, t, &on, 1);
    CHECK(std::abs(s.output(1) - 1.0f) < 0.01f);
}

TEST_CASE("Modulation: the envelope generator follows its stages")
{
    Settings st;
    auto& e = st.eg[0];
    e.on = true;
    e.midiTrigger = true;
    e.attackMs = 100.0f;
    e.decayMs = 100.0f;
    e.sustain = 0.5f;
    e.releaseMs = 200.0f;
    Sources s;
    s.prepare(fs);
    const int out = firstEg;
    Event on { Event::noteOn, 0, 60, 1.0f }, off { Event::noteOff, 0, 60, 0.0f };
    s.advance(st, block, 0.0f, {}, &on, 1);
    CHECK(std::abs(runFor(s, st, 0.05 - block / fs, out) - 0.5f) < 0.02f);   // halfway up
    CHECK(std::abs(runFor(s, st, 0.1, out) - 0.75f) < 0.02f);                // halfway down to the sustain
    CHECK(std::abs(runFor(s, st, 0.2, out) - 0.5f) < 1e-6f);                 // sustain
    s.advance(st, block, 0.0f, {}, &off, 1);
    CHECK(std::abs(runFor(s, st, 0.1 - block / fs, out) - 0.25f) < 0.02f);   // halfway released
    CHECK(runFor(s, st, 0.2, out) == 0.0f);

    SECTION("audio trigger and neutral range")
    {
        e.midiTrigger = false;
        e.neutral = true;
        Sources a;
        a.prepare(fs);
        CHECK(runFor(a, st, 0.5, out, 0.5f) == 0.0f);   // sustain = 0 in the neutral range
        CHECK(runFor(a, st, 0.05, out, 0.0f) < 0.0f);   // released: below zero
    }
}

TEST_CASE("Modulation: envelope follower, MIDI and XY sources")
{
    Settings st;
    st.ef[0].on = true;
    st.midi[0] = { true, pitchBend, 1, respSquare };
    st.midi[1] = { true, controller, 74, respLinear };
    st.xy[2] = { true, false, true, 0.75f, 0.25f };
    Sources s;
    s.prepare(fs);
    CHECK(std::abs(runFor(s, st, 1.0, firstEf, 0.1f) - 40.0f / 60.0f) < 0.01f);   // -20 dB
    Event ev[2] = { { Event::pitchBend, 0, 0, -0.5f }, { Event::controller, 0, 74, 0.3f } };
    s.advance(st, block, 0.0f, {}, ev, 2);
    CHECK(std::abs(s.output(firstMidi) + 0.25f) < 1e-6f);
    CHECK(std::abs(s.output(firstMidi + 1) - 0.3f) < 1e-6f);
    CHECK(std::abs(s.output(firstXy + 4) - 0.5f) < 1e-6f);    // XY 3, x: bipolar
    CHECK(std::abs(s.output(firstXy + 5) + 0.5f) < 1e-6f);
    CHECK(Sources::bipolar(st, firstMidi));
    CHECK_FALSE(Sources::bipolar(st, firstMidi + 1));
}

TEST_CASE("Modulation: slots add up, and a slot can move another slot's amount")
{
    Settings st;
    st.xy[0] = { true, false, false, 1.0f, 0.5f };
    Sources s;
    s.prepare(fs);
    s.advance(st, block, 0.0f, {}, nullptr, 0);
    const int x = 1 + firstXy, y = 2 + firstXy;
    std::vector<Slot> slots = { { x, 3, 0.5f, true }, { y, 3, -0.2f, true }, { y, 5, 1.0f, false }, { x, 10 + 0, 0.4f, true } };
    std::vector<float> offsets(10, 0.0f);
    applySlots(s, st, slots, 10, offsets);
    // slot 4 moves slot 1's amount: 0.5 + 0.4 x 1 = 0.9; slot 2 adds -0.2 x 0.5
    CHECK(std::abs(offsets[3] - (0.9f - 0.1f)) < 1e-6f);
    CHECK(offsets[5] == 0.0f);   // that slot is off
}
