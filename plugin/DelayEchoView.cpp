#include "DelayEchoView.h"

#include "Theme.h"

using namespace gt;

namespace
{
constexpr int taps = tp::DelayParams::maxTaps;
constexpr int mainTap = taps;
constexpr double historyRate = 120.0;   // input levels kept per second
constexpr double historySeconds = 9.0;
const juce::Colour leftColour { 0xffffc94a };    // the left (or mid) line
const juce::Colour rightColour { 0xff4aa3ff };   // the right (or side) line
const juce::Colour tapColour { 0xff4ad6c3 };

juce::File patternFolder()
{
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Kursat/Guitar Tools/Patterns");
}

// The built-in patterns: position (part of the line), level (dB), pan.
struct Pattern
{
    const char* name;
    std::vector<std::array<float, 3>> taps;
};
const std::vector<Pattern>& patterns()
{
    static const std::vector<Pattern> list {
        { "Straight 8ths", { { 0.5f, -3.0f, 0.0f } } },
        { "Straight 16ths", { { 0.25f, -6.0f, 0.0f }, { 0.5f, -3.0f, 0.0f }, { 0.75f, -6.0f, 0.0f } } },
        { "Triplets", { { 1.0f / 3.0f, -4.0f, -0.4f }, { 2.0f / 3.0f, -4.0f, 0.4f } } },
        { "Dotted 8th + 16th", { { 0.375f, -2.0f, -0.5f }, { 0.75f, -6.0f, 0.5f } } },
        { "Gallop", { { 0.5f, -3.0f, 0.0f }, { 0.75f, -6.0f, 0.0f } } },
        { "Reverse gallop", { { 0.25f, -6.0f, 0.0f }, { 0.5f, -3.0f, 0.0f } } },
        { "Swing 16ths", { { 0.29f, -6.0f, -0.3f }, { 0.5f, -3.0f, 0.0f }, { 0.79f, -6.0f, 0.3f } } },
        { "Off-beats", { { 0.25f, -3.0f, -0.7f }, { 0.75f, -3.0f, 0.7f } } },
        { "Clave 3-2", { { 0.1875f, -3.0f, -0.5f }, { 0.375f, -3.0f, 0.5f }, { 0.625f, -3.0f, -0.5f }, { 0.75f, -3.0f, 0.5f } } },
        { "Bouncing ball", { { 0.4f, -1.0f, 0.0f }, { 0.65f, -3.0f, 0.0f }, { 0.8f, -6.0f, 0.0f }, { 0.89f, -9.0f, 0.0f }, { 0.95f, -12.0f, 0.0f } } },
        { "Speed up", { { 0.3f, -3.0f, -0.6f }, { 0.55f, -4.0f, 0.6f }, { 0.75f, -5.0f, -0.6f }, { 0.9f, -6.0f, 0.6f } } },
        { "Wide 8ths", { { 0.25f, -4.0f, -1.0f }, { 0.5f, -4.0f, 1.0f }, { 0.75f, -4.0f, -1.0f } } },
    };
    return list;
}
} // namespace

DelayEchoView::DelayEchoView (TransposeProcessor& p) : proc (p), delay (p.delaySection())
{
    inputHistory.assign ((size_t) (historyRate * historySeconds), 0.0f);
    setWantsKeyboardFocus (true);
    setTapMode (false);
}

DelayEchoView::~DelayEchoView()
{
    delay.viewWanted = false;
}

void DelayEchoView::setViewOn (bool on)
{
    viewOn = on;
    updateRunning();
    repaint();
}

void DelayEchoView::setTapMode (bool on)
{
    tapMode = on;
    selection = 0;
    hover = -1;
    setTooltip (tapMode ? "Taps\nThe echoes inside one line time (0 ... 100 %), heard beside the main echo (the bar at 100 %) and "
                          "repeated by the feedback. In Rhythm mode they are the pattern.\nDouble-click: a new tap. Drag: position "
                          "and level (Shift: off the grid). Ctrl+drag left/right: pan. Alt+click: delete. Ctrl+click or a "
                          "rectangle: select several. Right-click: patterns, random, space evenly, ramps, pan shapes, repeats, files."
                        : "Echoes\nThe input (left) and every repeat: the left line above the middle, the right line below. A bar "
                          "lights up when the sound it repeats passes.\nDrag: left/right = time (synced: the offset), up/down = feedback.");
    repaint();
}

void DelayEchoView::visibilityChanged()
{
    updateRunning();
}

void DelayEchoView::updateRunning()
{
    const bool run = viewOn && isShowing();
    delay.viewWanted = run;
    if (run)
        startTimerHz (30);
    else
        stopTimer();
}

void DelayEchoView::timerCallback()
{
    if (! isShowing())
        return updateRunning();

    // the newest levels: one history value per 1/120 s
    auto& fifo = delay.frameFifo;
    const int ready = fifo.getNumReady();
    const double fs = delay.viewSampleRate.load();
    float in = 0.0f, l = 0.0f, r = 0.0f;
    if (ready > 0)
    {
        const auto scope = fifo.read (ready);
        auto take = [&] (int start, int size)
        {
            for (int i = 0; i < size; ++i)
            {
                const auto& f = delay.frames[(size_t) (start + i)];
                in = juce::jmax (in, f.input);
                l = juce::jmax (l, f.echo[0]);
                r = juce::jmax (r, f.echo[1]);
                historySamples += f.samples;
                inputHistory[(size_t) historyWrite] = juce::jmax (inputHistory[(size_t) historyWrite], f.input);
                while (historySamples >= fs / historyRate)
                {
                    historySamples -= fs / historyRate;
                    historyWrite = (historyWrite + 1) % (int) inputHistory.size();
                    inputHistory[(size_t) historyWrite] = 0.0f;
                }
            }
        };
        take (scope.startIndex1, scope.blockSize1);
        take (scope.startIndex2, scope.blockSize2);
    }
    liveInput = juce::jmax (in, liveInput * 0.8f);
    liveEcho[0] = juce::jmax (l, liveEcho[0] * 0.8f);
    liveEcho[1] = juce::jmax (r, liveEcho[1] * 0.8f);
    repaint();
}

