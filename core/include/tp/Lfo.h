#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace tp::lfo
{

// The waves of the Tremolo and the Envelope filter (PLAN.md 21).
enum Shape { sine, triangle, square, rampUp, rampDown, random, shapeCount };

// A number 0 ... 1 for cycle k, the same every time (the Random shape).
inline double randomOf(int64_t k)
{
    uint64_t x = static_cast<uint64_t>(k) * 0x9E3779B97F4A7C15ull + 0x632BE59BD9B4E019ull;
    x ^= x >> 30;
    x *= 0xBF58476D1CE4E5B9ull;
    x ^= x >> 27;
    x *= 0x94D049BB133111EBull;
    x ^= x >> 31;
    return static_cast<double>(x >> 11) * (1.0 / 9007199254740992.0);
}

// 0 below -width/2, 1 above +width/2, a half cosine in between (a hard step when width is 0).
inline double softStep(double d, double width)
{
    if (d <= -0.5 * width)
        return d >= 0.0 ? 1.0 : 0.0;
    if (d >= 0.5 * width)
        return 1.0;
    return 0.5 - 0.5 * std::cos(3.14159265358979323846 * (d + 0.5 * width) / width);
}

// The wave at a point in time, 0 ... 1 (1 = the top). Every shape starts at its top, except Ramp up, which starts at
// the bottom and climbs. cycles: how many cycles have gone by (the fraction is the place in the cycle; the whole part
// picks Random's value). smooth 0 ... 1 rounds the hard edges of Square, the ramps and Random (1: Random glides all
// the way). symmetry -1 ... 1 moves the bottom of the wave from the middle of the cycle earlier or later.
inline double wave(int shape, double cycles, double smooth, double symmetry)
{
    const double k = std::floor(cycles);
    const double raw = cycles - k;
    smooth = std::clamp(smooth, 0.0, 1.0);
    if (shape == random)
    {
        const double now = randomOf(static_cast<int64_t>(k)), before = randomOf(static_cast<int64_t>(k) - 1);
        if (raw >= smooth)
            return now;
        return before + (now - before) * (0.5 - 0.5 * std::cos(3.14159265358979323846 * raw / smooth));
    }
    const double bottom = std::clamp(0.5 + 0.45 * symmetry, 0.05, 0.95);
    const double p = raw < bottom ? 0.5 * raw / bottom : 0.5 + 0.5 * (raw - bottom) / (1.0 - bottom);
    const double edge = 0.5 * smooth;   // the part of the cycle an edge takes
    const double d = p < 0.5 ? p : p - 1.0;   // distance to the start of the cycle
    switch (shape)
    {
        case triangle: return std::abs(1.0 - 2.0 * p);
        case square:
            if (p >= 0.25 && p < 0.75)
                return 1.0 - softStep(p - 0.5, edge);
            return softStep(d, edge);
        case rampDown: return std::clamp(softStep(d, edge) - d, 0.0, 1.0);    // 1 - p, with a soft jump back up
        case rampUp: return std::clamp(1.0 + d - softStep(d, edge), 0.0, 1.0); // p, with a soft drop back down
        default: return 0.5 + 0.5 * std::cos(2.0 * 3.14159265358979323846 * p);
    }
}

// Note values for Sync, longest first: the name and the length of one cycle in beats (quarter notes).
// Index 0 is Off. Saved projects store the index: add new ones at the end only.
constexpr int syncCount = 15;
inline const char* syncName(int i)
{
    static const char* names[syncCount] = { "Off",   "2/1",  "1/1",    "1/2",  "1/4 D",  "1/2 T",  "1/4",  "1/8 D",
                                            "1/4 T", "1/8",  "1/16 D", "1/8 T", "1/16", "1/16 T", "1/32" };
    return names[std::clamp(i, 0, syncCount - 1)];
}
inline double syncBeats(int i)
{
    static const double beats[syncCount] = { 0.0,       8.0,  4.0,   2.0,  1.5,  4.0 / 3.0, 1.0,      0.75,
                                             2.0 / 3.0, 0.5,  0.375, 1.0 / 3.0, 0.25, 1.0 / 6.0, 0.125 };
    return beats[std::clamp(i, 0, syncCount - 1)];
}

} // namespace tp::lfo
