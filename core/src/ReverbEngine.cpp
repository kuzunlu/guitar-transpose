#include "tp/ReverbEngine.h"

#include "Biquad.h"

#include <algorithm>
#include <cmath>

namespace tp
{

namespace
{
constexpr double pi = 3.14159265358979323846;

constexpr int linesPerSide = 8;
constexpr int bands = 10;                 // octave bands 31.25 Hz ... 16 kHz in every loop
constexpr double firstBandHz = 31.25;
constexpr int diffusers = 4;
constexpr int earlyTaps = 10;
constexpr double maxPredelayMs = 500.0;
constexpr double maxMeanMs = 70.0;        // Modern: mean line length at Space 100 %
constexpr double maxModMs = 4.0;          // modulation depth at Character 100 % (chorus-like)

// Modern and Plate: line lengths against the mean, different on each side so the two sides are unrelated.
constexpr double ratios[2][linesPerSide] = { { 0.613, 0.703, 0.787, 0.871, 0.961, 1.069, 1.193, 1.331 },
                                             { 0.659, 0.743, 0.829, 0.917, 1.013, 1.129, 1.259, 1.409 } };
constexpr double diffuserMs[2][diffusers] = { { 4.771, 3.595, 12.73, 9.307 }, { 4.453, 3.721, 13.27, 8.893 } };

// Vintage: a figure-eight tank in the style of early digital reverbs (lengths in samples at 29761 Hz, as in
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

// Spring: every echo runs through a long chain of stretched allpasses, so it comes back as a chirp (highs later than
// lows), as in a real spring tank (V. Valimaki, J. Parker, J. S. Abel, "Parametric spring reverberation effect", 2010).
constexpr int springs = 2;               // springs per side
constexpr int springStages = 80;         // allpasses per spring
constexpr double springHz = 4500.0;      // a spring passes little above this
constexpr double springMaxMs = 55.0;     // the shortest spring's delay at Space 100 %
constexpr double springA[2][springs] = { { 0.62, 0.55 }, { 0.60, 0.57 } };
constexpr double springRatio[2][springs] = { { 1.0, 1.37 }, { 1.11, 1.53 } };

// Shimmer: the reverb's output, pitched by a shifter with two crossfaded read heads, is fed back into its input
constexpr double shimmerMs = 50.0;       // the shifter's window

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
        return 4.0 * std::pow(10.0, space);             // 4 ... 40 ms: a hard-walled room, smaller than a hall
    if (style == ReverbParams::plate)
        return 6.0 * std::pow(3.0, space);              // 6 ... 18 ms: a plate, not a room
    if (style == ReverbParams::vintage)
        return 0.18 * std::pow(1.0 / 0.18, space);      // 0.18 ... 1 x the original tank
    return 5.0 * std::pow(maxMeanMs / 5.0, space);      // 5 ms (small ambience) ... 70 ms (cathedral)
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

struct Line
{
    Delay d;
    Delay diffuse;                              // Plate and Chamber: an allpass inside the loop
    double length = 1000.0, target = 1000.0;   // samples, smoothed toward target
    double modPhase = 0.0, modStep = 0.0;
    std::array<detail::Biquad, bands> eq;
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
};

struct Tank
{
    // Modern and Plate
    std::array<Line, linesPerSide> lines;
    std::array<double, linesPerSide> inSign {}, outSign {};
    // all styles
    std::array<Delay, diffusers> diffuser;
    std::array<int, earlyTaps> tapDelay {};
    std::array<float, earlyTaps> tapGain {};
    double earlyLo = 0.0, bandLo = 0.0;
    // Vintage
    std::array<VintageBranch, 2> branch;
    double vScale = 1.0;
    // Spring
    std::array<Spring, springs> spring;
    detail::Biquad springHighPass;   // a spring carries little bass
    // Shimmer
    Delay shift;               // the late output, for the pitch shifter
    double shiftPhase = 0.0;
    float pitched = 0.0f;      // the shifter's last output, fed into the tank
};

constexpr int maxSections = 8;   // a 96 dB/oct cut is 16th order: 8 second-order sections

// The filter sections of one Post EQ band. Cuts are Butterworth filters of slope / 6 order.
int designPost(const PostBand& b, double fs, std::array<detail::Biquad, maxSections>& out)
{
    const double freq = std::clamp(static_cast<double>(b.freq), 10.0, 0.45 * fs);
    if (b.type == PostBand::bell || b.type == PostBand::lowShelf || b.type == PostBand::highShelf)
    {
        const int type = b.type == PostBand::bell ? detail::Biquad::peak : b.type == PostBand::lowShelf ? detail::Biquad::lowShelf
                                                                                                        : detail::Biquad::highShelf;
        out[0].design(type, freq, std::clamp(static_cast<double>(b.gainDb), -30.0, 30.0), b.q, fs);
        return 1;
    }
    const bool high = b.type == PostBand::lowCut;   // a low cut lets the highs through
    const int order = std::clamp(b.slope / 6, 1, 2 * maxSections);
    int n = 0;
    if (order % 2 == 1)   // first-order section (bilinear)
    {
        const double k = std::tan(pi * freq / fs);
        auto& f = out[static_cast<size_t>(n++)];
        f.b0 = high ? 1.0 / (k + 1.0) : k / (k + 1.0);
        f.b1 = high ? -f.b0 : f.b0;
        f.b2 = 0.0;
        f.a1 = (k - 1.0) / (k + 1.0);
        f.a2 = 0.0;
    }
    for (int k = 0; k < order / 2; ++k)
    {
        const double angle = order % 2 == 0 ? pi * (2 * k + 1) / (2.0 * order) : pi * (k + 1) / order;
        out[static_cast<size_t>(n++)].design(high ? detail::Biquad::highPass : detail::Biquad::lowPass, freq, 0.0,
                                             1.0 / (2.0 * std::cos(angle)), fs);
    }
    return n;
}

// In-place Walsh-Hadamard transform of 8 values, scaled to keep energy (orthogonal).
void hadamard8(float* x)
{
    for (int h = 1; h < linesPerSide; h *= 2)
        for (int i = 0; i < linesPerSide; i += 2 * h)
            for (int j = i; j < i + h; ++j)
            {
                const float a = x[j], b = x[j + h];
                x[j] = a + b;
                x[j + h] = a - b;
            }
    const float s = 1.0f / std::sqrt(static_cast<float>(linesPerSide));
    for (int i = 0; i < linesPerSide; ++i)
        x[i] *= s;
}
} // namespace

struct ReverbEngine::Impl
{
    double fs = 48000.0;
    ReverbParams params;
    bool prepared = false, curveDirty = true, snap = false;   // snap: empty tank, jump to the new lengths
    // cross-feed, side level, mix, input left/right, output left/right: they ramp per sample, so moves never zipper
    std::array<double, 7> ramp {};
    bool rampSnap = true;
    int style = ReverbParams::modern;

