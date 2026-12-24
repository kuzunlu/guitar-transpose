#include "tp/ReverbEngine.h"

#include "Biquad.h"
#include "PitchShifter.h"
#include "ReverbNetwork.h"
#include "VintageRing.h"

#include <algorithm>
#include <cmath>

namespace tp
{

namespace
{
constexpr double pi = 3.14159265358979323846;

constexpr int linesPerSide = detail::ReverbNetwork::lines;
constexpr int bands = 10;                 // octave bands 31.25 Hz ... 16 kHz in every loop
constexpr double firstBandHz = 31.25;
constexpr int diffusers = 4;
constexpr int earlyTaps = 24;            // early reflections per side
constexpr int nearTaps = 7;              // the first of them keep more highs than the rest
constexpr double earlyBlurMs[2][3] = { { 1.31, 3.17, 5.43 }, { 1.47, 2.89, 5.87 } };   // allpasses that blur them: real walls are rough
constexpr double earlyBlur = 0.6;
constexpr double maxPredelayMs = 500.0;
constexpr double maxMeanMs = 70.0;        // Modern: mean line length at Space 100 %
constexpr double maxModMs = 4.0;          // modulation depth at Character 100 % (chorus-like)
constexpr double baseModMs = 0.25;        // the networks always move this little: too little to hear as movement, but the
                                          // single tones of the tail no longer ring

// Modern, Plate, Chamber and Shimmer: line lengths against the mean, different on each side so the two sides are
// unrelated.
double lineRatio(int side, int line)
{
    // evenly spread steps from 0.55 to 1.6, each moved a little, so no two lengths share a simple ratio
    const double wander = 0.38 * std::sin(2.399963 * (line + 1) + 1.7 * side);
    return 0.55 * std::pow(1.6 / 0.55, (line + 0.5 * side + wander) / linesPerSide);
}
constexpr double diffuserMs[2][diffusers] = { { 4.771, 3.595, 12.73, 9.307 }, { 4.453, 3.721, 13.27, 8.893 } };

// Vintage, type Classic: a figure-eight tank in the style of early digital reverbs (lengths in samples at 29761 Hz, as in
// J. Dattorro, "Effect Design Part 1", 1997). Two branches feed each other; the output is tapped inside them.
constexpr double vintageRate = 29761.0;
constexpr int vintageIn[diffusers] = { 142, 107, 379, 277 };
constexpr int vintageBranch[2][4] = { { 672, 4453, 1800, 3720 }, { 908, 4217, 2656, 3163 } };   // mod allpass, delay, allpass, delay
struct Tap
{
    int branch, part, at;   // part: 1 = first delay, 2 = allpass, 3 = second delay
    double sign;
};
constexpr Tap vintageTaps[2][7] = {
    { { 1, 1, 266, 1 }, { 1, 1, 2974, 1 }, { 1, 2, 1913, -1 }, { 1, 3, 1996, 1 }, { 0, 1, 1990, -1 }, { 0, 2, 187, -1 }, { 0, 3, 1066, -1 } },
    { { 0, 1, 353, 1 }, { 0, 1, 3627, 1 }, { 0, 2, 1228, -1 }, { 0, 3, 2673, 1 }, { 1, 1, 2111, -1 }, { 1, 2, 335, -1 }, { 1, 3, 121, -1 } }
};

// Vintage, types Hall, Plate and Room: the ring's lengths in ms at size 1, and its size at Space 0 % and 100 %
struct RingType
{
    double delay[detail::VintageRing::stages], moving[detail::VintageRing::stages], still[detail::VintageRing::stages];
    double smallest, biggest;
    double early;       // level of the early reflections
    double decay;       // against the other styles
    double low;         // how much longer (or shorter) the lows ring, at Space 100 %
    double diffusion;   // of the ring's allpasses at Thickness 50 %
    double gain;        // about as loud as the other styles
};
constexpr RingType ringTypes[3] = {
    // a big hall: long delays, it opens slowly
    { { 97.3, 71.9, 113.9, 83.3, 61.7, 104.3, 77.1, 91.1 }, { 15.7, 23.3, 12.1, 19.9, 26.9, 13.7, 21.1, 17.3 },
      { 47.9, 38.3, 29.3, 53.9, 34.1, 43.1, 57.7, 31.7 }, 0.30, 1.10, 0.4, 1.0, 0.45, 0.60, 1.40 },
    // a digital plate: dense at once, no reflections
    { { 31.3, 22.7, 38.9, 27.1, 19.3, 34.7, 24.1, 29.3 }, { 6.1, 8.9, 4.7, 7.9, 10.3, 5.3, 9.7, 6.7 },
      { 17.9, 13.3, 21.1, 11.9, 19.7, 15.1, 23.3, 12.7 }, 0.55, 1.30, 0.0, 1.0, -0.15, 0.65, 1.25 },
    // a room: strong reflections, a shorter tail
    { { 43.1, 29.9, 51.7, 36.7, 25.3, 47.9, 33.1, 39.7 }, { 5.3, 7.3, 4.1, 6.7, 8.3, 4.7, 7.9, 5.9 },
      { 13.7, 10.1, 16.3, 9.1, 15.1, 11.3, 17.9, 9.7 }, 0.35, 1.30, 0.9, 0.7, 0.1, 0.55, 0.75 }
};
constexpr double maxRingDelayMs = 114.0 * 1.1 * 1.04, maxRingAllpassMs = 58.0 * 1.1 * 1.04;
constexpr double maxRingModMs = 2.5;     // movement at Character 100 %
const RingType& ringType(const ReverbParams& p)
{
    return ringTypes[static_cast<size_t>(std::clamp(p.vintageType, 0, 2))];
}
bool isRing(const ReverbParams& p) { return p.style == ReverbParams::vintage && p.vintageType != ReverbParams::vintageClassic; }
bool isClassic(const ReverbParams& p) { return p.style == ReverbParams::vintage && p.vintageType == ReverbParams::vintageClassic; }
double ringSize(const RingType& type, double space) { return type.smallest * std::pow(type.biggest / type.smallest, std::clamp(space, 0.0, 1.0)); }

// The Era switch, for every Vintage type.
struct EraSound
{
    double hz;       // the converters' top
    double steps;    // of the loudest sound in a range
    double amount;   // 0: no converters
    double tone;     // dB on the highs
    double highs;    // the highs' decay is raised to this power: above 1 they die faster
    double low;      // the lows ring this much longer
};
constexpr EraSound eras[3] = { { 8500.0, 128.0, 1.0, -2.0, 1.6, 1.15 }, { 14500.0, 512.0, 1.0, 2.0, 0.75, 1.0 }, { 20000.0, 4096.0, 0.0, 0.0, 1.0, 1.0 } };
const EraSound& eraOf(const ReverbParams& p) { return eras[static_cast<size_t>(std::clamp(p.era, 0, 2))]; }

// Spring: every echo runs through a long chain of stretched allpasses, so it comes back as a chirp (highs later than
// lows), as in a real spring tank (V. Valimaki, J. Parker, J. S. Abel, "Parametric spring reverberation effect", 2010).
constexpr int springs = 2;               // springs per side
constexpr int springStages = 80;         // allpasses per spring
constexpr double springHz = 4500.0;      // a spring passes little above this
constexpr double springMaxMs = 55.0;     // the shortest spring's delay at Space 100 %
constexpr double springA[2][springs] = { { 0.62, 0.55 }, { 0.60, 0.57 } };
constexpr double springRatio[2][springs] = { { 1.0, 1.37 }, { 1.11, 1.53 } };

// Plate: in steel the highs run faster than the lows. A chain of first-order allpasses holds the lows back.
constexpr int plateStages = 40;
constexpr double plateHz = 800.0;        // the lows are late by plateStages / (pi x plateHz) = 16 ms

// Cloud: four long allpasses in front of the network, so the sound swells up slowly
constexpr int swellers = 4;
constexpr double swellMs[2][swellers] = { { 41.3, 67.9, 97.1, 139.7 }, { 45.1, 63.7, 103.3, 133.9 } };   // at Space 100 %

// Reverse: every note swells up and stops: a row of echoes that get louder and closer together, blurred
constexpr int reverseTaps = 56;
constexpr double maxReverseMs = 2000.0;
double reverseMs(const ReverbParams& p)
{
    return std::clamp(150.0 * std::pow(8.0, std::clamp(static_cast<double>(p.space), 0.0, 1.0))
                          * std::clamp(static_cast<double>(p.decayRate), 0.25, 4.0), 60.0, maxReverseMs);
}

// Shimmer: the reverb's output, pitched by a shifter (detail::Shifter, the Delay's), is fed back into its input

double centre(int band)
{
    return firstBandHz * std::pow(2.0, band);
}

// How long a spring's allpass chain holds a frequency, in samples. stretch: each allpass delays by z^-stretch.
double springDelay(double a, int stretch, double freq, double fs)
{
    const double w = 2.0 * pi * freq / fs * stretch;
    return springStages * stretch * (1.0 - a * a) / (1.0 + 2.0 * a * std::cos(w) + a * a);
}

// The filter of a graphic-EQ band at a gain: low shelf, 8 bells 1.5 octaves wide, high shelf.
void designBand(detail::Biquad& f, int band, double gainDb, double fs)
{
    if (band == 0)
        f.design(detail::Biquad::lowShelf, centre(0) * std::sqrt(2.0), gainDb, 0.7071, fs);
    else if (band == bands - 1)
        f.design(detail::Biquad::highShelf, centre(bands - 1) / std::sqrt(2.0), gainDb, 0.7071, fs);
    else
        f.design(detail::Biquad::peak, centre(band), gainDb, 0.92, fs);
}

// Mean line length (Modern, Plate) or size of the Vintage tank against its original (Vintage).
double sizeOf(int style, double space)
{
    space = std::clamp(space, 0.0, 1.0);
    if (style == ReverbParams::spring)
        return springMaxMs / 3.0 * std::pow(3.0, space);   // 18 ... 55 ms: the delay of one spring
    if (style == ReverbParams::chamber)
        return 8.0 * std::pow(5.5, space);              // 8 ... 44 ms: a hard-walled room, smaller than a hall
    if (style == ReverbParams::plate)
        return 14.0 * std::pow(2.5, space);             // 14 ... 35 ms: a steel plate has its single tones very close together
    if (style == ReverbParams::cloud)
        return 28.0 * std::pow(maxMeanMs / 28.0, space);    // 28 ... 70 ms: always big
    if (style == ReverbParams::reverse)
        return 20.0;                                    // only a short tail after the swell
    if (style == ReverbParams::vintage)
        return 0.18 * std::pow(1.0 / 0.18, space);      // 0.18 ... 1 x the original tank
    return 8.0 * std::pow(maxMeanMs / 8.0, space);      // 8 ms (small ambience) ... 70 ms (cathedral)
}

// The size the early reflections and the input diffusers are made for, ms.
double earlySize(double space)
{
    return 5.0 * std::pow(maxMeanMs / 5.0, std::clamp(space, 0.0, 1.0));
}

// A delay line with whole-sample and interpolated reads. read(k) is the sample written k samples ago.
struct Delay
{
    std::vector<float> buf;
    int64_t mask = 0, w = 0;

