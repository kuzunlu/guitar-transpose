#include "ReverbDisplay.h"

#include "Theme.h"

using namespace gt;

namespace
{
constexpr double minFreq = 20.0, maxFreq = 20000.0;
constexpr float specFloor = -96.0f;
const juce::Colour decayColour { 0xff4aa3ff };   // blue: Decay Rate EQ
const juce::Colour postColour { 0xffffc94a };    // yellow: Post EQ
const char* decayTypes[] = { "Bell", "Low Shelf", "High Shelf", "Notch" };
const char* postTypes[] = { "Bell", "Low Shelf", "High Shelf", "Low Cut", "High Cut" };
const char* places[] = { "Stereo", "Left", "Right", "Mid", "Side" };
const char* slopeNames[] = { "6", "12", "18", "24", "30", "36", "48", "72", "96" };

juce::String hz (double f)
{
    return f >= 1000.0 ? juce::String (f / 1000.0, f >= 10000.0 ? 1 : 2) + " kHz" : juce::String (juce::roundToInt (f)) + " Hz";
}

bool isCut (int postType)
{
    return postType == tp::PostBand::lowCut || postType == tp::PostBand::highCut;
}
} // namespace

ReverbDisplay::ReverbDisplay (TransposeProcessor& p) : proc (p), reverb (p.reverbSection())
{
    history.assign (fftSize, 0.0f);
    historyPre.assign (fftSize, 0.0f);
    fftData.assign (2 * fftSize, 0.0f);
    spectrum.assign (fftSize / 2 + 1, specFloor);
    spectrumPre.assign (fftSize / 2 + 1, specFloor);
    window.resize (fftSize);
    for (int i = 0; i < fftSize; ++i)
        window[(size_t) i] = 0.5f - 0.5f * std::cos (2.0f * juce::MathConstants<float>::pi * (float) i / (float) fftSize);
    setTooltip ("Reverb view\n"
                "White line: the sound coming out, live (Pre+Post also shows what goes in, dim). Soft shape: how long "
                "the reverb rings at each frequency.\n"
                "Blue: Decay Rate EQ (left scale): makes the reverb ring longer or shorter around a frequency.\n"
                "Yellow: Post EQ (right scale): the tone of the reverb.\n"
                "Drag a dot to move a band. Mouse wheel on a dot: width (Q). Double-click on empty space: a new band in the "
                "EQ you are editing. Right-click a dot: type, slope, placement or delete.");
}

ReverbDisplay::~ReverbDisplay()
{
    reverb.viewWanted = false;
}

void ReverbDisplay::setViewOn (bool on)
{
    viewOn = on;
    updateRunning();
    repaint();
}

void ReverbDisplay::visibilityChanged()
{
    updateRunning();
}

void ReverbDisplay::setAnalyzer (int mode)
{
    analyzer = juce::jlimit (0, 2, mode);
    if (analyzer == 2)
    {
        std::fill (spectrum.begin(), spectrum.end(), specFloor);
        std::fill (spectrumPre.begin(), spectrumPre.end(), specFloor);
    }
    updateRunning();
    repaint();
}

void ReverbDisplay::updateRunning()
{
    const bool run = viewOn && isShowing();
    reverb.viewWanted = run && analyzer != 2;   // off: the audio thread stops sending samples
    if (run)
        startTimerHz (30);
    else
        stopTimer();
}

void ReverbDisplay::timerCallback()
{
    if (! isShowing())
    {
        updateRunning();
        return;
    }

    // take the newest samples
    auto& fifo = reverb.viewFifo;
    const int ready = fifo.getNumReady();
    if (ready > 0)
    {
        const auto scope = fifo.read (ready);
        auto take = [this] (int start, int size)
        {
            for (int i = 0; i < size; ++i)
            {
                history[(size_t) historyWrite] = reverb.viewSamples[(size_t) (start + i)];
                historyPre[(size_t) historyWrite] = reverb.viewInput[(size_t) (start + i)];
                historyWrite = (historyWrite + 1) % fftSize;
            }
        };
        take (scope.startIndex1, scope.blockSize1);
        take (scope.startIndex2, scope.blockSize2);
    }

    if (analyzer != 2)
        analyse (history, spectrum);
    if (analyzer == 1)
        analyse (historyPre, spectrumPre);
    repaint();
}