    std::array<Tank, 2> tanks;
    std::array<Delay, 2> predelay;   // also feeds the early reflections

    std::array<std::array<double, bands>, bands> inverse {};   // graphic EQ: band gains from target dB at the centres
    std::array<double, bands> decayTarget {};                   // T60 per band, seconds

    double inputGain = 1.0;   // fades to 0 while frozen
    double modDepth = 0.0, lateGain = 0.0, earlyGain = 0.0, earlyCoef = 0.0, bandCoef = 1.0;
    double diffusion = 0.5, loopDiffusion = 0.0;
    std::array<detail::Biquad, 2> tone;   // brightness on the wet output
    int stretch = 5, stagePos = 0;        // Spring: delay of each allpass, and where the chains are now
    double shimmerMix = 0.0, shimmerStep = 0.0, shimmerWindow = 2400.0;   // Shimmer: pitched feedback, phase per sample

    // Post EQ: sections per band; [0] = left (or mid/side), [1] = right
    std::array<std::array<std::array<detail::Biquad, maxSections>, ReverbParams::postBands>, 2> post {};
    std::array<int, ReverbParams::postBands> postSections {};
    double postGain = 1.0;   // keeps the level about the same whatever the EQ does

    // ducking and Auto Gate follow the input
    double envelope = 0.0, gateEnvelope = 0.0, peak = 0.0, duckGain = 1.0, gateGain = 1.0;
    int gateHold = 0;