float DelayEchoView::inputAt (double msAgo) const
{
    const int n = (int) inputHistory.size();
    const int back = (int) (msAgo / 1000.0 * historyRate);
    if (back < 0 || back >= n - 1)
        return 0.0f;
    const int i = ((historyWrite - back) % n + n) % n;
    return juce::jmax (inputHistory[(size_t) i], inputHistory[(size_t) ((i - 1 + n) % n)]);
}

// ---------------------------------------------------------------- the echoes the settings make

std::vector<DelayEchoView::Echo> DelayEchoView::echoesOf (const tp::DelayParams& p, double untilMs)
{
    // the segment times, as the engine sets them (without prime numbers)
    const double g = juce::jlimit (-1.0, 1.0, (double) p.groove) / 3.0;
    double left = p.timeMs, right = p.timeMs;
    const bool ping = p.mode == tp::DelayParams::pingPong;
    if (p.mode == tp::DelayParams::dual)
        right = p.time2Ms;
    else if (! ping)
    {
        left += juce::jmax (0.0, (double) -p.offsetMs);
        right += juce::jmax (0.0, (double) p.offsetMs);
    }
    double len[2][2] = { { left * (1.0 + g), left * (1.0 - g) }, { right * (1.0 + g), right * (1.0 - g) } };
    const int start = p.startRight ? 1 : 0;
    if (ping)
    {
        len[start][0] = p.timeMs * (1.0 + g);
        len[1 - start][1] = p.time2Ms * (1.0 - g);
    }
    const double fb = p.freeze ? 1.0 : juce::jlimit (0.0, 1.0, (double) p.feedback);
    const double x = ping ? 1.0 : juce::jlimit (0.0, 1.0, (double) p.cross);
    const double bal = juce::jlimit (-1.0, 1.0, (double) p.feedbackBalance);
    const double sideGain[2] = { juce::jmin (1.0, 1.0 - bal), juce::jmin (1.0, 1.0 + bal) };
    auto weight = [&] (int to, int from)
    {
        const double sign = (to == 0 ? p.invertLeft : p.invertRight) ? -1.0 : 1.0;
        return fb * sideGain[to] * sign * (to == from ? 1.0 - x : x);
    };
    const double acc = p.mode == tp::DelayParams::rhythm ? 0.0 : juce::jlimit (-1.0, 1.0, (double) p.accent);
    const double segGain[2] = { acc < 0.0 ? 1.0 + 0.9 * acc : 1.0, acc > 0.0 ? 1.0 - 0.9 * acc : 1.0 };
    const double mainGain = p.mainTap ? juce::Decibels::decibelsToGain ((double) p.mainLevelDb) : 0.0;
    const auto positions = tp::DelayEngine::warpedPositions (p);
    const auto shaped = tp::DelayEngine::shapedGains (p);

    struct Item
    {
        double ms;
        int side, seg;
        double amp;
    };
    std::vector<Item> items, next;
    for (int c = 0; c < 2; ++c)
        if (! ping || c == start)
            items.push_back ({ len[c][0], c, 0, 1.0 });

    std::vector<Echo> out;
    auto emit = [&] (double ms, int side, double gain, double pan, bool tap)
    {
        // pan moves an echo towards the other side
        const double stay = pan == 0.0 || (pan > 0.0) == (side == 1) ? 1.0 : 1.0 - std::abs (pan);
        if (ms <= untilMs && std::abs (gain * stay) > 1e-4)
            out.push_back ({ ms, side, gain * stay, tap });
        if (ms <= untilMs && pan != 0.0 && (pan > 0.0) != (side == 1) && std::abs (gain * pan) > 1e-4)
            out.push_back ({ ms, 1 - side, gain * std::abs (pan), tap });
    };
    for (int generation = 0; generation < 40 && ! items.empty(); ++generation)
    {
        next.clear();
        for (const auto& it : items)
        {
            const double segStart = it.ms - len[it.side][it.seg];
            emit (it.ms, it.side, it.amp * segGain[it.seg] * mainGain, p.mainPan, false);
            for (int k = 0; k < taps; ++k)
                if (p.taps[(size_t) k].enabled)
                    emit (segStart + positions[(size_t) k] * len[it.side][it.seg], it.side,
                          it.amp * segGain[it.seg] * juce::Decibels::decibelsToGain ((double) p.taps[(size_t) k].levelDb) * shaped[(size_t) k],
                          p.taps[(size_t) k].pan, true);
            const int s2 = 1 - it.seg;
            for (int d = 0; d < 2; ++d)
            {
                if (ping && ! ((s2 == 1 && d != start) || (s2 == 0 && d == start)))
                    continue;
                const double amp = it.amp * weight (d, it.side);
                const double ms = it.ms + len[d][s2];
                if (std::abs (amp) < 0.004 || ms > untilMs + 10.0)
                    continue;
                bool merged = false;
                for (auto& n : next)
                    if (n.side == d && n.seg == s2 && std::abs (n.ms - ms) < 0.01)
                    {
                        n.amp += amp;
                        merged = true;
                        break;
                    }
                if (! merged && next.size() < 300)
                    next.push_back ({ ms, d, s2, amp });
            }
        }
        std::swap (items, next);
    }
    return out;
}

