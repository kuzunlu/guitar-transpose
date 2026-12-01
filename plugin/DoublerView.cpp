#include "DoublerView.h"

#include "Theme.h"

using namespace gt;

namespace
{
constexpr double historySeconds = 3.0;

// Same layout as the engine (DoublerEngine.cpp, panOf).
float panOf (int takes, int t, float width)
{
    static constexpr float layout[3][4] = { { -1, 1, 0, 0 }, { -1, 1, 0, 0 }, { -1, 1, -0.8f, 0.8f } };
    return width * layout[juce::jlimit (2, 4, takes) - 2][t];
}

juce::String takeName (int t)
{
    return t == 0 ? juce::String ("Original") : "Copy " + juce::String (t);
}
} // namespace

DoublerView::DoublerView (TransposeProcessor& p) : proc (p)
{
    setTooltip ("Doubler view\n"
                "Stage: one speaker per take at its place left to right. It glows when the take plays. "
                "Under it: how late that take plays right now (ms; in Studio mode a minus means early) "
                "and its pitch offset (cents).\n"
                "Takes: the last 3 seconds of every take. Each pick is marked where the take played it: "
                "blue = this take came early on that note, orange = late. Real double takes look like this: "
                "no take is always first.\n"
                "Mono: how alike left and right are (correlation) and how loud the track stays when summed to mono. "
                "About -3 dB is normal for a wide double; below 0 correlation means parts cancel in mono.");
}

DoublerView::~DoublerView()
{
    proc.doublerViewWanted = false;
}

void DoublerView::setViewOn (bool on)
{
    viewOn = on;
    updateRunning();
    repaint();
}

void DoublerView::visibilityChanged()
{
    updateRunning();
}

// Runs only while it is on and showing; otherwise the audio side stops measuring for it.
void DoublerView::updateRunning()
{
    const bool run = viewOn && isShowing();
    proc.doublerViewWanted = run;
    if (run)
        startTimerHz (30);
    else
        stopTimer();
}

void DoublerView::timerCallback()
{
    if (! isShowing())
    {
        updateRunning();
        return;
    }
    const auto& fifo = proc.viewFifo;
    const int ready = fifo.getNumReady();
    if (ready > 0)
    {
        const auto scope = proc.viewFifo.read (ready);
        auto take = [this] (int start, int size)
        {
            for (int i = 0; i < size; ++i)
                history.push_back (proc.viewFrames[(size_t) (start + i)]);
        };
        take (scope.startIndex1, scope.blockSize1);
        take (scope.startIndex2, scope.blockSize2);
        latest = history.back();
    }

    // keep the last 3 seconds
    const double fs = proc.viewSampleRate.load();
    double total = 0.0;
    for (const auto& f : history)
        total += f.samples;
    while (! history.empty() && total - history.front().samples > historySeconds * fs)
    {
        total -= history.front().samples;
        history.pop_front();
    }

    // the stage glow rises at once and falls over about 0.3 s
    std::array<float, tp::DoublerEngine::maxTakes> peak {};
    for (int i = (int) history.size() - 1, n = 0; i >= 0 && n < 4; --i, ++n)
        for (size_t t = 0; t < peak.size(); ++t)
            peak[t] = std::max (peak[t], history[(size_t) i].peak[t]);
    for (size_t t = 0; t < glow.size(); ++t)
        glow[t] = std::max (std::min (1.0f, peak[t] * 2.0f), glow[t] * 0.9f);

    repaint();
}

void DoublerView::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    g.setColour (theme::panel);
    g.fillRoundedRectangle (r, 8.0f);
    r.reduce (14.0f, 10.0f);

    if (! viewOn)
    {
        g.setColour (theme::textDim);
        g.setFont (juce::FontOptions (15.0f));
        g.drawText ("View off (no CPU). Switch it on with View.", getLocalBounds(), juce::Justification::centred);
        return;
    }

    auto& state = proc.state();
    const int takes = 2 + (int) state.getRawParameterValue ("takes")->load();
    const float width = state.getRawParameterValue ("width")->load() / 100.0f;
    const bool on = state.getRawParameterValue ("doubler")->load() > 0.5f;

    if (! proc.stereoTrack.load())
    {
        g.setColour (theme::textDim);
        g.setFont (juce::FontOptions (16.0f));
        g.drawText ("The doubler needs a stereo track. This track is mono.", r, juce::Justification::centred);
        return;
    }

    auto mono = r.removeFromBottom (34.0f);
    r.removeFromBottom (8.0f);
    auto stage = r.removeFromLeft (r.getWidth() * 0.36f);
    r.removeFromLeft (14.0f);

    paintStage (g, stage, takes, width);
    paintTakes (g, r, takes);
    paintMono (g, mono);

    if (! on)
    {
        g.setColour (theme::panel.withAlpha (0.6f));
        g.fillRoundedRectangle (getLocalBounds().toFloat(), 8.0f);
        g.setColour (theme::text);
        g.setFont (juce::FontOptions (16.0f, juce::Font::bold));
        g.drawText ("Doubler is off", getLocalBounds(), juce::Justification::centred);
    }
}