    void prepare(double sampleRate);
    void update();
    void updateLoops();
    void loopEq(std::array<detail::Biquad, bands>& eq, double length);
    void loopEq(std::array<detail::Biquad, bands>& eq, const std::array<double, bands>& length,
                const std::array<double, bands>& lossDb);
    float modernLate(Tank& tank, float u, bool frozen, double saturation);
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
        for (int i = 0; i < linesPerSide; ++i)
        {
            auto& line = tank.lines[static_cast<size_t>(i)];
            line.d.allocate(maxMeanMs * 1e-3 * fs * 1.45 + modMax);
            line.diffuse.allocate(0.3 * 40.0 * 1e-3 * fs * 1.45);   // the longest Chamber line
            line.modStep = 2.0 * pi * (0.17 + 0.13 * i + 0.05 * side) / fs;   // 0.17 ... 1.2 Hz
            line.modPhase = 0.7 * i + 1.9 * side;
            // signs so the inputs and outputs of the lines are unrelated across the two sides
            tank.inSign[static_cast<size_t>(i)] = ((i * 5 + side * 3) % 4) < 2 ? 1.0 : -1.0;
            tank.outSign[static_cast<size_t>(i)] = ((i * 3 + side) % 3) == 0 ? -1.0 : 1.0;
        }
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
        }
        tank.shift.allocate(shimmerMs * 1e-3 * fs + 8);
        tank.shiftPhase = 0.3 * side;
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
        p.allocate((maxPredelayMs + 200.0) * 1e-3 * fs);   // predelay + the longest early reflection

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

    prepared = true;
    update();
    for (auto& tank : tanks)   // start at the target lengths, no glide
    {
        for (auto& line : tank.lines)
            line.length = line.target;
        for (auto& sp : tank.spring)
            sp.length = sp.target;
    }
    updateLoops();
}

void ReverbEngine::setParams(const ReverbParams& p)
{
    if (p == impl->params)
        return;
    if (p.style != impl->params.style && impl->prepared)
    {
        reset();   // a new tank: start empty, at its own lengths
        impl->snap = true;
    }
    impl->params = p;
    impl->curveDirty = true;
}

void ReverbEngine::reset()
{
    for (auto& tank : impl->tanks)
    {
        for (auto& line : tank.lines)
        {
            line.d.clear();
            line.diffuse.clear();
            for (auto& f : line.eq)
                f.clear();
        }
        for (auto& sp : tank.spring)
        {
            sp.d.clear();
            std::fill(sp.stages.begin(), sp.stages.end(), 0.0f);
            for (auto& f : sp.eq)
                f.clear();
            sp.lowPass.clear();
        }
        tank.springHighPass.clear();
        tank.shift.clear();
        tank.pitched = 0.0f;
        for (auto& d : tank.diffuser)
            d.clear();
        for (auto& br : tank.branch)
        {
            for (auto* d : { &br.modAp, &br.first, &br.ap, &br.second })
                d->clear();
            for (auto& f : br.eq)
                f.clear();
            br.out = 0.0f;
        }
        tank.earlyLo = tank.bandLo = 0.0;
    }
    for (auto& p : impl->predelay)
        p.clear();
    for (auto& t : impl->tone)
        t.clear();
    for (auto& side : impl->post)
        for (auto& band : side)
            for (auto& f : band)
                f.clear();
    impl->rampSnap = true;
    impl->envelope = impl->gateEnvelope = impl->peak = 0.0;
    impl->duckGain = impl->gateGain = 1.0;
    impl->gateHold = 0;
}