// Spectrum of the last fftSize samples; it rises at once and falls 1.5 dB per frame.
void ReverbDisplay::analyse (const std::vector<float>& samples, std::vector<float>& result)
{
    std::fill (fftData.begin(), fftData.end(), 0.0f);
    for (int i = 0; i < fftSize; ++i)
        fftData[(size_t) i] = samples[(size_t) ((historyWrite + i) % fftSize)] * window[(size_t) i];
    fft.performFrequencyOnlyForwardTransform (fftData.data(), true);
    for (size_t b = 0; b < result.size(); ++b)
    {
        const float db = juce::Decibels::gainToDecibels (fftData[b] * 4.0f / (float) fftSize, specFloor);
        result[b] = std::max (db, result[b] - 1.5f);
    }
}

// ---------------------------------------------------------------- mapping

juce::Rectangle<float> ReverbDisplay::plot() const
{
    auto r = getLocalBounds().toFloat().reduced (8.0f, 6.0f);
    r.removeFromLeft (38.0f);    // decay % scale
    r.removeFromRight (34.0f);   // dB scale
    r.removeFromBottom (piano ? 34.0f : 16.0f);
    return r;
}

float ReverbDisplay::xOf (double freq) const
{
    const auto r = plot();
    return r.getX() + r.getWidth() * (float) (std::log (freq / minFreq) / std::log (maxFreq / minFreq));
}

double ReverbDisplay::freqAt (float x) const
{
    const auto r = plot();
    return minFreq * std::pow (maxFreq / minFreq, juce::jlimit (0.0, 1.0, (double) ((x - r.getX()) / r.getWidth())));
}

float ReverbDisplay::yOfFactor (double factor) const
{
    const auto r = plot();
    return r.getCentreY() - (float) (std::log2 (juce::jlimit (0.2, 5.0, factor)) / 2.0) * r.getHeight() * 0.5f;
}

double ReverbDisplay::factorAt (float y) const
{
    const auto r = plot();
    return juce::jlimit (0.25, 4.0, std::pow (2.0, 2.0 * (r.getCentreY() - y) / (r.getHeight() * 0.5)));
}

float ReverbDisplay::yOfGain (double db) const
{
    const auto r = plot();
    return r.getCentreY() - (float) (db / gainRange) * r.getHeight() * 0.5f;
}

double ReverbDisplay::gainAt (float y) const
{
    const auto r = plot();
    return juce::jlimit (-30.0, 30.0, (double) ((r.getCentreY() - y) / (r.getHeight() * 0.5f) * gainRange));
}

juce::Point<float> ReverbDisplay::dotOf (const tp::ReverbParams& p, Hit h) const
{
    if (h.post)
    {
        const auto& b = p.postEq[(size_t) h.band];
        return { xOf (b.freq), yOfGain (isCut (b.type) ? 0.0 : b.gainDb) };
    }
    const auto& b = p.decayEq[(size_t) h.band];
    return { xOf (b.freq), b.type == tp::DecayBand::notch ? plot().getBottom() - 6.0f : yOfFactor (b.factor) };
}

ReverbDisplay::Hit ReverbDisplay::hitTest (juce::Point<float> pos) const
{
    const auto p = reverb.currentParams (reverb.lastBpm.load());
    Hit best;
    float bestDist = 10.0f;
    for (int post = 0; post < 2; ++post)
        for (int b = 0; b < 6; ++b)
        {
            const bool on = post ? p.postEq[(size_t) b].enabled : p.decayEq[(size_t) b].enabled;
            if (! on)
                continue;
            const float d = dotOf (p, { post == 1, b }).getDistanceFrom (pos);
            if (d < bestDist)
            {
                bestDist = d;
                best = { post == 1, b };
            }
        }
    return best;
}

