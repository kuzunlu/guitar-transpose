#pragma once

// The feedback delay network behind the reverb's Modern, Plate, Chamber, Shimmer and Cloud styles. Internal to tp_core.
//
// 16 delay lines, all mixed into each other on every trip (a Hadamard matrix, which keeps the energy). Every line
// has a 10-band EQ that sets how fast each frequency dies, and a small random movement of its length. The more
// sound the lines hold together, the closer the single tones of the tail lie, and the movement blurs what is left of
// them: a smooth tail instead of a ringing one. The values of all lines lie side by side in memory, so the compiler
// works them out several at a time.

#include "Biquad.h"
#include "SincRead.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace tp::detail
{

// The 10 octave bands of the loop EQ: 31.25 Hz ... 16 kHz, a low shelf, 8 bells 1.5 octaves wide and a high shelf.
// Same filters as Biquad::design(), but only the part that depends on the gain is worked out again.
struct OctaveBands
{
    static constexpr int count = 10;
    static double centre(int band) { return 31.25 * std::pow(2.0, band); }

    struct Coefficients
    {
        double b0, b1, b2, a1, a2;
    };

    std::array<double, count> cosine {}, alpha {};

    void prepare(double fs)
    {
        for (int b = 0; b < count; ++b)
        {
            const double freq = b == 0 ? centre(0) * std::sqrt(2.0) : b == count - 1 ? centre(b) / std::sqrt(2.0) : centre(b);
            const double w = 2.0 * 3.14159265358979323846 * std::min(freq, 0.49 * fs) / fs;
            cosine[static_cast<size_t>(b)] = std::cos(w);
            alpha[static_cast<size_t>(b)] = std::sin(w) / (2.0 * (b == 0 || b == count - 1 ? 0.7071 : 0.92));
        }
    }

    Coefficients design(int band, double gainDb) const
    {
        const double c = cosine[static_cast<size_t>(band)], al = alpha[static_cast<size_t>(band)];
        const double A = std::exp(gainDb * 0.05756462732485115);   // 10^(dB / 40)
        if (band > 0 && band < count - 1)
        {
            const double n = 1.0 / (1.0 + al / A);
            return { (1.0 + al * A) * n, -2.0 * c * n, (1.0 - al * A) * n, -2.0 * c * n, (1.0 - al / A) * n };
        }
        const double s = 2.0 * std::sqrt(A) * al;
        const double sign = band == 0 ? 1.0 : -1.0;   // the high shelf is the low shelf with cos turned round
        const double p = (A + 1.0) + sign * (A - 1.0) * c, m = (A + 1.0) - sign * (A - 1.0) * c;
        const double n = 1.0 / (p + s);
        return { A * (m + s) * n, sign * 2.0 * A * ((A - 1.0) - sign * (A + 1.0) * c) * n, A * (m - s) * n,
                 -sign * 2.0 * ((A - 1.0) + sign * (A + 1.0) * c) * n, (p - s) * n };
    }
};

class ReverbNetwork
{
public:
    static constexpr int lines = 16;
    static constexpr int bands = OctaveBands::count;
    static constexpr int step = 32;   // samples between two moves of the line lengths

    std::array<double, lines> target {};    // samples, the lengths the lines glide to
    std::array<double, lines> length {};    // where they are now

    // longest: of a line, in samples; furthest: how far the movement can reach past it
    void allocate(double longest, double furthest, int side)
    {
        const auto need = static_cast<int64_t>(longest + furthest) + SincTable::points + step;
        size = 1;
        while (size < need)
            size *= 2;
        buffer.assign(static_cast<size_t>((size + guard) * lines), 0.0f);
        diffuserSize = 1;
        while (diffuserSize < static_cast<int64_t>(diffuserPart * longest) + 2)
            diffuserSize *= 2;
        diffuser.assign(static_cast<size_t>(diffuserSize * lines), 0.0f);
        for (int i = 0; i < lines; ++i)
        {
            // which lines the input goes to and the output comes from with a minus: different on the two sides, so the
            // sides are unrelated
            inSign[static_cast<size_t>(i)] = ((i * 5 + side * 3 + i / 4) % 4) < 2 ? 1.0f : -1.0f;
            outSign[static_cast<size_t>(i)] = ((i * 3 + side + i / 5) % 3) == 0 ? -1.0f : 1.0f;
            seed[static_cast<size_t>(i)] = 0x9e3779b9u * static_cast<uint32_t>(i + 1 + lines * side);
            rate[static_cast<size_t>(i)] = 0.31 + 0.061 * i + 0.029 * side;   // new places per second
        }
        clear();
    }

    void clear()
    {
        std::fill(buffer.begin(), buffer.end(), 0.0f);
        std::fill(diffuser.begin(), diffuser.end(), 0.0f);
        for (auto* s : { &z1, &z2 })
            for (auto& band : *s)
                band.fill(0.0);
        write = 0;
        wait = 0;
        for (int i = 0; i < lines; ++i)
        {
            const auto k = static_cast<size_t>(i);
            from[k] = random(k);
            to[k] = random(k);
            place[k] = static_cast<double>((i * 7) % lines) / lines;
            offset[k] = movement(k);
        }
        settle();
    }

    void jumpToTargets()
    {
        length = target;
        settle();
    }

    bool moving() const
    {
        for (int i = 0; i < lines; ++i)
            if (std::abs(length[static_cast<size_t>(i)] - target[static_cast<size_t>(i)]) > 0.01)
                return true;
        return false;
    }

    void setEq(int line, int band, const OctaveBands::Coefficients& c)
    {
        const auto b = static_cast<size_t>(band), i = static_cast<size_t>(line);
        b0[b][i] = c.b0;
        b1[b][i] = c.b1;
        b2[b][i] = c.b2;
        a1[b][i] = c.a1;
        a2[b][i] = c.a2;
    }

    struct Settings
    {
        double depth = 0.0;        // samples the lengths move to each side
        double glide = 0.0;        // part of the way to the target lengths per step
        double speed = 1.0;        // of the movement
        float diffusion = 0.0f;    // of the allpass in every line, 0 = none
        float saturation = 0.0f;
        bool frozen = false;       // no losses
        double fs = 48000.0;
    };

    // One sample. x: into the lines; returns their sum.
    float process(float x, const Settings& s)
    {
        if (--wait <= 0)
            move(s);
        const auto& sinc = SincTable::get();
        alignas(16) float v[lines];
        for (int i = 0; i < lines; ++i)
        {
            const auto k = static_cast<size_t>(i);
            position[k] += slope[k];
            const auto whole = static_cast<int64_t>(position[k]);
            const auto frac = static_cast<float>(position[k] - static_cast<double>(whole));
            // the 8 samples around the wanted one, oldest first: position = 4 lies between x[3] and x[4]
            const int64_t first = (write - whole - 4) & (size - 1);
            v[i] = sinc.read(buffer.data() + i * (size + guard) + first, 1.0f - frac);
        }
        if (! s.frozen)
        {
            alignas(16) double w[lines];
            for (int i = 0; i < lines; ++i)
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
                for (int i = 0; i < lines; ++i)
                {
                    const double y = c0[i] * w[i] + s1[i];
                    s1[i] = c1[i] * w[i] - d1[i] * y + s2[i];
                    s2[i] = c2[i] * w[i] - d2[i] * y;
                    w[i] = y;
                }
            }
            for (int i = 0; i < lines; ++i)
                v[i] = static_cast<float>(w[i]);
        }
        if (s.diffusion > 0.0f)
            for (int i = 0; i < lines; ++i)
            {
                float* const d = diffuser.data() + i * diffuserSize;
                const auto k = static_cast<size_t>(i);
                float old = d[(write - diffuserLength[k]) & (diffuserSize - 1)];
                if (gliding)   // the lengths move: read between the samples, or every step would click
                {
                    diffuserAt[k] += diffuserSlope[k];
                    const auto whole = static_cast<int64_t>(diffuserAt[k]);
                    const auto t = static_cast<float>(diffuserAt[k] - static_cast<double>(whole));
                    old = d[(write - whole) & (diffuserSize - 1)];
                    old += t * (d[(write - whole - 1) & (diffuserSize - 1)] - old);
                }
                const float in = v[i] + s.diffusion * old;
                d[write & (diffuserSize - 1)] = in;
                v[i] = old - s.diffusion * in;
            }
        if (s.saturation > 0.0f)
            for (int i = 0; i < lines; ++i)
                v[i] = v[i] / std::sqrt(1.0f + s.saturation * v[i] * v[i]);

        float out = 0.0f;
        for (int i = 0; i < lines; ++i)
            out += outSign[static_cast<size_t>(i)] * v[i];
        mix(v);
        const int64_t at = write & (size - 1);
        for (int i = 0; i < lines; ++i)
        {
            float* const line = buffer.data() + i * (size + guard);
            const float y = v[i] + 0.25f * inSign[static_cast<size_t>(i)] * x;
            line[at] = y;
            if (at < guard)   // the first samples again behind the end, so a read never has to turn the corner
                line[size + at] = y;
        }
        ++write;
        return 0.25f * out;
    }

    // How much longer than the line itself a trip takes with the allpass in it.
    static constexpr double diffuserPart = 0.37;

private:
    static constexpr int64_t guard = SincTable::points;
    std::vector<float> buffer, diffuser;
    int64_t size = 0, diffuserSize = 0, write = 0;
    int wait = 0;
    std::array<int64_t, lines> diffuserLength {};               // whole samples while nothing moves
    std::array<double, lines> diffuserAt {}, diffuserSlope {}, diffuserGoal {};   // where they are while the lengths glide
    bool gliding = false;
    std::array<float, lines> inSign {}, outSign {};
    std::array<double, lines> position {}, slope {}, offset {}, from {}, to {}, place {}, rate {};
    std::array<uint32_t, lines> seed {};
    std::array<std::array<double, lines>, bands> b0 {}, b1 {}, b2 {}, a1 {}, a2 {}, z1 {}, z2 {};
    double depthNow = 0.0;

    double random(size_t i)
    {
        auto& s = seed[i];
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return static_cast<double>(s & 0xffffffu) / 8388608.0 - 1.0;
    }
    double movement(size_t i) const   // from one random place to the next, starting and stopping softly
    {
        const double t = place[i];
        return from[i] + (to[i] - from[i]) * t * t * t * (t * (6.0 * t - 15.0) + 10.0);
    }
    double wanted(size_t i) const { return length[i] + depthNow * (1.0 + offset[i]); }

    void settle()
    {
        for (int i = 0; i < lines; ++i)
        {
            const auto k = static_cast<size_t>(i);
            position[k] = std::max(6.0, wanted(k));
            slope[k] = 0.0;
        }
        setDiffusers();
        wait = 0;
    }
    double diffuserFor(size_t k) const
    {
        return std::clamp(std::floor(diffuserPart * length[k]), 1.0, std::max(1.0, static_cast<double>(diffuserSize - 2)));
    }
    void setDiffusersTo(const std::array<double, lines>& goal)
    {
        gliding = false;
        for (size_t k = 0; k < lines; ++k)
        {
            diffuserAt[k] = goal[k];
            diffuserLength[k] = static_cast<int64_t>(goal[k]);
        }
    }
    void setDiffusers()
    {
        gliding = false;
        for (size_t k = 0; k < lines; ++k)
        {
            diffuserAt[k] = diffuserFor(k);
            diffuserLength[k] = static_cast<int64_t>(diffuserAt[k]);
            diffuserSlope[k] = 0.0;
        }
    }

    void move(const Settings& s)
    {
        wait = step;
        depthNow = s.depth;
        if (gliding)   // they have arrived where the last step sent them
            setDiffusersTo(diffuserGoal);
        for (int i = 0; i < lines; ++i)
        {
            const auto k = static_cast<size_t>(i);
            length[k] += s.glide * (target[k] - length[k]);
            if (std::abs(length[k] - target[k]) < 0.01)
                length[k] = target[k];
            place[k] += rate[k] * s.speed * step / s.fs;
            if (place[k] >= 1.0)
            {
                place[k] -= std::floor(place[k]);
                from[k] = to[k];
                to[k] = random(k);
            }
            offset[k] = movement(k);
            slope[k] = (std::max(6.0, wanted(k)) - position[k]) / step;
        }
        for (size_t k = 0; k < lines; ++k)
        {
            diffuserGoal[k] = diffuserFor(k);
            diffuserSlope[k] = (diffuserGoal[k] - diffuserAt[k]) / step;
            gliding = gliding || diffuserSlope[k] != 0.0;
        }
    }

    // Walsh-Hadamard transform of the 16 values, scaled to keep their energy.
    static void mix(float* v)
    {
        for (int h = 1; h < lines; h *= 2)
            for (int i = 0; i < lines; i += 2 * h)
                for (int j = i; j < i + h; ++j)
                {
                    const float a = v[j], b = v[j + h];
                    v[j] = a + b;
                    v[j + h] = a - b;
                }
        // Shuffled, some turned round. Without this, 8 of the network's resonances fall together at 0 Hz and the tail booms.
        // This shuffle (found by a search) spreads them almost evenly.
        static constexpr int order[lines] = { 2, 14, 6, 7, 4, 0, 5, 10, 1, 15, 8, 11, 9, 13, 3, 12 };
        static constexpr float sign[lines] = { 1, -1, -1, -1, -1, -1, 1, 1, 1, -1, 1, -1, 1, -1, -1, -1 };
        float w[lines];
        for (int i = 0; i < lines; ++i)
            w[i] = 0.25f * sign[i] * v[order[i]];
        for (int i = 0; i < lines; ++i)
            v[i] = w[i];
    }
};

} // namespace tp::detail