// ---------------------------------------------------------------- helpers

juce::Rectangle<float> DelayEchoView::plot() const
{
    auto r = getLocalBounds().toFloat().reduced (8.0f, 6.0f);
    r.removeFromBottom (14.0f);
    r.removeFromLeft (tapMode ? 30.0f : 18.0f);   // the input bar, or the dB scale of the taps
    r.removeFromRight (14.0f);                    // the output meters
    return r;
}

juce::RangedAudioParameter* DelayEchoView::param (const juce::String& id) const
{
    return proc.state().getParameter (id);
}

float DelayEchoView::get (const juce::String& id) const
{
    const auto* p = param (id);
    return p->convertFrom0to1 (p->getValue());
}

void DelayEchoView::set (const juce::String& id, float value, bool gesture)
{
    auto* p = param (id);
    if (gesture)
        p->beginChangeGesture();
    p->setValueNotifyingHost (p->convertTo0to1 (value));
    if (gesture)
        p->endChangeGesture();
}

double DelayEchoView::spanMs (const tp::DelayParams& p) const
{
    const double longest = juce::jmax ((double) p.timeMs, p.mode == tp::DelayParams::dual || p.mode == tp::DelayParams::pingPong ? (double) p.time2Ms : 0.0);
    return juce::jlimit (300.0, historySeconds * 1000.0 - 200.0, longest * (p.mode == tp::DelayParams::pingPong ? 4.5 : 5.5) + 30.0);
}

double DelayEchoView::gridStep() const
{
    const auto p = delay.currentParams (delay.lastBpm.load());
    const int grid = (int) get ("dlGrid");
    constexpr double gridBeats[] = { 1.0, 0.5, 0.25, 0.125, 0.0625 };
    if ((int) get ("dlSync") == 0)
        return 1.0 / 16.0;
    const double beatMs = 60000.0 / delay.lastBpm.load();
    return juce::jlimit (1.0 / 128.0, 1.0, gridBeats[juce::jlimit (0, 4, grid)] * beatMs / p.timeMs);
}

float DelayEchoView::xOfPosition (double position) const
{
    const auto r = plot();
    return r.getX() + r.getWidth() * (float) position;
}

double DelayEchoView::positionAt (float x) const
{
    const auto r = plot();
    return juce::jlimit (0.0, 1.0, (double) ((x - r.getX()) / r.getWidth()));
}

float DelayEchoView::yOfLevel (double db) const
{
    const auto r = plot();
    return r.getBottom() - r.getHeight() * (float) ((juce::jlimit (-60.0, 6.0, db) + 60.0) / 66.0);
}

double DelayEchoView::levelAt (float y) const
{
    const auto r = plot();
    return juce::jlimit (-60.0, 6.0, (r.getBottom() - y) / r.getHeight() * 66.0 - 60.0);
}

juce::Point<float> DelayEchoView::tapPoint (int tap) const
{
    if (tap == mainTap)
        return { xOfPosition (1.0), yOfLevel (get ("dlMainLevel")) };
    return { xOfPosition (get (DelaySection::tapId (tap, "Pos")) / 100.0), yOfLevel (get (DelaySection::tapId (tap, "Level"))) };
}

int DelayEchoView::tapAt (juce::Point<float> pos) const
{
    int best = -1;
    float bestDist = 9.0f;
    for (int k = 0; k <= taps; ++k)
    {
        if (k < taps && get (DelaySection::tapId (k, "On")) < 0.5f)
            continue;
        const auto c = tapPoint (k);
        // the bar from the bottom to the top dot counts too
        const float d = std::abs (pos.x - c.x) < 5.0f && pos.y > c.y - 6.0f ? 0.0f : c.getDistanceFrom (pos);
        if (d < bestDist)
        {
            bestDist = d;
            best = k;
        }
    }
    return best;
}

// ---------------------------------------------------------------- drawing

