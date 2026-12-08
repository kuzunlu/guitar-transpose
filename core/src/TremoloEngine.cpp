#include "tp/TremoloEngine.h"

#include "Biquad.h"

#include <algorithm>
#include <cmath>

namespace tp
{

namespace
{
constexpr double pi = 3.14159265358979323846;

double coefficient(double seconds, double fs) { return 1.0 - std::exp(-1.0 / (std::max(seconds, 1.0e-6) * fs)); }
} // namespace

void TremoloEngine::prepare(double sampleRate, int numChannels)
{
    fs = sampleRate;
    channels = std::clamp(numChannels, 1, 2);
    designedCrossover = -1.0f;
    reset();
}

void TremoloEngine::reset()
{
    cycles = 0.0;
    level = fast = slow = 0.0;
    armed = true;
    holdOff = 0;
    rise = 1.0;
    smoothedGain = highGain = lamp = { 1.0, 1.0 };
    gain = { 1.0f, 1.0f };
    outGain = std::pow(10.0, params.outputDb / 20.0);
    picked = false;
    for (auto& s : split)
        for (auto* b : { &s.low[0], &s.low[1], &s.high[0], &s.high[1] })
            b->z1 = b->z2 = 0.0;
}

double TremoloEngine::volume(int type, double depth, double w)
{
    if (type == TremoloParams::bias)
        return std::pow(std::max(1.0 - depth, 0.01), 1.0 - w);
    return 1.0 - depth * (1.0 - w);
}

double TremoloEngine::levelOf(double peakDb)
{
    return std::clamp((peakDb + 48.0) / 48.0, 0.0, 1.0);
}

// Linkwitz-Riley: Clean is two Butterworth stages each way (24 dB/oct, lows + highs = all-pass). Vintage is one
// stage with Q 0.5 each way (12 dB/oct); its highs come out upside down, which makes lows + highs an all-pass too.
void TremoloEngine::designSplit()
{
    if (params.crossoverHz == designedCrossover && params.vintageSplit == designedVintage)
        return;
    designedCrossover = params.crossoverHz;
    designedVintage = params.vintageSplit;
    detail::Biquad lp, hp;
    const double q = designedVintage ? 0.5 : 0.7071067811865476;
    lp.design(detail::Biquad::lowPass, designedCrossover, 0.0, q, fs);
    hp.design(detail::Biquad::highPass, designedCrossover, 0.0, q, fs);
    for (auto& s : split)
        for (int stage = 0; stage < 2; ++stage)
        {
            auto set = [&](Split::Biquad& b, const detail::Biquad& from)
            {
                const bool pass = designedVintage && stage == 1;   // Vintage uses one stage
                b.b0 = pass ? 1.0 : from.b0;
                b.b1 = pass ? 0.0 : from.b1;
                b.b2 = pass ? 0.0 : from.b2;
                b.a1 = pass ? 0.0 : from.a1;
                b.a2 = pass ? 0.0 : from.a2;
            };
            set(s.low[static_cast<size_t>(stage)], lp);
            set(s.high[static_cast<size_t>(stage)], hp);
        }
}

void TremoloEngine::process(const float* const* in, float* const* out, int numSamples, const Transport& transport)
{
    designSplit();
    const auto& p = params;
    const double sens = std::pow(10.0, p.sensitivityDb / 20.0);
    const double levelAttack = coefficient(0.001, fs), levelRelease = coefficient(0.1, fs);
    const double fastAttack = coefficient(0.0003, fs), fastRelease = coefficient(0.015, fs);
    const double slowAttack = coefficient(0.03, fs), slowRelease = coefficient(0.3, fs);
    const double gainSmooth = coefficient(0.001, fs), outSmooth = coefficient(0.02, fs);
    const double outTarget = std::pow(10.0, p.outputDb / 20.0);

    const bool synced = p.syncBeats > 0.0;
    const double bpm = transport.bpm > 0.0 ? transport.bpm : 120.0;
    const double baseRate = synced ? bpm / 60.0 / p.syncBeats : std::clamp(static_cast<double>(p.rateHz), 0.01, 100.0);
    // synced while the song plays: the wave sits on the song position (Restart on pick breaks this on purpose)
    const bool locked = synced && transport.playing && ! p.restartOnPick;
    if (locked)
        cycles = transport.beats / p.syncBeats;
    const double lampFall = coefficient(0.002, fs), lampRise = coefficient(std::clamp(0.25 / baseRate, 0.005, 0.04), fs);
    const double riseStep = p.riseMs > 0.0f ? 1.0 / (p.riseMs * 0.001 * fs) : 1.0;
    const int holdSamples = static_cast<int>(0.05 * fs);
    const double depthAmount = std::clamp(static_cast<double>(p.depth), 0.0, 1.0);
    const double a = std::clamp(static_cast<double>(p.envToDepth), -1.0, 1.0);
    const bool stereo = channels > 1;
    picked = false;

    for (int i = 0; i < numSamples; ++i)
    {
        const double l = in[0][i], r = stereo ? in[1][i] : l;
        const double x = std::max(std::abs(l), std::abs(r)) * sens;
        level += (x > level ? levelAttack : levelRelease) * (x - level);
        fast += (x > fast ? fastAttack : fastRelease) * (x - fast);
        slow += (x > slow ? slowAttack : slowRelease) * (x - slow);

        // a pick: the fast level jumps 6 dB over the slow one; then 50 ms of rest, and it waits for the jump to end
        if (holdOff > 0)
            --holdOff;
        if (armed && holdOff == 0 && fast > 2.0 * slow && fast > 0.003)
        {
            armed = false;
            holdOff = holdSamples;
            picked = true;
            if (p.restartOnPick)
                cycles = std::floor(cycles + p.phase) + 1.0 - p.phase;   // the next cycle, from its top
            if (p.riseMs > 0.0f)
                rise = 0.0;
        }
        else if (! armed && holdOff == 0 && fast < 1.5 * slow)
            armed = true;
        rise = std::min(1.0, rise + riseStep);

        const double e = levelOf(20.0 * std::log10(std::max(level, 1.0e-9)));
        const double dynamics = a >= 0.0 ? (1.0 - a) + a * e : (1.0 + a) + (-a) * (1.0 - e);
        const double d = depthAmount * dynamics * rise;

        const double at = cycles + p.phase;
        std::array<double, 2> w;
        w[0] = lfo::wave(p.shape, at, p.smooth, p.symmetry);
        w[1] = stereo && p.stereoPhase != 0.0f ? lfo::wave(p.shape, at + p.stereoPhase, p.smooth, p.symmetry) : w[0];
        double rate = baseRate;
        if (! synced && p.envToRate != 0.0f)
            rate *= std::pow(2.0, 2.0 * p.envToRate * e);
        cycles += rate / fs;

        std::array<double, 2> target { 1.0, 1.0 }, highTarget { 1.0, 1.0 };
        if (p.type == TremoloParams::pan && stereo)
        {
            const double angle = (d * (2.0 * w[0] - 1.0) + 1.0) * 0.25 * pi;
            target = { std::sqrt(2.0) * std::cos(angle), std::sqrt(2.0) * std::sin(angle) };
        }
        else
            for (size_t c = 0; c < 2; ++c)
            {
                if (p.type == TremoloParams::optical)
                {
                    lamp[c] += (w[c] < lamp[c] ? lampFall : lampRise) * (w[c] - lamp[c]);
                    target[c] = volume(TremoloParams::standard, d, lamp[c]);
                }
                else if (p.type == TremoloParams::harmonic)
                {
                    const double b = std::clamp(static_cast<double>(p.balance), -1.0, 1.0);
                    target[c] = 1.0 - d * std::min(1.0, 1.0 - b) * (1.0 - w[c]);
                    highTarget[c] = 1.0 - d * std::min(1.0, 1.0 + b) * w[c];
                }
                else
                    target[c] = volume(p.type, d, w[c]);
            }
        outGain += outSmooth * (outTarget - outGain);

        const double floorGain = std::max(1.0 - d, 0.01);
        for (int c = 0; c < channels; ++c)
        {
            const auto cs = static_cast<size_t>(c);
            smoothedGain[cs] += gainSmooth * (target[cs] - smoothedGain[cs]);
            highGain[cs] += gainSmooth * (highTarget[cs] - highGain[cs]);
            const double v = c == 0 ? l : r;
            double y;
            if (p.type == TremoloParams::harmonic)
            {
                auto& s = split[cs];
                const double lows = s.low[1].run(s.low[0].run(v));
                double highs = s.high[1].run(s.high[0].run(v));
                if (p.vintageSplit)
                    highs = -highs;
                y = smoothedGain[cs] * lows + highGain[cs] * highs;
            }
            else
            {
                y = smoothedGain[cs] * v;
                if (p.type == TremoloParams::bias && d > 0.0)
                {
                    // the hot part of the wave warms up a little, like a tube pushed by its bias
                    const double hot = 1.5 * d * std::clamp((smoothedGain[cs] - floorGain) / (1.0 - floorGain), 0.0, 1.0);
                    if (hot > 1.0e-4)
                        y = std::tanh(hot * y) / hot;
                }
            }
            out[c][i] = static_cast<float>(y * outGain);
        }
    }
    for (size_t c = 0; c < 2; ++c)
        gain[c] = static_cast<float>(smoothedGain[stereo ? c : 0]);
    // keep the count small so the fraction stays exact (Random's values repeat after 2^20 cycles, nobody hears it)
    if (! locked && cycles > 1048576.0)
        cycles -= 1048576.0;
}

} // namespace tp