juce::RangedAudioParameter* ReverbDisplay::param (Hit h, const char* field) const
{
    return proc.state().getParameter (h.post ? ReverbSection::postId (h.band, field) : ReverbSection::decayId (h.band, field));
}

void ReverbDisplay::setParam (juce::RangedAudioParameter* p, float value)
{
    if (p == nullptr)
        return;
    const bool alone = dragging.band < 0;   // outside a drag: a gesture of its own, so it is an undo step
    if (alone)
        p->beginChangeGesture();
    p->setValueNotifyingHost (p->convertTo0to1 (value));
    if (alone)
        p->endChangeGesture();
}

juce::String ReverbDisplay::describe (const tp::ReverbParams& p, Hit h) const
{
    if (h.post)
    {
        const auto& b = p.postEq[(size_t) h.band];
        juce::String s;
        s << "Post EQ " << (h.band + 1) << ": " << postTypes[juce::jlimit (0, 4, b.type)] << "  " << hz (b.freq);
        if (isCut (b.type))
            s << "  " << b.slope << " dB/oct";
        else
            s << "  " << (b.gainDb >= 0 ? "+" : "") << juce::String (b.gainDb, 1) << " dB  Q " << juce::String (b.q, 2);
        s << "  (" << places[juce::jlimit (0, 4, b.placement)] << ")";
        return s;
    }
    const auto& b = p.decayEq[(size_t) h.band];
    juce::String s;
    s << "Decay EQ " << (h.band + 1) << ": " << decayTypes[juce::jlimit (0, 3, b.type)] << "  " << hz (b.freq);
    if (b.type != tp::DecayBand::notch)
        s << "  " << juce::roundToInt (b.factor * 100.0f) << " %";
    s << "  Q " << juce::String (b.q, 2);
    return s;
}

// ---------------------------------------------------------------- drawing