void DelayEchoView::paint (juce::Graphics& g)
{
    g.setColour (theme::background);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 8.0f);
    if (! viewOn)
    {
        g.setColour (theme::textDim);
        g.setFont (juce::FontOptions (14.0f));
        g.drawText ("View off (no CPU)", getLocalBounds(), juce::Justification::centred);
        return;
    }
    const auto r = plot();
    const auto p = delay.currentParams (delay.lastBpm.load());
    g.setFont (juce::FontOptions (11.0f));

    // output meters on the right
    for (int c = 0; c < 2; ++c)
    {
        const float level = juce::jlimit (0.0f, 1.0f, (juce::Decibels::gainToDecibels (liveEcho[c], -60.0f) + 60.0f) / 60.0f);
        auto bar = juce::Rectangle<float> (r.getRight() + 4.0f + 5.0f * (float) c, r.getY(), 3.0f, r.getHeight());
        g.setColour (theme::panelLight);
        g.fillRect (bar);
        g.setColour (c == 0 ? leftColour : rightColour);
        g.fillRect (bar.withTop (bar.getBottom() - bar.getHeight() * level));
    }

    if (tapMode)
    {
        // grid, dB scale
        const double step = gridStep();
        for (double pos = 0.0; pos <= 1.0001; pos += step)
        {
            const bool beat = std::abs (pos * 4.0 - std::round (pos * 4.0)) < 1e-6;
            g.setColour (theme::outline.withAlpha (beat ? 0.9f : 0.4f));
            g.drawVerticalLine (juce::roundToInt (xOfPosition (pos)), r.getY(), r.getBottom());
        }
        for (double db : { 0.0, -12.0, -24.0, -36.0, -48.0 })
        {
            g.setColour (theme::outline.withAlpha (0.5f));
            g.drawHorizontalLine (juce::roundToInt (yOfLevel (db)), r.getX(), r.getRight());
            g.setColour (theme::textDim);
            g.drawText (juce::String ((int) db), juce::Rectangle<float> (r.getX() - 30.0f, yOfLevel (db) - 7.0f, 26.0f, 14.0f),
                        juce::Justification::centredRight);
        }
        g.drawText ("0 %", juce::Rectangle<float> (r.getX() - 10.0f, r.getBottom() + 1.0f, 40.0f, 13.0f), juce::Justification::centredLeft);
        g.drawText (juce::String (p.timeMs, 0) + " ms", juce::Rectangle<float> (r.getRight() - 80.0f, r.getBottom() + 1.0f, 80.0f, 13.0f),
                    juce::Justification::centredRight);

        // taps: a bar up to a dot; the dot's colour shows the pan (left warm, right cold)
        const auto gains = tp::DelayEngine::shapedGains (p);
        const auto positions = tp::DelayEngine::warpedPositions (p);
        for (int k = 0; k <= taps; ++k)
        {
            if (k < taps && get (DelaySection::tapId (k, "On")) < 0.5f)
                continue;
            const auto c = tapPoint (k);
            const bool hot = hover == k || (selection & (1 << k)) != 0;
            const float pan = k == mainTap ? get ("dlMainPan") / 100.0f : get (DelaySection::tapId (k, "Pan")) / 100.0f;
            const auto colour = k == mainTap ? theme::text : tapColour;
            g.setColour (colour.withAlpha (hot ? 0.55f : 0.3f));
            g.fillRect (juce::Rectangle<float> (c.x - 3.0f, c.y, 6.0f, r.getBottom() - c.y));
            if (k < taps && (std::abs (positions[(size_t) k] - get (DelaySection::tapId (k, "Pos")) / 100.0) > 0.002 || gains[(size_t) k] < 0.999))
            {
                // where Warp and Shape put it
                const float wx = xOfPosition (positions[(size_t) k]);
                const float wy = yOfLevel (get (DelaySection::tapId (k, "Level")) + juce::Decibels::gainToDecibels (gains[(size_t) k], -60.0));
                g.setColour (tapColour.withAlpha (0.5f));
                g.drawLine (c.x, c.y, wx, wy, 1.0f);
                g.drawEllipse (wx - 3.0f, wy - 3.0f, 6.0f, 6.0f, 1.0f);
            }
            const auto dot = pan < 0.0f ? colour.interpolatedWith (leftColour, -pan) : colour.interpolatedWith (rightColour, pan);
            g.setColour (dot);
            const float rad = hot ? 6.0f : 5.0f;
            g.fillEllipse (c.x - rad, c.y - rad, 2 * rad, 2 * rad);
            if ((selection & (1 << k)) != 0)
            {
                g.setColour (theme::text);
                g.drawEllipse (c.x - rad - 3.0f, c.y - rad - 3.0f, 2 * rad + 6.0f, 2 * rad + 6.0f, 1.2f);
            }
        }
        if (drag == Drag::select && ! selectRect.isEmpty())
        {
            g.setColour (theme::text.withAlpha (0.08f));
            g.fillRect (selectRect);
            g.setColour (theme::text.withAlpha (0.4f));
            g.drawRect (selectRect, 1.0f);
        }
        if (hover >= 0)
        {
            juce::String text;
            if (hover == mainTap)
                text << "Main tap  " << juce::String (get ("dlMainLevel"), 1) << " dB  pan " << juce::roundToInt (get ("dlMainPan"));
            else
                text << "Tap " << (hover + 1) << "  " << juce::String (get (DelaySection::tapId (hover, "Pos")), 1) << " % ("
                     << juce::roundToInt (get (DelaySection::tapId (hover, "Pos")) / 100.0f * p.timeMs) << " ms)  "
                     << juce::String (get (DelaySection::tapId (hover, "Level")), 1) << " dB  pan "
                     << juce::roundToInt (get (DelaySection::tapId (hover, "Pan")));
            g.setColour (juce::Colour (0xee101216));
            g.fillRoundedRectangle (r.getX() + 4.0f, r.getY() + 2.0f, 330.0f, 18.0f, 4.0f);
            g.setColour (tapColour);
            g.drawText (text, juce::Rectangle<float> (r.getX() + 10.0f, r.getY() + 2.0f, 320.0f, 18.0f), juce::Justification::centredLeft);
        }
        return;
    }

    // echoes mode: time grid
    const double span = spanMs (p);
    auto xOfMs = [&] (double ms) { return r.getX() + r.getWidth() * (float) (ms / span); };
    const bool synced = (int) get ("dlSync") != 0;
    const double beatMs = 60000.0 / delay.lastBpm.load();
    const double tick = synced ? beatMs : (span > 3000.0 ? 1000.0 : span > 1200.0 ? 500.0 : span > 600.0 ? 200.0 : 100.0);
    for (double t = tick; t < span; t += tick)
    {
        g.setColour (theme::outline.withAlpha (0.5f));
        g.drawVerticalLine (juce::roundToInt (xOfMs (t)), r.getY(), r.getBottom());
        g.setColour (theme::textDim);
        g.drawText (synced ? juce::String (juce::roundToInt (t / beatMs)) : (t >= 1000.0 ? juce::String (t / 1000.0, 1) + " s" : juce::String ((int) t)),
                    juce::Rectangle<float> (xOfMs (t) - 20.0f, r.getBottom() + 1.0f, 40.0f, 13.0f), juce::Justification::centred);
    }
    g.setColour (theme::outline);
    g.drawHorizontalLine (juce::roundToInt (r.getCentreY()), r.getX(), r.getRight());
    g.setColour (theme::textDim);
    g.drawText ("L", juce::Rectangle<float> (r.getX() + 2.0f, r.getY(), 12.0f, 13.0f), juce::Justification::centredLeft);
    g.drawText ("R", juce::Rectangle<float> (r.getX() + 2.0f, r.getBottom() - 13.0f, 12.0f, 13.0f), juce::Justification::centredLeft);

    // the input bar
    const float inLevel = juce::jlimit (0.0f, 1.0f, (juce::Decibels::gainToDecibels (liveInput, -48.0f) + 48.0f) / 48.0f);
    g.setColour (theme::panelLight);
    g.fillRect (juce::Rectangle<float> (r.getX() - 14.0f, r.getY(), 6.0f, r.getHeight()));
    g.setColour (theme::text.withAlpha (0.85f));
    g.fillRect (juce::Rectangle<float> (r.getX() - 14.0f, r.getCentreY() - r.getHeight() * 0.5f * inLevel, 6.0f, r.getHeight() * inLevel));

    // every echo: its level, lit by the sound it repeats
    const auto echoes = echoesOf (p, span);
    for (const auto& e : echoes)
    {
        const double db = juce::Decibels::gainToDecibels (std::abs (e.gain), -48.0);
        const float h = r.getHeight() * 0.5f * (float) ((db + 48.0) / 48.0);
        if (h < 1.0f)
            continue;
        const float x = xOfMs (e.ms);
        const auto colour = e.tap ? tapColour : (e.side == 0 ? leftColour : rightColour);
        const auto bar = e.side == 0 ? juce::Rectangle<float> (x - 2.5f, r.getCentreY() - h, 5.0f, h)
                                     : juce::Rectangle<float> (x - 2.5f, r.getCentreY(), 5.0f, h);
        g.setColour (colour.withAlpha (0.45f));
        g.fillRect (bar);
        const float lit = juce::jlimit (0.0f, 1.0f, (juce::Decibels::gainToDecibels (inputAt (e.ms) * (float) std::abs (e.gain), -48.0f) + 48.0f) / 48.0f);
        if (lit > 0.0f)
        {
            g.setColour (colour.withAlpha (0.35f + 0.65f * lit));
            g.fillRect (e.side == 0 ? bar.withTop (bar.getBottom() - bar.getHeight() * lit) : bar.withHeight (bar.getHeight() * lit));
        }
    }

    juce::String info;
    info << (p.freeze ? "Frozen  " : "") << "Feedback " << juce::roundToInt (p.feedback * 100.0f) << " %   " << juce::String (p.timeMs, 1) << " ms";
    if (p.mode == tp::DelayParams::dual || p.mode == tp::DelayParams::pingPong)
        info << " / " << juce::String (p.time2Ms, 1) << " ms";
    g.setColour (theme::textDim);
    g.drawText (info, juce::Rectangle<float> (r.getRight() - 300.0f, r.getY(), 296.0f, 14.0f), juce::Justification::centredRight);
}