void DoublerView::paintStage (juce::Graphics& g, juce::Rectangle<float> r, int takes, float width)
{
    g.setColour (theme::textDim);
    g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
    g.drawText ("STAGE", r.removeFromTop (18.0f), juce::Justification::topLeft);

    // the floor: a soft arc from left to right
    const float floorY = r.getBottom() - 8.0f;
    juce::Path arc;
    arc.startNewSubPath (r.getX(), floorY);
    arc.quadraticTo (r.getCentreX(), floorY - r.getHeight() * 0.35f, r.getRight(), floorY);
    g.setColour (theme::outline);
    g.strokePath (arc, juce::PathStrokeType (1.5f));
    g.setColour (theme::textDim);
    g.setFont (juce::FontOptions (12.0f));
    g.drawText ("L", juce::Rectangle<float> (r.getX(), floorY - 16.0f, 16.0f, 14.0f), juce::Justification::centredLeft);
    g.drawText ("R", juce::Rectangle<float> (r.getRight() - 16.0f, floorY - 16.0f, 16.0f, 14.0f), juce::Justification::centredRight);

    const float radius = 15.0f;
    const float half = r.getWidth() * 0.5f - 40.0f;
    for (int t = 0; t < takes; ++t)
    {
        const float pan = panOf (takes, t, width);
        const float x = r.getCentreX() + pan * half;
        const float y = r.getY() + (t < 2 ? 0.22f : 0.55f) * r.getHeight() + (takes == 3 && t == 2 ? -0.1f * r.getHeight() : 0.0f);
        const auto colour = theme::takeColours[t];
        const float gl = glow[(size_t) t];

        // halo
        juce::ColourGradient halo (colour.withAlpha (0.45f * gl), x, y, colour.withAlpha (0.0f), x + radius * 2.6f, y, true);
        g.setGradientFill (halo);
        g.fillEllipse (x - radius * 2.6f, y - radius * 2.6f, radius * 5.2f, radius * 5.2f);

        // the speaker: cone with a centre
        g.setColour (theme::background);
        g.fillEllipse (x - radius, y - radius, radius * 2.0f, radius * 2.0f);
        g.setColour (colour.withAlpha (0.35f + 0.65f * gl));
        g.drawEllipse (x - radius, y - radius, radius * 2.0f, radius * 2.0f, 2.0f);
        g.fillEllipse (x - radius * 0.35f, y - radius * 0.35f, radius * 0.7f, radius * 0.7f);

        g.setColour (colour);
        g.setFont (juce::FontOptions (12.5f, juce::Font::bold));
        g.drawText (takeName (t), juce::Rectangle<float> (x - 50.0f, y + radius + 3.0f, 100.0f, 15.0f), juce::Justification::centred);
        g.setColour (theme::text);
        g.setFont (juce::FontOptions (12.0f));
        const float late = latest.lateMs[(size_t) t];
        juce::String info = (late >= 0.0f ? "+" : "") + juce::String (late, 1) + " ms";
        if (t > 0)
            info << "  " << (latest.cents[(size_t) t] >= 0.0f ? "+" : "") << juce::String (latest.cents[(size_t) t], 1) << " c";
        g.drawText (info, juce::Rectangle<float> (x - 60.0f, y + radius + 18.0f, 120.0f, 15.0f), juce::Justification::centred);
    }
}