    void allocate(double samples)
    {
        int64_t size = 1;
        while (size < static_cast<int64_t>(samples) + 8)
            size *= 2;
        buf.assign(static_cast<size_t>(size), 0.0f);
        mask = size - 1;
        w = 0;
    }
    void clear() { std::fill(buf.begin(), buf.end(), 0.0f); }
    void write(float x) { buf[static_cast<size_t>(w++ & mask)] = x; }
    float read(int64_t k) const { return buf[static_cast<size_t>((w - k) & mask)]; }

    float readFrac(double k) const   // cubic Lagrange
    {
        const double whole = std::floor(k);
        const auto i = static_cast<int64_t>(whole);
        const double t = 1.0 - (k - whole);   // position between read(i + 1) and read(i)
        const double ym1 = read(i + 2), y0 = read(i + 1), y1 = read(i), y2 = read(i - 1);
        const double c0 = y0, c1 = y1 - ym1 / 3.0 - y0 / 2.0 - y2 / 6.0;
        const double c2 = (ym1 + y1) / 2.0 - y0, c3 = (y2 - ym1) / 6.0 + (y0 - y1) / 2.0;
        return static_cast<float>(((c3 * t + c2) * t + c1) * t + c0);
    }

    // Schroeder allpass through this buffer
    float allpass(float x, double length, double g)
    {
        const double out = length == std::floor(length) ? read(static_cast<int64_t>(length)) : readFrac(length);
        const double v = x + g * out;
        write(static_cast<float>(v));
        return static_cast<float>(out - g * v);
    }
};

struct Spring
{
    Delay d;
    std::vector<float> stages;   // the allpass chain's state: springStages blocks of `stretch` samples
    std::array<detail::Biquad, bands> eq;
    detail::Biquad lowPass;
    double length = 1000.0, target = 1000.0;
    double modPhase = 0.0, modStep = 0.0;
};

struct VintageBranch
{
    Delay modAp, first, ap, second;
    std::array<detail::Biquad, bands> eq;
    double modPhase = 0.0, modStep = 0.0;
    float out = 0.0f;
    // the random movement: from one place to the next, 2 x faster than the wave
    uint32_t seed = 1;
    double from = 0.0, to = 0.0, place = 0.0;

    double wander()
    {
        if ((place += modStep / pi) >= 1.0)
        {
            place -= 1.0;
            from = to;
            seed ^= seed << 13;
            seed ^= seed >> 17;
            seed ^= seed << 5;
            to = static_cast<double>(seed & 0xffffffu) / 8388608.0 - 1.0;
        }
        return from + (to - from) * place * place * (3.0 - 2.0 * place);
    }
};

// A row of echoes. When it changes, the old and the new row cross over, so a moved knob does not click.
template <size_t count>
struct Taps
{
    std::array<int, count> delay {}, nextDelay {}, wantedDelay {};
    std::array<float, count> gain {}, nextGain {}, wantedGain {};
    float fade = 1.0f;

    void jump()
    {
        delay = wantedDelay;
        gain = wantedGain;
        fade = 1.0f;
    }
    void check()   // now and then: start to cross over if something changed
    {
        if (fade >= 1.0f && (delay != wantedDelay || gain != wantedGain))
        {
            nextDelay = wantedDelay;
            nextGain = wantedGain;
            fade = 0.0f;
        }
    }
    // The echoes from ... to - 1 of a line, `extra` samples later.
    double read(const Delay& line, int extra, size_t from, size_t to) const
    {
        double sum = 0.0;
        for (size_t j = from; j < to; ++j)
            sum += gain[j] * line.read(extra + delay[j] + 1);
        if (fade < 1.0f)
        {
            double next = 0.0;
            for (size_t j = from; j < to; ++j)
                next += nextGain[j] * line.read(extra + nextDelay[j] + 1);
            sum += fade * (next - sum);
        }
        return sum;
    }
    void step(float part)
    {
        if (fade < 1.0f && (fade += part) >= 1.0f)
        {
            delay = nextDelay;
            gain = nextGain;
            fade = 1.0f;
        }
    }
};

struct Tank
{
    // Modern, Plate, Chamber and Shimmer
    detail::ReverbNetwork network;
    // all styles
    std::array<Delay, diffusers> diffuser;
    std::array<Delay, 3> blur;   // of the early reflections
    Taps<earlyTaps> early;
    double earlyLo = 0.0, farLo = 0.0, bandLo = 0.0;
    // Vintage
    detail::VintageRing ring;
    detail::OldConverter converter;
    std::array<VintageBranch, 2> branch;   // type Classic
    double vScale = 1.0, vTarget = 1.0;   // Classic: the size it has now, and where it glides to
    // Spring
    std::array<Spring, springs> spring;
    detail::Biquad springHighPass;   // a spring carries little bass
    detail::Biquad rumble;           // the other styles: nothing below hearing goes into the tail, where it would pile up
    // Shimmer
    detail::Shifter shifter;   // pitches the late output
    float pitched = 0.0f;      // the shifter's last output, fed into the tank
    // Plate, Cloud, Reverse
    std::array<float, plateStages> plate {};
    std::array<Delay, swellers> swell;
    Taps<reverseTaps> swelling;
};
} // namespace

struct ReverbEngine::Impl
{
    double fs = 48000.0;
    ReverbParams params;
    OutputEq outputEq;
    float* wetTap = nullptr;   // the reverb sound alone, for the Output EQ's view
    bool prepared = false, curveDirty = true, snap = false;   // snap: empty tank, jump to the new lengths
    // cross-feed, side level, mix, input left/right, output left/right: they ramp per sample, so moves never zipper
    std::array<double, 7> ramp {};
    bool rampSnap = true;
    int style = ReverbParams::modern;

