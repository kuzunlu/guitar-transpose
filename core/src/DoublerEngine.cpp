#include "tp/DoublerEngine.h"

#include "DoublerStudio.h"

#include <algorithm>
#include <cmath>

namespace tp
{

namespace
{
constexpr double pi = 3.14159265358979323846;

constexpr int block = 32;            // samples per step; a new note starts at a block edge
constexpr int onsetFade = 64;        // crossfade when a take jumps to its new timing at a pick
constexpr int spliceFade = 192;      // crossfade when a long note drifts too far and is spliced back
constexpr int dMin = 12;             // smallest delay the interpolator allows; also the Live latency
constexpr double bandMs = 5.0;       // a note may drift this far from its timing before a splice
constexpr double searchMs = 10.0;    // a matched splice looks this far around the new timing
constexpr double momentMs = 300.0;   // between picks, a take moves to a new timing about this often
constexpr double matchMin = 0.8;     // a matched splice needs at least this much likeness, else it waits
constexpr double pickHz = 1500.0;    // the pick detector listens above this
constexpr double pickRatio = 4.0;    // pick = power above pickHz jumps by this factor (6 dB)
constexpr double toneHz = 1500.0;    // tone change = gain above this
constexpr double decorrHz = 600.0;   // the velvet filter only works above this, the low end stays tight
constexpr double velvetMs = 15.0;
constexpr double maxTimingMs = 40.0;
constexpr int corrLen = 480;         // length of the match in a splice search

// Studio (tp_double_studio.py)
constexpr double lookaheadMs = 50.0;   // the grid sits this far back; a take may be up to this early
constexpr double marginMs = 4.0;       // a timing jump ends this long before a found pick
constexpr double nearMs = 2.0;         // a jump may land this far from its exact timing if the waveform lines up there
constexpr int pickListSize = 64;

constexpr int taps = 16;
constexpr int phases = 64;
constexpr int firstTap = -(taps / 2 - 1);

double onePole(double hz, double fs)
{
    return 1.0 - std::exp(-2.0 * pi * hz / fs);
}

double besselI0(double x)
{
    double sum = 1.0, term = 1.0;
    for (int k = 1; k < 50 && term > 1e-12 * sum; ++k)
    {
        const double t = x / (2.0 * k);
        term *= t * t;
        sum += term;
    }
    return sum;
}

// Pan of take t, -1 = left, +1 = right. Take 0 is the original.
double panOf(int takes, int t, double w)
{
    static constexpr double layout[3][4] = { { -1, 1, 0, 0 }, { -1, 1, 0, 0 }, { -1, 1, -0.8, 0.8 } };
    return w * layout[std::clamp(takes, 2, 4) - 2][t];
}
} // namespace

// Pick finder, pick list and overtone drift of the Studio mode.
struct DoublerEngine::Studio
{
    detail::PickFinder finder;
    std::array<detail::DriftStage, maxTakes> drift;
    std::array<int64_t, pickListSize> list {};   // input sample of every pick, by number
    int64_t count = 0;                            // picks found so far
    int64_t heard = 0;                            // picks that reached the output (for the view)
    int64_t driftOrigin = 0;                      // take time at which the drift stages were reset
};

// ---------------------------------------------------------------- random numbers

uint64_t detail::Rng::next()
{
    // splitmix64: small, fast, the same on every compiler
    uint64_t z = (state += 0x9e3779b97f4a7c15ull);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    return z ^ (z >> 31);
}

double detail::Rng::uniform(double lo, double hi)
{
    return lo + (hi - lo) * static_cast<double>(next() >> 11) * (1.0 / 9007199254740992.0);
}

double detail::Rng::normal()
{
    if (hasSpare)
    {
        hasSpare = false;
        return spare;
    }
    const double u = uniform(1e-300, 1.0);
    const double v = uniform(0.0, 2.0 * pi);
    const double r = std::sqrt(-2.0 * std::log(u));
    spare = r * std::sin(v);
    hasSpare = true;
    return r * std::cos(v);
}

// One random number per note: a slow part (random walk) plus a fresh part. Unit spread, clipped to -2 ... 2.
double DoublerEngine::Take::Roll::next(detail::Rng& rng, float jitter, float drift)
{
    const double j = std::clamp(static_cast<double>(jitter), 0.0, 1.0);
    const double a = 0.995 - 0.6 * std::clamp(static_cast<double>(drift), 0.0, 1.0);   // how much of the slow part is kept per note
    slow = a * slow + std::sqrt(1.0 - a * a) * rng.normal();
    const double v = std::sqrt(1.0 - j) * slow + std::sqrt(j) * rng.normal();
    return std::clamp(v, -2.0, 2.0);
}

// ---------------------------------------------------------------- setup

DoublerEngine::DoublerEngine() : studio(std::make_unique<Studio>()) {}
DoublerEngine::~DoublerEngine() = default;

void DoublerEngine::prepare(double sampleRate, int /*maxBlockSize*/, int numInputChannels)
{
    fs = sampleRate;
    numIn = std::clamp(numInputChannels, 0, 2);
    studio->finder.prepare(fs);
    for (auto& d : studio->drift)
        d.prepare(fs);

    // the farthest any read or splice search reaches back (Studio reads a pick delay further back)
    const double reach = pickDelay() + (lookaheadMs + maxTimingMs + bandMs + 2.0 * searchMs) * 1e-3 * fs + dMin + corrLen + taps + 4 * block;
    int64_t size = 1;
    while (size < static_cast<int64_t>(reach))
        size *= 2;
    mask = size - 1;
    for (auto& r : rings)
        r.assign(static_cast<size_t>(size), 0.0f);

    table.assign(static_cast<size_t>((phases + 1) * taps), 0.0);
    for (int p = 0; p <= phases; ++p)
    {
        double sum = 0.0;
        for (int k = 0; k < taps; ++k)
        {
            const double u = (firstTap + k) - static_cast<double>(p) / phases;
            const double e = 1.0 - (u / (taps / 2)) * (u / (taps / 2));
            const double win = besselI0(8.0 * std::sqrt(std::clamp(e, 0.0, 1.0))) / besselI0(8.0);
            const double sinc = u == 0.0 ? 1.0 : std::sin(pi * u) / (pi * u);
            table[static_cast<size_t>(p * taps + k)] = sinc * win;
            sum += sinc * win;
        }
        for (int k = 0; k < taps; ++k)
            table[static_cast<size_t>(p * taps + k)] /= sum;
    }

    const int maxReach = static_cast<int>(searchMs * 1e-3 * fs) + 2;
    spliceRef.assign(corrLen, 0.0f);
    spliceStrip.assign(static_cast<size_t>(2 * maxReach + corrLen + 2), 0.0f);
    spliceMatch.assign(static_cast<size_t>(2 * maxReach + 2), 0.0);

    const int velvetLen = static_cast<int>(velvetMs * 1e-3 * fs);
    for (auto& t : takes)
        t.velvetHistory.assign(static_cast<size_t>(std::max(velvetLen, 1)), 0.0f);

    reset();
}

void DoublerEngine::setParams(const DoublerParams& p)
{
    if (p.takes != params.takes || p.seed != params.seed || p.studio != params.studio)
        newTakesPending = true;
    if (p.decorr != params.decorr)
        velvetPending = true;
    params = p;
    params.takes = std::clamp(params.takes, 2, maxTakes);
    params.timingMs = std::clamp(params.timingMs, 0.0f, static_cast<float>(maxTimingMs));
}

int DoublerEngine::pickDelay() const
{
    return studio->finder.lagSamples() + 128;   // a pick is known before any take needs it
}

double DoublerEngine::grid() const
{
    return params.studio ? lookaheadMs * 1e-3 * fs : dMin;
}

int DoublerEngine::latencySamples() const
{
    return latencySamples(params.studio);
}

int DoublerEngine::latencySamples(bool inStudio) const
{
    if (! inStudio)
        return dMin;
    return pickDelay() + static_cast<int>(std::lround(lookaheadMs * 1e-3 * fs)) + studio->drift[0].latencySamples();
}

double DoublerEngine::takeDelay(int take) const
{
    return take >= 0 && take < maxTakes ? takes[static_cast<size_t>(take)].d : 0.0;
}

double DoublerEngine::takeLate(int take) const
{
    return takeDelay(take) - grid();
}

double DoublerEngine::takeCents(int take) const
{
    return take >= 0 && take < maxTakes ? takes[static_cast<size_t>(take)].cents + takes[static_cast<size_t>(take)].wander : 0.0;
}

float DoublerEngine::takePeak(int take) const
{
    return take >= 0 && take < params.takes ? takes[static_cast<size_t>(take)].peak : 0.0f;
}

void DoublerEngine::reset()
{
    for (auto& r : rings)
        std::fill(r.begin(), r.end(), 0.0f);
    written = 0;
    pickLo1 = pickLo2 = pickFast = pickSlow = 0.0;
    pickHold = 0;
    studio->finder.reset();
    studio->count = studio->heard = 0;
    newTakesPending = true;
}

void DoublerEngine::startTakes()
{
    detail::Rng master;
    master.state = params.seed;
    studio->driftOrigin = written - pickDelay();
    studio->heard = studio->count;
    for (int t = 0; t < maxTakes; ++t)
    {
        const uint64_t seed = master.next();
        const uint64_t colourSeed = master.next();
        studio->drift[static_cast<size_t>(t)].reset(master.next(), params.decorr);
        startTake(t, seed, colourSeed);
    }
    newTakesPending = false;
}

void DoublerEngine::startTake(int index, uint64_t seed, uint64_t colourSeed)
{
    auto& t = takes[static_cast<size_t>(index)];
    t.rng = {};
    t.rng.state = seed;
    t.colourRng = {};
    t.colourRng.state = colourSeed;

    const bool original = index == 0;
    t.timing.slow = t.rng.normal();
    t.pitch.slow = t.rng.normal();
    t.target = drawDelay(t);
    t.d = t.target;
    t.dOld = t.d;
    t.cents = original ? 0.0 : 0.5 * params.pitchCents * t.pitch.next(t.rng, params.pitchJitter, params.timingDrift);
    t.wander = 0.0;
    t.fadeLeft = 0;
    t.fadeLen = 1;
    t.fadeEq = true;
    t.nextMoment = params.studio ? INT64_MAX : drawMoment(t, written);   // Studio: no timing moves between picks
    t.planned = drawDelay(t);
    t.nextPick = studio->count;

    t.noteHead = t.noteCount = 0;
    t.noteLevel = t.noteTone = 1.0;
    t.level = t.tone = t.toneLo = 0.0;    // as in the reference: a 0.5 ms fade-in

    // velvet filter: the first tap is the dry signal, then sparse random +-1 pulses that fade by
    // 30 dB over its length. Scaled to unit energy, so the level stays the same.
    const int n = static_cast<int>(t.velvetHistory.size());
    const double spacing = static_cast<double>(n) / velvetPulses;
    t.velvetPos[0] = 0;
    t.velvetPulse[0] = 1.0f;
    t.velvetTaps = 1;
    for (int k = 1; k < velvetPulses && n > velvetPulses; ++k)
    {
        const int pos = std::min(static_cast<int>(k * spacing + t.colourRng.uniform(0.0, spacing - 1.0)), n - 1);
        const double sign = t.colourRng.uniform(0.0, 1.0) < 0.5 ? -1.0 : 1.0;
        t.velvetPos[static_cast<size_t>(t.velvetTaps)] = pos;
        t.velvetPulse[static_cast<size_t>(t.velvetTaps)] = static_cast<float>(sign * std::pow(10.0, -1.5 * pos / n));
        ++t.velvetTaps;
    }
    updateVelvet(t);
    std::fill(t.velvetHistory.begin(), t.velvetHistory.end(), 0.0f);
    t.velvetWrite = 0;
    t.decorrLo1 = t.decorrLo2 = 0.0;
}

// The decorr amount scales the pulses, not the dry tap; the whole filter keeps unit energy.
void DoublerEngine::updateVelvet(Take& t) const
{
    const double amount = std::clamp(static_cast<double>(params.decorr), 0.0, 1.0);
    double energy = 1.0;
    for (int k = 1; k < t.velvetTaps; ++k)
    {
        const double g = amount * t.velvetPulse[static_cast<size_t>(k)];
        t.velvetGain[static_cast<size_t>(k)] = static_cast<float>(g);
        energy += g * g;
    }
    t.velvetGain[0] = 1.0f;
    for (int k = 0; k < t.velvetTaps; ++k)
        t.velvetGain[static_cast<size_t>(k)] /= static_cast<float>(std::sqrt(energy));
}

// ---------------------------------------------------------------- processing

void DoublerEngine::process(const float* const* in, float* const* out, int numSamples)
{
    if (numIn == 0 || rings[0].empty())
        return;
    if (newTakesPending)
        startTakes();
    if (velvetPending)
    {
        for (auto& t : takes)
            updateVelvet(t);
        velvetPending = false;
    }
    for (auto& t : takes)
        t.peak = 0.0f;

    const double norm = std::sqrt(2.0 / params.takes);
    const double copiesGain = norm * std::pow(10.0, params.copiesDb / 20.0);
    const int latency = latencySamples();

    for (int start = 0; start < numSamples; start += block)
    {
        const int n = std::min(block, numSamples - start);

        // copy the input first: out may be the same buffers as in
        float left[block], right[block], mid[block];
        for (int k = 0; k < n; ++k)
        {
            left[k] = in[0][start + k];
            right[k] = in[numIn - 1][start + k];
            mid[k] = 0.5f * (left[k] + right[k]);
            const auto w = static_cast<size_t>((written + k) & mask);
            rings[0][w] = left[k];
            rings[1][w] = right[k];
            rings[2][w] = mid[k];
        }

        // Live: find picks as they come. Studio: find them with look-ahead; the takes run a pick delay behind.
        bool onset = false;
        int64_t now = written;
        if (params.studio)
        {
            int64_t found[8];
            const int count = studio->finder.process(mid, written, n, found, 8);
            for (int i = 0; i < count; ++i)
                studio->list[static_cast<size_t>(studio->count++ % pickListSize)] = found[i];
            now = written - pickDelay();
        }
        else
            onset = detectPick(mid, n);

        float outL[block] = {}, outR[block] = {};
        for (int t = 0; t < params.takes; ++t)
        {
            const double pan = panOf(params.takes, t, std::clamp(static_cast<double>(params.width), 0.0, 1.0));
            const float* ring = rings[pan < 0.0 ? 0 : pan > 0.0 ? 1 : 2].data();
            float y[block];
            double delays[block];
            processTake(t, ring, now, n, onset, y, delays);
            double gain = norm;
            if (t > 0)
            {
                colour(t, y, delays, now, n);
                gain = copiesGain;
            }
            else if (params.studio)
            {
                auto& dry = studio->drift[0];   // the original gets no drift, only the same delay
                for (int k = 0; k < n; ++k)
                    y[k] = dry.processDry(y[k]);
            }
            const double a = 0.25 * pi * (pan + 1.0);   // constant-power pan
            const auto gl = static_cast<float>(gain * std::cos(a));
            const auto gr = static_cast<float>(gain * std::sin(a));
            auto& peak = takes[static_cast<size_t>(t)].peak;
            for (int k = 0; k < n; ++k)
            {
                outL[k] += gl * y[k];
                outR[k] += gr * y[k];
                peak = std::max(peak, std::abs(y[k]));
            }
        }
        for (int k = 0; k < n; ++k)
        {
            out[0][start + k] = outL[k];
            out[1][start + k] = outR[k];
        }
        written += n;

        if (params.studio)   // the view marks a pick when it reaches the output
            while (studio->heard < studio->count
                   && studio->list[static_cast<size_t>(studio->heard % pickListSize)] + latency < written)
            {
                ++studio->heard;
                ++picks;
            }
    }
}

// Clear picks only: power above pickHz in a 1 ms window against a 30 ms window. Distortion squashes
// the level jump of a pick in the full band, but the pick noise still stands out in the highs.
bool DoublerEngine::detectPick(const float* mid, int n)
{
    const double a = onePole(pickHz, fs);
    const double aFast = 1.0 - std::exp(-1.0 / (fs * 0.001));
    const double aSlow = 1.0 - std::exp(-1.0 / (fs * 0.030));
    bool found = false;
    for (int k = 0; k < n; ++k)
    {
        pickLo1 += a * (mid[k] - pickLo1);
        const double h1 = mid[k] - pickLo1;
        pickLo2 += a * (h1 - pickLo2);
        const double h = h1 - pickLo2;
        const double pw = h * h;
        pickFast += aFast * (pw - pickFast);
        if (pickHold > 0)
            --pickHold;
        else if (pickFast > pickRatio * pickSlow && pickFast > 1e-7)
        {
            found = true;
            ++picks;
            pickHold = static_cast<int>(0.040 * fs);
        }
        pickSlow += aSlow * (pw - pickSlow);
    }
    return found;
}

// now: the take's time (Live: the input's time; Studio: a pick delay behind it).
void DoublerEngine::processTake(int index, const float* ring, int64_t now, int n, bool onset, float* y, double* delays)
{
    auto& t = takes[static_cast<size_t>(index)];
    const bool original = index == 0;
    const int64_t b0 = now;
    const double band = bandMs * 1e-3 * fs;

    if (params.studio)
        studioNote(t, original, ring, b0, n);

    if (onset)
        newNote(t, original, b0);
    else if (t.fadeLeft == 0 && b0 >= t.nextMoment)
    {
        t.nextMoment = drawMoment(t, b0);
        newMoment(t, original, ring, b0);
    }
    else if (t.fadeLeft == 0 && (std::abs(t.d - t.target) > band || t.d < dMin + 1))
    {
        if (!spliceToward(t, ring, b0, band, static_cast<int>(0.5 * band)))
            jumpTo(t, t.target, spliceFade, true);
    }

    const double wanderCents = original ? 0.0 : params.wanderCents;
    t.wander += (1.0 - std::exp(-block / (fs * 0.4))) * (wanderCents * t.rng.normal() - t.wander);   // moves over about 0.4 s
    double step = 1.0 - std::pow(2.0, (t.cents + t.wander) / 1200.0);
    if (t.d + n * step < dMin)   // never read the future
        step = (dMin - t.d) / n;

    for (int k = 0; k < n; ++k)
    {
        delays[k] = t.d + k * step;
        y[k] = read(ring, static_cast<double>(b0 + k) - delays[k]);
    }
    if (t.fadeLeft > 0)
    {
        const int m = std::min(n, t.fadeLeft);
        for (int k = 0; k < m; ++k)
        {
            // the old read head may not reach the future either (the reference reads zeros there)
            const double dOld = std::max(t.dOld + k * step, static_cast<double>(dMin));
            const double old = read(ring, static_cast<double>(b0 + k) - dOld);
            const double g = static_cast<double>(t.fadeLen - t.fadeLeft + k + 1) / t.fadeLen;
            if (t.fadeEq)
                y[k] = static_cast<float>(std::sin(0.5 * pi * g) * y[k] + std::cos(0.5 * pi * g) * old);
            else
                y[k] = static_cast<float>(g * y[k] + (1.0 - g) * old);
        }
        t.dOld += n * step;
        t.fadeLeft -= m;
    }
    t.d += n * step;
}

// Studio (StudioTake.process): the picks are known ahead. At every pick the take jumps to its planned timing
// so that the jump ends marginMs before the attack reaches its read head. If the waveform lines up well within
// nearMs of the planned timing it lands there (a seamless splice); else exactly.
void DoublerEngine::studioNote(Take& t, bool original, const float* ring, int64_t now, int n)
{
    if (t.nextPick >= studio->count || t.fadeLeft != 0)
        return;
    const int64_t pick = studio->list[static_cast<size_t>(t.nextPick % pickListSize)];
    const double due = static_cast<double>(pick) + std::min(t.d, t.planned) - marginMs * 1e-3 * fs - onsetFade;
    if (static_cast<double>(now + n) <= due)
        return;

    const double near = nearMs * 1e-3 * fs;
    t.target = t.planned;
    if (!spliceToward(t, ring, now, near, 0) || std::abs(t.d - t.target) > near)
        if (t.fadeLeft == 0)
            jumpTo(t, t.target, onsetFade, true);

    const double pitchCents = original ? 0.0 : params.pitchCents;
    t.cents = 0.5 * pitchCents * t.pitch.next(t.rng, params.pitchJitter, params.timingDrift);
    addNote(t, pick);
    ++t.nextPick;
    t.planned = drawDelay(t);
}

// Level and tone per pick, then the velvet filter (Live) or the overtone drift (Studio). The level change
// follows the read head: a note's level starts when its pick is heard in this take.
void DoublerEngine::colour(int index, float* y, const double* delays, int64_t now, int n)
{
    auto& t = takes[static_cast<size_t>(index)];
    auto& drift = studio->drift[static_cast<size_t>(index)];
    const double aLevel = onePole(300.0, fs);   // about 0.5 ms smoothing, no clicks
    const double aTone = onePole(toneHz, fs);
    const double aDecorr = onePole(decorrHz, fs);
    const bool velvet = params.decorr > 0.0f && ! params.studio;
    const int hLen = static_cast<int>(t.velvetHistory.size());

    for (int k = 0; k < n; ++k)
    {
        const double readPos = static_cast<double>(now + k) - delays[k];
        while (t.noteCount > 0 && static_cast<double>(t.notes[static_cast<size_t>(t.noteHead)].pick) <= readPos)
        {
            const auto& note = t.notes[static_cast<size_t>(t.noteHead)];
            t.noteLevel = note.level;
            t.noteTone = note.tone;
            t.noteHead = (t.noteHead + 1) % maxNotes;
            --t.noteCount;
            if (params.studio)   // the attack reaches this take now: a new drift field from here
                drift.attack(now + k - studio->driftOrigin, params.decorr);
        }
        t.level += aLevel * (t.noteLevel - t.level);
        t.tone += aLevel * (t.noteTone - t.tone);
        t.toneLo += aTone * (y[k] - t.toneLo);
        double v = t.level * (t.toneLo + t.tone * (y[k] - t.toneLo));

        if (velvet)
        {
            t.decorrLo1 += aDecorr * (v - t.decorrLo1);
            t.decorrLo2 += aDecorr * (t.decorrLo1 - t.decorrLo2);
            t.velvetHistory[static_cast<size_t>(t.velvetWrite)] = static_cast<float>(v - t.decorrLo2);
            double high = 0.0;
            for (int i = 0; i < t.velvetTaps; ++i)
            {
                int p = t.velvetWrite - t.velvetPos[static_cast<size_t>(i)];
                if (p < 0)
                    p += hLen;
                high += t.velvetGain[static_cast<size_t>(i)] * t.velvetHistory[static_cast<size_t>(p)];
            }
            if (++t.velvetWrite == hLen)
                t.velvetWrite = 0;
            v = t.decorrLo2 + high;
        }
        y[k] = params.studio ? drift.process(static_cast<float>(v)) : static_cast<float>(v);
    }
}

double DoublerEngine::drawDelay(Take& t)
{
    const double spread = params.timingMs * 1e-3 * fs;
    const double roll = t.timing.next(t.rng, params.timingJitter, params.timingDrift);
    if (params.studio)   // early or late around the grid
        return grid() + std::clamp(0.5 * spread * roll, -spread, spread);
    // Live: a take cannot be earlier than dMin, so the timing is folded to the late side.
    return dMin + std::min(std::abs(0.5 * spread * roll), spread);
}

int64_t DoublerEngine::drawMoment(Take& t, int64_t now)
{
    return now + static_cast<int64_t>(momentMs * 1e-3 * fs * t.rng.uniform(0.5, 1.5));
}

void DoublerEngine::addNote(Take& t, int64_t pick)
{
    const double level = std::pow(10.0, 0.5 * params.levelDb * std::clamp(t.rng.normal(), -2.0, 2.0) / 20.0);
    const double tone = std::pow(10.0, 2.0 * params.tone * std::clamp(t.rng.normal(), -2.0, 2.0) / 20.0);
    if (t.noteCount == maxNotes)   // cannot happen with the 40 ms pick hold; drop the oldest
    {
        t.noteHead = (t.noteHead + 1) % maxNotes;
        --t.noteCount;
    }
    t.notes[static_cast<size_t>((t.noteHead + t.noteCount) % maxNotes)] = { pick, static_cast<float>(level), static_cast<float>(tone) };
    ++t.noteCount;
}

// A clear pick: new timing, pitch, level and tone. The jump happens now, before the attack
// reaches this take's read head.
void DoublerEngine::newNote(Take& t, bool original, int64_t now)
{
    t.target = drawDelay(t);
    const double pitchCents = original ? 0.0 : params.pitchCents;
    t.cents = 0.5 * pitchCents * t.pitch.next(t.rng, params.pitchJitter, params.timingDrift);
    addNote(t, now);
    t.nextMoment = drawMoment(t, now);
    if (t.fadeLeft == 0)
        jumpTo(t, t.target, onsetFade, true);
}

// Between picks: new timing and pitch, reached with a matched splice.
// If no good match is found the take keeps its timing and tries again.
void DoublerEngine::newMoment(Take& t, bool original, const float* ring, int64_t now)
{
    const double old = t.target;
    t.target = drawDelay(t);
    if (std::abs(t.d - t.target) >= 24.0 && !spliceToward(t, ring, now, searchMs * 1e-3 * fs, 24))
    {
        t.target = old;
        return;
    }
    const double pitchCents = original ? 0.0 : params.pitchCents;
    t.cents = 0.5 * pitchCents * t.pitch.next(t.rng, params.pitchJitter, params.timingDrift);
}

// Jump by a whole number of waveform periods (best match of the recent past), as close to the
// target as the match allows. Returns false if nothing matches well enough.
bool DoublerEngine::spliceToward(Take& t, const float* ring, int64_t now, double reach, int minJump)
{
    const int di = static_cast<int>(std::lround(t.d));
    const int lo = static_cast<int>(std::max(static_cast<double>(dMin), t.target - reach));
    const int hi = static_cast<int>(t.target + reach);
    const int count = hi - lo + 1;   // candidate j <-> delay hi - j
    if (hi <= lo || count + corrLen > static_cast<int>(spliceStrip.size()) || count > static_cast<int>(spliceMatch.size()))
        return false;

    double refEnergy = 0.0;
    for (int i = 0; i < corrLen; ++i)
    {
        const float v = ring[(now - di - corrLen + i) & mask];
        spliceRef[static_cast<size_t>(i)] = v;
        refEnergy += static_cast<double>(v) * v;
    }
    const int stripLen = count - 1 + corrLen;
    for (int i = 0; i < stripLen; ++i)
        spliceStrip[static_cast<size_t>(i)] = ring[(now - hi - corrLen + i) & mask];

    double energy = 0.0;
    for (int i = 0; i < corrLen; ++i)
        energy += static_cast<double>(spliceStrip[static_cast<size_t>(i)]) * spliceStrip[static_cast<size_t>(i)];
    double best = -1.0;
    for (int j = 0; j < count; ++j)
    {
        if (j > 0)
        {
            const double gone = spliceStrip[static_cast<size_t>(j - 1)];
            const double added = spliceStrip[static_cast<size_t>(j - 1 + corrLen)];
            energy = std::max(energy - gone * gone + added * added, 0.0);
        }
        double num = 0.0;
        for (int i = 0; i < corrLen; ++i)
            num += static_cast<double>(spliceStrip[static_cast<size_t>(j + i)]) * spliceRef[static_cast<size_t>(i)];
        const double c = num / std::sqrt(refEnergy * energy + 1e-20);
        spliceMatch[static_cast<size_t>(j)] = c;
        best = std::max(best, c);
    }

    const double floor = std::max(best - 0.05, matchMin);
    int chosen = -1;
    double chosenDist = 0.0;
    for (int j = 0; j < count; ++j)
    {
        const double c = spliceMatch[static_cast<size_t>(j)];
        const bool isMax = j == 0 || j == count - 1
                           || (c >= spliceMatch[static_cast<size_t>(j - 1)] && c >= spliceMatch[static_cast<size_t>(j + 1)]);
        const int cand = hi - j;
        if (!isMax || c < floor || std::abs(cand - di) < minJump)
            continue;
        const double dist = std::abs(cand - t.target);
        if (chosen < 0 || dist < chosenDist)
        {
            chosen = j;
            chosenDist = dist;
        }
    }
    if (chosen < 0 || chosenDist >= std::abs(di - t.target))   // nothing good, or the take is already closer
        return false;

    double frac = 0.0;
    if (chosen > 0 && chosen < count - 1)
    {
        const double cm = spliceMatch[static_cast<size_t>(chosen - 1)];
        const double c0 = spliceMatch[static_cast<size_t>(chosen)];
        const double cp = spliceMatch[static_cast<size_t>(chosen + 1)];
        const double curve = cm - 2.0 * c0 + cp;
        if (curve < 0.0)
            frac = 0.5 * (cm - cp) / curve;
    }
    t.dOld = t.d;
    t.d = t.d - (di - (hi - (chosen + frac)));
    t.fadeLen = t.fadeLeft = spliceFade;
    t.fadeEq = spliceMatch[static_cast<size_t>(chosen)] < 0.5;
    return true;
}

void DoublerEngine::jumpTo(Take& t, double target, int fade, bool eq)
{
    if (std::abs(t.d - target) < 4.0)
        return;
    t.dOld = t.d;
    t.d = target;
    t.fadeLen = t.fadeLeft = fade;
    t.fadeEq = eq;
}

// Windowed-sinc interpolation, 16 taps, 64 phases with linear blending between them.
float DoublerEngine::read(const float* ring, double pos) const
{
    const double whole = std::floor(pos);
    const auto ip = static_cast<int64_t>(whole);
    const double fp = (pos - whole) * phases;
    const int p = std::min(static_cast<int>(fp), phases - 1);
    const double a = fp - p;
    const double* t0 = table.data() + p * taps;
    const double* t1 = t0 + taps;
    double sum = 0.0;
    for (int k = 0; k < taps; ++k)
        sum += ring[(ip + firstTap + k) & mask] * (t0[k] * (1.0 - a) + t1[k] * a);
    return static_cast<float>(sum);
}

} // namespace tp