void DoublerView::paintTakes (juce::Graphics& g, juce::Rectangle<float> r, int takes)
{
    auto title = r.removeFromTop (18.0f);
    g.setColour (theme::textDim);
    g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
    g.drawText ("TAKES", title, juce::Justification::topLeft);
    g.setFont (juce::FontOptions (12.0f));
    g.setColour (theme::early);
    g.drawText ("early", title.removeFromRight (44.0f), juce::Justification::topRight);
    g.setColour (theme::late);
    g.drawText ("late", title.removeFromRight (40.0f), juce::Justification::topRight);

    const double fs = proc.viewSampleRate.load();
    const float pxPerSample = (float) (r.getWidth() / (historySeconds * fs));
    const float laneH = r.getHeight() / (float) takes;

    for (int t = 0; t < takes; ++t)
    {
        auto lane = r.withY (r.getY() + laneH * (float) t).withHeight (laneH).reduced (0.0f, 2.0f);
        g.setColour (theme::background);
        g.fillRoundedRectangle (lane, 4.0f);
        g.setColour (theme::takeColours[t].withAlpha (0.8f));
        g.setFont (juce::FontOptions (11.5f));
        g.drawText (takeName (t), lane.reduced (6.0f, 2.0f), juce::Justification::topLeft);

        // the waveform, newest on the right
        const auto colour = theme::takeColours[t].withAlpha (0.55f);
        float x = lane.getRight();
        for (auto it = history.rbegin(); it != history.rend() && x > lane.getX(); ++it)
        {
            const float w = (float) it->samples * pxPerSample;
            const float h = std::min (1.0f, it->peak[(size_t) t] * 1.6f) * (lane.getHeight() * 0.5f - 2.0f);
            g.setColour (colour);
            g.fillRect (juce::Rectangle<float> (x - w, lane.getCentreY() - h, std::max (w, 1.0f), h * 2.0f + 0.5f));
            x -= w;
        }
    }

    // picks: marked where each take played them; early or late against the other takes on that note
    float x = r.getRight();
    for (auto it = history.rbegin(); it != history.rend() && x > r.getX(); ++it)
    {
        if (it->pick)
        {
            float mean = 0.0f;
            for (int t = 0; t < takes; ++t)
                mean += it->lateMs[(size_t) t] / (float) takes;
            for (int t = 0; t < takes; ++t)
            {
                const float late = it->lateMs[(size_t) t];
                const float mx = x + late * 0.001f * (float) fs * pxPerSample;
                if (mx < r.getX() || mx > r.getRight())
                    continue;
                g.setColour (late < mean - 0.5f ? theme::early : late > mean + 0.5f ? theme::late : theme::text);
                const float y = r.getY() + laneH * (float) t;
                g.fillRect (juce::Rectangle<float> (mx - 1.0f, y + 3.0f, 2.0f, laneH - 6.0f));
            }
        }
        x -= (float) it->samples * pxPerSample;
    }
}

void DoublerView::paintMono (juce::Graphics& g, juce::Rectangle<float> r)
{
    const float corr = juce::jlimit (-1.0f, 1.0f, proc.correlation.load());
    const float monoDb = proc.monoSumDb.load();

    g.setColour (theme::textDim);
    g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
    g.drawText ("MONO", r.removeFromLeft (52.0f), juce::Justification::centredLeft);

    auto textArea = r.removeFromRight (300.0f);
    auto bar = r.reduced (0.0f, 11.0f);
    g.setColour (theme::background);
    g.fillRoundedRectangle (bar, 4.0f);
    // red left of the middle: parts cancel when summed to mono
    g.setColour (theme::bad.withAlpha (0.25f));
    g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * 0.5f), 4.0f);
    g.setColour (theme::outline);
    g.fillRect (juce::Rectangle<float> (bar.getCentreX() - 0.5f, bar.getY() - 3.0f, 1.0f, bar.getHeight() + 6.0f));

    const float mx = bar.getX() + (corr + 1.0f) * 0.5f * bar.getWidth();
    const auto colour = corr < -0.3f ? theme::bad : corr < 0.0f ? theme::accent : theme::good;
    g.setColour (colour);
    g.fillRoundedRectangle (juce::Rectangle<float> (mx - 3.0f, bar.getY() - 4.0f, 6.0f, bar.getHeight() + 8.0f), 2.0f);

    g.setFont (juce::FontOptions (12.5f));
    g.setColour (theme::text);
    juce::String s;
    s << "Correlation " << juce::String (corr, 2) << "   Mono sum " << juce::String (monoDb, 1) << " dB   "
      << (corr < -0.3f ? "check in mono" : "fine in mono");
    g.drawText (s, textArea.withTrimmedLeft (12.0f), juce::Justification::centredLeft);
}