    std::array<Tank, 2> tanks;
    std::array<Delay, 2> predelay;   // also feeds the early reflections

    std::array<std::array<double, bands>, bands> inverse {};   // graphic EQ: band gains from target dB at the centres
    std::array<double, bands> decayTarget {}, decayNow {};      // T60 per band, seconds; what the loops use glides to the target
    double toneTarget = 0.0, toneNow = 0.0;                     // Brightness: the shelf on the wet output, dB
    int glideWait = 0;                                          // samples until these two move their next step

    double inputGain = 1.0;   // fades to 0 while frozen
    double modDepth = 0.0, lateGain = 0.0, earlyGain = 0.0;            // they glide to their targets: a step clicks
    detail::OctaveBands octaves;
    detail::ReverbNetwork::Settings network;
    std::array<double, bands> readLoss {};   // what one trip loses by reading between the samples, dB
    double earlySizeNow = 30.0;              // what the input diffusers are made for now, ms
    double modTarget = 0.0, lateTarget = 0.0, earlyTarget = 0.0;
    double earlyCoef = 0.0, bandCoef = 1.0;
    // of the input, of the network's lines, of the ring; and the saturation in the loops: they glide to their targets
    enum { inputDiffusion, loopDiffusion, ringDiffusion, saturation, smoothCount };
    std::array<double, smoothCount> smooth {}, smoothTarget {};
    std::array<detail::Biquad, 2> tone;   // brightness on the wet output
    int stretch = 5, stagePos = 0;        // Spring: delay of each allpass, and where the chains are now
    detail::VintageRing::Settings ring;
    double blendTarget = 0.0;   // Vintage: chorus ... random movement
    double eraHzNow = 20000.0, eraStepsNow = 4096.0, eraAmountNow = 0.0;   // they glide to the Era's values
    double shimmerMix = 0.0, shimmerRatio = 2.0;   // Shimmer: pitched feedback, pitch ratio

    // ducking and Auto Gate follow the input
    double envelope = 0.0, gateEnvelope = 0.0, peak = 0.0, duckGain = 1.0, gateGain = 1.0;
    int gateHold = 0;

