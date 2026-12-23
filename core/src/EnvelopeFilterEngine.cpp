#include "tp/EnvelopeFilterEngine.h"

#include "HalfbandIir.h"

#include <algorithm>
#include <cmath>
#include <complex>

namespace tp
{

namespace
{
constexpr double pi = 3.14159265358979323846;

double coefficient(double seconds, double fs) { return 1.0 - std::exp(-1.0 / (std::max(seconds, 1.0e-6) * fs)); }

struct Outputs
{
    double low, band, high;
};

// One sample of a state-variable filter (Zavalishin's trapezoidal form: stable while the frequency moves).
// g = tan(pi f / fs), k = 1 / Q. band has a peak of Q at the frequency; k * band peaks at 1.
template <typename State>
Outputs tick(State& s, double v0, double g, double k)
{
    const double a1 = 1.0 / (1.0 + g * (g + k)), a2 = g * a1, a3 = g * a2;
    const double v3 = v0 - s.ic2;
    const double v1 = a1 * s.ic1 + a2 * v3;
    const double v2 = s.ic2 + a2 * s.ic1 + a3 * v3;
    s.ic1 = 2.0 * v1 - s.ic1;
    s.ic2 = 2.0 * v2 - s.ic2;
    return { v2, v1, v0 - k * v1 - v2 };
}
} // namespace

// Drive at 4 times the sample rate (2 times from 60 kHz up): at the normal rate its overtones folded back as
// out-of-tune tones, only 26 dB under a high note at 24 dB. Lane 0 is clipped; lane 1 is the plain sound through the same
// filters, so Mix blends two sounds that are in line.
struct EnvelopeFilterEngine::DriveStage
{
    struct Side
    {
        detail::Halfband<8, 2> up1, down1;
        detail::Halfband<4, 2> up2, down2;
    };
    std::array<Side, 2> sides;
    bool four = true;
    double amount = 0.0;   // 0 = the plain way, 1 = this; it glides when Drive leaves 0 or comes back to it