// ---------------------------------------------------------------- mouse

void DelayEchoView::mouseMove (const juce::MouseEvent& e)
{
    if (! tapMode)
        return;
    const int h = tapAt (e.position);
    if (h != hover)
    {
        hover = h;
        repaint();
    }
}

void DelayEchoView::mouseExit (const juce::MouseEvent&)
{
    hover = -1;
    repaint();
}

void DelayEchoView::mouseDown (const juce::MouseEvent& e)
{
    grabKeyboardFocus();
    dragFrom = e.position;
    if (! tapMode)
    {
        if (e.mods.isPopupMenu())
            return;
        drag = Drag::timeFeedback;
        const bool synced = (int) get ("dlSync") != 0;
        startTime = get (synced ? "dlSyncOffset" : "dlTime");
        startFeedback = get ("dlFeedback");
        param (synced ? "dlSyncOffset" : "dlTime")->beginChangeGesture();
        param ("dlFeedback")->beginChangeGesture();
        return;
    }

    const int h = tapAt (e.position);
    const auto& m = e.mods;
    if (m.isPopupMenu())
        return h >= 0 ? tapMenu (h) : showPatternMenu();
    if (h < 0)
    {
        drag = Drag::select;
        selection = 0;
        selectRect = {};
        return repaint();
    }
    if (h == mainTap)
    {
        drag = Drag::main;
        dragTaps = { { mainTap, 1.0, get ("dlMainLevel"), get ("dlMainPan") } };
        param ("dlMainLevel")->beginChangeGesture();
        param ("dlMainPan")->beginChangeGesture();
        return;
    }
    if (m.isAltDown())   // Alt+click deletes a tap
    {
        set (DelaySection::tapId (h, "On"), 0.0f);
        return repaint();
    }
    if (m.isCommandDown() && ! m.isShiftDown())
    {
        selection ^= 1 << h;
        lastClicked = h;
        return repaint();
    }
    if (m.isShiftDown() && lastClicked >= 0 && lastClicked != h)   // the taps between the two in time
    {
        const double a = get (DelaySection::tapId (lastClicked, "Pos")), b = get (DelaySection::tapId (h, "Pos"));
        for (int k = 0; k < taps; ++k)
            if (get (DelaySection::tapId (k, "On")) > 0.5f)
                if (const double pos = get (DelaySection::tapId (k, "Pos")); pos >= juce::jmin (a, b) && pos <= juce::jmax (a, b))
                    selection |= 1 << k;
    }
    else if ((selection & (1 << h)) == 0)
        selection = 1 << h;
    lastClicked = h;
    drag = Drag::taps;
    dragTaps.clear();
    for (int k = 0; k < taps; ++k)
        if ((selection & (1 << k)) != 0)
        {
            dragTaps.push_back ({ k, get (DelaySection::tapId (k, "Pos")) / 100.0, get (DelaySection::tapId (k, "Level")), get (DelaySection::tapId (k, "Pan")) });
            for (const char* f : { "Pos", "Level", "Pan" })
                param (DelaySection::tapId (k, f))->beginChangeGesture();
        }
}