double ReverbEngine::postEqResponse(const ReverbParams& p, double freq, double sampleRate)
{
    double db = 0.0;
    std::array<detail::Biquad, maxSections> sections;
    for (const auto& band : p.postEq)
    {
        if (! band.enabled)
            continue;
        const int n = designPost(band, sampleRate, sections);
        for (int i = 0; i < n; ++i)
            db += sections[static_cast<size_t>(i)].responseDb(freq, sampleRate);
    }
    return db;
}

double ReverbEngine::targetDecay(const ReverbParams& p, double freq)
{
    double t = 0.2 * std::pow(50.0, std::clamp(static_cast<double>(p.space), 0.0, 1.0));   // 0.2 s ... 10 s
    t *= std::clamp(static_cast<double>(p.decayRate), 0.25, 4.0);

    const double low = 1.0 / (1.0 + (freq / 200.0) * (freq / 200.0));
    if (p.style == ReverbParams::plate)
        t *= 1.0 - 0.3 * low;                    // a plate holds little bass
    else if (p.style == ReverbParams::spring)
        t *= 1.0 - 0.5 * low;                    // a spring even less
    else if (p.style == ReverbParams::chamber)
        t *= 1.0 + 0.1 * p.space * low;          // hard walls: the lows die about as fast as the mids
    else
        t *= 1.0 + 0.25 * p.space * low;         // bigger rooms hold their lows a little longer

    // brightness: how fast the highs die (air and wall absorption); a plate stays brighter, a chamber a little
    const double b = std::clamp(static_cast<double>(p.brightness), 0.0, 1.0);
    const double highs = p.style == ReverbParams::plate     ? 0.3 + 0.7 * b
                         : p.style == ReverbParams::chamber ? 0.2 + 0.8 * std::pow(b, 1.2)
                                                            : 0.12 + 0.88 * std::pow(b, 1.3);
    t *= std::pow(highs, 1.0 / (1.0 + (2500.0 / freq) * (2500.0 / freq)));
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
    style = std::clamp(p.style, 0, 5);
    const bool spring = style == ReverbParams::spring;
    const double size = sizeOf(style, p.space);
    for (int side = 0; side < 2; ++side)
    {
        auto& tank = tanks[static_cast<size_t>(side)];
        for (int i = 0; i < linesPerSide; ++i)
            tank.lines[static_cast<size_t>(i)].target = size * 1e-3 * fs * ratios[side][i];
        tank.vScale = style == ReverbParams::vintage ? size * fs / vintageRate * (side == 0 ? 1.0 : 1.031) : 1.0;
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

        // early reflections: spread over about three line lengths, later and weaker when far away
        const double spanMs = std::clamp(3.0 * sizeOf(ReverbParams::modern, p.space), 6.0, 120.0) * (1.0 + 0.5 * p.distance);
        double energy = 0.0;
        for (int j = 0; j < earlyTaps; ++j)
        {
            const double x = (j + 0.5 + 0.3 * std::sin(3.7 * j + 1.3 * side)) / earlyTaps;
            tank.tapDelay[static_cast<size_t>(j)] = static_cast<int>(spanMs * 1e-3 * fs * std::pow(std::clamp(x, 0.02, 1.0), 1.3));
            const double g = (1.0 - 0.7 * j / earlyTaps) * (((j + side) % 3) == 1 ? -1.0 : 1.0);
            tank.tapGain[static_cast<size_t>(j)] = static_cast<float>(g);
            energy += g * g;
        }
        for (auto& g : tank.tapGain)
            g = static_cast<float>(g / std::sqrt(energy));
    }

    for (int k = 0; k < bands; ++k)
        decayTarget[static_cast<size_t>(k)] = targetDecay(p, centre(k));

    // input diffusion: denser with Thickness and Distance; a plate and a chamber are dense from the start. A spring
    // close up is not diffused at all, so every pick "drips".
    if (spring)
        diffusion = 0.6 * p.distance;
    else
        diffusion = std::min(0.8, (style == ReverbParams::plate ? 0.55 : style == ReverbParams::chamber ? 0.45 : 0.3)
                                      + 0.3 * p.thickness + 0.15 * p.distance);
    loopDiffusion = style == ReverbParams::plate ? 0.45 + 0.2 * p.thickness : style == ReverbParams::chamber ? 0.3 : 0.0;

    // levels: close = strong early reflections; Character up to 50 % makes them more pronounced. A plate and a spring
    // have none; the early digital reverbs had few; a chamber has many from its hard walls.
    const double earlyStyle = style == ReverbParams::plate || spring ? 0.0
                              : style == ReverbParams::vintage       ? 0.5
                              : style == ReverbParams::chamber       ? 1.2
                              : style == ReverbParams::shimmer       ? 0.6
                                                                     : 1.0;
    earlyGain = earlyStyle * (0.85 - 0.7 * p.distance) * (1.0 + 0.6 * std::min(p.character, 0.5f));
    earlyCoef = 1.0 - std::exp(-2.0 * pi * (12000.0 - 8000.0 * p.distance) * (0.5 + 0.5 * p.brightness) / fs);
    // the early digital reverbs always moved a little; a shimmer hall too
    const double baseMod = style == ReverbParams::vintage ? 0.4 : style == ReverbParams::shimmer ? 0.3 : 0.0;
    modDepth = (baseMod + std::pow(static_cast<double>(p.character), 1.5) * maxModMs) * 1e-3 * fs;
    if (spring)
        modDepth *= 0.5;   // a spring only wobbles a little

    // Shimmer: how much of the pitched output goes back in; phase step of the shifter's window per sample (a ratio
    // above 1 reads ever closer to the newest sample)
    shimmerWindow = shimmerMs * 1e-3 * fs;
    shimmerMix = style == ReverbParams::shimmer ? 0.6 * std::clamp(static_cast<double>(p.shimmerAmount), 0.0, 1.0) : 0.0;
    shimmerStep = (1.0 - std::pow(2.0, std::clamp(static_cast<double>(p.shimmerPitch), -12.0, 24.0) / 12.0)) / shimmerWindow;
    // Vintage: band-limited input, like the converters of the time
    bandCoef = style == ReverbParams::vintage ? 1.0 - std::exp(-2.0 * pi * (7000.0 + 6000.0 * p.brightness) / fs) : 1.0;

    // the late level, so long and short spaces are about as loud (the tail's energy grows with decay / loop length)
    const double loop = style == ReverbParams::vintage ? 2.0 * 10645.0 * tanks[0].vScale
                        : spring                       ? 1.2 * size * 1e-3 * fs + springStages * stretch
                                                       : size * 1e-3 * fs;
    // A spring's sound is mostly its first, direct chirp, so its level hardly grows with the decay.
    constexpr double styleGains[] = { 0.9, 0.45, 2.5, 0.9, 0.54, 1.34 };   // about equally loud
    const double styleGain = styleGains[style];
    lateGain = styleGain * std::pow(fs * targetDecay(p, 1000.0) / (6.91 * loop), spring ? -0.05 : -0.35);

    for (auto& t : tone)
        t.design(detail::Biquad::highShelf, 5000.0, (p.brightness - 0.6) * 15.0, 0.7071, fs);

    for (int b = 0; b < ReverbParams::postBands; ++b)
    {
        const auto& band = p.postEq[static_cast<size_t>(b)];
        postSections[static_cast<size_t>(b)] = 0;
        if (! band.enabled)
            continue;
        for (int side = 0; side < 2; ++side)
        {
            auto& sections = post[static_cast<size_t>(side)][static_cast<size_t>(b)];
            std::array<double, maxSections * 2> state {};
            for (int i = 0; i < maxSections; ++i)
            {
                state[static_cast<size_t>(2 * i)] = sections[static_cast<size_t>(i)].z1;
                state[static_cast<size_t>(2 * i + 1)] = sections[static_cast<size_t>(i)].z2;
            }
            postSections[static_cast<size_t>(b)] = designPost(band, fs, sections);
            for (int i = 0; i < maxSections; ++i)
            {
                sections[static_cast<size_t>(i)].z1 = state[static_cast<size_t>(2 * i)];
                sections[static_cast<size_t>(i)].z2 = state[static_cast<size_t>(2 * i + 1)];
            }
        }
    }
    // level compensation: the EQ's average power over 60 Hz ... 12 kHz (log spaced, like pink noise) is brought back
    // to 0 dB, at most +-12 dB. Left and right of a reverb are unrelated, so mid and side carry half the power each.
    double power = 0.0;
    constexpr int points = 32;
    std::array<detail::Biquad, maxSections> sections;
    for (int i = 0; i < points; ++i)
    {
        const double f = 60.0 * std::pow(200.0, i / (points - 1.0));
        std::array<double, 5> db {};   // per placement
        for (const auto& band : p.postEq)
            if (band.enabled)
            {
                const int count = designPost(band, fs, sections);
                for (int k = 0; k < count; ++k)
                    db[static_cast<size_t>(std::clamp(band.placement, 0, 4))] += sections[static_cast<size_t>(k)].responseDb(f, fs);
            }
        auto pw = [](double d) { return std::pow(10.0, d / 10.0); };
        const double ms = 0.5 * (pw(db[PostBand::mid]) + pw(db[PostBand::side]));
        power += pw(db[PostBand::stereo]) * ms * 0.5 * (pw(db[PostBand::left]) + pw(db[PostBand::right]));
    }
    postGain = std::clamp(1.0 / std::sqrt(power / points), 0.25, 4.0);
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
        t[i] = std::clamp(-60.0 * length[i] / (fs * decayTarget[i]) - lossDb[i], -40.0, 0.0);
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
        if (style == ReverbParams::vintage)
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
            for (auto& line : tank.lines)
                loopEq(line.eq, line.length * (loopDiffusion > 0.0 ? 1.3 : 1.0));   // Plate: the loop allpass adds delay
    }
}

