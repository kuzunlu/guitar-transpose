#pragma once

// A circular buffer that can be read between its samples, and a pitch shifter built on it. Internal to tp_core.

#include "SincRead.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace tp::detail
{

// A long circular buffer of any size. at(k): the sample written k samples ago (k >= 1).
struct Tape
{
    std::vector<float> buf;
    int size = 8, w = 0;

    void allocate(int n)
    {
        size = std::max(n, 16);
        buf.assign(static_cast<size_t>(size), 0.0f);
        w = 0;
    }
    void clear() { std::fill(buf.begin(), buf.end(), 0.0f); }
    void write(float x)
    {
        buf[static_cast<size_t>(w)] = x;
        if (++w == size)
            w = 0;
    }
    float at(int k) const
    {
        int i = w - k;
        if (i < 0)
            i += size;
        return buf[static_cast<size_t>(i)];
    }
    // Between the samples: 8 points, so a loop keeps its highs; closer than 5 samples only cubic (Catmull-Rom).
    float read(double k) const
    {
        k = std::clamp(k, 2.0, size - 6.0);
        const int i = static_cast<int>(k);
        const float t = static_cast<float>(k - i);
        if (i >= 5)
        {
            float around[SincTable::points];
            int first = w - i - 4;
            if (first < 0)
                first += size;
            const float* x = buf.data() + first;
            if (first + SincTable::points > size)   // round the corner
            {
                for (int n = 0; n < SincTable::points; ++n)
                    around[n] = at(i + 4 - n);
                x = around;
            }
            return SincTable::get().read(x, 1.0f - t);
        }
        const float ym1 = at(i - 1), y0 = at(i), y1 = at(i + 1), y2 = at(i + 2);
        const float c1 = 0.5f * (y1 - ym1);
        const float c2 = ym1 - 2.5f * y0 + 2.0f * y1 - 0.5f * y2;
        const float c3 = 0.5f * (y2 - ym1) + 1.5f * (y0 - y1);
        return ((c3 * t + c2) * t + c1) * t + y0;
    }
};

// Pitch shifter: a read head that moves faster or slower than the tape. When it gets too close to (or too far from)
// the write position, a second head takes over with an 8 ms crossfade. The new head starts where the waveform
// matches what the old one is about to play, so a held note does not flutter at the crossovers.
struct Shifter
{
    Tape buf;
    double d[2] = { 0.0, 0.0 };   // the two heads' delays in samples
    int active = 0;
    double fade = 1.0;            // < 1: crossfading from the other head to the active one
    int xfade = 8, low = 20, high = 40, search = 10;

    // the delay the shifter adds on average, in samples
    // maxRatio: the highest pitch ratio it will be asked for (2 = an octave up)
    static double meanDelay(double fs, double maxRatio)
    {
        return std::ceil(std::floor(0.008 * fs) * maxRatio) + 4.0 + 0.012 * fs;
    }

    void allocate(double fs, double maxRatio)
    {
        xfade = static_cast<int>(0.008 * fs);
        low = static_cast<int>(std::ceil(xfade * maxRatio)) + 4;   // the head reads up to 8 ms x the ratio ahead
        high = low + static_cast<int>(0.024 * fs);
        search = static_cast<int>(0.010 * fs);     // one period of 100 Hz
        buf.allocate(high + search + 16);
        clear();
    }
    void clear()
    {
        buf.clear();
        d[0] = d[1] = 0.5 * (low + high);
        fade = 1.0;
        active = 0;
    }

    // how alike the old head's next samples and a new head's would be (both move at the ratio)
    double match(double from, double to, double ratio, int stride) const
    {
        double xy = 0.0, yy = 1e-12;
        for (int i = 0; i < xfade; i += stride)
        {
            const float x = buf.at(std::max(1, static_cast<int>(from - i * ratio + 0.5)));
            const float y = buf.at(std::max(1, static_cast<int>(to - i * ratio + 0.5)));
            xy += x * y;
            yy += y * y;
        }
        return xy / std::sqrt(yy);
    }

    void splice(double ratio)
    {
        const double old = d[active];
        const int from = ratio > 1.0 ? high - search : low, to = ratio > 1.0 ? high : low + search;
        int best = (from + to) / 2;
        double bestMatch = -1e30;
        for (int c = from; c <= to; c += 2)   // coarse
            if (const double m = match(old, c, ratio, 4); m > bestMatch)
            {
                bestMatch = m;
                best = c;
            }
        const int centre = best;
        for (int c = centre - 2; c <= centre + 2; ++c)   // fine
            if (const double m = match(old, c, ratio, 2); m > bestMatch)
            {
                bestMatch = m;
                best = c;
            }
        active = 1 - active;
        d[active] = best + (old - std::floor(old));   // keep the fraction, so the read stays smooth
        fade = 0.0;
    }

    float process(float x, double ratio)
    {
        buf.write(x);
        const double step = 1.0 - ratio;
        d[0] += step;
        d[1] += step;
        if (fade >= 1.0 && ((ratio > 1.0 && d[active] < low) || (ratio < 1.0 && d[active] > high)))
            splice(ratio);
        const float y = buf.read(d[active]);
        if (fade >= 1.0)
            return y;
        const float w = static_cast<float>(std::sin(0.5 * 3.14159265358979323846 * fade));
        fade += 1.0 / xfade;
        const float o = buf.read(d[1 - active]);
        return o + w * w * (y - o);
    }
};

} // namespace tp::detail
