#pragma once

// The loop behind the reverb's Vintage types Hall, Plate and Room, and the old converters of the Era switch.
// Internal to tp_core.
//
// The first digital reverbs had little memory and little speed. They sent the sound round one long ring of delays and
// allpasses, listened to it at many places, and slowly moved the delays so the ring would not whistle. That movement
// became their sound. Here: 8 stages per side, each a moving delay, a loop EQ, a moving allpass and a still allpass.
// All 8 stages are worked out side by side, because each one starts with a delay.

#include "Biquad.h"
#include "ReverbNetwork.h"
#include "SincRead.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace tp::detail
{

class VintageRing
{
public:
    static constexpr int stages = 8;
    static constexpr int bands = OctaveBands::count;
    static constexpr int step = 32;   // samples between two moves of the lengths

    // The lengths of one stage's three parts, in samples.
    struct Lengths
    {
        std::array<double, stages> delay {}, moving {}, still {};
        bool operator==(const Lengths&) const = default;
    };
    Lengths target {}, length {};   // the lengths glide from `length` to `target`

    // longest: of a delay and of an allpass, in samples; furthest: how far the movement can reach past them
    void allocate(double longestDelay, double longestAllpass, double furthest, int side)
    {
        delaySize = powerOfTwo(longestDelay + furthest);
        allpassSize = powerOfTwo(longestAllpass + furthest);
        delays.assign(static_cast<size_t>((delaySize + guard) * stages), 0.0f);
        moving.assign(static_cast<size_t>((allpassSize + guard) * stages), 0.0f);
        still.assign(static_cast<size_t>(allpassSize * stages), 0.0f);
        for (int i = 0; i < stages; ++i)
        {
            const auto k = static_cast<size_t>(i);
            seed[k] = 0x9e3779b9u * static_cast<uint32_t>(i + 41 + stages * side);
            chorusRate[k] = 0.53 + 0.071 * ((i * 3) % stages) + 0.031 * side;   // Hz
            randomRate[k] = 1.01 + 0.127 * ((i * 5) % stages) + 0.053 * side;   // new places per second
            startPhase[k] = std::fmod(0.618034 * i + 0.25 * side, 1.0);
        }
        clear();
    }

    void clear()
    {
        std::fill(delays.begin(), delays.end(), 0.0f);
        std::fill(moving.begin(), moving.end(), 0.0f);
        std::fill(still.begin(), still.end(), 0.0f);
        for (auto* s : { &z1, &z2 })
            for (auto& band : *s)
                band.fill(0.0);
        write = 0;
        for (size_t k = 0; k < stages; ++k)
        {
            phase[k] = place[k] = startPhase[k];
            from[k] = random(k);
            to[k] = random(k);
        }
        settle();
    }

    void jumpToTargets()
    {
        length = target;
        settle();
    }
    bool isMoving() const { return length != target; }

    void setEq(int stage, int band, const OctaveBands::Coefficients& c)
    {
        const auto b = static_cast<size_t>(band), i = static_cast<size_t>(stage);
        b0[b][i] = c.b0;
        b1[b][i] = c.b1;
        b2[b][i] = c.b2;
        a1[b][i] = c.a1;
        a2[b][i] = c.a2;
    }

    struct Settings
    {
        double depth = 0.0;       // samples the lengths move to each side
        double blend = 0.0;       // movement: 0 = chorus (even waves), 1 = random
        double glide = 0.0;       // part of the way to the target lengths per step
        float diffusion = 0.6f;   // of the allpasses
        float saturation = 0.0f;
        bool frozen = false;      // no losses
        double fs = 48000.0;
    };

    // One sample. x: into the ring; returns what the 16 listening places hear.
    float process(float x, const Settings& s)
    {
        if (--wait <= 0)
            move(s);
        const auto& sinc = SincTable::get();
        alignas(16) float v[stages];
        double out = 0.0;
        for (int i = 0; i < stages; ++i)
        {
            const auto k = static_cast<size_t>(i);
            const float* const line = delays.data() + i * (delaySize + guard);
            v[i] = readMoving(sinc, line, delaySize, delayAt[k] += delaySlope[k]);
            // two places in every delay
            for (size_t t = 0; t < 2; ++t)
            {
                auto& tap = tapAt[t][k];
                tap += tapSlope[t][k];
                const auto whole = static_cast<int64_t>(tap);
                float heard = line[(write - whole) & (delaySize - 1)];
                if (gliding)   // the places move: read between the samples, or every step would click
                    heard += static_cast<float>(tap - static_cast<double>(whole)) * (line[(write - whole - 1) & (delaySize - 1)] - heard);
                out += tapSign[t][k] * heard;
            }
        }
        if (! s.frozen)
        {
            alignas(16) double w[stages];
            for (int i = 0; i < stages; ++i)
                w[i] = v[i];
            for (size_t b = 0; b < bands; ++b)
            {
                double* const s1 = z1[b].data();
                double* const s2 = z2[b].data();
                const double* const c0 = b0[b].data();
                const double* const c1 = b1[b].data();
                const double* const c2 = b2[b].data();
                const double* const d1 = a1[b].data();
                const double* const d2 = a2[b].data();
                for (int i = 0; i < stages; ++i)
                {
                    const double y = c0[i] * w[i] + s1[i];
                    s1[i] = c1[i] * w[i] - d1[i] * y + s2[i];
                    s2[i] = c2[i] * w[i] - d2[i] * y;
                    w[i] = y;
                }
            }
            for (int i = 0; i < stages; ++i)
                v[i] = static_cast<float>(w[i]);
        }
        if (s.saturation > 0.0f)
            for (int i = 0; i < stages; ++i)
                v[i] = v[i] / std::sqrt(1.0f + s.saturation * v[i] * v[i]);

        const int64_t at = write & (allpassSize - 1);
        for (int i = 0; i < stages; ++i)
        {
            const auto k = static_cast<size_t>(i);
            float* const m = moving.data() + i * (allpassSize + guard);
            float old = readMoving(sinc, m, allpassSize, movingAt[k] += movingSlope[k]);
            float in = v[i] + s.diffusion * old;
            m[at] = in;
            if (at < guard)
                m[allpassSize + at] = in;
            v[i] = old - s.diffusion * in;

            float* const q = still.data() + i * allpassSize;
            stillAt[k] += stillSlope[k];
            const auto whole = static_cast<int64_t>(stillAt[k]);
            old = q[(write - whole) & (allpassSize - 1)];
            if (gliding)
                old += static_cast<float>(stillAt[k] - static_cast<double>(whole)) * (q[(write - whole - 1) & (allpassSize - 1)] - old);
            in = v[i] - s.diffusion * old;   // turned round against the first one: their colours do not add up
            q[at] = in;
            v[i] = old + s.diffusion * in;
        }

        const int64_t end = write & (delaySize - 1);
        for (int i = 0; i < stages; ++i)
        {
            const int next = (i + 1) % stages;
            float* const line = delays.data() + next * (delaySize + guard);
            // one stage turns the sound round, so the ring has no resonance at 0 Hz
            const float y = (next == 0 ? -v[i] : v[i]) + inSign[next] * x;
            line[end] = y;
            if (end < guard)   // the first samples again behind the end, so a read never has to turn the corner
                line[delaySize + end] = y;
        }
        ++write;
        return static_cast<float>(0.25 * out);
    }

private:
    static constexpr int64_t guard = SincTable::points;
    static constexpr float inSign[stages] = { 0.354f, -0.354f, 0.354f, 0.354f, -0.354f, 0.354f, -0.354f, -0.354f };
    static constexpr double tapSign[2][stages] = { { 1, 1, -1, 1, -1, -1, 1, -1 }, { -1, 1, 1, -1, -1, 1, -1, 1 } };
    // where they listen, as a part of the delay: all different, so no two hear the same echo together
    static constexpr double tapPlace[2][stages] = { { 0.113, 0.291, 0.047, 0.377, 0.193, 0.331, 0.079, 0.241 },
                                                    { 0.617, 0.829, 0.541, 0.907, 0.683, 0.953, 0.739, 0.587 } };

    std::vector<float> delays, moving, still;
    int64_t delaySize = 0, allpassSize = 0, write = 0;
    int wait = 0;
    bool gliding = false;
    std::array<double, stages> delayAt {}, delaySlope {}, movingAt {}, movingSlope {}, stillAt {}, stillSlope {};
    std::array<std::array<double, stages>, 2> tapAt {}, tapSlope {};
    std::array<double, stages> chorusRate {}, randomRate {}, startPhase {}, phase {}, place {}, from {}, to {};
    std::array<uint32_t, stages> seed {};
    std::array<std::array<double, stages>, bands> b0 {}, b1 {}, b2 {}, a1 {}, a2 {}, z1 {}, z2 {};

    static int64_t powerOfTwo(double samples)
    {
        int64_t size = 1;
        while (size < static_cast<int64_t>(samples) + SincTable::points + step)
            size *= 2;
        return size;
    }
    float readMoving(const SincTable& sinc, const float* line, int64_t size, double position) const
    {
        const auto whole = static_cast<int64_t>(position);
        const auto frac = static_cast<float>(position - static_cast<double>(whole));
        return sinc.read(line + ((write - whole - 4) & (size - 1)), 1.0f - frac);
    }
    double random(size_t i)
    {
        auto& s = seed[i];
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return static_cast<double>(s & 0xffffffu) / 8388608.0 - 1.0;
    }

    void settle()
    {
        gliding = false;
        for (size_t k = 0; k < stages; ++k)
        {
            delayAt[k] = std::max(6.0, length.delay[k]);
            movingAt[k] = std::max(6.0, length.moving[k]);
            stillAt[k] = std::max(1.0, std::floor(length.still[k]));
            for (size_t t = 0; t < 2; ++t)
            {
                tapAt[t][k] = std::max(1.0, std::floor(tapPlace[t][k] * length.delay[k]));
                tapSlope[t][k] = 0.0;
            }
            delaySlope[k] = movingSlope[k] = stillSlope[k] = 0.0;
        }
        wait = 0;
    }

    void move(const Settings& s)
    {
        wait = step;
        auto glideTo = [&s](double& now, double goal)
        {
            now += s.glide * (goal - now);
            if (std::abs(now - goal) < 0.01)
                now = goal;
        };
        gliding = false;
        for (size_t k = 0; k < stages; ++k)
        {
            glideTo(length.delay[k], target.delay[k]);
            glideTo(length.moving[k], target.moving[k]);
            glideTo(length.still[k], target.still[k]);

            phase[k] += chorusRate[k] * step / s.fs;
            phase[k] -= std::floor(phase[k]);
            place[k] += randomRate[k] * step / s.fs;
            if (place[k] >= 1.0)
            {
                place[k] -= std::floor(place[k]);
                from[k] = to[k];
                to[k] = random(k);
            }
            const double t = place[k];
            const double wander = 1.6 * (from[k] + (to[k] - from[k]) * t * t * t * (t * (6.0 * t - 15.0) + 10.0));   // wider than the wave: it turns less often
            const double angle = 2.0 * 3.14159265358979323846 * phase[k];
            // the allpass moves a quarter wave behind the delay, so together they never stand still
            const double first = (1.0 - s.blend) * std::sin(angle) + s.blend * wander;
            const double second = (1.0 - s.blend) * std::cos(angle) - s.blend * wander;
            delaySlope[k] = (std::max(6.0, length.delay[k] + s.depth * (1.0 + first)) - delayAt[k]) / step;
            movingSlope[k] = (std::max(6.0, length.moving[k] + 0.6 * s.depth * (1.0 + second)) - movingAt[k]) / step;

            auto stillTo = [this](double& slope, double& now, double goal)
            {
                goal = std::max(1.0, std::floor(goal));
                if (std::abs(now - goal) < 1.0e-6)
                    now = goal;   // whole samples again
                slope = (goal - now) / step;
                gliding = gliding || slope != 0.0;
            };
            stillTo(stillSlope[k], stillAt[k], length.still[k]);
            for (size_t t2 = 0; t2 < 2; ++t2)
                stillTo(tapSlope[t2][k], tapAt[t2][k], tapPlace[t2][k] * length.delay[k]);
        }
    }
};

// What the converters of the time did to the sound: a steep filter near the top, and few steps of loudness. A
// circuit shifted quiet sound up before the converter, so the steps get finer with the sound: the grain follows the tail.
class OldConverter
{
public:
    void clear()
    {
        for (auto& f : filter)
            f.clear();
        level = 0.0;
        range = lowest;
    }
    void design(double hz, double fs)
    {
        constexpr double q[3] = { 0.5176, 0.7071, 1.9319 };   // together: Butterworth, 36 dB per octave
        for (size_t i = 0; i < filter.size(); ++i)
        {
            const double s1 = filter[i].z1, s2 = filter[i].z2;
            filter[i].design(Biquad::lowPass, std::min(hz, 0.45 * fs), 0.0, q[i], fs);
            filter[i].z1 = s1;
            filter[i].z2 = s2;
        }
        fall = std::exp(-1.0 / (0.05 * fs));
    }
    // steps: how many the loudest sound of a range has
    float process(float x, double steps)
    {
        level = std::max(static_cast<double>(std::abs(x)), level * fall);
        while (level > range)
            range *= 2.0;
        while (range > lowest && level < 0.4 * range)
            range *= 0.5;
        const double size = range / steps;
        auto y = static_cast<float>(size * std::nearbyint(x / size));
        for (auto& f : filter)
            y = f.process(y);
        return y;
    }

private:
    static constexpr double lowest = 1.0 / 262144.0;   // -108 dB: below this there is silence
    std::array<Biquad, 3> filter;
    double level = 0.0, range = lowest, fall = 0.0;
};

} // namespace tp::detail