// Modern and Plate: a feedback delay network of 8 lines.
float ReverbEngine::Impl::modernLate(Tank& tank, float u, bool frozen, double saturation)
{
    const double glide = 1.0 - std::exp(-1.0 / (0.15 * fs));   // line lengths glide over about 0.15 s
    float x[linesPerSide];
    double out = 0.0;
    for (int i = 0; i < linesPerSide; ++i)
    {
        auto& line = tank.lines[static_cast<size_t>(i)];
        line.length += glide * (line.target - line.length);
        line.modPhase += line.modStep;
        float v = line.d.readFrac(line.length + modDepth * (1.0 + std::sin(line.modPhase)));
        if (! frozen)
            for (auto& f : line.eq)
                v = f.process(v);
        if (loopDiffusion > 0.0)
            v = line.diffuse.allpass(v, std::floor(0.3 * line.length), loopDiffusion);
        if (saturation > 0.0)
            v = static_cast<float>(v / std::sqrt(1.0 + saturation * v * v));
        x[i] = v;
        out += tank.outSign[static_cast<size_t>(i)] * v;
    }
    hadamard8(x);
    const double feed = u / std::sqrt(static_cast<double>(linesPerSide));
    for (int i = 0; i < linesPerSide; ++i)
        tank.lines[static_cast<size_t>(i)].d.write(static_cast<float>(x[i] + tank.inSign[static_cast<size_t>(i)] * feed));
    return static_cast<float>(out / std::sqrt(static_cast<double>(linesPerSide)));
}