    void prepare(double fs)
    {
        four = fs < 60000.0;
        for (auto& s : sides)
        {
            s.up1.design(0.04);
            s.down1.design(0.04);
            s.up2.design(0.13);
            s.down2.design(0.13);
        }
        clear();
    }
    void clear()
    {
        amount = 0.0;
        for (auto& s : sides)
        {
            s.up1.clear();
            s.down1.clear();
            s.up2.clear();
            s.down2.clear();
        }
    }
    template <typename Curve>
    std::array<float, 2> run(int channel, double x, Curve&& curve)
    {
        auto& s = sides[static_cast<size_t>(channel)];
        const auto v = static_cast<float>(x);
        std::array<float, 2> a, b, out;
        s.up1.up({ v, v }, a, b);
        for (auto* half : { &a, &b })
        {
            if (! four)
            {
                (*half)[0] = curve((*half)[0]);
                continue;
            }
            std::array<float, 2> c, d;
            s.up2.up(*half, c, d);
            c[0] = curve(c[0]);
            d[0] = curve(d[0]);
            s.down2.down(c, d, *half);
        }
        s.down1.down(a, b, out);
        return out;
    }
};

EnvelopeFilterEngine::EnvelopeFilterEngine() : driveStage(std::make_unique<DriveStage>()) {}
EnvelopeFilterEngine::~EnvelopeFilterEngine() = default;
EnvelopeFilterEngine::EnvelopeFilterEngine(EnvelopeFilterEngine&&) noexcept = default;
EnvelopeFilterEngine& EnvelopeFilterEngine::operator=(EnvelopeFilterEngine&&) noexcept = default;

void EnvelopeFilterEngine::prepare(double sampleRate, int numChannels)
{
    fs = sampleRate;
    channels = std::clamp(numChannels, 1, 2);
    driveStage->prepare(fs);
    reset();
}

void EnvelopeFilterEngine::reset()
{
    follower = envelopePosition = 0.0;
    pedalNow = params.pedalPosition;
    cycles = 0.0;
    outGain = std::pow(10.0, params.outputDb / 20.0);
    mixNow = params.mix;
    first = true;
    svf = {};
    driveStage->clear();
}

double EnvelopeFilterEngine::qOf(double resonance)
{
    return 0.5 * std::pow(24.0, std::clamp(resonance, 0.0, 1.0));
}

double EnvelopeFilterEngine::frequencyAt(const EnvelopeFilterParams& p, double position)
{
    const double from = std::clamp(static_cast<double>(p.fromHz), 20.0, 20000.0);
    const double to = std::clamp(static_cast<double>(p.toHz), 20.0, 20000.0);
    return from * std::pow(to / from, std::clamp(position, 0.0, 1.0));
}

double EnvelopeFilterEngine::positionOf(double levelDb)
{
    return std::clamp((levelDb + 54.0) / 48.0, 0.0, 1.0);
}

double EnvelopeFilterEngine::responseDb(const EnvelopeFilterParams& p, double cutoffHz, double freq, double sampleRate)
{
    // the trapezoidal filter is the analog one with the frequency axis bent so the cutoff lands exactly
    const double fc = std::clamp(cutoffHz, 10.0, 0.45 * sampleRate);
    const double w = std::tan(pi * std::min(freq, 0.4999 * sampleRate) / sampleRate) / std::tan(pi * fc / sampleRate);
    const std::complex<double> s(0.0, w);
    const double k = 1.0 / qOf(p.resonance);
    auto den = [&](double kk) { return s * s + kk * s + 1.0; };
    const auto d1 = den(k), d2 = den(std::sqrt(2.0));
    const auto low = 1.0 / d1, band = s / d1, high = s * s / d1;
    std::complex<double> h;
    switch (p.type)
    {
        case EnvelopeFilterParams::wah: h = 2.0 * k * band + 0.25 * low; break;
        case EnvelopeFilterParams::bandPass: h = k * band * (p.steep ? k * s / den(k) : 1.0); break;
        case EnvelopeFilterParams::highPass: h = high * (p.steep ? s * s / d2 : 1.0); break;
        case EnvelopeFilterParams::peak: h = 1.0 + 3.0 * k * band; break;
        case EnvelopeFilterParams::notch: h = 1.0 - k * band; break;
        default: h = low * (p.steep ? 1.0 / d2 : 1.0); break;
    }
    return 20.0 * std::log10(std::max(std::abs(h), 1.0e-12));
}

void EnvelopeFilterEngine::process(const float* const* in, float* const* out, int numSamples, const Transport& transport)
{
    const auto& p = params;
    const double sens = std::pow(10.0, p.sensitivityDb / 20.0);
    const double attack = coefficient(p.attackMs * 0.001, fs), release = coefficient(p.releaseMs * 0.001, fs);
    const double freqSmooth = coefficient(0.002, fs), slowSmooth = coefficient(0.02, fs);
    const double outTarget = std::pow(10.0, p.outputDb / 20.0), mixTarget = std::clamp(static_cast<double>(p.mix), 0.0, 1.0);
    const double k = 1.0 / qOf(p.resonance), k2 = std::sqrt(2.0);
    const double drive = std::pow(10.0, p.driveDb / 20.0), driveMix = std::clamp(p.driveDb / 6.0, 0.0, 1.0);
    const double driveNorm = 0.25 / std::tanh(0.25 * drive);   // a -12 dBFS note keeps about its level
    const double maxFreq = 0.45 * fs;
    auto driven = [&](double v) { return (1.0 - driveMix) * v + driveMix * std::tanh(drive * v) * driveNorm; };
    auto& stage = *driveStage;
    if (first && driveMix > 0.0)
        stage.amount = 1.0;

    const bool synced = p.lfoSyncBeats > 0.0;
    const double bpm = transport.bpm > 0.0 ? transport.bpm : 120.0;
    const double rate = synced ? bpm / 60.0 / p.lfoSyncBeats : std::clamp(static_cast<double>(p.lfoRateHz), 0.01, 100.0);
    if (synced && transport.playing)
        cycles = transport.beats / p.lfoSyncBeats;
    const bool stereo = channels > 1;

    for (int i = 0; i < numSamples; ++i)
    {
        const double l = in[0][i], r = stereo ? in[1][i] : l;
        const double x = std::max(std::abs(l), std::abs(r)) * sens;
        follower += (x > follower ? attack : release) * (x - follower);
        envelopePosition = positionOf(20.0 * std::log10(std::max(follower, 1.0e-9)));
        pedalNow += slowSmooth * (p.pedalPosition - pedalNow);

        std::array<double, 2> position;
        if (p.control == EnvelopeFilterParams::lfoControl)
        {
            // Smooth 0 jumps, but the 2 ms frequency smoothing below still keeps the jump free of clicks
            position[0] = lfo::wave(p.lfoShape, cycles + p.lfoPhase, p.lfoSmooth, 0.0);
            position[1] = lfo::wave(p.lfoShape, cycles + p.lfoPhase + p.stereoPhase, p.lfoSmooth, 0.0);
            cycles += rate / fs;
        }
        else if (p.control == EnvelopeFilterParams::pedal)
            position = { pedalNow, pedalNow };
        else
            position[0] = position[1] = p.down ? 1.0 - envelopePosition : envelopePosition;

        mixNow += slowSmooth * (mixTarget - mixNow);
        outGain += slowSmooth * (outTarget - outGain);
        stage.amount += slowSmooth * ((driveMix > 0.0 ? 1.0 : 0.0) - stage.amount);
        if (driveMix == 0.0 && stage.amount > 0.0 && stage.amount < 1.0e-5)
            stage.clear();   // Drive is off: the plain way, exactly
        for (int c = 0; c < channels; ++c)
        {
            const auto cs = static_cast<size_t>(c);
            const double target = std::log(frequencyAt(p, position[cs]));
            logFreq[cs] = first ? target : logFreq[cs] + freqSmooth * (target - logFreq[cs]);
            const double g = std::tan(pi * std::min(std::exp(logFreq[cs]), maxFreq) / fs);

            double dry = c == 0 ? l : r;
            double v = dry;
            if (stage.amount > 0.0)
            {
                const auto o4 = stage.run(c, dry, [&](float x4) { return static_cast<float>(driven(x4)); });
                v += stage.amount * (o4[0] - v);
                dry += stage.amount * (o4[1] - dry);
            }
            const auto o = tick(svf[cs][0], v, g, k);
            double y;
            switch (p.type)
            {
                case EnvelopeFilterParams::wah: y = 2.0 * k * o.band + 0.25 * o.low; break;
                case EnvelopeFilterParams::bandPass: y = p.steep ? k * tick(svf[cs][1], k * o.band, g, k).band : k * o.band; break;
                case EnvelopeFilterParams::highPass: y = p.steep ? tick(svf[cs][1], o.high, g, k2).high : o.high; break;
                case EnvelopeFilterParams::peak: y = v + 3.0 * k * o.band; break;
                case EnvelopeFilterParams::notch: y = v - k * o.band; break;
                default: y = p.steep ? tick(svf[cs][1], o.low, g, k2).low : o.low; break;
            }
            out[c][i] = static_cast<float>(((1.0 - mixNow) * dry + mixNow * y) * outGain);
        }
        if (! stereo)
            logFreq[1] = logFreq[0];
        first = false;
    }
    if (! (synced && transport.playing) && cycles > 1048576.0)
        cycles -= 1048576.0;
}

} // namespace tp