void DelayEchoView::mouseDrag (const juce::MouseEvent& e)
{
    const auto r = plot();
    float dx = e.position.x - dragFrom.x, dy = e.position.y - dragFrom.y;
    auto setNow = [this] (const juce::String& id, double v)
    {
        auto* p = param (id);
        p->setValueNotifyingHost (p->convertTo0to1 ((float) v));
    };
    switch (drag)
    {
        case Drag::timeFeedback:
        {
            if (e.mods.isShiftDown())
            {
                dx *= 0.15f;
                dy *= 0.15f;
            }
            const bool synced = (int) get ("dlSync") != 0;
            const double factor = std::pow (2.0, dx / (r.getWidth() * 0.5));
            setNow (synced ? "dlSyncOffset" : "dlTime", synced ? juce::jlimit (50.0, 200.0, startTime * factor) : juce::jlimit (1.0, 4000.0, startTime * factor));
            setNow ("dlFeedback", juce::jlimit (0.0, 100.0, startFeedback - dy / r.getHeight() * 150.0));
            break;
        }
        case Drag::main:
            if (e.mods.isCommandDown())
                setNow ("dlMainPan", juce::jlimit (-100.0, 100.0, dragTaps[0].pan + dx / 1.5));
            else
                setNow ("dlMainLevel", juce::jlimit (-60.0, 6.0, dragTaps[0].level - dy / r.getHeight() * 66.0));
            break;
        case Drag::taps:
        {
            if (e.mods.isAltDown())
                (std::abs (dx) > std::abs (dy) ? dy : dx) = 0.0f;
            const double step = gridStep();
            for (const auto& t : dragTaps)
            {
                if (e.mods.isCommandDown())   // Ctrl: pan
                {
                    setNow (DelaySection::tapId (t.tap, "Pan"), juce::jlimit (-100.0, 100.0, t.pan + dx / 1.5));
                    continue;
                }
                double pos = juce::jlimit (0.0, 1.0, t.position + dx / r.getWidth());
                if (! e.mods.isShiftDown())   // snap to the grid
                    pos = juce::jlimit (0.0, 1.0, std::round (pos / step) * step);
                setNow (DelaySection::tapId (t.tap, "Pos"), pos * 100.0);
                setNow (DelaySection::tapId (t.tap, "Level"), juce::jlimit (-60.0, 6.0, t.level - dy / r.getHeight() * 66.0));
            }
            break;
        }
        case Drag::select:
        {
            selectRect = juce::Rectangle<float> (dragFrom, e.position);
            selection = 0;
            for (int k = 0; k < taps; ++k)
                if (get (DelaySection::tapId (k, "On")) > 0.5f && selectRect.contains (tapPoint (k)))
                    selection |= 1 << k;
            break;
        }
        default:
            break;
    }
    repaint();
}

void DelayEchoView::mouseUp (const juce::MouseEvent&)
{
    if (drag == Drag::timeFeedback)
    {
        param ((int) get ("dlSync") != 0 ? "dlSyncOffset" : "dlTime")->endChangeGesture();
        param ("dlFeedback")->endChangeGesture();
    }
    else if (drag == Drag::main)
    {
        param ("dlMainLevel")->endChangeGesture();
        param ("dlMainPan")->endChangeGesture();
    }
    else if (drag == Drag::taps)
        for (const auto& t : dragTaps)
            for (const char* f : { "Pos", "Level", "Pan" })
                param (DelaySection::tapId (t.tap, f))->endChangeGesture();
    dragTaps.clear();
    drag = Drag::none;
    repaint();
}

void DelayEchoView::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (! tapMode || ! plot().contains (e.position) || tapAt (e.position) >= 0)
        return;
    double pos = positionAt (e.position.x);
    if (! e.mods.isShiftDown())
        pos = std::round (pos / gridStep()) * gridStep();
    const int k = addTap (juce::jlimit (0.001, 0.999, pos), levelAt (e.position.y));
    if (k >= 0)
        selection = 1 << k;
    repaint();
}