    void prepare(double sampleRate);
    void update();
    void updateLoops();
    bool glideFilters(double part);
    void glideEra(double part);
    void loopEq(std::array<detail::Biquad, bands>& eq, double length);
    void loopEq(std::array<detail::Biquad, bands>& eq, const std::array<double, bands>& length,
                const std::array<double, bands>& lossDb);
    float vintageLate(Tank& tank, int side, float u, bool frozen, double saturation);
    float springLate(Tank& tank, int side, float u, bool frozen, double saturation);
};

ReverbEngine::ReverbEngine() : impl(std::make_unique<Impl>()) {}
ReverbEngine::~ReverbEngine() = default;

void ReverbEngine::prepare(double sampleRate, int /*maxBlockSize*/)
{
    impl->prepare(sampleRate);
}

void ReverbEngine::Impl::prepare(double sampleRate)
{
    fs = sampleRate;
    const double modMax = 2.0 * (maxModMs + 0.4) * 1e-3 * fs + 8;   // a read reaches up to twice the depth past the length
    const double vintageMax = fs / vintageRate * 1.05;   // the Vintage tank at full size, either side
    for (int side = 0; side < 2; ++side)
    {
        auto& tank = tanks[static_cast<size_t>(side)];
        tank.network.allocate(maxMeanMs * 1e-3 * fs * 1.7, modMax, side);
        for (int d = 0; d < diffusers; ++d)
            tank.diffuser[static_cast<size_t>(d)].allocate(std::max(diffuserMs[side][d] * 2e-3 * fs, vintageIn[d] * vintageMax * 1.5));
        for (int b = 0; b < 2; ++b)
        {
            auto& br = tank.branch[static_cast<size_t>(b)];
            br.modAp.allocate(vintageBranch[b][0] * vintageMax + modMax);
            br.first.allocate(vintageBranch[b][1] * vintageMax);
            br.ap.allocate(vintageBranch[b][2] * vintageMax);
            br.second.allocate(vintageBranch[b][3] * vintageMax);
            br.modStep = 2.0 * pi * (0.5 + 0.23 * b + 0.07 * side) / fs;
            br.modPhase = 1.3 * b + 0.4 * side;
            br.seed = 0x9e3779b9u * static_cast<uint32_t>(71 + b + 2 * side);
        }
        tank.ring.allocate(maxRingDelayMs * 1e-3 * fs, maxRingAllpassMs * 1e-3 * fs, modMax, side);
        for (size_t d = 0; d < swellers; ++d)
            tank.swell[d].allocate(swellMs[side][d] * 1e-3 * fs + modMax);
        for (size_t d = 0; d < tank.blur.size(); ++d)
            tank.blur[d].allocate(earlyBlurMs[side][d] * 1e-3 * fs);
        tank.shifter.allocate(fs, 4.0);   // up to +24 semitones
        stretch = std::max(1, static_cast<int>(std::lround(fs / (2.0 * springHz))));
        for (int k = 0; k < springs; ++k)
        {
            auto& sp = tank.spring[static_cast<size_t>(k)];
            sp.d.allocate(springMaxMs * 1e-3 * fs * springRatio[side][k] + modMax);
            sp.stages.assign(static_cast<size_t>(springStages * stretch), 0.0f);
            sp.modStep = 2.0 * pi * (0.31 + 0.19 * k + 0.07 * side) / fs;
            sp.modPhase = 0.9 * k + 2.1 * side;
        }
    }
    stagePos = 0;
    for (auto& p : predelay)
        p.allocate((maxPredelayMs + maxReverseMs) * 1e-3 * fs);   // predelay + the longest early reflection or Reverse swell

    // graphic EQ: response (dB) of each band filter at each centre, per dB of gain; then its inverse
    constexpr double proto = 6.0;
    std::array<std::array<double, 2 * bands>, bands> m {};
    for (int k = 0; k < bands; ++k)
    {
        for (int b = 0; b < bands; ++b)
        {
            detail::Biquad f;
            designBand(f, b, proto, fs);
            m[static_cast<size_t>(k)][static_cast<size_t>(b)] = f.responseDb(std::min(centre(k), 0.45 * fs), fs) / proto;
        }
        for (int b = 0; b < bands; ++b)
            m[static_cast<size_t>(k)][static_cast<size_t>(bands + b)] = k == b ? 1.0 : 0.0;
    }
    for (int c = 0; c < bands; ++c)   // Gauss-Jordan with partial pivoting
    {
        int best = c;
        for (int r = c + 1; r < bands; ++r)
            if (std::abs(m[static_cast<size_t>(r)][static_cast<size_t>(c)]) > std::abs(m[static_cast<size_t>(best)][static_cast<size_t>(c)]))
                best = r;
        std::swap(m[static_cast<size_t>(c)], m[static_cast<size_t>(best)]);
        const double p = m[static_cast<size_t>(c)][static_cast<size_t>(c)];
        for (auto& v : m[static_cast<size_t>(c)])
            v /= p;
        for (int r = 0; r < bands; ++r)
        {
            if (r == c)
                continue;
            const double f = m[static_cast<size_t>(r)][static_cast<size_t>(c)];
            for (int k = 0; k < 2 * bands; ++k)
                m[static_cast<size_t>(r)][static_cast<size_t>(k)] -= f * m[static_cast<size_t>(c)][static_cast<size_t>(k)];
        }
    }
    for (int r = 0; r < bands; ++r)
        for (int k = 0; k < bands; ++k)
            inverse[static_cast<size_t>(r)][static_cast<size_t>(k)] = m[static_cast<size_t>(r)][static_cast<size_t>(bands + k)];

    octaves.prepare(fs);
    for (auto& tank : tanks)
        tank.rumble.design(detail::Biquad::highPass, 30.0, 0.0, 0.7071, fs);
    for (int k = 0; k < bands; ++k)
        readLoss[static_cast<size_t>(k)] = detail::SincTable::get().meanLossDb(std::min(centre(k), 11000.0) / fs);   // not more: it would lift 12 kHz
    outputEq.prepare(fs);
    prepared = true;
    update();
    modDepth = modTarget;
    lateGain = lateTarget;
    earlyGain = earlyTarget;
    glideFilters(1.0);
    glideEra(1.0);
    smooth = smoothTarget;
    ring.blend = blendTarget;
    earlySizeNow = earlySize(params.space);
    for (auto& tank : tanks)   // start at the target lengths, no glide
    {
        tank.early.jump();
        tank.swelling.jump();
        tank.network.jumpToTargets();
        tank.ring.jumpToTargets();
        tank.vScale = tank.vTarget;
        for (auto& sp : tank.spring)
            sp.length = sp.target;
    }
    updateLoops();
}

void ReverbEngine::setParams(const ReverbParams& p)
{
    if (p == impl->params)
        return;
    const bool otherTank = p.style != impl->params.style || (p.style == ReverbParams::vintage && p.vintageType != impl->params.vintageType);
    if (otherTank && impl->prepared)
    {
        reset();   // a new tank: start empty, at its own lengths
        impl->snap = true;
    }
    impl->params = p;
    impl->curveDirty = true;
    impl->outputEq.setBands(p.outputEq);
}

void ReverbEngine::setWetTap(float* mono)
{
    impl->wetTap = mono;
}

void ReverbEngine::reset()
{
    for (auto& tank : impl->tanks)
    {
        tank.network.clear();
        tank.ring.clear();
        tank.converter.clear();
        for (auto& sp : tank.spring)
        {
            sp.d.clear();
            std::fill(sp.stages.begin(), sp.stages.end(), 0.0f);
            for (auto& f : sp.eq)
                f.clear();
            sp.lowPass.clear();
        }
        tank.springHighPass.clear();
        tank.rumble.clear();
        tank.shifter.clear();
        tank.pitched = 0.0f;
        for (auto& d : tank.diffuser)
            d.clear();
        for (auto& d : tank.blur)
            d.clear();
        for (auto& d : tank.swell)
            d.clear();
        tank.plate.fill(0.0f);
        for (auto& br : tank.branch)
        {
            for (auto* d : { &br.modAp, &br.first, &br.ap, &br.second })
                d->clear();
            for (auto& f : br.eq)
                f.clear();
            br.out = 0.0f;
        }
        tank.earlyLo = tank.farLo = tank.bandLo = 0.0;
    }
    for (auto& p : impl->predelay)
        p.clear();
    for (auto& t : impl->tone)
        t.clear();
    impl->outputEq.reset();
    impl->rampSnap = true;
    impl->envelope = impl->gateEnvelope = impl->peak = 0.0;
    impl->duckGain = impl->gateGain = 1.0;
    impl->gateHold = 0;
}

double ReverbEngine::swellSeconds(const ReverbParams& p)
{
    return p.style == ReverbParams::reverse ? reverseMs(p) / 1000.0 : 0.0;
}

double ReverbEngine::targetDecay(const ReverbParams& p, double freq)
{
    double t = 0.2 * std::pow(50.0, std::clamp(static_cast<double>(p.space), 0.0, 1.0));   // 0.2 s ... 10 s
    t *= std::clamp(static_cast<double>(p.decayRate), 0.25, 4.0);

    if (p.style == ReverbParams::reverse)
        t = 0.3 * std::sqrt(t);                  // the tail after the swell: short, so the stop is heard
    if (p.style == ReverbParams::cloud)
        t *= 2.0;                                // always long
    if (isRing(p))
        t *= ringType(p).decay;

    const double low = 1.0 / (1.0 + (freq / 200.0) * (freq / 200.0));
    if (p.style == ReverbParams::plate)
        t *= 1.0 - 0.3 * low;                    // a plate holds little bass
    else if (p.style == ReverbParams::spring)
        t *= 1.0 - 0.5 * low;                    // a spring even less
    else if (p.style == ReverbParams::chamber)
        t *= 1.0 + 0.1 * p.space * low;          // hard walls: the lows die about as fast as the mids
    else if (isRing(p))
        t *= 1.0 + ringType(p).low * p.space * low;
    else
        t *= 1.0 + 0.25 * p.space * low;         // bigger rooms hold their lows a little longer

    // brightness: how fast the highs die (air and wall absorption); a plate stays brighter, a chamber a little
    const double b = std::clamp(static_cast<double>(p.brightness), 0.0, 1.0);
    const double highs = p.style == ReverbParams::plate     ? 0.3 + 0.7 * b
                         : p.style == ReverbParams::chamber ? 0.2 + 0.8 * std::pow(b, 1.2)
                                                            : 0.12 + 0.88 * std::pow(b, 1.3);
    const double aboveMids = 1.0 / (1.0 + (2500.0 / freq) * (2500.0 / freq));
    t *= std::pow(highs, aboveMids);
    if (p.style == ReverbParams::vintage)
    {
        const auto& era = eraOf(p);
        t *= std::pow(0.75 * highs, aboveMids * (era.highs - 1.0)) * (1.0 + (era.low - 1.0) * low);
    }
    if (p.style == ReverbParams::spring)   // nothing much above the spring's top frequency
        t /= 1.0 + std::pow(freq / springHz, 4.0);

    // the Decay Rate EQ, as a curve in dB of the decay factor
    double db = 0.0;
    for (const auto& band : p.decayEq)
    {
        if (! band.enabled)
            continue;
        detail::Biquad f;
        const double gain = band.type == DecayBand::notch ? -20.0 : 20.0 * std::log10(std::clamp(static_cast<double>(band.factor), 0.25, 4.0));
        const int type = band.type == DecayBand::lowShelf ? detail::Biquad::lowShelf
                         : band.type == DecayBand::highShelf ? detail::Biquad::highShelf : detail::Biquad::peak;
        f.design(type, band.freq, gain, band.q, 96000.0);
        db += f.responseDb(freq, 96000.0);
    }
    t *= std::pow(10.0, std::clamp(db, -26.0, 18.0) / 20.0);
    return std::clamp(t, 0.05, 60.0);
}

// Control-rate values from the parameters.
void ReverbEngine::Impl::update()
{
    const auto& p = params;
    style = std::clamp(p.style, 0, ReverbParams::styles - 1);
    const bool spring = style == ReverbParams::spring;
    const double size = sizeOf(style, p.space);
    for (int side = 0; side < 2; ++side)
    {
        auto& tank = tanks[static_cast<size_t>(side)];
        for (int i = 0; i < linesPerSide; ++i)
        {
            // frozen: whole samples, so a trip changes nothing at all
            const double length = size * 1e-3 * fs * lineRatio(side, i);
            tank.network.target[static_cast<size_t>(i)] = p.freeze ? std::round(length) : length;
        }
        const auto& type = ringType(p);
        const double ringScale = ringSize(type, p.space) * 1e-3 * fs * (side == 0 ? 1.0 : 1.037);
        for (size_t i = 0; i < detail::VintageRing::stages; ++i)
        {
            const size_t from = side == 0 ? i : detail::VintageRing::stages - 1 - i;   // the right side runs the other way round
            const double lengths[3] = { type.delay[from] * ringScale, type.moving[from] * ringScale, type.still[from] * ringScale };
            tank.ring.target.delay[i] = p.freeze ? std::round(lengths[0]) : lengths[0];
            tank.ring.target.moving[i] = p.freeze ? std::round(lengths[1]) : lengths[1];
            tank.ring.target.still[i] = lengths[2];
        }
        tank.vTarget = isClassic(p) ? size * fs / vintageRate * (side == 0 ? 1.0 : 1.031) : 1.0;
        for (int k = 0; k < springs; ++k)
        {
            auto& sp = tank.spring[static_cast<size_t>(k)];
            sp.target = size * 1e-3 * fs * springRatio[side][k];
            const double z1 = sp.lowPass.z1, z2 = sp.lowPass.z2;
            sp.lowPass.design(detail::Biquad::lowPass, std::min(0.9 * springHz, 0.45 * fs), 0.0, 0.7071, fs);
            sp.lowPass.z1 = z1;
            sp.lowPass.z2 = z2;
        }
        const double z1 = tank.springHighPass.z1, z2 = tank.springHighPass.z2;
        tank.springHighPass.design(detail::Biquad::highPass, 120.0, 0.0, 0.7071, fs);
        tank.springHighPass.z1 = z1;
        tank.springHighPass.z2 = z2;

        // early reflections: spread over about three line lengths, later and weaker when far away; they come closer and
        // closer together, as in a room
        const double spanMs = std::clamp(3.0 * earlySize(p.space), 6.0, 120.0) * (1.0 + 0.5 * p.distance);
        double energy = 0.0, sum = 0.0;
        for (int j = 0; j < earlyTaps; ++j)
        {
            const double x = (j + 0.6 + 0.45 * std::sin(3.7 * j * j + 2.3 * j + 2.9 * side)) / earlyTaps;
            tank.early.wantedDelay[static_cast<size_t>(j)] = static_cast<int>(spanMs * 1e-3 * fs * std::pow(std::clamp(x, 0.01, 1.0), 0.7));
            // every second one turns against the sum so far, so very deep sound does not add up
            const bool minus = j % 2 == 0 ? std::sin(12.9898 * (j + 1) + 78.233 * side) < 0.0 : sum > 0.0;
            const double g = (minus ? -1.0 : 1.0) / (1.0 + 2.5 * x);
            sum += g;
            tank.early.wantedGain[static_cast<size_t>(j)] = static_cast<float>(g);
            energy += g * g;
        }
        for (auto& g : tank.early.wantedGain)
            g = static_cast<float>(g / std::sqrt(energy));

        // Reverse: up by 34 dB, then nothing
        const double swellSamples = reverseMs(p) * 1e-3 * fs;
        double swellEnergy = 0.0;
        for (int j = 0; j < reverseTaps; ++j)
        {
            const double x = std::pow((j + 0.5 + 0.45 * std::sin(5.3 * j * j + 1.9 * j + 2.1 * side)) / reverseTaps, 0.7);
            const double g = std::pow(10.0, 34.0 * (x - 1.0) / 20.0) * (std::sin(12.9898 * (j + 3) + 78.233 * side) < 0.0 ? -1.0 : 1.0);
            tank.swelling.wantedDelay[static_cast<size_t>(j)] = static_cast<int>(x * swellSamples);
            tank.swelling.wantedGain[static_cast<size_t>(j)] = static_cast<float>(g);
            swellEnergy += g * g;
        }
        for (auto& g : tank.swelling.wantedGain)
            g = static_cast<float>(g / std::sqrt(swellEnergy));
    }

    for (int k = 0; k < bands; ++k)
        decayTarget[static_cast<size_t>(k)] = targetDecay(p, centre(k));

    // input diffusion: denser with Thickness and Distance; a plate and a chamber are dense from the start. A spring
    // close up is not diffused at all, so every pick "drips".
    if (spring)
        smoothTarget[inputDiffusion] = 0.6 * p.distance;
    else
        smoothTarget[inputDiffusion] = std::min(0.8, (style == ReverbParams::plate ? 0.55 : style == ReverbParams::chamber ? 0.45 : 0.3)
                                      + 0.3 * p.thickness + 0.15 * p.distance);
    // the ring's allpasses must not ring longer than the tail at 4 kHz
    const double allpassMs = 40.0 * ringSize(ringType(p), p.space) * (p.vintageType == ReverbParams::vintageHall ? 1.0 : 0.55);
    smoothTarget[ringDiffusion] = std::min(ringType(p).diffusion + 0.2 * (p.thickness - 0.5),
                                                 std::pow(10.0, -3.0 * allpassMs * 1e-3 / (0.5 * decayTarget[7])));
    smoothTarget[loopDiffusion] = style == ReverbParams::plate ? 0.45 + 0.2 * p.thickness : style == ReverbParams::vintage || spring ? 0.0 : 0.5;

    // Shimmer always has a little: its pitched feedback could build up, and this keeps the loops bounded
    smoothTarget[saturation] = p.freeze ? 0.0 : std::max(style == ReverbParams::shimmer ? 0.02 : 0.0, std::max(0.0, p.thickness - 0.5) * 2.0 * 0.6);

    // levels: close = strong early reflections; Character up to 50 % makes them more pronounced. A plate and a spring
    // have none; the early digital reverbs had few; a chamber has many from its hard walls.
    const double earlyStyle = style == ReverbParams::plate || spring || style == ReverbParams::cloud || style == ReverbParams::reverse ? 0.0
                              : isRing(p)                            ? ringType(p).early
                              : style == ReverbParams::vintage       ? 0.5
                              : style == ReverbParams::chamber       ? 1.2
                              : style == ReverbParams::shimmer       ? 0.6
                                                                     : 1.0;
    earlyTarget = earlyStyle * (0.85 - 0.7 * p.distance) * (1.0 + 0.6 * std::min(p.character, 0.5f));
    earlyCoef = 1.0 - std::exp(-2.0 * pi * (12000.0 - 8000.0 * p.distance) * (0.5 + 0.5 * p.brightness) / fs);
    // the early digital reverbs always moved a little; a shimmer hall too
    const double baseMod = isRing(p) ? (p.freeze ? 0.0 : 0.45) : style == ReverbParams::vintage ? 0.4 : style == ReverbParams::shimmer ? 0.3
                           : style == ReverbParams::cloud ? 0.8
                           : spring || p.freeze ? 0.0 : baseModMs;
    modTarget = (baseMod + std::pow(static_cast<double>(p.character), 1.5) * (isRing(p) ? maxRingModMs : maxModMs)) * 1e-3 * fs;
    if (spring)
        modTarget *= 0.5;   // a spring only wobbles a little
    blendTarget = p.movement == ReverbParams::random ? 1.0 : 0.0;

    // Shimmer: how much of the pitched output goes back in; phase step of the shifter's window per sample (a ratio
    // above 1 reads ever closer to the newest sample)
    shimmerMix = style == ReverbParams::shimmer ? 0.6 * std::clamp(static_cast<double>(p.shimmerAmount), 0.0, 1.0) : 0.0;
    shimmerRatio = std::pow(2.0, std::clamp(static_cast<double>(p.shimmerPitch), -12.0, 24.0) / 12.0);
    // Vintage Classic: band-limited input
    bandCoef = isClassic(p) ? 1.0 - std::exp(-2.0 * pi * (7000.0 + 6000.0 * p.brightness) / fs) : 1.0;

    // the late level, so long and short spaces are about as loud (the tail's energy grows with decay / loop length)
    const double loop = isRing(p) ? 0.15 * ringSize(ringType(p), p.space) * fs
                        : style == ReverbParams::vintage ? 2.0 * 10645.0 * tanks[0].vTarget
                        : spring                       ? 1.2 * size * 1e-3 * fs + springStages * stretch
                                                       : size * 1e-3 * fs;
    // A spring's sound is mostly its first, direct chirp, so its level hardly grows with the decay.
    constexpr double styleGains[] = { 1.3, 0.45, 3.3, 1.1, 0.54, 2.4, 3.3, 1.0 };   // about equally loud
    const double styleGain = isRing(p) ? ringType(p).gain : styleGains[style];
    lateTarget = styleGain * std::pow(fs * targetDecay(p, 1000.0) / (6.91 * loop), spring ? -0.05 : -0.35);

    if (style == ReverbParams::reverse)
        lateTarget = 0.6;   // the swell itself, whose level does not depend on its length

    toneTarget = (p.brightness - 0.6) * 15.0 + (style == ReverbParams::vintage ? eraOf(p).tone : 0.0);
}

// Vintage: moves the converters' values a part (0 ... 1) of the way to the Era's.
void ReverbEngine::Impl::glideEra(double part)
{
    const auto& era = eraOf(params);
    const double amount = style == ReverbParams::vintage ? era.amount : 0.0;
    if (part < 1.0 && eraAmountNow == amount && (amount == 0.0 || (eraHzNow == era.hz && eraStepsNow == era.steps)))
        return;
    if (eraAmountNow == 0.0)   // nothing to hear yet: start at the new Era's values
    {
        eraHzNow = era.hz;
        eraStepsNow = era.steps;
    }
    auto glide = [part](double& now, double goal, double close) { now = part >= 1.0 || std::abs(goal - now) < close ? goal : now + part * (goal - now); };
    if (amount > 0.0)   // on the way out the values stay and only the amount goes
    {
        glide(eraHzNow, era.hz, 1.0);
        glide(eraStepsNow, era.steps, 0.5);
    }
    glide(eraAmountNow, amount, 0.001);
    for (auto& tank : tanks)
        tank.converter.design(eraHzNow, fs);
}

// Moves the decay times and the brightness shelf a part (0 ... 1) of the way to their targets. A step in these
// filters clicks. Returns whether anything moved.
bool ReverbEngine::Impl::glideFilters(double part)
{
    bool moved = false;
    for (size_t k = 0; k < bands; ++k)
        if (decayNow[k] != decayTarget[k])
        {
            const double ratio = decayTarget[k] / std::max(decayNow[k], 1.0e-3);
            decayNow[k] = part >= 1.0 || std::abs(ratio - 1.0) < 1.0e-3 ? decayTarget[k] : std::max(decayNow[k], 1.0e-3) * std::pow(ratio, part);
            moved = true;
        }
    if (toneNow != toneTarget)
    {
        toneNow = part >= 1.0 || std::abs(toneTarget - toneNow) < 0.01 ? toneTarget : toneNow + part * (toneTarget - toneNow);
        moved = true;
    }
    if (part >= 1.0 || moved)
        for (auto& t : tone)
            t.design(detail::Biquad::highShelf, 5000.0, toneNow, 0.7071, fs);
    return moved;
}

// One loop EQ: gain per pass = -60 dB x loop length / T60, per band.
void ReverbEngine::Impl::loopEq(std::array<detail::Biquad, bands>& eq, double length)
{
    std::array<double, bands> lengths {}, none {};
    lengths.fill(length);
    loopEq(eq, lengths, none);
}

// The same, with a loop length per band and a loss per band (dB, <= 0) that the loop already has without the EQ.
void ReverbEngine::Impl::loopEq(std::array<detail::Biquad, bands>& eq, const std::array<double, bands>& length,
                                const std::array<double, bands>& lossDb)
{
    std::array<double, bands> t {};
    for (int k = 0; k < bands; ++k)
    {
        const auto i = static_cast<size_t>(k);
        t[i] = std::clamp(-60.0 * length[i] / (fs * decayNow[i]) - lossDb[i], -40.0, 0.0);
    }
    for (int b = 0; b < bands; ++b)
    {
        double g = 0.0;
        for (int k = 0; k < bands; ++k)
            g += inverse[static_cast<size_t>(b)][static_cast<size_t>(k)] * t[static_cast<size_t>(k)];
        auto& f = eq[static_cast<size_t>(b)];
        const double z1 = f.z1, z2 = f.z2;
        designBand(f, b, g, fs);
        f.z1 = z1;
        f.z2 = z2;
    }
}

void ReverbEngine::Impl::updateLoops()
{
    for (auto& tank : tanks)
    {
        if (isRing(params))
        {
            const auto& len = tank.ring.length;
            for (size_t i = 0; i < detail::VintageRing::stages; ++i)
            {
                const double length = 1.06 * (len.delay[i] + len.moving[i] + len.still[i]);   // an allpass holds the sound a little longer than its length
                std::array<double, bands> t {};
                for (size_t k = 0; k < bands; ++k)
                    t[k] = std::clamp(-60.0 * length / (fs * decayNow[k]) - 1.5 * readLoss[k], -40.0, 0.0);
                for (int b = 0; b < bands; ++b)
                {
                    double g = 0.0;
                    for (size_t k = 0; k < bands; ++k)
                        g += inverse[static_cast<size_t>(b)][k] * t[k];
                    tank.ring.setEq(static_cast<int>(i), b, octaves.design(b, g));
                }
            }
        }
        else if (style == ReverbParams::vintage)
            for (int b = 0; b < 2; ++b)
            {
                double length = 0.0;
                for (int part = 0; part < 4; ++part)
                    length += vintageBranch[b][part] * tank.vScale;
                loopEq(tank.branch[static_cast<size_t>(b)].eq, 1.12 * length);   // the allpasses hold the sound a little longer
            }
        else if (style == ReverbParams::spring)
        {
            const int side = &tank == &tanks[1] ? 1 : 0;
            for (int k = 0; k < springs; ++k)
            {
                auto& sp = tank.spring[static_cast<size_t>(k)];
                std::array<double, bands> lengths {}, loss {};
                for (int b = 0; b < bands; ++b)
                {
                    const double f = std::min(centre(b), 0.45 * fs);
                    lengths[static_cast<size_t>(b)] = sp.length + springDelay(springA[side][k], stretch, f, fs);
                    loss[static_cast<size_t>(b)] = sp.lowPass.responseDb(f, fs);
                }
                loopEq(sp.eq, lengths, loss);
            }
        }
        else
        {
            // the allpass in the lines adds delay
            const double longer = smoothTarget[loopDiffusion] > 0.0 ? 1.0 + 1.15 * detail::ReverbNetwork::diffuserPart : 1.0;
            for (int i = 0; i < linesPerSide; ++i)
            {
                std::array<double, bands> t {};
                for (size_t k = 0; k < bands; ++k)
                    t[k] = std::clamp(-60.0 * tank.network.length[static_cast<size_t>(i)] * longer / (fs * decayNow[k]) - readLoss[k], -40.0, 0.0);
                for (int b = 0; b < bands; ++b)
                {
                    double g = 0.0;
                    for (size_t k = 0; k < bands; ++k)
                        g += inverse[static_cast<size_t>(b)][k] * t[k];
                    tank.network.setEq(i, b, octaves.design(b, g));
                }
            }
        }
    }
}

// Vintage Classic: two branches in a figure eight, each a modulated allpass, a delay, the loop EQ, an allpass and a delay.
float ReverbEngine::Impl::vintageLate(Tank& tank, int side, float u, bool frozen, double saturation)
{
    const bool moves = tank.vScale != tank.vTarget;   // then every place is read between the samples, or each step would click
    if (moves)
    {
        tank.vScale += (tank.vTarget - tank.vScale) / (0.15 * fs);
        if (std::abs(tank.vScale - tank.vTarget) < 1.0e-5 * tank.vTarget)
            tank.vScale = tank.vTarget;
    }
    const double s = tank.vScale;
    auto read = [moves](const Delay& d, double at) { return moves ? d.readFrac(std::max(2.0, at)) : d.read(static_cast<int64_t>(at)); };
    const float feedA = tank.branch[1].out, feedB = tank.branch[0].out;
    for (int b = 0; b < 2; ++b)
    {
        auto& br = tank.branch[static_cast<size_t>(b)];
        const auto& len = vintageBranch[b];
        br.modPhase += br.modStep;
        const double wave = ring.blend < 1.0 ? (1.0 - ring.blend) * std::sin(br.modPhase) : 0.0;
        const double moved = wave + (ring.blend > 0.0 ? ring.blend * br.wander() : 0.0);
        float v = u + (b == 0 ? feedA : feedB);
        v = br.modAp.allpass(v, len[0] * s + modDepth * (1.0 + moved), -0.7);
        br.first.write(v);
        v = read(br.first, len[1] * s);
        if (! frozen)
            for (auto& f : br.eq)
                v = f.process(v);
        if (saturation > 0.0)
            v = static_cast<float>(v / std::sqrt(1.0 + saturation * v * v));
        v = br.ap.allpass(v, moves ? len[2] * s : std::floor(len[2] * s), 0.5);
        br.second.write(v);
        br.out = read(br.second, len[3] * s);
    }
    double out = 0.0;
    for (const auto& tap : vintageTaps[side])
    {
        const auto& br = tank.branch[static_cast<size_t>(tap.branch)];
        const Delay& d = tap.part == 1 ? br.first : tap.part == 2 ? br.ap : br.second;
        out += tap.sign * read(d, tap.at * s + 1.0);
    }
    return static_cast<float>(0.6 * out);
}

// Spring: per spring a delay, the loop EQ, a low-pass at the spring's top frequency, then the allpass chain.
float ReverbEngine::Impl::springLate(Tank& tank, int side, float u, bool frozen, double saturation)
{
    const double glide = 1.0 - std::exp(-1.0 / (0.15 * fs));
    const float in = tank.springHighPass.process(u);
    double out = 0.0;
    for (int k = 0; k < springs; ++k)
    {
        auto& sp = tank.spring[static_cast<size_t>(k)];
        sp.length += glide * (sp.target - sp.length);
        sp.modPhase += sp.modStep;
        float v = sp.d.readFrac(sp.length + modDepth * (1.0 + std::sin(sp.modPhase)));
        if (! frozen)
            for (auto& f : sp.eq)
                v = f.process(v);
        v = sp.lowPass.process(v);
        if (saturation > 0.0)
            v = static_cast<float>(v / std::sqrt(1.0 + saturation * v * v));
        v += in;

        // (a + z^-K) / (1 + a z^-K), springStages times: w = x - a w[n-K], y = a w + w[n-K]
        const auto a = static_cast<float>(springA[side][k]);
        float* state = sp.stages.data() + stagePos;
        for (int st = 0; st < springStages; ++st, state += stretch)
        {
            const float old = *state;
            const float w = v - a * old;
            *state = w;
            v = a * w + old;
        }
        sp.d.write(v);
        out += k == 0 ? v : -v;
    }
    return static_cast<float>(out / std::sqrt(static_cast<double>(springs)));
}

void ReverbEngine::process(const float* const* in, float* const* out, int numSamples)
{
    auto& s = *impl;
    if (! s.prepared)
        return;
    const auto& p = s.params;
    if (s.curveDirty)
    {
        s.update();
        if (s.snap || s.rampSnap)
        {
            s.modDepth = s.modTarget;
            s.lateGain = s.lateTarget;
            s.earlyGain = s.earlyTarget;
            s.glideFilters(1.0);
            s.glideEra(1.0);
            s.smooth = s.smoothTarget;
            s.glideWait = 0;
            s.ring.blend = s.blendTarget;
            s.earlySizeNow = earlySize(p.space);
            for (auto& tank : s.tanks)
            {
                tank.early.jump();
                tank.swelling.jump();
            }
        }
        if (s.snap)
            for (auto& tank : s.tanks)
            {
                tank.network.jumpToTargets();
                tank.ring.jumpToTargets();
                tank.vScale = tank.vTarget;
                for (auto& sp : tank.spring)
                    sp.length = sp.target;
            }
        s.snap = false;
        s.updateLoops();
        s.curveDirty = false;
    }

    const bool frozen = p.freeze;
    const double fadeStep = 1.0 / (0.03 * s.fs);   // freeze fades the input over 30 ms
    const int predelay = std::clamp(static_cast<int>(p.predelayMs * 1e-3 * s.fs), 0, static_cast<int>(maxPredelayMs * 1e-3 * s.fs));
    const double width = std::clamp(static_cast<double>(p.width), 0.0, 2.0);
    const double crossTarget = width <= 0.5 ? 1.0 : width <= 1.0 ? 1.0 - 2.0 * (width - 0.5) : 0.0;   // input cross-feed
    const double sideTarget = width < 0.5 ? 2.0 * width : width > 1.0 ? width : 1.0;                   // output side level
    const double mixTarget = std::clamp(static_cast<double>(p.mix), 0.0, 1.0);
    const bool ring = isRing(p), classic = isClassic(p);
    const bool plate = s.style == ReverbParams::plate, cloud = s.style == ReverbParams::cloud, reverse = s.style == ReverbParams::reverse;
    const double plateT = std::tan(pi * plateHz / s.fs);
    const auto plateA = static_cast<float>((1.0 - plateT) / (1.0 + plateT));
    const bool eqOn = s.outputEq.active();

    // input and output level and pan (balance)
    auto balance = [](double db, double pan, bool right)
    {
        const double g = std::pow(10.0, db / 20.0);
        return g * (right ? std::min(1.0, 1.0 + pan) : std::min(1.0, 1.0 - pan));
    };
    const double inPan = std::clamp(static_cast<double>(p.inputPan), -1.0, 1.0);
    const double outPan = std::clamp(static_cast<double>(p.outputPan), -1.0, 1.0);
    const std::array<double, 7> target { crossTarget, sideTarget, mixTarget, balance(p.inputDb, inPan, false), balance(p.inputDb, inPan, true),
                                         balance(p.outputDb, outPan, false), balance(p.outputDb, outPan, true) };
    if (s.rampSnap)
        s.ramp = target;
    s.rampSnap = false;

    auto coef = [&s](double seconds) { return 1.0 - std::exp(-1.0 / (seconds * s.fs)); };
    const double envAttack = coef(0.001), envRelease = coef(0.08), gateRelease = coef(0.02);
    const double peakFall = std::pow(0.5, 1.0 / s.fs);   // the recent peak halves every second
    const double duckDown = coef(0.01), duckUp = coef(0.25);
    const double gateOpen = coef(0.002), gateClose = coef(0.06);
    const double rampStep = coef(0.02), modGlide = coef(0.15);   // the modulation depth moves the pitch: slower
    const int gateHoldSamples = static_cast<int>(std::clamp(static_cast<double>(p.gateHoldMs), 1.0, 5000.0) * 1e-3 * s.fs);

    const bool spring = s.style == ReverbParams::spring;
    bool lengthsMoving = false;
    for (auto& tank : s.tanks)
    {
        if (spring)
            for (auto& sp : tank.spring)
                lengthsMoving |= std::abs(sp.length - sp.target) > 0.01;
        else if (ring)
            lengthsMoving |= tank.ring.isMoving();
        else if (classic)
            lengthsMoving |= tank.vScale != tank.vTarget;
        else
            lengthsMoving |= tank.network.moving();
    }

    const auto tapFade = static_cast<float>(1.0 / (0.04 * s.fs));   // the early reflections cross over in 40 ms
    const double sizeTarget = earlySize(p.space), sizeGlide = coef(0.05);
    const int glideStep = std::max(1, static_cast<int>(s.fs / 1500.0));   // 32 samples at 48 kHz
    const double glidePart = 1.0 - std::exp(-glideStep / (0.05 * s.fs));

    s.network.glide = 1.0 - std::exp(-detail::ReverbNetwork::step / (0.15 * s.fs));   // the lengths glide over about 0.15 s
    s.network.frozen = frozen;
    s.network.fs = s.fs;
    s.ring.glide = s.network.glide;
    s.ring.frozen = frozen;
    s.ring.fs = s.fs;

    for (int n = 0; n < numSamples; ++n)
    {
        s.network.depth = s.ring.depth = s.modDepth;
        if (--s.glideWait <= 0)
        {
            s.glideWait = glideStep;
            for (auto& tank : s.tanks)
            {
                tank.early.check();
                tank.swelling.check();
            }
            if (s.glideFilters(glidePart))   // Decay, Brightness or the Decay Rate EQ moved
                s.updateLoops();
            s.glideEra(glidePart);
            for (size_t k = 0; k < s.smooth.size(); ++k)
            {
                s.smooth[k] += glidePart * (s.smoothTarget[k] - s.smooth[k]);
                if (std::abs(s.smooth[k] - s.smoothTarget[k]) < 1.0e-4)
                    s.smooth[k] = s.smoothTarget[k];
            }
            s.network.diffusion = static_cast<float>(s.smooth[Impl::loopDiffusion]);
            s.ring.diffusion = static_cast<float>(s.smooth[Impl::ringDiffusion]);
            s.network.saturation = s.ring.saturation = static_cast<float>(s.smooth[Impl::saturation]);
        }
        for (size_t k = 0; k < target.size(); ++k)
            s.ramp[k] += rampStep * (target[k] - s.ramp[k]);
        if (s.earlySizeNow != sizeTarget)   // the input diffusers glide with Space
        {
            s.earlySizeNow += sizeGlide * (sizeTarget - s.earlySizeNow);
            if (std::abs(s.earlySizeNow - sizeTarget) < 1.0e-4 * sizeTarget)
                s.earlySizeNow = sizeTarget;
        }
        const bool sizeMoves = s.earlySizeNow != sizeTarget;
        const double diffuserSize = std::sqrt(s.earlySizeNow / 30.0) * 1e-3 * s.fs;
        s.modDepth += modGlide * (s.modTarget - s.modDepth);
        if (s.ring.blend != s.blendTarget)
        {
            s.ring.blend += modGlide * (s.blendTarget - s.ring.blend);
            if (std::abs(s.ring.blend - s.blendTarget) < 1.0e-4)
                s.ring.blend = s.blendTarget;
        }
        s.lateGain += rampStep * (s.lateTarget - s.lateGain);
        s.earlyGain += rampStep * (s.earlyTarget - s.earlyGain);
        const double cross = s.ramp[0], side = s.ramp[1], mix = s.ramp[2];
        const double inL = s.ramp[3], inR = s.ramp[4], outL = s.ramp[5], outR = s.ramp[6];
        const auto dryL = static_cast<float>(in[0][n] * inL), dryR = static_cast<float>(in[1][n] * inR);

        // the input's level, for ducking and the Auto Gate
        const double level = std::max(std::abs(dryL), std::abs(dryR));
        s.envelope += (level > s.envelope ? envAttack : envRelease) * (level - s.envelope);
        s.gateEnvelope += (level > s.gateEnvelope ? envAttack : gateRelease) * (level - s.gateEnvelope);
        s.peak = std::max(s.gateEnvelope, s.peak * peakFall);
        s.inputGain = frozen ? std::max(0.0, s.inputGain - fadeStep) : std::min(1.0, s.inputGain + fadeStep);
        s.predelay[0].write(static_cast<float>((dryL * (1.0 - 0.5 * cross) + dryR * 0.5 * cross) * s.inputGain));
        s.predelay[1].write(static_cast<float>((dryR * (1.0 - 0.5 * cross) + dryL * 0.5 * cross) * s.inputGain));

        float wet[2];
        for (int sd = 0; sd < 2; ++sd)
        {
            auto& tank = s.tanks[static_cast<size_t>(sd)];
            const auto& pre = s.predelay[static_cast<size_t>(sd)];

            // early reflections
            double early = 0.0;
            if (s.earlyGain > 1.0e-5)
            {
                const double near = tank.early.read(pre, predelay, 0, nearTaps), far = tank.early.read(pre, predelay, nearTaps, earlyTaps);
                tank.earlyLo += s.earlyCoef * (near - tank.earlyLo);
                tank.farLo += 0.6 * s.earlyCoef * (far - tank.farLo);   // the later ones met more walls: darker
                auto e = static_cast<float>(tank.earlyLo + tank.farLo);
                for (size_t d = 0; d < tank.blur.size(); ++d)
                    e = tank.blur[d].allpass(e, std::floor(earlyBlurMs[sd][d] * 1e-3 * s.fs), earlyBlur);
                early = e;
            }

            // late reverb: band-limited (Vintage Classic), diffused input into the tank
            double source = reverse ? tank.swelling.read(pre, predelay, 0, reverseTaps) : pre.read(predelay + 1);
            tank.early.step(tapFade);
            tank.swelling.step(tapFade);
            if (! spring)
                source = tank.rumble.process(static_cast<float>(source));
            tank.bandLo += s.bandCoef * (source - tank.bandLo);
            auto u = static_cast<float>(tank.bandLo + (frozen ? 0.0 : s.shimmerMix) * tank.pitched);
            for (int d = 0; d < diffusers; ++d)
            {
                const double length = classic  ? (tank.vScale != tank.vTarget ? vintageIn[d] * tank.vScale * 1.5 : std::floor(vintageIn[d] * tank.vScale * 1.5))
                                      : spring ? std::floor(diffuserMs[sd][d] * 0.25 * 1e-3 * s.fs)   // only a short smear
                                               : sizeMoves ? diffuserMs[sd][d] * diffuserSize
                                               : std::floor(diffuserMs[sd][d] * diffuserSize);
                u = tank.diffuser[static_cast<size_t>(d)].allpass(u, std::max(1.0, length), (d < 2 ? 1.0 : 0.85) * s.smooth[Impl::inputDiffusion]);
            }
            if (plate)
            {
                // (-a + z^-1) / (1 - a z^-1), plateStages times
                const float a = plateA;
                float before = u;   // this stage's input
                for (auto& z : tank.plate)
                {
                    const float y = z - a * before;
                    z = before + a * y;
                    before = y;
                }
                u = before;
            }
            else if (cloud)
            {
                const double at = 0.35 + 0.65 * std::clamp(static_cast<double>(p.space), 0.0, 1.0);
                for (size_t d = 0; d < swellers; ++d)   // they must not ring longer than the tail
                    u = tank.swell[d].allpass(u, std::floor(swellMs[sd][d] * at * 1e-3 * s.fs),
                                              std::min(0.62, std::pow(10.0, -3.0 * swellMs[sd][d] * at * 1e-3 / (0.6 * s.decayNow[7]))));
            }
            float swell = 0.0f;
            if (reverse)
            {
                // the taps read the input; the short diffusers above only blur what comes back out of them
                swell = u;
                u *= 0.5f;
            }
            const float late = swell + (ring      ? tank.ring.process(u, s.ring)
                               : classic ? s.vintageLate(tank, sd, u, frozen, s.smooth[Impl::saturation])
                               : spring ? s.springLate(tank, sd, u, frozen, s.smooth[Impl::saturation])
                                        : tank.network.process(u, s.network));
            if (s.style == ReverbParams::shimmer)
            {
                // the crossovers start where the waveform matches, so held notes do not flutter
                tank.pitched = tank.shifter.process(static_cast<float>(s.lateGain * late), s.shimmerRatio);
            }
            wet[sd] = s.tone[static_cast<size_t>(sd)].process(static_cast<float>(s.earlyGain * early + s.lateGain * late));
            if (s.eraAmountNow > 0.0)   // Vintage: everything went through the converters
                wet[sd] += static_cast<float>(s.eraAmountNow) * (tank.converter.process(wet[sd], s.eraStepsNow) - wet[sd]);
        }
        if (spring)
            s.stagePos = s.stagePos + 1 == s.stretch ? 0 : s.stagePos + 1;

        // the EQ, on the reverb sound only, before Ducking and Width (left/right bands do not commute with Width)
        double l = wet[0], r = wet[1];
        if (eqOn)
        {
            float el = static_cast<float>(l), er = static_cast<float>(r);
            s.outputEq.process(el, er);
            l = el;
            r = er;
        }

        // ducking: down to -24 dB while the input plays (from -50 to -10 dBFS), back up over about 0.3 s
        const double levelDb = 20.0 * std::log10(s.envelope + 1e-9);
        const double duckTarget = std::pow(10.0, -24.0 * p.ducking * std::clamp((levelDb + 50.0) / 40.0, 0.0, 1.0) / 20.0);
        s.duckGain += (duckTarget < s.duckGain ? duckDown : duckUp) * (duckTarget - s.duckGain);

        // Auto Gate: open while the input is within 30 dB of its recent peak, then hold, then close
        if (p.gate)
        {
            const double threshold = std::max(1e-3, s.peak * 0.0316);
            if (s.gateEnvelope > threshold)
                s.gateHold = gateHoldSamples;
            else if (s.gateHold > 0)
                --s.gateHold;
            const double gateTarget = s.gateHold > 0 ? 1.0 : 0.0;
            s.gateGain += (gateTarget > s.gateGain ? gateOpen : gateClose) * (gateTarget - s.gateGain);
        }
        else
            s.gateGain = 1.0;
        const double wetGain = s.duckGain * s.gateGain;

        // width on the output: mid stays, side scaled
        const double mid = 0.5 * (l + r) * wetGain;
        const double sideSig = 0.5 * (l - r) * side * wetGain;
        const double wetL = mid + sideSig, wetR = mid - sideSig;
        if (s.wetTap != nullptr)
            s.wetTap[n] = static_cast<float>(0.5 * (wetL + wetR));
        // like the Delay: up to 50 % the dry stays whole and the reverb comes up; above, the dry fades out
        const double dryShare = std::min(1.0, 2.0 * (1.0 - mix)), wetShare = std::min(1.0, 2.0 * mix);
        out[0][n] = static_cast<float>((dryShare * dryL + wetShare * wetL) * outL);
        out[1][n] = static_cast<float>((dryShare * dryR + wetShare * wetR) * outR);
    }

    if (lengthsMoving)   // Space moved: the loop EQ follows the new lengths
        s.updateLoops();
}

} // namespace tp
