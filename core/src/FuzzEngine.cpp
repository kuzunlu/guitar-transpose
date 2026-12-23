#include "tp/FuzzEngine.h"

#include "Biquad.h"
#include "HalfbandIir.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace tp
{

namespace
{
constexpr double pi = 3.14159265358979323846;
constexpr size_t bandCount = 7, laneCount = bandCount + 1;   // lane 0 is the whole sound, then the bands
constexpr double crossovers[bandCount - 1] = { 130.0, 220.0, 370.0, 620.0, 1100.0, 2200.0 };
constexpr int controlStep = 32;      // the knobs glide in steps of this many samples
constexpr double reference = 0.25;   // a normal pick's peak (-12 dBFS): Touch counts from it
constexpr double woolGain = 4.0, raspGain = 4.0;   // into their second clipping stage
constexpr double mostWarmth = 0.6, mostBloom = 0.45, warmthLimit = 0.85;

using Lanes = std::array<float, laneCount>;

double coefficient(double seconds, double fs) { return 1.0 - std::exp(-1.0 / (std::max(seconds, 1.0e-6) * fs)); }
double gainOf(double db) { return std::pow(10.0, db / 20.0); }
double curve(double u) { return u / std::sqrt(1.0 + u * u); }

// The clipping curve u / sqrt(1 + u^2), averaged over the line from the last sample to this one (antiderivative
// anti-aliasing). The curve's integral is sqrt(1 + u^2), and for this curve the average simplifies to the line below:
// no division by a difference that can be zero. It takes away most of the tones that would fold back into the sound.
struct Clipper
{
    Lanes u0 {}, s0 {};
    Clipper() { clear(); }
    void clear()
    {
        u0.fill(0.0f);
        s0.fill(1.0f);
    }
    void run(Lanes& x)
    {
        for (size_t l = 0; l < laneCount; ++l)
        {
            const float u = x[l], s = std::sqrt(1.0f + u * u);
            x[l] = (u + u0[l]) / (s + s0[l]);
            u0[l] = u;
            s0[l] = s;
        }
    }
};

struct OnePole
{
    double z = 0.0;
    double low(double x, double a) { return z += a * (x - z); }
};

// Splits a signal into bands that add up to the signal again (all-passed): 24 dB/oct crossovers in a row, and in
// each band the all-passes of the splits it did not go through.
struct Bands
{
    detail::Biquad low[bandCount - 1][2], high[bandCount - 1][2], align[bandCount - 1][bandCount - 1];
    void design(double fs)
    {
        for (size_t s = 0; s + 1 < bandCount; ++s)
        {
            for (int k = 0; k < 2; ++k)
            {
                low[s][k].design(detail::Biquad::lowPass, crossovers[s], 0.0, 0.7071067811865476, fs);
                high[s][k].design(detail::Biquad::highPass, crossovers[s], 0.0, 0.7071067811865476, fs);
            }
            for (size_t b = 0; b < s; ++b)
                align[b][s].design(detail::Biquad::allPass, crossovers[s], 0.0, 0.7071067811865476, fs);
        }
    }
    void clear()
    {
        for (size_t s = 0; s + 1 < bandCount; ++s)
        {
            for (int k = 0; k < 2; ++k)
            {
                low[s][k].clear();
                high[s][k].clear();
            }
            for (size_t b = 0; b < s; ++b)
                align[b][s].clear();
        }
    }
    void run(double x, Lanes& out)   // out[0]: the sum
    {
        auto rest = static_cast<float>(x);
        float sum = 0.0f;
        for (size_t b = 0; b < bandCount; ++b)
        {
            float v = rest;
            if (b + 1 < bandCount)
            {
                v = low[b][1].process(low[b][0].process(rest));
                rest = high[b][1].process(high[b][0].process(rest));
                for (size_t s = b + 1; s + 1 < bandCount; ++s)
                    v = align[b][s].process(v);
            }
            out[b + 1] = v;
            sum += v;
        }
        out[0] = sum;
    }
};

struct Channel
{
    OnePole load, bodyA, bodyB, dc;
    detail::Biquad tight, pre, tone, mids, cab[4];
    Bands bands;
    detail::Halfband<8, laneCount> up1;
    detail::Halfband<4, laneCount> up2;
    detail::Halfband<2, laneCount> up3;
    detail::Halfband<8, 1> down1;
    detail::Halfband<4, 1> down2;
    detail::Halfband<2, 1> down3;
    Clipper first, second;
    Lanes between {};   // Wool's low pass between its two stages
    std::array<double, laneCount> hold {}, level {}, mean {};

    void clear()
    {
        load = bodyA = bodyB = dc = {};
        for (auto* b : { &tight, &pre, &tone, &mids, &cab[0], &cab[1], &cab[2], &cab[3] })
            b->clear();
        bands.clear();
        up1.clear();
        up2.clear();
        up3.clear();
        down1.clear();
        down2.clear();
        down3.clear();
        first.clear();
        second.clear();
        between = {};
        hold = level = mean = {};
    }
};

// The knobs, gliding.
struct Knobs
{
    static constexpr size_t count = 17;
    enum { fuzzDb, warmth, bloom, touch, starve, clarity, tight, body, load, tone, mids, speaker, input, gateDb, mix, output, bloomMs };
    std::array<double, count> v {};
};
} // namespace

struct FuzzEngine::Impl
{
    FuzzParams params;
    double fs = 48000.0;
    int channels = 2, factor = 8;
    std::array<Channel, 2> ch;
    bool same = true;        // both sides have had the same sound since reset(): one is worked out, then copied
    Knobs knobs;
    int voice = 0, step = 0;
    double voiceFade = 1.0;  // a new voice comes in through silence, so it does not click
    // the playing, for both sides together
    double hold = 0.0, level = 0.0, fast = 0.0, slow = 0.0, power = 0.0, peakHold = 0.0;
    double ring = 0.0;       // Bloom: 0 at a pick, towards 1 while the note rings
    int pickRest = 0;
    bool armed = true;
    double gate = 0.0, share = 0.0;
    double mixNow = 1.0, outNow = 1.0;   // Mix and Output glide every sample: they also move the clean guitar
    // coefficients
    double loadA = 1.0, makeUp = 1.0, drive = 1.0;
    float betweenA = 1.0f;

    static Knobs target(const FuzzParams& p)
    {
        Knobs k;
        auto unit = [](float x) { return std::clamp(static_cast<double>(x), 0.0, 1.0); };
        k.v[Knobs::fuzzDb] = driveDb(p.fuzz);
        k.v[Knobs::warmth] = unit(p.warmth);
        k.v[Knobs::bloom] = unit(p.bloom);
        k.v[Knobs::touch] = unit(p.touch);
        k.v[Knobs::starve] = unit(p.starve);
        k.v[Knobs::clarity] = unit(p.clarity);
        k.v[Knobs::tight] = std::log(std::clamp(static_cast<double>(p.tightHz), 10.0, 1000.0));
        k.v[Knobs::body] = unit(p.body);
        k.v[Knobs::load] = unit(p.load);
        k.v[Knobs::tone] = std::log(std::clamp(static_cast<double>(p.toneHz), 200.0, 16000.0));
        k.v[Knobs::mids] = std::clamp(static_cast<double>(p.midsDb), -24.0, 24.0);
        k.v[Knobs::speaker] = p.speaker ? 1.0 : 0.0;
        k.v[Knobs::input] = gainOf(p.inputDb);
        k.v[Knobs::gateDb] = p.gateDb;
        k.v[Knobs::mix] = unit(p.mix);
        k.v[Knobs::output] = gainOf(p.outputDb);
        k.v[Knobs::bloomMs] = std::clamp(static_cast<double>(p.bloomMs), 10.0, 10000.0);
        return k;
    }

    void prepare(double sampleRate, int numChannels)
    {
        fs = sampleRate;
        channels = std::clamp(numChannels, 1, 2);
        factor = fs < 60000.0 ? 8 : fs < 120000.0 ? 4 : 2;
        for (auto& c : ch)
        {
            c.bands.design(fs);
            c.up1.design(0.04);
            c.down1.design(0.04);
            c.up2.design(0.13);
            c.down2.design(0.13);
            c.up3.design(0.2);
            c.down3.design(0.2);
            // a guitar speaker: no deep lows, a bump at its resonance, a push at 2.5 kHz, a steep end above 5 kHz
            c.cab[0].design(detail::Biquad::highPass, 75.0, 0.0, 0.9, fs);
            c.cab[1].design(detail::Biquad::peak, 2500.0, 3.0, 1.0, fs);
            c.cab[2].design(detail::Biquad::lowPass, 5000.0, 0.0, 0.54, fs);
            c.cab[3].design(detail::Biquad::lowPass, 5000.0, 0.0, 1.31, fs);
        }
        reset();
    }

    void reset()
    {
        for (auto& c : ch)
            c.clear();
        same = true;
        knobs = target(params);
        voice = std::clamp(params.voice, 0, FuzzParams::voiceCount - 1);
        voiceFade = 1.0;
        hold = level = fast = slow = power = peakHold = ring = gate = share = 0.0;
        pickRest = step = 0;
        armed = true;
        mixNow = knobs.v[Knobs::mix];
        outNow = knobs.v[Knobs::output];
        design();
    }

    void design()
    {
        const auto& k = knobs.v;
        // the pickup (a coil) against the pedal's input: a gentle roll-off that comes down to 900 Hz
        const double loadHz = std::min(20000.0 * std::pow(900.0 / 20000.0, k[Knobs::load]), 0.45 * fs);
        loadA = 1.0 - std::exp(-2.0 * pi * loadHz / fs);
        betweenA = static_cast<float>(1.0 - std::exp(-2.0 * pi * 2200.0 / (fs * factor)));
        for (auto& c : ch)
        {
            c.tight.design(detail::Biquad::highPass, std::exp(k[Knobs::tight]), 0.0, 0.7071, fs);
            if (voice == FuzzParams::rasp)
                c.pre.design(detail::Biquad::highShelf, 1100.0, 9.0, 0.6, fs);
            else
                c.pre.design(detail::Biquad::peak, 1000.0, 0.0, 0.7, fs);
            c.tone.design(detail::Biquad::lowPass, std::exp(k[Knobs::tone]), 0.0, 0.6, fs);
            const double scoop = voice == FuzzParams::wool ? -5.0 : 0.0;
            c.mids.design(detail::Biquad::peak, 650.0, k[Knobs::mids] + scoop, 0.6, fs);
        }
        // a note comes out about as loud as it went in, at every Fuzz setting and with every voice (the numbers at the
        // end are measured on a -12 dBFS pluck)
        drive = voice == FuzzParams::rasp ? 0.25 : 1.0;
        double peak = curve(gainOf(k[Knobs::fuzzDb]) * drive * 0.12);
        if (voice == FuzzParams::wool || voice == FuzzParams::rasp)
            peak = curve(peak * (voice == FuzzParams::wool ? woolGain : raspGain));
        static constexpr double trim[FuzzParams::voiceCount] = { 0.125, 0.14, 0.125, 0.16 };
        makeUp = trim[voice] / peak;
    }

    void control()
    {
        const auto t = target(params);
        const double a = coefficient(0.02, fs / controlStep);
        bool moved = false;
        for (size_t i = 0; i < Knobs::count; ++i)
        {
            const double d = t.v[i] - knobs.v[i];
            if (d == 0.0)
                continue;
            knobs.v[i] = std::abs(d) < 1.0e-5 ? t.v[i] : knobs.v[i] + a * d;
            moved = true;
        }
        const int wanted = std::clamp(params.voice, 0, FuzzParams::voiceCount - 1);
        if (wanted != voice)
        {
            voiceFade = std::max(0.0, voiceFade - controlStep / (0.008 * fs));
            if (voiceFade == 0.0)
            {
                voice = wanted;
                moved = true;
            }
        }
        else
            voiceFade = std::min(1.0, voiceFade + controlStep / (0.008 * fs));
        if (moved)
            design();
    }

    // One channel's sample through the clipping, at the higher rate.
    double clip(Channel& c, const Lanes& x, float gain, const Lanes& bias, const Lanes& amount)
    {
        std::array<Lanes, 8> s;
        std::array<Lanes, 8> t;
        int n = 2;
        c.up1.up(x, s[0], s[1]);
        if (factor >= 4)
        {
            c.up2.up(s[0], t[0], t[1]);
            c.up2.up(s[1], t[2], t[3]);
            n = 4;
            if (factor >= 8)
            {
                for (size_t i = 0; i < 4; ++i)
                    c.up3.up(t[i], s[2 * i], s[2 * i + 1]);
                n = 8;
            }
            else
                s = t;
        }
        std::array<std::array<float, 1>, 8> y;
        for (int i = 0; i < n; ++i)
        {
            Lanes& v = s[static_cast<size_t>(i)];
            if (voice == FuzzParams::octave)
                for (size_t l = 0; l < laneCount; ++l)
                {
                    // both halves of the wave turned the same way up: an octave higher
                    const float e = 0.05f * static_cast<float>(c.level[l]);
                    v[l] = 1.6f * (std::sqrt(v[l] * v[l] + e * e) - static_cast<float>(c.mean[l])) + 0.3f * v[l];
                }
            for (size_t l = 0; l < laneCount; ++l)
                v[l] = gain * (v[l] + bias[l]);
            c.first.run(v);
            if (voice == FuzzParams::wool)
            {
                for (size_t l = 0; l < laneCount; ++l)
                {
                    c.between[l] += betweenA * (v[l] - c.between[l]);
                    v[l] = static_cast<float>(woolGain) * c.between[l];
                }
                c.second.run(v);
            }
            else if (voice == FuzzParams::rasp)
            {
                for (size_t l = 0; l < laneCount; ++l)
                    v[l] *= static_cast<float>(raspGain);
                c.second.run(v);
            }
            float sum = 0.0f;
            for (size_t l = 0; l < laneCount; ++l)
                sum += amount[l] * v[l];
            y[static_cast<size_t>(i)][0] = sum;
        }
        if (n == 8)
            for (size_t i = 0; i < 4; ++i)
                c.down3.down(y[2 * i], y[2 * i + 1], y[i]);
        if (n >= 4)
            for (size_t i = 0; i < 2; ++i)
                c.down2.down(y[2 * i], y[2 * i + 1], y[i]);
        c.down1.down(y[0], y[1], y[0]);
        return y[0][0];
    }

    void process(const float* const* in, float* const* out, int numSamples)
    {
        const bool stereo = channels > 1;
        if (stereo && same && std::memcmp(in[0], in[1], static_cast<size_t>(numSamples) * sizeof(float)) != 0)
        {
            ch[1] = ch[0];
            same = false;
        }
        const int run = stereo && ! same ? 2 : 1;

        const double release = std::exp(-1.0 / (0.06 * fs)), smooth = coefficient(0.002, fs);
        const double fastAttack = coefficient(0.0003, fs), fastRelease = coefficient(0.015, fs);
        const double slowAttack = coefficient(0.03, fs), slowRelease = coefficient(0.3, fs);
        const double powerA = coefficient(0.03, fs), peakA = coefficient(0.05, fs);
        const double gateOpen = coefficient(0.001, fs), gateClose = coefficient(0.08, fs);
        const double meanA = coefficient(0.015, fs), bodyA = 1.0 - std::exp(-2.0 * pi * 400.0 / fs);
        const double dcA = 1.0 - std::exp(-2.0 * pi * 15.0 / fs), ringDown = coefficient(0.008, fs), shareA = coefficient(0.004, fs);
        const double levelA = coefficient(0.005, fs);
        const auto& k = knobs.v;

        for (int i = 0; i < numSamples; ++i)
        {
            if (step == 0)
                control();
            step = (step + 1) % controlStep;
            mixNow += levelA * (k[Knobs::mix] - mixNow);
            outNow += levelA * (k[Knobs::output] - outNow);

            const std::array<double, 2> dry { in[0][i], run > 1 ? in[1][i] : in[0][i] };

            // ---- the playing: its level, the gate and the picks
            const double x = std::max(std::abs(dry[0]), std::abs(dry[1])) * k[Knobs::input];
            hold = std::max(x, hold * release);
            level += smooth * (hold - level);
            fast += (x > fast ? fastAttack : fastRelease) * (x - fast);
            slow += (x > slow ? slowAttack : slowRelease) * (x - slow);
            power += powerA * (x * x - power);
            peakHold = x > peakHold ? x : peakHold + peakA * (x - peakHold);
            if (pickRest > 0)
                --pickRest;
            if (armed && pickRest == 0 && fast > 2.0 * slow && fast > 0.003)
            {
                armed = false;
                pickRest = static_cast<int>(0.05 * fs);
            }
            else if (! armed && pickRest == 0 && fast < 1.5 * slow)
                armed = true;
            // a pick lets the bloom go at once (over 8 ms); then it comes in over Bloom time
            ring += pickRest > static_cast<int>(0.02 * fs) ? -ringDown * ring : coefficient(k[Knobs::bloomMs] * 0.001, fs) * (1.0 - ring);

            // the gate listens to the guitar before the gain, so the fuzz cannot hide the pauses from it
            double open = 1.0;
            if (k[Knobs::gateDb] > -99.0)
            {
                const double inDb = std::max(10.0 * std::log10(power + 1.0e-20), 20.0 * std::log10(peakHold + 1.0e-10) - 12.0);
                const double under = std::clamp((k[Knobs::gateDb] + 6.0 - inDb) / 6.0, 0.0, 1.0);
                open = (1.0 - under) * (1.0 - under);
            }
            gate += (open > gate ? gateOpen : gateClose) * (open - gate);

            // ---- the gain and the bias for this moment
            const double lower = std::max(0.0, -20.0 * std::log10(std::max(level, 1.0e-6) / reference));
            const double gain = drive * std::max(1.0, gainOf(k[Knobs::fuzzDb] - k[Knobs::touch] * lower));
            const double warm = std::min(warmthLimit, mostWarmth * k[Knobs::warmth] + mostBloom * k[Knobs::bloom] * ring);
            const double choke = starveLevel(k[Knobs::starve]);
            share += shareA * (warm + choke / std::max(level, 1.0e-6) - share);

            for (int n = 0; n < run; ++n)
            {
                auto& c = ch[static_cast<size_t>(n)];
                const double plain = dry[static_cast<size_t>(n)] * k[Knobs::input];
                double v = c.load.low(plain, loadA);
                const double lows = c.bodyB.low(c.bodyA.low(v, bodyA), bodyA);
                v = c.pre.process(c.tight.process(static_cast<float>(v)));

                Lanes lanes;
                c.bands.run(v, lanes);
                Lanes bias, amount;
                double total = 1.0e-9;
                for (size_t l = 0; l < laneCount; ++l)
                {
                    const double a = std::abs(static_cast<double>(lanes[l]));
                    c.mean[l] += meanA * (a - c.mean[l]);
                    c.hold[l] = std::max(a, c.hold[l] * release);
                    c.level[l] += smooth * (c.hold[l] - c.level[l]);
                    bias[l] = static_cast<float>(warm * c.level[l] + choke);
                    if (l > 0)
                        total += c.level[l];
                }
                amount[0] = static_cast<float>(1.0 - k[Knobs::clarity]);
                for (size_t l = 1; l < laneCount; ++l)
                    amount[l] = static_cast<float>(k[Knobs::clarity] * c.level[l] / total);

                double y = clip(c, lanes, static_cast<float>(gain), bias, amount) * makeUp;
                y += k[Knobs::body] * std::clamp((1.1 - share) / 0.2, 0.0, 1.0) * 0.2 * lows / std::max(level, 1.0e-3);
                y -= c.dc.low(y, dcA);
                y = c.tone.process(c.mids.process(static_cast<float>(y)));
                double boxed = y;
                for (auto& b : c.cab)
                    boxed = b.process(static_cast<float>(boxed));
                y += k[Knobs::speaker] * (boxed - y);
                y *= gate * voiceFade;
                const double d = dry[static_cast<size_t>(n)];
                out[n][i] = static_cast<float>((d + mixNow * (y - d)) * outNow);
            }
            if (stereo && run == 1)
                out[1][i] = out[0][i];
        }
    }
};

FuzzEngine::FuzzEngine() : impl(std::make_unique<Impl>()) {}
FuzzEngine::~FuzzEngine() = default;
FuzzEngine::FuzzEngine(FuzzEngine&&) noexcept = default;
FuzzEngine& FuzzEngine::operator=(FuzzEngine&&) noexcept = default;

void FuzzEngine::prepare(double sampleRate, int channels) { impl->prepare(sampleRate, channels); }
void FuzzEngine::reset() { impl->reset(); }
void FuzzEngine::setParams(const FuzzParams& p) { impl->params = p; }
void FuzzEngine::process(const float* const* in, float* const* out, int numSamples) { impl->process(in, out, numSamples); }
float FuzzEngine::warmthNow() const { return static_cast<float>(impl->share); }
float FuzzEngine::gateNow() const { return static_cast<float>(impl->gate); }

double FuzzEngine::driveDb(double fuzz) { return 6.0 + 54.0 * std::clamp(fuzz, 0.0, 1.0); }
double FuzzEngine::starveLevel(double starve)
{
    return starve <= 0.0 ? 0.0 : gainOf(-60.0 + 34.0 * std::min(starve, 1.0));
}

} // namespace tp