void ReverbDisplay::paint (juce::Graphics& g)
{
    g.setColour (theme::background);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 8.0f);
    if (! viewOn)
    {
        g.setColour (theme::textDim);
        g.setFont (juce::FontOptions (15.0f));
        g.drawText ("View off (no CPU). Switch it on with View.", getLocalBounds(), juce::Justification::centred);
        return;
    }

    const auto r = plot();
    const auto p = reverb.currentParams (reverb.lastBpm.load());

    // grid: frequencies, 100 % decay and 0 dB
    g.setFont (juce::FontOptions (11.0f));
    for (double f : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 })
    {
        const float x = xOf (f);
        g.setColour (theme::outline.withAlpha (0.6f));
        g.drawVerticalLine (juce::roundToInt (x), r.getY(), r.getBottom());
        g.setColour (theme::textDim);
        g.drawText (f >= 1000.0 ? juce::String (juce::roundToInt (f / 1000.0)) + "k" : juce::String (juce::roundToInt (f)),
                    juce::Rectangle<float> (x - 20.0f, r.getBottom() + (piano ? 18.0f : 1.0f), 40.0f, 14.0f), juce::Justification::centred);
    }
    g.setColour (theme::outline);
    g.drawHorizontalLine (juce::roundToInt (r.getCentreY()), r.getX(), r.getRight());

    // scales: decay % on the left (blue), dB on the right (yellow)
    for (double factor : { 0.25, 0.5, 1.0, 2.0, 4.0 })
    {
        g.setColour (decayColour.withAlpha (0.8f));
        g.drawText (juce::String (juce::roundToInt (factor * 100.0)) + "%", juce::Rectangle<float> (r.getX() - 44.0f, yOfFactor (factor) - 7.0f, 40.0f, 14.0f),
                    juce::Justification::centredRight);
    }
    for (double db : { -gainRange, -gainRange / 2.0f, 0.0f, gainRange / 2.0f, gainRange })
    {
        g.setColour (postColour.withAlpha (0.8f));
        g.drawText ((db > 0 ? "+" : "") + juce::String (juce::roundToInt (db)), juce::Rectangle<float> (r.getRight() + 4.0f, yOfGain (db) - 7.0f, 30.0f, 14.0f),
                    juce::Justification::centredLeft);
    }

    // decay time per frequency: a soft shape, 0.05 ... 30 s from the bottom up
    tp::ReverbParams plain = p;
    for (auto& b : plain.decayEq)
        b.enabled = false;
    const int steps = juce::jmax (2, (int) r.getWidth() / 3);
    juce::Path decayArea, decayCurve, postCurve;
    decayArea.startNewSubPath (r.getX(), r.getBottom());
    for (int i = 0; i <= steps; ++i)
    {
        const float x = r.getX() + r.getWidth() * (float) i / (float) steps;
        const double f = freqAt (x);
        const double t = tp::ReverbEngine::targetDecay (p, f);
        const float ty = r.getBottom() - r.getHeight() * (float) (std::log (t / 0.05) / std::log (30.0 / 0.05));
        decayArea.lineTo (x, juce::jlimit (r.getY(), r.getBottom(), ty));
        const float fy = yOfFactor (t / tp::ReverbEngine::targetDecay (plain, f));
        const float py = juce::jlimit (r.getY() - 2.0f, r.getBottom() + 2.0f, yOfGain (tp::ReverbEngine::postEqResponse (p, f, 48000.0)));
        if (i == 0)
        {
            decayCurve.startNewSubPath (x, fy);
            postCurve.startNewSubPath (x, py);
        }
        else
        {
            decayCurve.lineTo (x, fy);
            postCurve.lineTo (x, py);
        }
    }
    decayArea.lineTo (r.getRight(), r.getBottom());
    decayArea.closeSubPath();
    g.setColour (postColour.withAlpha (0.08f));
    g.fillPath (decayArea);
    g.setColour (theme::textDim);
    g.drawText ("Decay " + juce::String (tp::ReverbEngine::targetDecay (p, 1000.0), 2) + " s at 1 kHz",
                juce::Rectangle<float> (r.getX() + 6.0f, r.getY() + 2.0f, 220.0f, 14.0f), juce::Justification::centredLeft);

    // the analyzer: what goes in (Pre+Post: dim, filled) and what comes out (white line)
    const double binHz = reverb.viewSampleRate.load() / fftSize;
    auto spectrumPath = [&] (const std::vector<float>& s)
    {
        juce::Path path;
        for (int px = 0; px <= (int) r.getWidth(); px += 2)
        {
            const float x = r.getX() + (float) px;
            const int lo = juce::jlimit (1, (int) s.size() - 1, (int) (freqAt (x) / binHz));
            const int hi = juce::jlimit (lo, (int) s.size() - 1, (int) (freqAt (x + 2.0f) / binHz));
            float db = specFloor;
            for (int b = lo; b <= hi; ++b)
                db = std::max (db, s[(size_t) b]);
            const float y = r.getBottom() - r.getHeight() * (db - specFloor) / -specFloor;
            if (px == 0)
                path.startNewSubPath (x, y);
            else
                path.lineTo (x, y);
        }
        return path;
    };
    if (analyzer == 1)
    {
        auto pre = spectrumPath (spectrumPre);
        pre.lineTo (r.getRight(), r.getBottom());
        pre.lineTo (r.getX(), r.getBottom());
        pre.closeSubPath();
        g.setColour (theme::textDim.withAlpha (0.18f));
        g.fillPath (pre);
    }
    if (analyzer != 2)
    {
        g.setColour (theme::text.withAlpha (0.55f));
        g.strokePath (spectrumPath (spectrum), juce::PathStrokeType (1.0f));
    }

    // the two EQ curves; the one being edited is brighter
    g.setColour (decayColour.withAlpha (editingPost ? 0.45f : 0.95f));
    g.strokePath (decayCurve, juce::PathStrokeType (editingPost ? 1.5f : 2.2f));
    g.setColour (postColour.withAlpha (editingPost ? 0.95f : 0.45f));
    g.strokePath (postCurve, juce::PathStrokeType (editingPost ? 2.2f : 1.5f));

    // dots
    for (int post = 0; post < 2; ++post)
        for (int b = 0; b < 6; ++b)
        {
            const bool on = post ? p.postEq[(size_t) b].enabled : p.decayEq[(size_t) b].enabled;
            if (! on)
                continue;
            const Hit h { post == 1, b };
            const auto c = dotOf (p, h);
            const bool active = (post == 1) == editingPost;
            const bool hot = (hover.band == b && hover.post == h.post) || (dragging.band == b && dragging.post == h.post);
            const auto colour = post ? postColour : decayColour;
            g.setColour (colour.withAlpha (active ? 1.0f : 0.5f));
            const float radius = hot ? 7.0f : 5.5f;
            g.fillEllipse (c.x - radius, c.y - radius, 2 * radius, 2 * radius);
            g.setColour (theme::background);
            g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
            g.drawText (juce::String (b + 1), juce::Rectangle<float> (c.x - radius, c.y - radius, 2 * radius, 2 * radius), juce::Justification::centred);
        }

    // piano strip: 88 keys, A0 ... C8
    if (piano)
    {
        const float top = r.getBottom() + 2.0f;
        for (int key = 21; key <= 108; ++key)
        {
            const double f = 440.0 * std::pow (2.0, (key - 69) / 12.0);
            const double lo = f * std::pow (2.0, -1.0 / 24.0), hi = f * std::pow (2.0, 1.0 / 24.0);
            const bool black = juce::MidiMessage::isMidiNoteBlack (key);
            g.setColour (black ? theme::panel : theme::text.withAlpha (0.8f));
            g.fillRect (juce::Rectangle<float> (xOf (lo), top, std::max (1.0f, xOf (hi) - xOf (lo) - 0.5f), black ? 9.0f : 14.0f));
        }
    }

    // the band under the mouse
    const Hit shown = dragging.band >= 0 ? dragging : hover;
    if (shown.band >= 0)
    {
        const auto c = dotOf (p, shown);
        const auto text = describe (p, shown);
        g.setFont (juce::FontOptions (12.5f));
        const float w = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), text) + 14.0f;
        auto box = juce::Rectangle<float> (c.x + 12.0f, c.y - 26.0f, w, 20.0f);
        box = box.withX (juce::jlimit (r.getX(), r.getRight() - w, box.getX())).withY (juce::jlimit (r.getY(), r.getBottom() - 20.0f, box.getY()));
        g.setColour (juce::Colour (0xee101216));
        g.fillRoundedRectangle (box, 4.0f);
        g.setColour (shown.post ? postColour : decayColour);
        g.drawText (text, box, juce::Justification::centred);
    }
}

