#include "tp/DelayEngine.h"

#include "Biquad.h"
#include "Oversampler.h"
#include "PitchShifter.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace tp
{

namespace
{
constexpr double pi = 3.14159265358979323846;
constexpr double tapeSeconds = 11.0;     // 2 x (4 s x 4/3 groove + feel): room for Reverse at the longest time
constexpr double fadeMs = 30.0;          // Fade time change
constexpr double smoothMs = 20.0;        // gains move this smoothly
constexpr double maxWobbleMs = 6.0;      // wobble depth 1
constexpr double maxFlutterMs = 0.2;     // flutter 1, typical size: about 1 % of pitch, as from a very bad machine
constexpr int diffuserStages = 6;
constexpr double diffuserMs[diffuserStages] = { 7.3, 5.1, 3.7, 2.3, 1.37, 0.83 };
constexpr int filterCount = DelayParams::maxFilters;
constexpr int tapCount = DelayParams::maxTaps;

// Butterworth stage Qs for the steeper low and high passes
constexpr double butter24[2] = { 0.5412, 1.3066 };
constexpr double butter48[4] = { 0.5098, 0.6013, 0.9000, 2.5629 };

// every wobble path's own rate (negative Spread): loop A/B left, A/B right, output left, right
constexpr double pathRate[6] = { 0.0, 0.37, 0.61, 0.83, 0.23, 0.71 };

inline float fastTanh(float x)
{
    if (x > 3.0f)
        return 1.0f;
    if (x < -3.0f)
        return -1.0f;
    const float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

inline float dbToGain(double db)
{
    return static_cast<float>(std::pow(10.0, db / 20.0));
}

inline uint32_t nextRandom(uint32_t& s)
{
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}

inline float randomBipolar(uint32_t& s)
{
    return static_cast<float>(nextRandom(s) & 0xffffff) / 8388608.0f - 1.0f;
}

bool isPrime(int64_t n)
{
    if (n < 2)
        return false;
    if (n % 2 == 0)
        return n == 2;
    for (int64_t d = 3; d * d <= n; d += 2)
        if (n % d == 0)
            return false;
    return true;
}

int64_t nextPrimeAbove(int64_t n)
{
    while (! isPrime(++n))
    {
    }
    return n;
}

int64_t nearestPrime(double x)
{
    const auto n = std::max<int64_t>(3, static_cast<int64_t>(std::llround(x)));
    for (int64_t d = 0;; ++d)
    {
        if (isPrime(n - d))
            return n - d;
        if (isPrime(n + d))
            return n + d;
    }
}

void copyCoefficients(detail::Biquad& to, const detail::Biquad& from)
{
    to.b0 = from.b0;
    to.b1 = from.b1;
    to.b2 = from.b2;
    to.a1 = from.a1;
    to.a2 = from.a2;
}

using detail::Shifter;
using detail::Tape;

// Six allpasses in a row: blurs every echo (in the loop: more on every repeat).
struct Diffuser
{
    Tape lines[diffuserStages];
    int length[diffuserStages] = { 2, 2, 2, 2, 2, 2 };

    void allocate(double fs)
    {
        for (auto& l : lines)
            l.allocate(static_cast<int>(0.03 * fs) + 8);
    }
    void clear()
    {
        for (auto& l : lines)
            l.clear();
    }
    void setSize(double size, double fs, int instance)
    {
        for (int i = 0; i < diffuserStages; ++i)
            length[i] = std::clamp(static_cast<int>(diffuserMs[i] * (0.2 + 1.8 * size) * (1.0 + 0.071 * instance) * 1e-3 * fs), 2,
                                   lines[i].size - 2);
    }
    float process(float x, float g)
    {
        for (int i = 0; i < diffuserStages; ++i)
        {
            const float d = lines[i].at(length[i]);
            const float v = x + g * d;
            lines[i].write(v);
            x = d - g * v;
        }
        return x;
    }
};

// Lower sample rate (hold) and fewer bits.
struct LoFi
{
    double acc = 0.0;
    float held = 0.0f;

    float process(float x, double hold, float levels)
    {
        acc += 1.0;
        if (acc >= hold)
        {
            acc -= hold;
            held = std::round(x * levels) / levels;
        }
        return held;
    }
};

// The saturation and limiter types. k: how hard it is driven (the output is divided by k again).
struct Saturator
{
    float env = 0.0f, lp = 0.0f, dcX = 0.0f, dcY = 0.0f, hp = 0.0f;

    struct Coefficients
    {
        float fastAttack, fastRelease, pumpRelease, limitRelease, softAttack, softRelease, tapeLp, brightHp;
    };

    void clear() { env = lp = dcX = dcY = hp = 0.0f; }

    void follow(float level, float attack, float release)
    {
        env += (level - env) * (level > env ? attack : release);
    }

    float warmShape(float u)
    {
        const float s = fastTanh(u + 0.25f) - 0.2449f;   // tanh(0.25): even harmonics, then the offset is removed
        const float y = s - dcX + 0.995f * dcY;
        dcX = s;
        dcY = y;
        return y;
    }

    float softLimit(float u, const Coefficients& c)
    {
        follow(std::abs(u), c.softAttack, c.softRelease);
        return fastTanh(u / (1.0f + std::max(0.0f, env - 0.5f) * 1.5f));
    }

    float process(float x, int type, float k, const Coefficients& c)
    {
        const float u = k * x;
        float y = u;
        switch (type)
        {
            case DelayParams::clean:
            {
                const float a = std::abs(u);
                y = a < 0.8f ? u : std::copysign(0.8f + 0.2f * fastTanh((a - 0.8f) / 0.2f), u);
                break;
            }
            case DelayParams::tapeSat:   // loud highs get softer: the low-pass closes with the level
                follow(std::abs(u), c.fastAttack, c.fastRelease);
                lp += (fastTanh(u) - lp) * c.tapeLp / (1.0f + 3.0f * env);
                y = lp;
                break;
            case DelayParams::warm:
                y = warmShape(u);
                break;
            case DelayParams::pump:
                follow(std::abs(u), c.fastAttack, c.pumpRelease);
                y = fastTanh(env > 0.5f ? u * 0.5f / env : u);
                break;
            case DelayParams::dirt:
                y = 0.75f * fastTanh(2.0f * u) + 0.25f * std::clamp(u, -1.0f, 1.0f);
                break;
            case DelayParams::hardLimit:
                env = std::max(std::abs(u), env * c.limitRelease);
                y = std::clamp(env > 0.9f ? u * 0.9f / env : u, -1.0f, 1.0f);
                break;
            case DelayParams::softLimit:
                y = softLimit(u, c);
                break;
            case DelayParams::warmLimit:
                y = warmShape(softLimit(u, c) * 1.2f);
                break;
            case DelayParams::brightLimit:
            {
                const float s = softLimit(u, c);
                hp += (s - hp) * c.brightHp;   // hp holds the low part
                y = s + 0.3f * (s - hp);
                break;
            }
            default:
                break;
        }
        return y / k;
    }
};

// A saturation that can run oversampled.
struct SatStage
{
    Saturator sat;
    detail::Oversampler os;
    void clear()
    {
        sat.clear();
        os.clear();
    }
};

// One filter's coefficients for one side.
struct FilterCoefficients
{
    enum Kind { off = 0, lowPass, highPass, bandPass, equalizer };
    int kind = off;
    int stages = 0;   // 0: a one-pole (6 dB/oct)
    int style = DelayFilter::clean;
    float a1[4] {}, a2[4] {}, a3[4] {}, k[4] {};
    float onePole = 0.0f;
    detail::Biquad eq;
};

struct FilterState
{
    float ic1[4] {}, ic2[4] {};
    float s = 0.0f;
    detail::Biquad eq;

    void clear()
    {
        std::fill(std::begin(ic1), std::end(ic1), 0.0f);
        std::fill(std::begin(ic2), std::end(ic2), 0.0f);
        s = 0.0f;
        eq.clear();
    }

    static float saturate(float v, int style)
    {
        switch (style)
        {
            case DelayFilter::smooth: return 4.0f * fastTanh(v * 0.25f);
            case DelayFilter::warm: return 2.0f * fastTanh(v * 0.5f + 0.02f) - 0.04f;
            case DelayFilter::raw: return fastTanh(v);
            case DelayFilter::crunch: return std::clamp(1.4f * fastTanh(1.2f * v), -0.9f, 0.9f);
            default: return v;
        }
    }

    // A state-variable filter stage (topology-preserving, A. Zavalishin); the band state saturates by style.
    void stage(int i, float x, const FilterCoefficients& c, float& lp, float& bp, float& hp)
    {
        const float v3 = x - ic2[i];
        const float v1 = c.a1[i] * ic1[i] + c.a2[i] * v3;
        const float v2 = ic2[i] + c.a2[i] * ic1[i] + c.a3[i] * v3;
        ic1[i] = saturate(2.0f * v1 - ic1[i], c.style);
        ic2[i] = 2.0f * v2 - ic2[i];
        lp = v2;
        bp = v1;
        hp = x - c.k[i] * v1 - v2;
    }

    float process(float x, const FilterCoefficients& c)
    {
        float lp = 0.0f, bp = 0.0f, hp = 0.0f;
        switch (c.kind)
        {
            case FilterCoefficients::lowPass:
            case FilterCoefficients::highPass:
                if (c.stages == 0)
                {
                    const float v = (x - s) * c.onePole;
                    const float low = v + s;
                    s = low + v;
                    return c.kind == FilterCoefficients::lowPass ? low : x - low;
                }
                for (int i = 0; i < c.stages; ++i)
                {
                    stage(i, x, c, lp, bp, hp);
                    x = c.kind == FilterCoefficients::lowPass ? lp : hp;
                }
                return x;
            case FilterCoefficients::bandPass:
                for (int i = 0; i < c.stages; ++i)
                {
                    stage(i, x, c, lp, bp, hp);
                    x = c.k[i] * bp;
                }
                return x;
            case FilterCoefficients::equalizer:
                return eq.process(x);
            default:
                return x;
        }
    }
};

void designFilter(FilterCoefficients& c, const DelayFilter& f, double fs, int side, bool calm)
{
    c.kind = FilterCoefficients::off;
    if (! f.enabled)
        return;
    const double freq = std::clamp(f.freq * std::pow(2.0, 2.0 * f.pan * (side == 0 ? -1.0 : 1.0)), 10.0, 0.49 * fs);
    const double q = std::clamp(static_cast<double>(f.q), 0.1, 20.0);
    c.style = f.style;
    if (f.shape >= DelayFilter::bell)
    {
        const int type = f.shape == DelayFilter::bell ? detail::Biquad::peak
                         : f.shape == DelayFilter::lowShelf ? detail::Biquad::lowShelf
                         : f.shape == DelayFilter::highShelf ? detail::Biquad::highShelf
                                                             : detail::Biquad::notch;
        c.eq.design(type, freq, f.gainDb, f.shape == DelayFilter::lowShelf || f.shape == DelayFilter::highShelf ? 0.7071 : q, fs);
        c.kind = FilterCoefficients::equalizer;
        return;
    }
    const double g = std::tan(pi * freq / fs);
    c.kind = f.shape == DelayFilter::lowPass ? FilterCoefficients::lowPass
             : f.shape == DelayFilter::highPass ? FilterCoefficients::highPass
                                                : FilterCoefficients::bandPass;
    if (c.kind != FilterCoefficients::bandPass && f.slope <= 6)
    {
        c.stages = 0;
        c.onePole = static_cast<float>(g / (1.0 + g));
        return;
    }
    c.stages = std::clamp(f.slope / 12, 1, 4);
    if (c.stages == 3)
        c.stages = 2;
    // raw and crunchy styles can ring forever at high Q (they self-oscillate), unless they are calmed
    const double push = calm ? 0.0 : f.style == DelayFilter::raw ? 0.03 : f.style == DelayFilter::crunch ? 0.05 : 0.0;
    for (int i = 0; i < c.stages; ++i)
    {
        double stageQ = q;
        if (c.kind != FilterCoefficients::bandPass && c.stages > 1)
        {
            const double base = c.stages == 2 ? butter24[i] : butter48[i];
            stageQ = i == c.stages - 1 ? base * q / 0.7071 : base;
        }
        double k = 1.0 / stageQ;
        if (i == c.stages - 1 && q > 8.0)
            k -= push * (q - 8.0) / 12.0;
        const double a1 = 1.0 / (1.0 + g * (g + k));
        c.k[i] = static_cast<float>(k);
        c.a1[i] = static_cast<float>(a1);
        c.a2[i] = static_cast<float>(g * a1);
        c.a3[i] = static_cast<float>(g * g * a1);
    }
}

// The six filters for one side, by the routing.
float processBank(FilterState* states, const FilterCoefficients* coeffs, float x, int routing, int side)
{
    if (routing == DelayParams::parallel)
    {
        float sum = 0.0f;
        int n = 0;
        for (int i = 0; i < filterCount; ++i)
            if (coeffs[i].kind != FilterCoefficients::off)
            {
                sum += states[i].process(x, coeffs[i]);
                ++n;
            }
        return n == 0 ? x : sum / static_cast<float>(n);
    }
    for (int i = 0; i < filterCount; ++i)
        if (coeffs[i].kind != FilterCoefficients::off && (routing != DelayParams::perChannel || i % 2 == side))
            x = states[i].process(x, coeffs[i]);
    return x;
}

// Wobble: a slow pitch movement of a read position, -1 ... 1.
struct Wobble
{
    double phase = 0.0;
    float value = 0.0f, from = 0.0f, to = 0.0f;
    uint32_t seed = 1;

    float next(double phaseValue, bool wrapped, int shape, float slew)
    {
        if (wrapped)
        {
            from = to;
            to = randomBipolar(seed);
        }
        float v = 0.0f;
        switch (shape)
        {
            case DelayParams::triangle: v = 1.0f - 4.0f * static_cast<float>(std::abs(phaseValue - 0.5)); break;
            case DelayParams::sine: v = static_cast<float>(std::sin(2.0 * pi * phaseValue)); break;
            case DelayParams::square: v = phaseValue < 0.5 ? 1.0f : -1.0f; break;
            case DelayParams::randomWalk: v = from + (to - from) * static_cast<float>(0.5 - 0.5 * std::cos(pi * phaseValue)); break;
            default: v = to; break;
        }
        const bool stepped = shape == DelayParams::square || shape == DelayParams::randomStep;
        value += (v - value) * (stepped ? slew : 1.0f);
        return value;
    }
};

// Flutter: the fast movement of a tape machine. Two turning parts (about 5 and 9 times a second, never quite even)
// and a random part, together of size 1 on average.
struct Flutter
{
    float a = 0.0f, b = 0.0f;
    float turn[2] = { 0.0f, 0.0f };   // 0 ... 1
    uint32_t seed = 7;

    static float wave(float t)   // a sine from two parabolas
    {
        const float x = 2.0f * t - 1.0f;
        return 4.0f * x * (1.0f - std::abs(x));
    }

    // c: of the random part's two low-passes (10 Hz); level: makes that part's size 1; step: 1 / sample rate
    float next(float c, float level, float step)
    {
        a += (randomBipolar(seed) - a) * c;
        b += (a - b) * c;
        const float random = level * b;
        turn[0] += 5.3f * step * (1.0f - 0.07f * random);
        turn[1] += 9.1f * step * (1.0f + 0.05f * random);
        for (auto& t : turn)
            t -= std::floor(t);
        return 0.75f * random + 0.65f * (wave(turn[0]) + wave(turn[1]));
    }
};

// Everything one repeat goes through between two tape segments.
struct Pass
{
    Diffuser diffuser;
    detail::Biquad tone[3], lowCut, highCut;
    FilterState filters[filterCount];
    Shifter shifter;
    LoFi lofi;
    SatStage sat;
    uint32_t seed = 12345;
    float hiss = 0.0f;

    void clear()
    {
        diffuser.clear();
        for (auto& t : tone)
            t.clear();
        lowCut.clear();
        highCut.clear();
        for (auto& f : filters)
            f.clear();
        shifter.clear();
        lofi = {};
        sat.clear();
        hiss = 0.0f;
    }
};

struct Smooth
{
    float value = 0.0f, target = 0.0f;
    void step(float c) { value += (target - value) * c; }
    void snap() { value = target; }
};

// The levels from smoothing helpers are kept in one place so they can all be snapped together.
struct Segment
{
    Tape tape;
    double len = 2.0, next = 2.0, target = 2.0, fade = 1.0;   // read position in samples; fade < 1: crossfading to next
    bool active = true;
    Pass pass;
    Wobble wobble;
    Flutter flutter;
    double reversePhase[tapCount + 1] {};
    double primeRatio[tapCount] {};   // Prime Numbers: a tap's position, nudged to a prime number of samples

    // the tape read at a position, through a running crossfade
    float read(double extra) const
    {
        const float a = tape.read(len + extra);
        if (fade >= 1.0)
            return a;
        return a + static_cast<float>(fade) * (tape.read(next + extra) - a);
    }
    float readScaled(double scale, double extra) const
    {
        const float a = tape.read(len * scale + extra);
        if (fade >= 1.0)
            return a;
        return a + static_cast<float>(fade) * (tape.read(next * scale + extra) - a);
    }
};

const DelayStyle styles[DelayEngine::styleCount] = {
    // name, description, saturation, loop sat, out sat, low cut, high cut, tone low / mid / high (freq, gain, decay, q),
    // wobble depth, rate, shape, spread, loop, out, flutter, diffusion, size, post, noise, lofi
    { "Clean Digital", "Clean, clear repeats that sound like the input.", DelayParams::clean, 0.0f, 0.0f, 20.0f, 20000.0f,
      { 200, 0, 0, 0.7071f }, { 1000, 0, 0, 0.7f }, { 5000, 0, 0, 0.7071f }, 0.0f, 1.0f, DelayParams::sine, 0.0f, true, false, 0.0f, 0.0f, 0.5f, false, 0.0f, 0.0f },
    { "Master Tape", "High-end tape at full speed: smooth, a little compression, saturates nicely.", DelayParams::tapeSat, 0.25f, 0.1f, 30.0f, 16000.0f,
      { 120, 0.5f, 0, 0.7071f }, { 1000, 0, 0, 0.7f }, { 8000, 0, -0.4f, 0.7071f }, 0.05f, 0.6f, DelayParams::randomWalk, -0.3f, true, false, 0.1f, 0.0f, 0.5f, false, 0.04f, 0.0f },
    { "Studio Tape", "Tracking tape at half speed: softer highs that darken with every repeat.", DelayParams::tapeSat, 0.35f, 0.15f, 40.0f, 12000.0f,
      { 120, 1.0f, 0, 0.7071f }, { 1000, 0, 0, 0.7f }, { 6000, 0, -1.0f, 0.7071f }, 0.08f, 0.6f, DelayParams::randomWalk, -0.3f, true, false, 0.15f, 0.0f, 0.5f, false, 0.07f, 0.0f },
    { "Tape Echo", "A solid-state tape echo box: present mids, gentle wow and flutter.", DelayParams::tapeSat, 0.45f, 0.1f, 80.0f, 7000.0f,
      { 150, 0, 0, 0.7071f }, { 1500, 2.0f, 0, 0.8f }, { 5000, 0, -1.5f, 0.7071f }, 0.15f, 0.9f, DelayParams::randomWalk, -0.4f, true, false, 0.3f, 0.0f, 0.5f, false, 0.12f, 0.0f },
    { "Space Tape", "A multi-head tape echo: warm and gritty, dub-friendly, howls at high feedback.", DelayParams::warm, 0.5f, 0.1f, 100.0f, 5000.0f,
      { 150, 0, -1.0f, 0.7071f }, { 1200, 3.0f, 0, 0.8f }, { 4000, 0, -2.0f, 0.7071f }, 0.2f, 0.7f, DelayParams::randomWalk, -0.4f, true, false, 0.35f, 0.0f, 0.5f, false, 0.18f, 0.0f },
    { "Modern Tape", "A modern tape echo: lots of high mids and grit.", DelayParams::tapeSat, 0.6f, 0.2f, 120.0f, 9000.0f,
      { 150, 0, 0, 0.7071f }, { 2500, 4.0f, 0, 0.9f }, { 6000, 0, -1.0f, 0.7071f }, 0.1f, 0.8f, DelayParams::randomWalk, -0.3f, true, false, 0.2f, 0.0f, 0.5f, false, 0.08f, 0.0f },
    { "Worn Cassette", "Cheap tape stock: bright, very compressed, wobbly.", DelayParams::softLimit, 0.6f, 0.2f, 150.0f, 8000.0f,
      { 150, 0, 0, 0.7071f }, { 1000, 0, 0, 0.7f }, { 5000, 2.0f, -1.0f, 0.7071f }, 0.35f, 0.5f, DelayParams::randomWalk, -0.6f, true, false, 0.5f, 0.0f, 0.5f, false, 0.3f, 0.0f },
    { "Bucket Brigade", "The classic analog guitar pedal: warm, resonant, punchy but clean.", DelayParams::warm, 0.3f, 0.05f, 60.0f, 3500.0f,
      { 150, 0, 0, 0.7071f }, { 800, 2.0f, 0, 0.8f }, { 3000, 0, -1.5f, 0.7071f }, 0.05f, 0.5f, DelayParams::sine, 0.0f, true, false, 0.0f, 0.0f, 0.5f, false, 0.1f, 0.0f },
    { "Chorus Echo", "A low-bandwidth analog echo with chorus on the repeats.", DelayParams::warm, 0.3f, 0.05f, 80.0f, 3000.0f,
      { 150, 0, 0, 0.7071f }, { 900, 1.0f, 0, 0.8f }, { 3000, 0, -1.0f, 0.7071f }, 0.35f, 1.2f, DelayParams::sine, 0.6f, true, true, 0.05f, 0.0f, 0.5f, false, 0.08f, 0.0f },
    { "Oil Can", "An oil-can echo: dark, warbling and wavering.", DelayParams::warm, 0.4f, 0.1f, 200.0f, 2500.0f,
      { 200, 0, 0, 0.7071f }, { 900, 4.0f, 0, 1.0f }, { 2500, 0, -1.5f, 0.7071f }, 0.45f, 3.5f, DelayParams::randomWalk, -0.5f, true, false, 0.4f, 0.3f, 0.2f, false, 0.12f, 0.0f },
    { "Drum Echo", "A magnetic drum echo: warbly and compressed, great for guitar and keys.", DelayParams::softLimit, 0.5f, 0.1f, 100.0f, 4500.0f,
      { 150, 1.0f, 0, 0.7071f }, { 1100, 1.5f, 0, 0.8f }, { 4000, 0, -1.0f, 0.7071f }, 0.25f, 0.8f, DelayParams::randomWalk, -0.5f, true, false, 0.25f, 0.15f, 0.4f, false, 0.1f, 0.0f },
    { "Rack Analog", "A 70s/80s rack analog delay: warm and lightly distorted.", DelayParams::warm, 0.35f, 0.1f, 50.0f, 6000.0f,
      { 150, 0, 0, 0.7071f }, { 1000, 0, 0, 0.7f }, { 5000, 0, -1.0f, 0.7071f }, 0.03f, 0.4f, DelayParams::sine, 0.0f, true, false, 0.0f, 0.0f, 0.5f, false, 0.06f, 0.0f },
    { "80s Digital", "An early studio digital delay: compressed, limited bandwidth, warm and full.", DelayParams::softLimit, 0.4f, 0.15f, 30.0f, 9000.0f,
      { 150, 0, 0, 0.7071f }, { 1000, 0, 0, 0.7f }, { 6000, 2.0f, -0.5f, 0.7071f }, 0.0f, 1.0f, DelayParams::sine, 0.0f, true, false, 0.0f, 0.0f, 0.5f, false, 0.02f, 0.1f },
    { "Digital Chorus", "The 80s chorus: present and clear, a little grainy.", DelayParams::clean, 0.1f, 0.0f, 40.0f, 12000.0f,
      { 150, 0, 0, 0.7071f }, { 1000, 0, 0, 0.7f }, { 6000, 0, 0, 0.7071f }, 0.35f, 0.9f, DelayParams::triangle, 1.0f, false, true, 0.0f, 0.0f, 0.5f, false, 0.0f, 0.15f },
    { "Analog Chorus", "A warm all-round chorus.", DelayParams::warm, 0.15f, 0.0f, 40.0f, 8000.0f,
      { 150, 0, 0, 0.7071f }, { 1000, 0, 0, 0.7f }, { 5000, 0, 0, 0.7071f }, 0.4f, 0.7f, DelayParams::sine, 1.0f, false, true, 0.0f, 0.0f, 0.5f, false, 0.03f, 0.0f },
    { "Ensemble", "A rich, slow, very wide chorus ensemble, lovely on guitar.", DelayParams::warm, 0.1f, 0.0f, 40.0f, 9000.0f,
      { 150, 0, 0, 0.7071f }, { 1000, 0, 0, 0.7f }, { 5000, 0, 0, 0.7071f }, 0.5f, 0.5f, DelayParams::sine, -0.8f, false, true, 0.15f, 0.0f, 0.5f, false, 0.02f, 0.0f },
    { "Vibrato", "True pitch vibrato on the echoes.", DelayParams::clean, 0.0f, 0.0f, 20.0f, 20000.0f,
      { 150, 0, 0, 0.7071f }, { 1000, 0, 0, 0.7f }, { 5000, 0, 0, 0.7071f }, 0.45f, 5.0f, DelayParams::sine, 0.0f, false, true, 0.0f, 0.0f, 0.5f, false, 0.0f, 0.0f },
    { "Saturated", "Strong tape distortion.", DelayParams::tapeSat, 0.85f, 0.3f, 40.0f, 14000.0f,
      { 150, 0, 0, 0.7071f }, { 1000, 0, 0, 0.7f }, { 5000, 0, -0.5f, 0.7071f }, 0.05f, 0.6f, DelayParams::randomWalk, 0.0f, true, false, 0.1f, 0.0f, 0.5f, false, 0.05f, 0.0f },
    { "Fat", "Very warm, distorted echoes: a thick bed around the guitar.", DelayParams::warm, 0.75f, 0.25f, 30.0f, 6000.0f,
      { 150, 4.0f, 0, 0.7071f }, { 1200, -2.0f, 0, 0.7f }, { 4000, 0, -1.0f, 0.7071f }, 0.05f, 0.5f, DelayParams::randomWalk, 0.0f, true, false, 0.05f, 0.0f, 0.5f, false, 0.05f, 0.0f },
    { "Telephone", "A narrow telephone band.", DelayParams::dirt, 0.4f, 0.2f, 400.0f, 3400.0f,
      { 150, 0, 0, 0.7071f }, { 1500, 6.0f, 0, 1.2f }, { 5000, 0, 0, 0.7071f }, 0.0f, 1.0f, DelayParams::sine, 0.0f, true, false, 0.0f, 0.0f, 0.5f, false, 0.05f, 0.1f },
    { "AM Radio", "The squashed, medium band of AM radio.", DelayParams::hardLimit, 0.6f, 0.3f, 150.0f, 5000.0f,
      { 150, 0, 0, 0.7071f }, { 1500, 2.0f, 0, 0.8f }, { 5000, 0, 0, 0.7071f }, 0.0f, 1.0f, DelayParams::sine, 0.0f, true, false, 0.0f, 0.0f, 0.5f, false, 0.15f, 0.0f },
    { "Morning DJ", "Ultra-compressed and loud.", DelayParams::pump, 0.7f, 0.4f, 60.0f, 12000.0f,
      { 120, 3.0f, 0, 0.7071f }, { 1000, 0, 0, 0.7f }, { 7000, 3.0f, 0, 0.7071f }, 0.0f, 1.0f, DelayParams::sine, 0.0f, true, false, 0.0f, 0.0f, 0.5f, false, 0.0f, 0.0f },
    { "Shortwave", "A far-away radio: very narrow, wavering, noisy.", DelayParams::hardLimit, 0.6f, 0.3f, 600.0f, 2400.0f,
      { 150, 0, 0, 0.7071f }, { 1200, 5.0f, 0, 1.0f }, { 5000, 0, 0, 0.7071f }, 0.3f, 6.0f, DelayParams::randomStep, -0.5f, true, false, 0.2f, 0.0f, 0.5f, false, 0.45f, 0.0f },
    { "Transmitter", "A CB radio: distorted and resonant in the mids.", DelayParams::dirt, 0.7f, 0.3f, 300.0f, 4000.0f,
      { 150, 0, 0, 0.7071f }, { 1800, 8.0f, 0, 2.0f }, { 5000, 0, 0, 0.7071f }, 0.0f, 1.0f, DelayParams::sine, 0.0f, true, false, 0.0f, 0.0f, 0.5f, false, 0.2f, 0.0f },
    { "Distressed", "Heavily compressed and distorted echoes.", DelayParams::pump, 0.8f, 0.3f, 80.0f, 10000.0f,
      { 150, 0, 0, 0.7071f }, { 1000, 0, 0, 0.7f }, { 5000, 0, 0, 0.7071f }, 0.05f, 0.5f, DelayParams::randomWalk, 0.0f, true, false, 0.1f, 0.0f, 0.5f, false, 0.05f, 0.0f },
    { "Limited", "A built-in limiter: great with very high feedback.", DelayParams::hardLimit, 0.5f, 0.1f, 30.0f, 16000.0f,
      { 150, 0, 0, 0.7071f }, { 1000, 0, 0, 0.7f }, { 5000, 0, 0, 0.7071f }, 0.0f, 1.0f, DelayParams::sine, 0.0f, true, false, 0.0f, 0.0f, 0.5f, false, 0.0f, 0.0f },
    { "Distorted", "Distortion, and lots of it.", DelayParams::dirt, 0.95f, 0.5f, 60.0f, 9000.0f,
      { 150, 0, 0, 0.7071f }, { 1000, 2.0f, 0, 0.7f }, { 5000, 0, 0, 0.7071f }, 0.0f, 1.0f, DelayParams::sine, 0.0f, true, false, 0.0f, 0.0f, 0.5f, false, 0.05f, 0.0f },
    { "Squashed Bands", "An odd multi-band squash: scooped mids, effect-laden.", DelayParams::pump, 0.8f, 0.2f, 40.0f, 14000.0f,
      { 150, -2.0f, 0, 0.7071f }, { 900, -3.0f, 0, 0.7f }, { 6000, 3.0f, 0, 0.7071f }, 0.05f, 0.5f, DelayParams::randomWalk, 0.0f, true, false, 0.0f, 0.0f, 0.5f, false, 0.02f, 0.0f },
    { "Ambient", "Distortion and diffusion together: for long feedback and solo lines.", DelayParams::tapeSat, 0.5f, 0.1f, 60.0f, 9000.0f,
      { 150, 0, 0, 0.7071f }, { 1000, 0, 0, 0.7f }, { 5000, 0, -0.5f, 0.7071f }, 0.1f, 0.4f, DelayParams::randomWalk, -0.4f, true, false, 0.1f, 0.6f, 0.7f, false, 0.05f, 0.0f },
    { "Diffused", "Every repeat blurs more: reverb-like echoes.", DelayParams::clean, 0.1f, 0.0f, 40.0f, 14000.0f,
      { 150, 0, 0, 0.7071f }, { 1000, 0, 0, 0.7f }, { 5000, 0, -0.3f, 0.7071f }, 0.03f, 0.4f, DelayParams::sine, -0.5f, true, false, 0.0f, 0.8f, 0.6f, false, 0.0f, 0.0f },
    { "Splattered", "Highly reflective: short, bright, dense smears.", DelayParams::clean, 0.15f, 0.0f, 40.0f, 18000.0f,
      { 150, 0, 0, 0.7071f }, { 1000, 0, 0, 0.7f }, { 6000, 2.0f, 0, 0.7071f }, 0.0f, 1.0f, DelayParams::sine, 0.0f, true, false, 0.0f, 0.9f, 0.3f, false, 0.0f, 0.0f },
    { "Verbed", "Echoes with a cheap reverb after them.", DelayParams::warm, 0.3f, 0.1f, 60.0f, 9000.0f,
      { 150, 0, 0, 0.7071f }, { 1000, 0, 0, 0.7f }, { 5000, 0, -0.5f, 0.7071f }, 0.05f, 0.5f, DelayParams::sine, 0.0f, true, false, 0.0f, 0.7f, 0.9f, true, 0.0f, 0.0f },
    { "Lo-Fi Digital", "A cheap early digital delay: grainy and aliased.", DelayParams::clean, 0.2f, 0.0f, 80.0f, 10000.0f,
      { 150, 0, 0, 0.7071f }, { 1000, 0, 0, 0.7f }, { 5000, 0, 0, 0.7071f }, 0.0f, 1.0f, DelayParams::sine, 0.0f, true, false, 0.0f, 0.0f, 0.5f, false, 0.03f, 0.5f },
};

double shapeCurve(int shape, double x, int index)
{
    switch (shape)
    {
        case DelayParams::decay: return 1.0 - 0.9 * x;
        case DelayParams::rise: return 0.1 + 0.9 * x;
        case DelayParams::swell: return 0.1 + 0.9 * std::sin(pi * x);
        case DelayParams::dip: return 1.0 - 0.9 * std::sin(pi * x);
        case DelayParams::cluster:   // fixed peaks and valleys, like the non-linear programs of 80s reverbs
        {
            uint32_t s = 0x9e3779b9u * static_cast<uint32_t>(index + 1);
            nextRandom(s);
            return 0.25 + 0.75 * (0.5 + 0.5 * randomBipolar(s)) * (1.0 - 0.5 * x);
        }
        default: return 1.0;
    }
}

double warpPosition(double x, double warp)
{
    const double k = 1.0 + 3.0 * std::abs(warp);
    return warp < 0.0 ? std::pow(x, k) : 1.0 - std::pow(1.0 - x, k);
}
} // namespace

const DelayStyle& DelayEngine::style(int index)
{
    return styles[std::clamp(index, 0, styleCount - 1)];
}

void DelayEngine::applyStyle(DelayParams& p, int index)
{
    const auto& s = style(index);
    p.saturation = s.saturation;
    p.loopSaturation = s.loopSaturation;
    p.outSaturation = s.outSaturation;
    p.lowCutHz = s.lowCutHz;
    p.highCutHz = s.highCutHz;
    p.toneLow = s.toneLow;
    p.toneMid = s.toneMid;
    p.toneHigh = s.toneHigh;
    p.wobbleDepth = s.wobbleDepth;
    p.wobbleRateHz = s.wobbleRateHz;
    p.wobbleShape = s.wobbleShape;
    p.wobbleSpread = s.wobbleSpread;
    p.wobbleLoop = s.wobbleLoop;
    p.wobbleOut = s.wobbleOut;
    p.flutter = s.flutter;
    p.diffusion = s.diffusion;
    p.diffusionSize = s.diffusionSize;
    p.diffusionPost = s.diffusionPost;
    p.noise = s.noise;
    p.lofi = s.lofi;
}

std::array<double, DelayParams::maxTaps> DelayEngine::warpedPositions(const DelayParams& p)
{
    std::array<double, DelayParams::maxTaps> out {};
    for (int k = 0; k < tapCount; ++k)
        out[static_cast<size_t>(k)] = warpPosition(std::clamp(static_cast<double>(p.taps[static_cast<size_t>(k)].position), 0.0, 1.0), p.warp);
    return out;
}

std::array<double, DelayParams::maxTaps> DelayEngine::shapedGains(const DelayParams& p)
{
    const auto pos = warpedPositions(p);
    // order of the enabled taps in time, for the accent in Rhythm mode
    std::array<int, tapCount> order {};
    int n = 0;
    for (int k = 0; k < tapCount; ++k)
        if (p.taps[static_cast<size_t>(k)].enabled)
            order[static_cast<size_t>(n++)] = k;
    std::sort(order.begin(), order.begin() + n, [&pos](int a, int b) { return pos[static_cast<size_t>(a)] < pos[static_cast<size_t>(b)]; });

    std::array<double, DelayParams::maxTaps> out {};
    out.fill(1.0);
    for (int i = 0; i < n; ++i)
    {
        const int k = order[static_cast<size_t>(i)];
        double g = 1.0 - p.shapeAmount + p.shapeAmount * shapeCurve(p.tapShape, pos[static_cast<size_t>(k)], k);
        if (p.mode == DelayParams::rhythm)   // the first, third ... tap (or the second, fourth ...) is louder
        {
            const bool first = i % 2 == 0;
            if (p.accent > 0.0f && ! first)
                g *= 1.0 - 0.9 * p.accent;
            if (p.accent < 0.0f && first)
                g *= 1.0 + 0.9 * p.accent;
        }
        out[static_cast<size_t>(k)] = g;
    }
    return out;
}

double DelayEngine::filterResponseDb(const DelayParams& p, double freq, double fs, int side)
{
    using C = std::complex<double>;
    C sum = 0.0, product = 1.0;
    int n = 0;
    for (int i = 0; i < filterCount; ++i)
    {
        const auto& f = p.filters[static_cast<size_t>(i)];
        if (! f.enabled || (p.routing == DelayParams::perChannel && i % 2 != side))
            continue;
        const double fc = std::clamp(f.freq * std::pow(2.0, 2.0 * f.pan * (side == 0 ? -1.0 : 1.0)), 10.0, 0.49 * fs);
        C h = 1.0;
        if (f.shape >= DelayFilter::bell)
        {
            FilterCoefficients c;
            designFilter(c, f, fs, side, true);
            const double w = 2.0 * pi * freq / fs;
            const C z1 = std::polar(1.0, -w), z2 = std::polar(1.0, -2.0 * w);
            h = (c.eq.b0 + c.eq.b1 * z1 + c.eq.b2 * z2) / (1.0 + c.eq.a1 * z1 + c.eq.a2 * z2);
        }
        else
        {
            // the filters are bilinear with a prewarped cutoff, so the digital response is the analog one here
            const C s(0.0, std::tan(pi * std::min(freq, 0.499 * fs) / fs) / std::tan(pi * fc / fs));
            FilterCoefficients c;
            designFilter(c, f, fs, side, true);
            if (c.stages == 0)
                h = f.shape == DelayFilter::lowPass ? 1.0 / (s + 1.0) : s / (s + 1.0);
            else
                for (int st = 0; st < c.stages; ++st)
                {
                    const double k = c.k[st];
                    const C den = s * s + k * s + 1.0;
                    h *= f.shape == DelayFilter::lowPass ? 1.0 / den : f.shape == DelayFilter::highPass ? s * s / den : k * s / den;
                }
        }
        sum += h;
        product *= h;
        ++n;
    }
    const C total = n == 0 ? C(1.0) : p.routing == DelayParams::parallel ? sum / static_cast<double>(n) : product;
    return 20.0 * std::log10(std::max(std::abs(total), 1e-9));
}

struct DelayEngine::Impl
{
    double fs = 48000.0;
    bool prepared = false;
    bool snap = true;   // the next setParams jumps to its values (after prepare and reset)
    DelayParams p;
    OutputEq outputEq;
    float* wetTap = nullptr;   // the echoes alone, for the Output EQ's view

    Segment seg[2][2];   // [side][A, B]
    Pass inPass[2];      // the input on its way to A: the first echo goes through the loop chain once (not the tone decay)
    // the output chain
    Diffuser postDiffuser[2];
    Shifter postShifter[2];
    SatStage outSat[2];
    Wobble outWobble[2];
    detail::Biquad toneIn[2][3];

    // designs, copied into every instance when they change
    detail::Biquad toneGainDesign[3], toneDecayDesign[3], lowCutDesign, highCutDesign;
    FilterCoefficients filterDesign[2][filterCount];
    bool toneGainOn = false, toneDecayOn = false, lowCutOn = false, highCutOn = false, filtersOn = false, calm = false;
    Saturator::Coefficients satCoef {}, satCoefFast[4] {};   // at the normal rate; at 1, 2, 4 and 8 x
    double osDelay = 0.0;   // what the oversampled saturation adds to every pass, in samples

    // values the loop reads every sample
    Smooth loopK, outK;   // how hard the saturations are driven: they glide, or moving Drive clicks
    Smooth outAmount;     // 0 ... 1: the output saturation fades in when it leaves 0 %
    float diffusionGain = 0.0f;
    double shiftRatio[2] { 1.0, 1.0 }, shiftDelay = 0.0;
    bool shiftLoop = false, shiftPost = false;
    double lofiHold = 1.0;
    float lofiLevels = 32768.0f;
    float hissLevel = 0.0f;
    double wobbleInc[6] {};
    double masterPhase = 0.0;
    Smooth wobbleDepth, flutterDepth;   // they glide: a step in them is a step on the tape
    float wobbleSlew = 1.0f, flutterCoef = 0.0f, flutterLevel = 1.0f;
    double feelSamples = 0.0;
    double glideCoef = 1.0;
    float duckAttack = 0.0f, duckRelease = 0.0f, dynAttack = 0.0f, dynRelease = 0.0f;
    float smoothCoef = 0.01f;

    // smoothed gains
    Smooth inGain[2], outGain[2], dryGain, wetGain, width, balanceL, balanceR, matrix[2][2], segGain[2], frozen, feed;
    Smooth mainGain, mainPan, tapGain[tapCount], tapPan[tapCount];
    double tapPosition[tapCount] {};
    bool tapOn[tapCount] {};
    bool anyTap = false;

    float duckEnv = 0.0f, dynEnv = 0.0f;
    int64_t primeIn[4] = { -1, -1, -1, -1 }, primeOut[4] = {};
    int64_t tapPrimeIn[2][2][tapCount] {}, tapPrimeOut[2][2][tapCount] {};
    int silentSamples = 0;
    Levels levels;

    void allocate()
    {
        outputEq.prepare(fs);
        const int tapeSize = static_cast<int>(tapeSeconds * fs) + 16;
        for (int c = 0; c < 2; ++c)
            for (int s = 0; s < 2; ++s)
            {
                auto& g = seg[c][s];
                g.tape.allocate(tapeSize);
                g.pass.diffuser.allocate(fs);
                g.pass.shifter.allocate(fs, 2.0);
                g.pass.seed = 12345u + 977u * static_cast<uint32_t>(2 * c + s);
                g.wobble.seed = 101u + 7919u * static_cast<uint32_t>(2 * c + s);
                g.flutter.seed = 31u + 104729u * static_cast<uint32_t>(2 * c + s);
            }
        for (int c = 0; c < 2; ++c)
        {
            inPass[c].diffuser.allocate(fs);
            inPass[c].shifter.allocate(fs, 2.0);
            inPass[c].seed = 777u + 13u * static_cast<uint32_t>(c);
        }
        for (int c = 0; c < 2; ++c)
        {
            postDiffuser[c].allocate(fs);
            postShifter[c].allocate(fs, 2.0);
            outWobble[c].seed = 555u + 31u * static_cast<uint32_t>(c);
        }
        smoothCoef = static_cast<float>(1.0 - std::exp(-1.0 / (smoothMs * 1e-3 * fs)));
        auto coef = [this](double ms) { return static_cast<float>(1.0 - std::exp(-1.0 / (ms * 1e-3 * fs))); };
        satCoef.fastAttack = coef(1.0);
        satCoef.fastRelease = coef(50.0);
        satCoef.pumpRelease = coef(250.0);
        satCoef.limitRelease = static_cast<float>(std::exp(-1.0 / (0.08 * fs)));
        satCoef.softAttack = coef(5.0);
        satCoef.softRelease = coef(200.0);
        satCoef.tapeLp = static_cast<float>(1.0 - std::exp(-2.0 * pi * 16000.0 / fs));
        satCoef.brightHp = static_cast<float>(1.0 - std::exp(-2.0 * pi * 4000.0 / fs));
        for (int i = 0; i < 4; ++i)   // the same time constants at the oversampled rates
        {
            const double rate = fs * (1 << i);
            auto c = [rate](double ms) { return static_cast<float>(1.0 - std::exp(-1.0 / (ms * 1e-3 * rate))); };
            satCoefFast[i] = { c(1.0), c(50.0), c(250.0), static_cast<float>(std::exp(-1.0 / (0.08 * rate))), c(5.0), c(200.0),
                               static_cast<float>(1.0 - std::exp(-2.0 * pi * 16000.0 / rate)),
                               static_cast<float>(1.0 - std::exp(-2.0 * pi * 4000.0 / rate)) };
        }
        duckAttack = coef(5.0);
        dynAttack = coef(2.0);
        dynRelease = coef(120.0);
        const double fc = 1.0 - std::exp(-2.0 * pi * 10.0 / fs), pole = (1.0 - fc) * (1.0 - fc);
        flutterCoef = static_cast<float>(fc);
        // white noise from -1 to 1 has a size of 1 / sqrt(3); this is what the two low-passes leave of it, turned round
        flutterLevel = static_cast<float>(std::sqrt(3.0 * std::pow(1.0 - pole, 3.0) / (std::pow(fc, 4.0) * (1.0 + pole))));
        wobbleSlew = coef(3.0);
    }

    void clear()
    {
        outputEq.reset();
        for (auto& side : seg)
            for (auto& g : side)
            {
                g.tape.clear();
                g.pass.clear();
                g.fade = 1.0;
                std::fill(std::begin(g.reversePhase), std::end(g.reversePhase), 0.0);
                g.wobble.value = 0.0f;
                g.flutter.a = g.flutter.b = 0.0f;
                g.flutter.turn[0] = 0.13f * static_cast<float>(g.flutter.seed % 7);
                g.flutter.turn[1] = 0.11f * static_cast<float>(g.flutter.seed % 9);
            }
        for (int c = 0; c < 2; ++c)
        {
            inPass[c].clear();
            postDiffuser[c].clear();
            postShifter[c].clear();
            outSat[c].clear();
            for (auto& t : toneIn[c])
                t.clear();
        }
        duckEnv = dynEnv = 0.0f;
        silentSamples = 0;
        masterPhase = 0.0;
    }

    // Read positions in samples for every segment (before wobble), after mode, groove, offset and prime numbers.
    void segmentTargets(double out[2][2])
    {
        const double t1 = std::clamp(static_cast<double>(p.timeMs), 1.0, static_cast<double>(DelayParams::maxTimeMs));
        const double t2 = std::clamp(static_cast<double>(p.time2Ms), 1.0, static_cast<double>(DelayParams::maxTimeMs));
        const double g = std::clamp(static_cast<double>(p.groove), -1.0, 1.0) / 3.0;   // 1/3: a triplet feel
        double left = t1, right = t1;
        if (p.mode == DelayParams::dual)
            right = t2;
        else if (p.mode != DelayParams::pingPong)
        {
            const double off = std::clamp(static_cast<double>(p.offsetMs), -50.0, 50.0);
            left = t1 + std::max(0.0, -off);
            right = t1 + std::max(0.0, off);
        }
        double ms[2][2] = { { left * (1.0 + g), left * (1.0 - g) }, { right * (1.0 + g), right * (1.0 - g) } };
        if (p.mode == DelayParams::pingPong)   // ping on the start side's A, pong on the other side's B
        {
            const int a = p.startRight ? 1 : 0;
            ms[a][0] = t1 * (1.0 + g);
            ms[1 - a][1] = t2 * (1.0 - g);
            ms[a][1] = ms[a][0];
            ms[1 - a][0] = ms[1 - a][1];
        }
        const double minMs = shiftLoop ? DelayParams::minPitchTimeMs : 0.0;
        for (int c = 0; c < 2; ++c)
            for (int s = 0; s < 2; ++s)
                out[c][s] = std::max({ ms[c][s], minMs, 0.05 }) * 1e-3 * fs;
        if (p.primeNumbers)
        {
            int64_t used[4] = {};
            for (int i = 0; i < 4; ++i)
            {
                double& v = out[i / 2][i % 2];
                const auto whole = std::llround(v);
                if (whole != primeIn[i])   // the search is slow-ish; modulation calls this often
                {
                    primeIn[i] = whole;
                    primeOut[i] = nearestPrime(static_cast<double>(whole));
                }
                int64_t prime = primeOut[i];
                for (bool again = true; again;)
                {
                    again = false;
                    for (int j = 0; j < i; ++j)
                        if (used[j] == prime)
                        {
                            prime = nextPrimeAbove(prime);
                            again = true;
                        }
                }
                used[i] = prime;
                v = static_cast<double>(prime);
            }
        }
    }

    void setParams(const DelayParams& n)
    {
        const bool first = snap;
        const DelayParams old = p;
        p = n;
        outputEq.setBands(p.outputEq);

        // effects that decide how long the loop is
        shiftLoop = std::abs(p.pitch) > 0.005f && ! p.pitchPost;
        shiftPost = std::abs(p.pitch) > 0.005f && p.pitchPost;
        shiftDelay = Shifter::meanDelay(fs, 2.0);
        const int factor = p.oversampling >= 8 ? 8 : p.oversampling >= 4 ? 4 : p.oversampling >= 2 ? 2 : 1;
        osDelay = detail::Oversampler::latency(factor);
        for (auto& side : seg)
            for (auto& g : side)
                g.pass.sat.os.setFactor(factor);
        for (int ch = 0; ch < 2; ++ch)
        {
            inPass[ch].sat.os.setFactor(factor);
            outSat[ch].os.setFactor(factor);
        }
        for (int c = 0; c < 2; ++c)
        {
            const double st = (c == 1 && p.pitchMirror) ? -p.pitch : p.pitch;
            shiftRatio[c] = std::pow(2.0, std::clamp(st, -12.0, 12.0) / 12.0);
        }

        double targets[2][2];
        segmentTargets(targets);
        const bool ping = p.mode == DelayParams::pingPong;
        const int a = p.startRight ? 1 : 0;
        for (int c = 0; c < 2; ++c)
            for (int s = 0; s < 2; ++s)
            {
                auto& g = seg[c][s];
                // the shifter in the loop adds its delay: the read comes earlier by that much
                // the oversampled saturation in front of every segment adds its filter delay too
                g.target = std::max(2.0, targets[c][s] - (shiftLoop ? shiftDelay : 0.0) - osDelay);
                g.active = ! ping || (c == a && s == 0) || (c != a && s == 1);
                if (first)
                {
                    g.len = g.next = g.target;
                    g.fade = 1.0;
                }
                for (int k = 0; k < tapCount; ++k)
                    g.primeRatio[k] = 0.0;
            }
        glideCoef = 1.0 - std::exp(-1.0 / (std::max(1.0, static_cast<double>(p.glideMs)) * 1e-3 * fs));
        feelSamples = std::clamp(static_cast<double>(p.feelMs), -50.0, 50.0) * 1e-3 * fs;

        // taps
        const auto pos = warpedPositions(p);
        const auto shaped = shapedGains(p);
        anyTap = false;
        for (int k = 0; k < tapCount; ++k)
        {
            const auto& t = p.taps[static_cast<size_t>(k)];
            tapOn[k] = t.enabled;
            anyTap = anyTap || t.enabled;
            tapPosition[k] = std::max(pos[static_cast<size_t>(k)], 1e-4);
            tapGain[k].target = t.enabled ? dbToGain(t.levelDb) * static_cast<float>(shaped[static_cast<size_t>(k)]) : 0.0f;
            tapPan[k].target = std::clamp(t.pan, -1.0f, 1.0f);
            if (p.primeNumbers && t.enabled)
                for (int ch = 0; ch < 2; ++ch)
                    for (int s = 0; s < 2; ++s)
                    {
                        auto& g = seg[ch][s];
                        const auto whole = std::max<int64_t>(3, std::llround(tapPosition[k] * g.target));
                        if (whole != tapPrimeIn[ch][s][k])
                        {
                            tapPrimeIn[ch][s][k] = whole;
                            tapPrimeOut[ch][s][k] = nearestPrime(static_cast<double>(whole));
                        }
                        g.primeRatio[k] = static_cast<double>(tapPrimeOut[ch][s][k]) / g.target;
                    }
        }
        mainGain.target = p.mainTap ? dbToGain(p.mainLevelDb) : 0.0f;
        mainPan.target = std::clamp(p.mainPan, -1.0f, 1.0f);

        // accent between the A and B echoes (Rhythm mode accents the taps instead)
        const float acc = p.mode == DelayParams::rhythm ? 0.0f : std::clamp(p.accent, -1.0f, 1.0f);
        segGain[0].target = acc < 0.0f ? 1.0f + 0.9f * acc : 1.0f;
        segGain[1].target = acc > 0.0f ? 1.0f - 0.9f * acc : 1.0f;

        // feedback matrix: [receiving side][sending side]
        const float fb = std::clamp(p.feedback, 0.0f, 1.0f);   // above 100 % the repeats would grow
        const float x = ping ? 1.0f : std::clamp(p.cross, 0.0f, 1.0f);
        const float bal = std::clamp(p.feedbackBalance, -1.0f, 1.0f);
        const float sideGain[2] = { std::min(1.0f, 1.0f - bal), std::min(1.0f, 1.0f + bal) };
        const float sign[2] = { p.invertLeft ? -1.0f : 1.0f, p.invertRight ? -1.0f : 1.0f };
        for (int r = 0; r < 2; ++r)
            for (int s = 0; s < 2; ++s)
                matrix[r][s].target = fb * sideGain[r] * sign[r] * (r == s ? 1.0f - x : x);
        frozen.target = p.freeze ? 1.0f : 0.0f;
        feed.target = p.freeze ? 0.0f : 1.0f;

        // output
        const float mix = std::clamp(p.mix, 0.0f, 1.0f);
        dryGain.target = std::min(1.0f, 2.0f * (1.0f - mix));
        wetGain.target = std::min(1.0f, 2.0f * mix) * dbToGain(p.wetDb);
        width.target = std::clamp(p.width, 0.0f, 2.0f);
        const float b = std::clamp(p.balance, -1.0f, 1.0f);
        balanceL.target = std::min(1.0f, 1.0f - b);
        balanceR.target = std::min(1.0f, 1.0f + b);
        const float inG = dbToGain(p.inputDb), outG = dbToGain(p.outputDb);
        const float ip = std::clamp(p.inputPan, -1.0f, 1.0f), op = std::clamp(p.outputPan, -1.0f, 1.0f);
        inGain[0].target = inG * std::min(1.0f, 1.0f - ip);
        inGain[1].target = inG * std::min(1.0f, 1.0f + ip);
        outGain[0].target = outG * std::min(1.0f, 1.0f - op);
        outGain[1].target = outG * std::min(1.0f, 1.0f + op);

        // tone and character
        const float drive = dbToGain(p.driveDb);
        // at 0 the stage is clean up to about +4 dB and never passes more than +6 dB: high feedback stays bounded
        loopK.target = drive * (0.5f + 3.0f * std::clamp(p.loopSaturation, 0.0f, 1.0f));
        outAmount.target = p.outSaturation > 0.0f ? 1.0f : 0.0f;
        outK.target = drive * (0.5f + 3.0f * std::clamp(p.outSaturation, 0.0f, 1.0f));
        diffusionGain = 0.75f * std::clamp(p.diffusion, 0.0f, 1.0f);
        const double lofi = std::clamp(static_cast<double>(p.lofi), 0.0, 1.0);
        lofiHold = 1.0 + 15.0 * lofi * lofi;
        lofiLevels = static_cast<float>(std::pow(2.0, 15.0 - 11.0 * lofi));
        hissLevel = 0.006f * p.noise * p.noise;
        wobbleDepth.target = static_cast<float>(maxWobbleMs * 1e-3 * fs) * p.wobbleDepth * p.wobbleDepth;
        flutterDepth.target = static_cast<float>(maxFlutterMs * 1e-3 * fs) * p.flutter * p.flutter;
        const double rate = std::clamp(static_cast<double>(p.wobbleRateHz), 0.01, 40.0) / fs;
        for (int i = 0; i < 6; ++i)
            wobbleInc[i] = rate * (1.0 + (p.wobbleSpread < 0.0f ? -p.wobbleSpread * pathRate[i] : 0.0));
        duckRelease = static_cast<float>(1.0 - std::exp(-1.0 / (std::max(10.0, static_cast<double>(p.duckReleaseMs)) * 1e-3 * fs)));

        if (first || p.diffusionSize != old.diffusionSize)
        {
            for (int c = 0; c < 2; ++c)
            {
                for (int s = 0; s < 2; ++s)
                    seg[c][s].pass.diffuser.setSize(p.diffusionSize, fs, 2 * c + s);
                inPass[c].diffuser.setSize(p.diffusionSize, fs, 6 + c);
                postDiffuser[c].setSize(p.diffusionSize, fs, 4 + c);
            }
        }
        if (first || p.toneLow != old.toneLow || p.toneMid != old.toneMid || p.toneHigh != old.toneHigh)
            designTone();
        if (first || p.lowCutHz != old.lowCutHz || p.highCutHz != old.highCutHz)
            designCuts();
        if (first || p.filters != old.filters)
            designFilters();

        if (first)
        {
            for (auto* s : { &dryGain, &wetGain, &width, &balanceL, &balanceR, &frozen, &feed, &mainGain, &mainPan, &segGain[0], &segGain[1], &loopK, &outK, &outAmount, &wobbleDepth, &flutterDepth })
                s->snap();
            for (int c = 0; c < 2; ++c)
            {
                inGain[c].snap();
                outGain[c].snap();
                for (int s = 0; s < 2; ++s)
                    matrix[c][s].snap();
            }
            for (int k = 0; k < tapCount; ++k)
            {
                tapGain[k].snap();
                tapPan[k].snap();
            }
        }
        snap = false;
    }

    void designTone()
    {
        const DelayToneBand* bands[3] = { &p.toneLow, &p.toneMid, &p.toneHigh };
        const int types[3] = { detail::Biquad::lowShelf, detail::Biquad::peak, detail::Biquad::highShelf };
        toneGainOn = toneDecayOn = false;
        for (int i = 0; i < 3; ++i)
        {
            const double q = i == 1 ? std::clamp(static_cast<double>(bands[i]->q), 0.1, 10.0) : 0.7071;
            toneGainDesign[i].design(types[i], bands[i]->freq, bands[i]->gainDb, q, fs);
            toneDecayDesign[i].design(types[i], bands[i]->freq, bands[i]->decayDb, q, fs);
            toneGainOn = toneGainOn || std::abs(bands[i]->gainDb) > 0.01f;
            toneDecayOn = toneDecayOn || std::abs(bands[i]->decayDb) > 0.01f;
            for (int c = 0; c < 2; ++c)
            {
                copyCoefficients(toneIn[c][i], toneGainDesign[i]);
                for (int s = 0; s < 2; ++s)
                    copyCoefficients(seg[c][s].pass.tone[i], toneDecayDesign[i]);
            }
        }
    }

    void designCuts()
    {
        lowCutOn = p.lowCutHz > 20.5f;
        highCutOn = p.highCutHz < 19999.0f && p.highCutHz < 0.45 * fs;
        lowCutDesign.design(detail::Biquad::highPass, std::max(20.0f, p.lowCutHz), 0.0, 0.7071, fs);
        highCutDesign.design(detail::Biquad::lowPass, std::min(static_cast<double>(p.highCutHz), 0.45 * fs), 0.0, 0.7071, fs);
        for (auto& side : seg)
            for (auto& g : side)
            {
                copyCoefficients(g.pass.lowCut, lowCutDesign);
                copyCoefficients(g.pass.highCut, highCutDesign);
            }
        for (auto& pass : inPass)
        {
            copyCoefficients(pass.lowCut, lowCutDesign);
            copyCoefficients(pass.highCut, highCutDesign);
        }
    }

    void designFilters()
    {
        filtersOn = false;
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < filterCount; ++i)
            {
                auto& d = filterDesign[c][i];
                designFilter(d, p.filters[static_cast<size_t>(i)], fs, c, calm);
                filtersOn = filtersOn || d.kind != FilterCoefficients::off;
                if (d.kind == FilterCoefficients::equalizer)
                {
                    for (int s = 0; s < 2; ++s)
                        copyCoefficients(seg[c][s].pass.filters[i].eq, d.eq);
                    copyCoefficients(inPass[c].filters[i].eq, d.eq);
                }
            }
    }

    float runPass(Pass& pass, float x, int side, bool processing, bool input = false)
    {
        if (! processing)
            return x;
        if (diffusionGain > 0.0f && ! p.diffusionPost)
            x = pass.diffuser.process(x, diffusionGain);
        if (toneDecayOn && ! input)
            for (auto& t : pass.tone)
                x = t.process(x);
        if (lowCutOn)
            x = pass.lowCut.process(x);
        if (highCutOn)
            x = pass.highCut.process(x);
        if (filtersOn)
            x = processBank(pass.filters, filterDesign[side], x, p.routing, side);
        if (shiftLoop)
            x = pass.shifter.process(x, shiftRatio[side]);
        if (lofiHold > 1.0001)
            x = pass.lofi.process(x, lofiHold, lofiLevels);
        if (hissLevel > 0.0f)
        {
            pass.hiss += (randomBipolar(pass.seed) - pass.hiss) * 0.5f;
            x += hissLevel * pass.hiss;
        }
        // the loop's saturation comes after the feedback gain (see the writes); the input gets it here
        return input ? saturate(pass.sat, x, loopK.value) : x;
    }

    float saturate(SatStage& s, float x, float k)
    {
        const int f = s.os.getFactor();
        if (f == 1)
            return s.sat.process(x, p.saturation, k, satCoef);
        const auto& coef = satCoefFast[f == 2 ? 1 : f == 4 ? 2 : 3];
        return s.os.process(x, [&](float v) { return s.sat.process(v, p.saturation, k, coef); });
    }

    void moveLength(Segment& g)
    {
        if (p.timeChange == DelayParams::fade)
        {
            if (g.fade >= 1.0 && std::abs(g.target - g.len) > 0.5)
            {
                if (std::abs(g.target - g.len) < 0.002 * g.len)   // tiny changes (modulation) glide instead
                    g.len += (g.target - g.len) * 0.01;
                else
                {
                    g.next = g.target;
                    g.fade = 0.0;
                }
            }
            if (g.fade < 1.0)
            {
                g.fade += 1.0 / (fadeMs * 1e-3 * fs);
                if (g.fade >= 1.0)
                {
                    g.len = g.next;
                    g.fade = 1.0;
                }
            }
        }
        else
        {
            g.fade = 1.0;
            // a tape speeds up or slows down: the pitch bends; never so fast that the tape runs backwards
            g.len += std::clamp((g.target - g.len) * glideCoef, -3.0, 0.9);
        }
    }

    // A read at a delay, forwards or (Reverse) through two backward heads.
    float tapRead(Segment& g, double scale, double extra, int phaseIndex)
    {
        if (! p.reverse)
            return g.readScaled(scale, extra);
        const double window = std::max(4.0, g.len * scale + extra);
        double& ph = g.reversePhase[phaseIndex];
        ph += 1.0 / window;
        ph -= std::floor(ph);
        double b = ph + 0.5;
        b -= std::floor(b);
        // sin^2 fades (Bhaskara's sine), the two always summing to 1
        const double q = ph * (1.0 - ph), ga = 16.0 * q / (5.0 - 4.0 * q), wa = ga * ga;
        return static_cast<float>(wa * g.tape.read(2.0 + 2.0 * window * ph) + (1.0 - wa) * g.tape.read(2.0 + 2.0 * window * b));
    }

    void process(const float* const* in, float* const* out, int n)
    {
        const bool ping = p.mode == DelayParams::pingPong;
        const bool midSide = p.channels == DelayParams::midSide && ! ping;
        const int start = p.startRight ? 1 : 0;
        const bool square = p.wobbleShape == DelayParams::square || p.wobbleShape == DelayParams::randomStep;
        const float c = smoothCoef;
        const bool eqOn = outputEq.active();

        for (int i = 0; i < n; ++i)
        {
            // gains
            for (auto* s : { &dryGain, &wetGain, &width, &balanceL, &balanceR, &frozen, &feed, &mainGain, &mainPan, &segGain[0], &segGain[1], &loopK, &outK, &outAmount })
                s->step(c);
            for (int ch = 0; ch < 2; ++ch)
            {
                inGain[ch].step(c);
                outGain[ch].step(c);
                for (int s = 0; s < 2; ++s)
                    matrix[ch][s].step(c);
            }
            wobbleDepth.step(0.2f * c);   // slower: it moves the pitch
            flutterDepth.step(0.2f * c);
            if (anyTap)
                for (int k = 0; k < tapCount; ++k)
                {
                    tapGain[k].step(c);
                    tapPan[k].step(c);
                }

            const float inL = in[0][i] * inGain[0].value, inR = in[1][i] * inGain[1].value;
            const float level = std::max(std::abs(inL), std::abs(inR));
            levels.input = std::max(levels.input, level);

            // self-oscillating filters calm down after a second of silence
            silentSamples = level < 3e-5f ? silentSamples + 1 : 0;
            const bool nowCalm = p.autoMute && silentSamples > static_cast<int>(fs);
            if (nowCalm != calm)
            {
                calm = nowCalm;
                designFilters();
            }

            float x[2] = { midSide ? 0.5f * (inL + inR) : inL, midSide ? 0.5f * (inL - inR) : inR };
            for (int ch = 0; ch < 2; ++ch)
            {
                if (toneGainOn)
                    for (auto& t : toneIn[ch])
                        x[ch] = t.process(x[ch]);
                x[ch] *= feed.value;
            }
            if (ping)
            {
                const float mono = 0.5f * (x[0] + x[1]);
                x[start] = mono;
                x[1 - start] = 0.0f;
            }
            for (int ch = 0; ch < 2; ++ch)
                if (seg[ch][0].active)
                    x[ch] = runPass(inPass[ch], x[ch], ch, true, true);

            // wobble and flutter of every path
            float wob[6] = {};
            if (wobbleDepth.value > 1.0e-3f)
            {
                const bool phaseMode = p.wobbleSpread >= 0.0f;
                double mp = masterPhase + wobbleInc[0];
                const bool masterWrapped = mp >= 1.0;
                masterPhase = mp - std::floor(mp);
                for (int path = 0; path < 6; ++path)
                {
                    Wobble& w = path < 4 ? seg[path / 2][path % 2].wobble : outWobble[path - 4];
                    bool wrapped;
                    double phase;
                    if (phaseMode)
                    {
                        const bool right = path == 2 || path == 3 || path == 5;
                        const bool second = path == 1 || path == 3;
                        phase = masterPhase + p.wobbleSpread * ((right ? 0.5 : 0.0) + (second ? 0.25 : 0.0));
                        phase -= std::floor(phase);
                        wrapped = masterWrapped;
                    }
                    else
                    {
                        w.phase += wobbleInc[path];
                        wrapped = w.phase >= 1.0;
                        w.phase -= std::floor(w.phase);
                        phase = w.phase;
                    }
                    wob[path] = wobbleDepth.value * w.next(phase, wrapped, p.wobbleShape, square ? wobbleSlew : 1.0f);
                }
            }
            float flut[4] = {};
            if (flutterDepth.value > 1.0e-3f)
                for (int path = 0; path < 4; ++path)
                    flut[path] = flutterDepth.value * seg[path / 2][path % 2].flutter.next(flutterCoef, flutterLevel, static_cast<float>(1.0 / fs));

            // loop reads and passes
            float passed[2][2] = {}, played[2][2] = {};   // played: what the loop reads
            for (int ch = 0; ch < 2; ++ch)
                for (int s = 0; s < 2; ++s)
                {
                    auto& g = seg[ch][s];
                    if (! g.active)
                        continue;
                    moveLength(g);
                    const double move = (p.wobbleLoop ? wob[2 * ch + s] : 0.0f) + flut[2 * ch + s];
                    const float r = played[ch][s] = g.read(move);
                    const float processed = runPass(g.pass, r, ch, frozen.value < 0.999f);
                    passed[ch][s] = processed + frozen.value * (r - processed);
                }

            // outputs (read before the writes, so a read never sees this sample's write)
            float wet[2] = {};
            for (int ch = 0; ch < 2; ++ch)
                for (int s = 0; s < 2; ++s)
                {
                    auto& g = seg[ch][s];
                    if (! g.active)
                        continue;
                    const double move = (p.wobbleLoop ? wob[2 * ch + s] : 0.0f) + flut[2 * ch + s] + (p.wobbleOut ? wob[4 + ch] : 0.0f);
                    const double extra = feelSamples + move;
                    const float sg = segGain[s].value;
                    // a tap at position x reads the segment at x of its length; pan moves it to the other side
                    auto add = [&wet, ch](float v, float pan)
                    {
                        if (pan >= 0.0f)
                        {
                            wet[ch] += (ch == 1 ? 1.0f : 1.0f - pan) * v;
                            if (ch == 0)
                                wet[1] += pan * v;
                        }
                        else
                        {
                            wet[ch] += (ch == 0 ? 1.0f : 1.0f + pan) * v;
                            if (ch == 1)
                                wet[0] += -pan * v;
                        }
                    };
                    if (mainGain.value > 1e-5f)
                    {
                        const bool same = ! p.reverse && feelSamples == 0.0 && ! p.wobbleOut;   // the loop has read it already
                        add(sg * mainGain.value * (same ? played[ch][s] : tapRead(g, 1.0, extra, tapCount)), mainPan.value);
                    }
                    if (anyTap)
                        for (int k = 0; k < tapCount; ++k)
                            if (tapOn[k] || tapGain[k].value > 1e-5f)
                            {
                                const double scale = g.primeRatio[k] > 0.0 ? g.primeRatio[k] : tapPosition[k];
                                add(sg * tapGain[k].value * tapRead(g, scale, extra, k), tapPan[k].value);
                            }
                }

            // writes: A gets the input and what comes back from B; B gets what comes out of A
            const float m00 = matrix[0][0].value, m01 = matrix[0][1].value, m10 = matrix[1][0].value, m11 = matrix[1][1].value;
            const float f = frozen.value;
            // frozen: the loop keeps its level exactly (no feedback loss, no balance, no inversion change)
            auto mix = [f](float m, float unity) { return m + f * (unity - m); };
            const float x01 = std::clamp(p.cross, 0.0f, 1.0f);
            const float u00 = ping ? 0.0f : 1.0f - x01, u01 = ping ? 1.0f : x01;
            const float k00 = mix(m00, u00), k01 = mix(m01, u01), k10 = mix(m10, u01), k11 = mix(m11, u00);
            const float toB[2] = { k00 * passed[0][0] + k01 * passed[1][0], k10 * passed[0][0] + k11 * passed[1][0] };
            const float toA[2] = { k00 * passed[0][1] + k01 * passed[1][1], k10 * passed[0][1] + k11 * passed[1][1] };
            // the saturation after the feedback gain: it is always on, so boosts in the loop (filters, tone) stay bounded
            auto limit = [this, f](Segment& g, float v)
            {
                if (f >= 0.999f)
                    return v;
                const float s = saturate(g.pass.sat, v, loopK.value);
                return s + f * (v - s);
            };
            for (int ch = 0; ch < 2; ++ch)
            {
                if (seg[ch][0].active)
                    seg[ch][0].tape.write(x[ch] + limit(seg[ch][0], toA[ch]));
                if (seg[ch][1].active)
                    seg[ch][1].tape.write(limit(seg[ch][1], toB[ch]));
            }

            // the echo output chain
            for (int ch = 0; ch < 2; ++ch)
            {
                float y = wet[ch];
                if (diffusionGain > 0.0f && p.diffusionPost)
                    y = postDiffuser[ch].process(y, diffusionGain);
                if (shiftPost)
                    y = postShifter[ch].process(y, shiftRatio[ch]);
                if (outAmount.value > 1.0e-4f)
                    y += outAmount.value * (saturate(outSat[ch], y, outK.value) - y);
                wet[ch] = y;
            }
            if (midSide)
            {
                const float m = wet[0], sd = wet[1];
                wet[0] = m + sd;
                wet[1] = m - sd;
            }

            // dynamics and ducking on the echoes
            float gain = wetGain.value;
            if (p.dynamics != 0.0f)
            {
                const float lv = std::max(std::abs(wet[0]), std::abs(wet[1]));
                dynEnv += (lv - dynEnv) * (lv > dynEnv ? dynAttack : dynRelease);
                const float envDb = 20.0f * std::log10(std::max(dynEnv, 1e-6f));
                float gDb = 0.0f;
                if (p.dynamics > 0.0f)
                {
                    const float thr = -6.0f - 30.0f * p.dynamics, ratio = 1.0f + 9.0f * p.dynamics;
                    if (envDb > thr)
                        gDb = -(envDb - thr) * (1.0f - 1.0f / ratio);
                }
                else
                {
                    const float d = -p.dynamics, thr = -50.0f + 35.0f * d, ratio = 1.0f + 9.0f * d;
                    if (envDb < thr)
                        gDb = std::max(-80.0f, -(thr - envDb) * (ratio - 1.0f));
                }
                gain *= dbToGain(gDb);
            }
            if (p.ducking > 0.0f)
            {
                duckEnv += (level - duckEnv) * (level > duckEnv ? duckAttack : duckRelease);
                const float envDb = 20.0f * std::log10(std::max(duckEnv, 1e-6f));
                gain *= dbToGain(-24.0f * p.ducking * std::clamp((envDb + 40.0f) / 40.0f, 0.0f, 1.0f));
            }

            float l = wet[0] * gain, r = wet[1] * gain;
            const float mid = 0.5f * (l + r), side = 0.5f * (l - r) * width.value;
            l = (mid + side) * balanceL.value;
            r = (mid - side) * balanceR.value;
            if (eqOn)
                outputEq.process(l, r);
            if (wetTap != nullptr)
                wetTap[i] = 0.5f * (l + r);
            levels.echo[0] = std::max(levels.echo[0], std::abs(l));
            levels.echo[1] = std::max(levels.echo[1], std::abs(r));

            out[0][i] = (dryGain.value * inL + l) * outGain[0].value;
            out[1][i] = (dryGain.value * inR + r) * outGain[1].value;
        }
    }
};

DelayEngine::DelayEngine() : impl(std::make_unique<Impl>()) {}
DelayEngine::~DelayEngine() = default;

void DelayEngine::prepare(double sampleRate, int)
{
    impl->fs = sampleRate;
    impl->allocate();
    impl->prepared = true;
    reset();
}

void DelayEngine::setParams(const DelayParams& params)
{
    if (impl->prepared)
        impl->setParams(params);
    else
        impl->p = params;
}

void DelayEngine::reset()
{
    impl->clear();
    impl->snap = true;
    if (impl->prepared)
        impl->setParams(impl->p);
    impl->snap = true;   // the next settings jump to their values too (no glide from the old ones)
}

void DelayEngine::process(const float* const* in, float* const* out, int numSamples)
{
    if (impl->prepared)
        impl->process(in, out, numSamples);
}

void DelayEngine::setWetTap(float* mono)
{
    impl->wetTap = mono;
}

DelayEngine::Levels DelayEngine::takeLevels()
{
    const Levels l = impl->levels;
    impl->levels = {};
    return l;
}

std::array<std::array<double, 2>, 2> DelayEngine::segmentMs() const
{
    std::array<std::array<double, 2>, 2> ms {};
    for (int c = 0; c < 2; ++c)
        for (int s = 0; s < 2; ++s)
            ms[static_cast<size_t>(c)][static_cast<size_t>(s)] =
                (impl->seg[c][s].target + (impl->shiftLoop ? impl->shiftDelay : 0.0) + impl->osDelay) * 1000.0 / impl->fs;
    return ms;
}

} // namespace tp
