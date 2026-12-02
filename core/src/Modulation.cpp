#include "tp/Modulation.h"

#include <algorithm>
#include <cmath>

namespace tp::mod
{

namespace
{
constexpr double pi = 3.14159265358979323846;

float curveOf(int curve, float t)
{
    switch (curve)
    {
        case square: return t * t;
        case squareRoot: return std::sqrt(t);
        case sine: return static_cast<float>(0.5 - 0.5 * std::cos(pi * t));
        default: return t;
    }
}

// an envelope stage's shape: 0 straight, positive slow start (exponential), negative fast start (logarithmic)
float slope(float t, float s)
{
    t = std::clamp(t, 0.0f, 1.0f);
    return s >= 0.0f ? std::pow(t, 1.0f + 3.0f * s) : 1.0f - std::pow(1.0f - t, 1.0f - 3.0f * s);
}

float randomUnit(uint32_t& s)
{
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return static_cast<float>(s & 0xffffff) / 16777216.0f;
}

float stepValue(const Xlfo& x, int i, const float* randoms)
{
    const auto& st = x.step[static_cast<size_t>(i)];
    const float v = st.random && randoms != nullptr ? randoms[i] : st.value;
    return x.snap ? std::round(v * 24.0f) / 24.0f : v;
}

float shapeAt(const Xlfo& x, double position, const float* randoms, int* stepOut)
{
    const int n = std::clamp(x.steps, 1, maxSteps);
    position -= std::floor(position);
    const double h = 0.5 + 0.45 * std::clamp(static_cast<double>(x.balance), -1.0, 1.0);   // share of the first half
    const double p = position < h ? 0.5 * position / h : 0.5 + 0.5 * (position - h) / (1.0 - h);
    const double f = p * n;
    const int i = std::min(static_cast<int>(f), n - 1);
    const float t = static_cast<float>(f - i);
    if (stepOut != nullptr)
        *stepOut = i;
    const float g = std::clamp(x.step[static_cast<size_t>(i)].glide + x.glide, 0.0f, 1.0f);
    const float v0 = stepValue(x, i, randoms);
    if (g <= 0.0f || t < 1.0f - g)
        return v0;
    const float v1 = stepValue(x, (i + 1) % n, randoms);
    return v0 + (v1 - v0) * curveOf(x.step[static_cast<size_t>(i)].curve, (t - (1.0f - g)) / g);
}
} // namespace

void Sources::prepare(double sampleRate)
{
    fs = sampleRate;
    reset();
}

void Sources::reset()
{
    out.fill(0.0f);
    phase.fill(0.0);
    lastStep.fill(-1);
    for (auto& r : randomValue)
        r.fill(0.0f);
    egState = {};
    efEnv.fill(0.0f);
    efSlow.fill(0.0f);
    notesHeld = 0;
    velocityValue = bendValue = touchValue = noteValue = 0.0f;
    ccValue.fill(0.0f);
}

float Sources::response(int curve, float x)
{
    x = std::clamp(x, 0.0f, 1.0f);
    switch (curve)
    {
        case respExponential: return (std::exp(3.0f * x) - 1.0f) / (std::exp(3.0f) - 1.0f);
        case respLogarithmic: return std::log1p((std::exp(3.0f) - 1.0f) * x) / 3.0f;
        case respSquare: return x * x;
        case respSquareRoot: return std::sqrt(x);
        case respSine: return static_cast<float>(std::sin(0.5 * pi * x));
        default: return x;
    }
}

float Sources::xlfoShape(const Xlfo& x, double position)
{
    return shapeAt(x, position, nullptr, nullptr);
}

bool Sources::bipolar(const Settings& s, int index)
{
    if (index < firstEg)
        return true;
    if (index < firstEf)
        return s.eg[static_cast<size_t>(index - firstEg)].neutral;
    if (index < firstMidi)
        return false;
    if (index < firstXy)
        return s.midi[static_cast<size_t>(index - firstMidi)].input == pitchBend;
    return s.xy[static_cast<size_t>((index - firstXy) / 2)].bipolar;
}

void Sources::advance(const Settings& s, int n, float level, const Transport& transport, const Event* events, int eventCount)
{
    const double seconds = n / fs;

    // MIDI first: notes retrigger the XLFOs and open the MIDI-triggered envelopes
    for (int e = 0; e < eventCount; ++e)
    {
        const auto& ev = events[e];
        switch (ev.type)
        {
            case Event::noteOn:
            {
                const bool first = notesHeld == 0;
                ++notesHeld;
                velocityValue = ev.value;
                noteValue = static_cast<float>(ev.number) / 127.0f;
                for (int i = 0; i < xlfos; ++i)
                {
                    const auto& x = s.xlfo[static_cast<size_t>(i)];
                    if (x.midiSync == retrigger || (x.midiSync == legato && first))
                        phase[static_cast<size_t>(i)] = 0.0;
                }
                for (int i = 0; i < egs; ++i)
                    if (s.eg[static_cast<size_t>(i)].midiTrigger)
                    {
                        auto& st = egState[static_cast<size_t>(i)];
                        st.gate = true;
                        st.stage = s.eg[static_cast<size_t>(i)].delayMs > 0.0f ? 1 : 2;
                        st.time = 0.0;
                        st.from = st.value;
                    }
                break;
            }
            case Event::noteOff:
                notesHeld = std::max(0, notesHeld - 1);
                if (notesHeld == 0)
                    for (int i = 0; i < egs; ++i)
                        if (s.eg[static_cast<size_t>(i)].midiTrigger)
                            egState[static_cast<size_t>(i)].gate = false;
                break;
            case Event::controller: ccValue[static_cast<size_t>(std::clamp(ev.number, 0, 127))] = ev.value; break;
            case Event::pitchBend: bendValue = ev.value; break;
            case Event::aftertouch: touchValue = ev.value; break;
            default: break;
        }
    }

    // XLFOs
    for (int i = 0; i < xlfos; ++i)
    {
        const auto& x = s.xlfo[static_cast<size_t>(i)];
        auto& ph = phase[static_cast<size_t>(i)];
        if (! x.on)
        {
            out[static_cast<size_t>(i)] = 0.0f;
            continue;
        }
        if (x.syncBeats > 0.0)
        {
            const double cycle = x.syncBeats * std::clamp(static_cast<double>(x.offset), 0.5, 2.0);
            if (transport.playing && x.midiSync == free)
                ph = transport.beats / cycle;   // locked to the song position
            else
                ph += seconds * transport.bpm / 60.0 / cycle;
        }
        else
            ph += seconds * std::clamp(static_cast<double>(x.rateHz), 0.0, 500.0);
        ph -= std::floor(ph);
        int step = 0;
        auto& randoms = randomValue[static_cast<size_t>(i)];
        float v = shapeAt(x, ph + x.phase, randoms.data(), &step);
        if (step != lastStep[static_cast<size_t>(i)])
        {
            lastStep[static_cast<size_t>(i)] = step;
            if (x.step[static_cast<size_t>(step)].random)
            {
                randoms[static_cast<size_t>(step)] = 2.0f * randomUnit(seed) - 1.0f;
                v = shapeAt(x, ph + x.phase, randoms.data(), nullptr);
            }
        }
        out[static_cast<size_t>(i)] = std::clamp(v, -1.0f, 1.0f);
    }

    // envelope generators
    const float levelDb = 20.0f * std::log10(std::max(level, 1e-6f));
    for (int i = 0; i < egs; ++i)
    {
        const auto& e = s.eg[static_cast<size_t>(i)];
        auto& st = egState[static_cast<size_t>(i)];
        if (! e.on)
        {
            st = {};
            out[static_cast<size_t>(firstEg + i)] = 0.0f;
            continue;
        }
        if (! e.midiTrigger)
        {
            if (! st.gate && levelDb > e.thresholdDb)
            {
                st.gate = true;
                st.stage = e.delayMs > 0.0f ? 1 : 2;
                st.time = 0.0;
                st.from = st.value;
            }
            else if (st.gate && levelDb < e.thresholdDb - 3.0f)
                st.gate = false;
        }
        if (! st.gate && st.stage >= 1 && st.stage <= 4)
        {
            st.stage = e.holdMs > 0.0f ? 5 : 6;
            st.time = 0.0;
            st.from = st.value;
        }
        double left = seconds * 1000.0;
        for (int guard = 0; guard < 8 && left > 0.0; ++guard)
        {
            const double length = st.stage == 1 ? e.delayMs : st.stage == 2 ? e.attackMs : st.stage == 3 ? e.decayMs
                                  : st.stage == 5 ? e.holdMs : st.stage == 6 ? e.releaseMs : 0.0;
            if (st.stage == 0 || st.stage == 4)
                break;
            const double take = std::min(left, std::max(0.0, length - st.time));
            st.time += take;
            left -= take;
            const float t = length > 0.0 ? static_cast<float>(st.time / length) : 1.0f;
            switch (st.stage)
            {
                case 2: st.value = st.from + (1.0f - st.from) * slope(t, e.attackSlope); break;
                case 3: st.value = 1.0f - (1.0f - e.sustain) * slope(t, e.decaySlope); break;
                case 6: st.value = st.from * (1.0f - slope(t, e.releaseSlope)); break;
                default: break;
            }
            if (st.time >= length)
            {
                st.time = 0.0;
                st.from = st.value;
                st.stage = st.stage == 1 ? 2 : st.stage == 2 ? 3 : st.stage == 3 ? 4 : st.stage == 5 ? 6 : 0;
                if (st.stage == 4)
                    st.value = e.sustain;
                if (st.stage == 0)
                    st.value = 0.0f;
            }
        }
        if (st.stage == 4)
            st.value = e.sustain;
        out[static_cast<size_t>(firstEg + i)] = e.neutral ? st.value - e.sustain : st.value;
    }

    // envelope followers: the level in dB, -60 ... 0 dB read as 0 ... 1
    for (int i = 0; i < efs; ++i)
    {
        const auto& e = s.ef[static_cast<size_t>(i)];
        if (! e.on)
        {
            out[static_cast<size_t>(firstEf + i)] = 0.0f;
            continue;
        }
        const float x = std::clamp((levelDb + e.gainDb + 60.0f) / 60.0f, 0.0f, 1.0f);
        auto coef = [seconds](double ms) { return static_cast<float>(1.0 - std::exp(-seconds / std::max(0.1, ms) * 1000.0)); };
        auto& env = efEnv[static_cast<size_t>(i)];
        env += (x - env) * (x > env ? coef(e.attackMs) : coef(e.releaseMs));
        auto& slow = efSlow[static_cast<size_t>(i)];
        slow += (x - slow) * coef(8.0 * std::max(e.attackMs, 5.0f) + e.releaseMs);
        out[static_cast<size_t>(firstEf + i)] = e.transient ? std::clamp(3.0f * (env - slow), 0.0f, 1.0f) : env;
    }

    // MIDI sources
    for (int i = 0; i < midis; ++i)
    {
        const auto& m = s.midi[static_cast<size_t>(i)];
        float v = 0.0f;
        if (m.on)
            switch (m.input)
            {
                case velocity: v = response(m.response, velocityValue); break;
                case pitchBend: v = std::copysign(response(m.response, std::abs(bendValue)), bendValue); break;
                case modWheel: v = response(m.response, ccValue[1]); break;
                case aftertouch: v = response(m.response, touchValue); break;
                case controller: v = response(m.response, ccValue[static_cast<size_t>(std::clamp(m.controller, 0, 127))]); break;
                default: v = response(m.response, noteValue); break;
            }
        out[static_cast<size_t>(firstMidi + i)] = v;
    }

    // XY pads and sliders
    for (int i = 0; i < xys; ++i)
    {
        const auto& xy = s.xy[static_cast<size_t>(i)];
        auto map = [&xy](float v) { return xy.bipolar ? 2.0f * v - 1.0f : v; };
        out[static_cast<size_t>(firstXy + 2 * i)] = xy.on && ! xy.slider ? map(xy.x) : 0.0f;
        out[static_cast<size_t>(firstXy + 2 * i + 1)] = xy.on ? map(xy.y) : 0.0f;
    }
}

void applySlots(const Sources& sources, const Settings&, const std::vector<Slot>& slots, int firstSlotTarget, std::vector<float>& offsets)
{
    // every slot's amount, after the slots that move it
    std::array<float, 64> amount {};
    const int count = std::min<int>(static_cast<int>(slots.size()), 64);
    for (int k = 0; k < count; ++k)
        amount[k] = slots[static_cast<size_t>(k)].amount;
    auto value = [&sources](const Slot& s) { return s.source > 0 && s.source <= outputs ? sources.output(s.source - 1) : 0.0f; };
    for (int k = 0; k < count; ++k)
    {
        const auto& s = slots[static_cast<size_t>(k)];
        if (s.on && s.target >= firstSlotTarget && s.target - firstSlotTarget < count)
            amount[s.target - firstSlotTarget] += s.amount * value(s);
    }
    for (int k = 0; k < count; ++k)
    {
        const auto& s = slots[static_cast<size_t>(k)];
        if (s.on && s.target >= 0 && s.target < firstSlotTarget && s.target < static_cast<int>(offsets.size()))
            offsets[static_cast<size_t>(s.target)] += amount[k] * value(s);
    }
}

} // namespace tp::mod