// ---------------------------------------------------------------- mouse

void ReverbDisplay::mouseMove (const juce::MouseEvent& e)
{
    const auto h = hitTest (e.position);
    if (h.band != hover.band || h.post != hover.post)
    {
        hover = h;
        repaint();
    }
}

void ReverbDisplay::mouseDown (const juce::MouseEvent& e)
{
    const auto h = hitTest (e.position);
    if (h.band < 0)
        return;

    if (e.mods.isPopupMenu())
    {
        const auto p = reverb.currentParams (reverb.lastBpm.load());
        juce::PopupMenu menu, slopeMenu, placeMenu;
        const int type = h.post ? p.postEq[(size_t) h.band].type : p.decayEq[(size_t) h.band].type;
        const int count = h.post ? 5 : 4;
        for (int t = 0; t < count; ++t)
            menu.addItem (1 + t, h.post ? postTypes[t] : decayTypes[t], true, t == type);
        if (h.post)
        {
            const auto& b = p.postEq[(size_t) h.band];
            for (int s = 0; s < 9; ++s)
                slopeMenu.addItem (100 + s, juce::String (slopeNames[s]) + " dB/oct", isCut (b.type), b.slope == juce::String (slopeNames[s]).getIntValue());
            for (int s = 0; s < 5; ++s)
                placeMenu.addItem (200 + s, places[s], true, b.placement == s);
            menu.addSeparator();
            menu.addSubMenu ("Slope", slopeMenu, isCut (b.type));
            menu.addSubMenu ("Placement", placeMenu);
        }
        menu.addSeparator();
        menu.addItem (999, "Delete band");
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(),
                            [this, h] (int id)
                            {
                                if (id >= 1 && id <= 5)
                                    setParam (param (h, "Type"), (float) (id - 1));
                                else if (id >= 100 && id < 109)
                                    setParam (param (h, "Slope"), (float) (id - 100));
                                else if (id >= 200 && id < 205)
                                    setParam (param (h, "Place"), (float) (id - 200));
                                else if (id == 999)
                                    setParam (param (h, "On"), 0.0f);
                                repaint();
                            });
        return;
    }

    dragging = h;
    for (const char* f : { "Freq", h.post ? "Gain" : "Factor" })
        if (auto* p = param (h, f))
            p->beginChangeGesture();
}