int DelayEchoView::addTap (double position, double levelDb)
{
    for (int k = 0; k < taps; ++k)
        if (get (DelaySection::tapId (k, "On")) < 0.5f)
        {
            set (DelaySection::tapId (k, "Pos"), (float) (position * 100.0));
            set (DelaySection::tapId (k, "Level"), (float) levelDb);
            set (DelaySection::tapId (k, "Pan"), 0.0f);
            set (DelaySection::tapId (k, "On"), 1.0f);
            return k;
        }
    return -1;
}

void DelayEchoView::deleteSelected()
{
    for (int k = 0; k < taps; ++k)
        if ((selection & (1 << k)) != 0)
            set (DelaySection::tapId (k, "On"), 0.0f);
    selection = 0;
    repaint();
}

bool DelayEchoView::keyPressed (const juce::KeyPress& key)
{
    if (tapMode && (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey) && selection != 0)
    {
        deleteSelected();
        return true;
    }
    if (key == juce::KeyPress::escapeKey && selection != 0)
    {
        selection = 0;
        repaint();
        return true;
    }
    return false;
}

void DelayEchoView::tapMenu (int tap)
{
    juce::PopupMenu menu;
    if (tap == mainTap)
    {
        menu.addItem (1, "Main tap on", true, get ("dlMainOn") > 0.5f);
        menu.addItem (2, "Pan to the middle");
        menu.addItem (3, "Level to 0 dB");
    }
    else
    {
        menu.addItem (2, "Pan to the middle");
        menu.addItem (3, "Level to 0 dB");
        menu.addItem (4, (selection & (1 << tap)) != 0 && juce::BigInteger (selection).countNumberOfSetBits() > 1 ? "Delete selected taps" : "Delete tap");
    }
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(),
                        [safe = juce::Component::SafePointer<DelayEchoView> (this), tap] (int id)
                        {
                            if (safe == nullptr || id == 0)
                                return;
                            auto& v = *safe;
                            const juce::String pan = tap == mainTap ? juce::String ("dlMainPan") : DelaySection::tapId (tap, "Pan");
                            const juce::String level = tap == mainTap ? juce::String ("dlMainLevel") : DelaySection::tapId (tap, "Level");
                            if (id == 1)
                                v.set ("dlMainOn", v.get ("dlMainOn") > 0.5f ? 0.0f : 1.0f);
                            else if (id == 2)
                                v.set (pan, 0.0f);
                            else if (id == 3)
                                v.set (level, 0.0f);
                            else if (id == 4)
                            {
                                if ((v.selection & (1 << tap)) == 0)
                                    v.selection = 1 << tap;
                                v.deleteSelected();
                            }
                            v.repaint();
                        });
}

void DelayEchoView::showPatternMenu()
{
    juce::PopupMenu menu, built, pans, repeats;
    for (size_t i = 0; i < patterns().size(); ++i)
        built.addItem (100 + (int) i, patterns()[i].name);
    const char* panNames[] = { "All in the middle", "Alternate left / right", "Alternate right / left", "Sweep left to right",
                               "Sweep right to left", "Random", "Wide pairs" };
    for (int i = 0; i < 7; ++i)
        pans.addItem (200 + i, panNames[i]);
    for (int n = 1; n <= 16; ++n)
        repeats.addItem (300 + n, juce::String (n) + (n == 1 ? " echo" : " echoes") + " per line");
    menu.addSubMenu ("Patterns", built);
    menu.addSubMenu ("Repeats (even spacing)", repeats);
    menu.addItem (1, "Random pattern");
    menu.addItem (2, "Space evenly");
    menu.addItem (3, "Ramp up (louder later)");
    menu.addItem (4, "Ramp down (quieter later)");
    menu.addSubMenu ("Pan shape", pans);
    menu.addItem (5, "Delete all taps");
    menu.addSeparator();
    menu.addItem (6, "Save pattern...");
    menu.addItem (7, "Load pattern...");
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(),
                        [safe = juce::Component::SafePointer<DelayEchoView> (this)] (int id)
                        {
                            if (safe == nullptr || id == 0)
                                return;
                            auto& v = *safe;
                            std::vector<int> on;   // the taps in use, in time order
                            for (int k = 0; k < taps; ++k)
                                if (v.get (DelaySection::tapId (k, "On")) > 0.5f)
                                    on.push_back (k);
                            std::sort (on.begin(), on.end(), [&v] (int a, int b)
                                       { return v.get (DelaySection::tapId (a, "Pos")) < v.get (DelaySection::tapId (b, "Pos")); });
                            if (id >= 100 && id < 200)
                                v.applyPattern (patterns()[(size_t) (id - 100)].taps);
                            else if (id >= 200 && id < 300)
                                v.setPans (id - 200);
                            else if (id > 300 && id <= 316)
                            {
                                std::vector<std::array<float, 3>> t;
                                const int n = id - 300;
                                for (int k = 1; k < n; ++k)
                                    t.push_back ({ (float) k / (float) n, 0.0f, 0.0f });
                                v.applyPattern (t);
                            }
                            else if (id == 1)
                            {
                                auto& rnd = juce::Random::getSystemRandom();
                                std::vector<std::array<float, 3>> t;
                                const double step = v.gridStep();
                                const int slotsInLine = juce::jmax (2, (int) std::round (1.0 / step));
                                std::vector<int> used;
                                for (int k = 0; k < juce::jmin (6, slotsInLine - 1); ++k)
                                {
                                    const int s = 1 + rnd.nextInt (slotsInLine - 1);
                                    if (std::find (used.begin(), used.end(), s) != used.end())
                                        continue;
                                    used.push_back (s);
                                    t.push_back ({ (float) (s * step), -18.0f * rnd.nextFloat(), 2.0f * rnd.nextFloat() - 1.0f });
                                }
                                v.applyPattern (t);
                            }
                            else if (id == 2)
                                for (size_t i = 0; i < on.size(); ++i)
                                    v.set (DelaySection::tapId (on[i], "Pos"), 100.0f * (float) (i + 1) / (float) (on.size() + 1));
                            else if (id == 3 || id == 4)
                                for (size_t i = 0; i < on.size(); ++i)
                                {
                                    const float t = on.size() > 1 ? (float) i / (float) (on.size() - 1) : 1.0f;
                                    v.set (DelaySection::tapId (on[i], "Level"), -24.0f * (id == 3 ? 1.0f - t : t));
                                }
                            else if (id == 5)
                                v.applyPattern ({});
                            else if (id == 6)
                                v.savePattern();
                            else if (id == 7)
                                v.loadPattern();
                            v.repaint();
                        });
}