// Vintage: two branches in a figure eight, each a modulated allpass, a delay, the loop EQ, an allpass and a delay.
float ReverbEngine::Impl::vintageLate(Tank& tank, int side, float u, bool frozen, double saturation)
{
    const double s = tank.vScale;
    const float feedA = tank.branch[1].out, feedB = tank.branch[0].out;
    for (int b = 0; b < 2; ++b)
    {
        auto& br = tank.branch[static_cast<size_t>(b)];
        const auto& len = vintageBranch[b];
        br.modPhase += br.modStep;
        float v = u + (b == 0 ? feedA : feedB);
        v = br.modAp.allpass(v, len[0] * s + modDepth * (1.0 + std::sin(br.modPhase)), -0.7);
        br.first.write(v);
        v = br.first.read(static_cast<int64_t>(len[1] * s));
        if (! frozen)
            for (auto& f : br.eq)
                v = f.process(v);
        if (saturation > 0.0)
            v = static_cast<float>(v / std::sqrt(1.0 + saturation * v * v));
        v = br.ap.allpass(v, std::floor(len[2] * s), 0.5);
        br.second.write(v);
        br.out = br.second.read(static_cast<int64_t>(len[3] * s));
    }
    double out = 0.0;
    for (const auto& tap : vintageTaps[side])
    {
        const auto& br = tank.branch[static_cast<size_t>(tap.branch)];
        const Delay& d = tap.part == 1 ? br.first : tap.part == 2 ? br.ap : br.second;
        out += tap.sign * d.read(static_cast<int64_t>(tap.at * s) + 1);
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
    if (s.curveDirty)
    {
        s.update();
        if (s.snap)
            for (auto& tank : s.tanks)
            {
                for (auto& line : tank.lines)
                    line.length = line.target;
                for (auto& sp : tank.spring)
                    sp.length = sp.target;
            }
        s.snap = false;
        s.updateLoops();
        s.curveDirty = false;
    }

    const auto& p = s.params;
    const bool frozen = p.freeze;
    const double fadeStep = 1.0 / (0.03 * s.fs);   // freeze fades the input over 30 ms
    const int predelay = std::clamp(static_cast<int>(p.predelayMs * 1e-3 * s.fs), 0, static_cast<int>(maxPredelayMs * 1e-3 * s.fs));
    const double width = std::clamp(static_cast<double>(p.width), 0.0, 2.0);
    const double crossTarget = width <= 0.5 ? 1.0 : width <= 1.0 ? 1.0 - 2.0 * (width - 0.5) : 0.0;   // input cross-feed
    const double sideTarget = width < 0.5 ? 2.0 * width : width > 1.0 ? width : 1.0;                   // output side level
    // Shimmer always has a little: its pitched feedback could build up, and this keeps the loops bounded
    const double saturation = frozen ? 0.0
                                     : std::max(s.style == ReverbParams::shimmer ? 0.02 : 0.0, std::max(0.0, p.thickness - 0.5) * 2.0 * 0.6);
    const double mixTarget = std::clamp(static_cast<double>(p.mix), 0.0, 1.0);
    const bool vintage = s.style == ReverbParams::vintage;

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
    const double rampStep = coef(0.02);
    const int gateHoldSamples = static_cast<int>(std::clamp(static_cast<double>(p.gateHoldMs), 1.0, 5000.0) * 1e-3 * s.fs);

    const bool spring = s.style == ReverbParams::spring;
    bool lengthsMoving = false;
    for (auto& tank : s.tanks)
    {
        if (spring)
            for (auto& sp : tank.spring)
                lengthsMoving |= std::abs(sp.length - sp.target) > 0.01;
        else if (! vintage)
            for (auto& line : tank.lines)
                lengthsMoving |= std::abs(line.length - line.target) > 0.01;
    }

    for (int n = 0; n < numSamples; ++n)
    {
        for (size_t k = 0; k < target.size(); ++k)
            s.ramp[k] += rampStep * (target[k] - s.ramp[k]);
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
            for (int j = 0; j < earlyTaps; ++j)
                early += tank.tapGain[static_cast<size_t>(j)] * pre.read(predelay + tank.tapDelay[static_cast<size_t>(j)] + 1);
            tank.earlyLo += s.earlyCoef * (early - tank.earlyLo);

            // late reverb: band-limited (Vintage), diffused input into the tank
            tank.bandLo += s.bandCoef * (pre.read(predelay + 1) - tank.bandLo);
            auto u = static_cast<float>(tank.bandLo + (frozen ? 0.0 : s.shimmerMix) * tank.pitched);
            for (int d = 0; d < diffusers; ++d)
            {
                const double length = vintage  ? std::floor(vintageIn[d] * tank.vScale * 1.5)
                                      : spring ? std::floor(diffuserMs[sd][d] * 0.25 * 1e-3 * s.fs)   // only a short smear
                                               : std::floor(diffuserMs[sd][d] * std::sqrt(sizeOf(ReverbParams::modern, p.space) / 30.0) * 1e-3 * s.fs);
                u = tank.diffuser[static_cast<size_t>(d)].allpass(u, std::max(1.0, length), d < 2 ? s.diffusion : 0.85 * s.diffusion);
            }
            const float late = vintage  ? s.vintageLate(tank, sd, u, frozen, saturation)
                               : spring ? s.springLate(tank, sd, u, frozen, saturation)
                                        : s.modernLate(tank, u, frozen, saturation);
            if (s.style == ReverbParams::shimmer)
            {
                // two read heads, half a window apart, each faded in and out so its jump back is never heard
                tank.shift.write(static_cast<float>(s.lateGain * late));
                const double a = tank.shiftPhase + s.shimmerStep - std::floor(tank.shiftPhase + s.shimmerStep);
                const double b = a + 0.5 - std::floor(a + 0.5);
                tank.shiftPhase = a;
                const double ga = std::sin(pi * a), gb = std::sin(pi * b);
                tank.pitched = static_cast<float>(ga * ga * tank.shift.readFrac(2.0 + a * s.shimmerWindow)
                                                  + gb * gb * tank.shift.readFrac(2.0 + b * s.shimmerWindow));
            }
            wet[sd] = s.tone[static_cast<size_t>(sd)].process(static_cast<float>(s.earlyGain * tank.earlyLo + s.lateGain * late));
        }
        if (spring)
            s.stagePos = s.stagePos + 1 == s.stretch ? 0 : s.stagePos + 1;

        // Post EQ, band by band, each on its own part of the stereo image
        double l = wet[0], r = wet[1];
        for (int b = 0; b < ReverbParams::postBands; ++b)
        {
            const int count = s.postSections[static_cast<size_t>(b)];
            if (count == 0)
                continue;
            auto& fl = s.post[0][static_cast<size_t>(b)];
            auto& fr = s.post[1][static_cast<size_t>(b)];
            auto run = [count](std::array<detail::Biquad, maxSections>& f, double x)
            {
                auto v = static_cast<float>(x);
                for (int i = 0; i < count; ++i)
                    v = f[static_cast<size_t>(i)].process(v);
                return static_cast<double>(v);
            };
            switch (p.postEq[static_cast<size_t>(b)].placement)
            {
                case PostBand::left: l = run(fl, l); break;
                case PostBand::right: r = run(fr, r); break;
                case PostBand::mid: { const double m = run(fl, 0.5 * (l + r)), d = 0.5 * (l - r); l = m + d; r = m - d; break; }
                case PostBand::side: { const double m = 0.5 * (l + r), d = run(fl, 0.5 * (l - r)); l = m + d; r = m - d; break; }
                default: l = run(fl, l); r = run(fr, r); break;
            }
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
        const double wetGain = s.postGain * s.duckGain * s.gateGain;

        // width on the output: mid stays, side scaled
        const double mid = 0.5 * (l + r) * wetGain;
        const double sideSig = 0.5 * (l - r) * side * wetGain;
        out[0][n] = static_cast<float>(((1.0 - mix) * dryL + mix * (mid + sideSig)) * outL);
        out[1][n] = static_cast<float>(((1.0 - mix) * dryR + mix * (mid - sideSig)) * outR);
    }

    if (lengthsMoving)   // Space moved: the loop EQ follows the new lengths
        s.updateLoops();
}

} // namespace tp