void ReverbDisplay::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging.band < 0)
        return;
    double f = freqAt (e.position.x);
    if (piano)   // snap to the nearest note
        f = 440.0 * std::pow (2.0, std::round (12.0 * std::log2 (f / 440.0)) / 12.0);
    setParam (param (dragging, "Freq"), (float) juce::jlimit (20.0, 20000.0, f));
    if (dragging.post)
        setParam (param (dragging, "Gain"), (float) gainAt (e.position.y));
    else
        setParam (param (dragging, "Factor"), (float) (factorAt (e.position.y) * 100.0));
    repaint();
}

void ReverbDisplay::mouseUp (const juce::MouseEvent&)
{
    if (dragging.band >= 0)
        for (const char* f : { "Freq", dragging.post ? "Gain" : "Factor" })
            if (auto* p = param (dragging, f))
                p->endChangeGesture();
    dragging = {};
}

void ReverbDisplay::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (hitTest (e.position).band >= 0 || ! plot().contains (e.position))
        return;
    const auto p = reverb.currentParams (reverb.lastBpm.load());
    for (int b = 0; b < 6; ++b)
    {
        const bool used = editingPost ? p.postEq[(size_t) b].enabled : p.decayEq[(size_t) b].enabled;
        if (used)
            continue;
        const Hit h { editingPost, b };
        const auto r = plot();
        const float edge = (e.position.x - r.getX()) / r.getWidth();
        // near the edges: a shelf (Decay EQ) or a cut (Post EQ); else a bell
        int type = 0;
        if (edge < 0.06f)
            type = editingPost ? (int) tp::PostBand::lowCut : (int) tp::DecayBand::lowShelf;
        else if (edge > 0.94f)
            type = editingPost ? (int) tp::PostBand::highCut : (int) tp::DecayBand::highShelf;
        setParam (param (h, "Type"), (float) type);
        setParam (param (h, "Freq"), (float) freqAt (e.position.x));
        if (editingPost)
            setParam (param (h, "Gain"), (float) gainAt (e.position.y));
        else
            setParam (param (h, "Factor"), (float) (factorAt (e.position.y) * 100.0));
        setParam (param (h, "On"), 1.0f);
        repaint();
        return;
    }
}

void ReverbDisplay::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    const auto h = hitTest (e.position);
    if (h.band < 0)
        return;
    if (auto* q = param (h, "Q"))
    {
        const float now = q->convertFrom0to1 (q->getValue());
        q->beginChangeGesture();
        setParam (q, juce::jlimit (0.1f, 10.0f, now * std::exp (wheel.deltaY * 2.0f)));
        q->endChangeGesture();
        repaint();
    }
}