void DelayEchoView::applyPattern (const std::vector<std::array<float, 3>>& list)
{
    for (int k = 0; k < taps; ++k)
    {
        const bool used = k < (int) list.size();
        if (used)
        {
            set (DelaySection::tapId (k, "Pos"), 100.0f * list[(size_t) k][0]);
            set (DelaySection::tapId (k, "Level"), list[(size_t) k][1]);
            set (DelaySection::tapId (k, "Pan"), 100.0f * list[(size_t) k][2]);
        }
        if ((get (DelaySection::tapId (k, "On")) > 0.5f) != used)
            set (DelaySection::tapId (k, "On"), used ? 1.0f : 0.0f);
    }
    selection = 0;
}

void DelayEchoView::setPans (int shape)
{
    std::vector<int> on;
    for (int k = 0; k < taps; ++k)
        if (get (DelaySection::tapId (k, "On")) > 0.5f)
            on.push_back (k);
    std::sort (on.begin(), on.end(), [this] (int a, int b) { return get (DelaySection::tapId (a, "Pos")) < get (DelaySection::tapId (b, "Pos")); });
    auto& rnd = juce::Random::getSystemRandom();
    for (size_t i = 0; i < on.size(); ++i)
    {
        const float t = on.size() > 1 ? (float) i / (float) (on.size() - 1) : 0.5f;
        float pan = 0.0f;
        switch (shape)
        {
            case 1: pan = i % 2 == 0 ? -70.0f : 70.0f; break;
            case 2: pan = i % 2 == 0 ? 70.0f : -70.0f; break;
            case 3: pan = -100.0f + 200.0f * t; break;
            case 4: pan = 100.0f - 200.0f * t; break;
            case 5: pan = 200.0f * rnd.nextFloat() - 100.0f; break;
            case 6: pan = (i / 2) % 2 == 0 ? -100.0f : 100.0f; break;
            default: break;
        }
        set (DelaySection::tapId (on[i], "Pan"), pan);
    }
}

void DelayEchoView::savePattern()
{
    patternFolder().createDirectory();
    chooser = std::make_unique<juce::FileChooser> ("Save the tap pattern", patternFolder(), "*.gtpattern");
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::warnAboutOverwriting,
                          [safe = juce::Component::SafePointer<DelayEchoView> (this)] (const juce::FileChooser& fc)
                          {
                              if (safe == nullptr || fc.getResult() == juce::File())
                                  return;
                              juce::XmlElement root ("GuitarToolsPattern");
                              for (int k = 0; k < taps; ++k)
                                  if (safe->get (DelaySection::tapId (k, "On")) > 0.5f)
                                  {
                                      auto* t = root.createNewChildElement ("Tap");
                                      t->setAttribute ("position", safe->get (DelaySection::tapId (k, "Pos")) / 100.0);
                                      t->setAttribute ("level", safe->get (DelaySection::tapId (k, "Level")));
                                      t->setAttribute ("pan", safe->get (DelaySection::tapId (k, "Pan")) / 100.0);
                                  }
                              root.writeTo (fc.getResult().withFileExtension ("gtpattern"));
                          });
}

void DelayEchoView::loadPattern()
{
    patternFolder().createDirectory();
    chooser = std::make_unique<juce::FileChooser> ("Load a tap pattern", patternFolder(), "*.gtpattern");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [safe = juce::Component::SafePointer<DelayEchoView> (this)] (const juce::FileChooser& fc)
                          {
                              if (safe == nullptr)
                                  return;
                              const auto xml = juce::XmlDocument::parse (fc.getResult());
                              if (xml == nullptr || ! xml->hasTagName ("GuitarToolsPattern"))
                                  return;
                              std::vector<std::array<float, 3>> list;
                              for (auto* t : xml->getChildWithTagNameIterator ("Tap"))
                                  if (list.size() < (size_t) taps)
                                      list.push_back ({ (float) juce::jlimit (0.0, 1.0, t->getDoubleAttribute ("position")),
                                                        (float) juce::jlimit (-60.0, 6.0, t->getDoubleAttribute ("level")),
                                                        (float) juce::jlimit (-1.0, 1.0, t->getDoubleAttribute ("pan")) });
                              safe->applyPattern (list);
                              safe->repaint();
                          });
}
