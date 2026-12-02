#include "ReverbDisplay.h"

#include "Controls.h"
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
                "Drag a dot to move a band (Shift: fine, Alt: one direction, Ctrl: width). Mouse wheel on a dot: width (Q). "
                "Double-click (or Ctrl+click) on empty space, or drag the curve: a new band in the EQ you are editing. "
                "Double-click a dot: type its values. Alt+click: bypass. Ctrl+Alt+click: next shape. Alt+Shift+click: "
                "next slope. Ctrl+click or a rectangle: select several, then drag them together or press Delete. "
                "Right-click a dot: all its options.");
    setWantsKeyboardFocus (true);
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
            if (! reverb.bandState (post == 1, b).on)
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
        if (piano)
            s << " (" << gt::hzToNote (b.freq) << ")";
        if (isCut (b.type))
            s << "  " << b.slope << " dB/oct";
        else
            s << "  " << (b.gainDb >= 0 ? "+" : "") << juce::String (b.gainDb, 1) << " dB  Q " << juce::String (b.q, 2);
        s << "  (" << places[juce::jlimit (0, 4, b.placement)] << ")";
        if (reverb.bandState (true, h.band).bypassed)
            s << "  bypassed";
        return s;
    }
    const auto& b = p.decayEq[(size_t) h.band];
    juce::String s;
    s << "Decay EQ " << (h.band + 1) << ": " << decayTypes[juce::jlimit (0, 3, b.type)] << "  " << hz (b.freq);
    if (piano)
        s << " (" << gt::hzToNote (b.freq) << ")";
    if (b.type != tp::DecayBand::notch)
        s << "  " << juce::roundToInt (b.factor * 100.0f) << " %";
    s << "  Q " << juce::String (b.q, 2);
    if (reverb.bandState (false, h.band).bypassed)
        s << "  bypassed";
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
            const auto band = reverb.bandState (post == 1, b);
            if (! band.on)
                continue;
            const Hit h { post == 1, b };
            const auto c = dotOf (p, h);
            const bool active = (post == 1) == editingPost;
            const bool hot = (hover.band == b && hover.post == h.post) || (dragging.band == b && dragging.post == h.post);
            const auto colour = post ? postColour : decayColour;
            const float radius = hot ? 7.0f : 5.5f;
            if ((selection & bit (h)) != 0)   // selected: a ring around the dot
            {
                g.setColour (theme::text.withAlpha (0.9f));
                g.drawEllipse (c.x - radius - 3.0f, c.y - radius - 3.0f, 2 * radius + 6.0f, 2 * radius + 6.0f, 1.3f);
            }
            g.setColour (colour.withAlpha (active ? 1.0f : 0.5f));
            if (band.bypassed)   // bypassed: only an outline
            {
                g.drawEllipse (c.x - radius, c.y - radius, 2 * radius, 2 * radius, 1.5f);
                g.setColour (colour.withAlpha (0.8f));
            }
            else
            {
                g.fillEllipse (c.x - radius, c.y - radius, 2 * radius, 2 * radius);
                g.setColour (theme::background);
            }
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

    if (selecting && ! selectRect.isEmpty())
    {
        g.setColour (theme::text.withAlpha (0.08f));
        g.fillRect (selectRect);
        g.setColour (theme::text.withAlpha (0.4f));
        g.drawRect (selectRect, 1.0f);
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

namespace
{
// The value box of one band: frequency (also notes, "1k"), amount and Q. Tab goes to the next box, Enter applies.
class BandValues final : public juce::Component
{
public:
    BandValues (const juce::StringArray& names, const juce::StringArray& values, std::function<void (const juce::StringArray&)> applyFn)
        : apply (std::move (applyFn))
    {
        for (int i = 0; i < 3; ++i)
        {
            labels[i].setText (names[i], juce::dontSendNotification);
            labels[i].setColour (juce::Label::textColourId, theme::textDim);
            editors[i].setText (values[i], false);
            editors[i].setSelectAllWhenFocused (true);
            editors[i].setExplicitFocusOrder (i + 1);
            editors[i].onReturnKey = [this] { done (true); };
            editors[i].onEscapeKey = [this] { done (false); };
            addAndMakeVisible (labels[i]);
            addAndMakeVisible (editors[i]);
        }
        setSize (220, 3 * 30 + 12);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (6);
        for (int i = 0; i < 3; ++i)
        {
            auto row = r.removeFromTop (30).reduced (0, 3);
            labels[i].setBounds (row.removeFromLeft (90));
            editors[i].setBounds (row);
        }
    }

    void visibilityChanged() override
    {
        if (isShowing())
            editors[0].grabKeyboardFocus();
    }

private:
    void done (bool ok)
    {
        if (ok)
            apply ({ editors[0].getText(), editors[1].getText(), editors[2].getText() });
        if (auto* box = findParentComponentOfClass<juce::CallOutBox>())
            box->dismiss();
    }

    juce::Label labels[3];
    juce::TextEditor editors[3];
    std::function<void (const juce::StringArray&)> apply;
};
} // namespace

int ReverbDisplay::bit (Hit h)
{
    return 1 << ((h.post ? 6 : 0) + h.band);
}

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
    grabKeyboardFocus();
    const auto h = hitTest (e.position);
    const auto& m = e.mods;

    if (h.band < 0)
    {
        if (m.isPopupMenu() || ! plot().contains (e.position))
            return;
        if (m.isCommandDown())   // Ctrl+click on empty space: a new band (at the bottom of the Decay EQ: a notch)
        {
            addBand (e.position, editingPost ? -1 : (e.position.y > plot().getBottom() - plot().getHeight() * 0.15f ? (int) tp::DecayBand::notch : -1));
            return;
        }
        if (nearCurve (e.position))   // dragging the curve itself makes a band there
        {
            const auto added = addBand (e.position, -1, false);
            if (added.band >= 0)
            {
                selection = bit (added);
                startDrag (added, e.position);
            }
            return;
        }
        rectangleBase = selection = 0;   // a rectangle around dots selects them
        selecting = true;
        selectFrom = e.position;
        selectRect = {};
        repaint();
        return;
    }

    if (m.isPopupMenu())
        return showMenu (h);
    if (m.isAltDown() && m.isCommandDown())   // next shape
    {
        const auto* type = param (h, "Type");
        const int count = h.post ? 5 : 4;
        setParam (param (h, "Type"), (float) (((int) type->convertFrom0to1 (type->getValue()) + 1) % count));
        return repaint();
    }
    if (m.isAltDown() && m.isShiftDown())   // next slope (cuts only)
    {
        const auto p = reverb.currentParams (reverb.lastBpm.load());
        if (h.post && isCut (p.postEq[(size_t) h.band].type))
        {
            const auto* slope = param (h, "Slope");
            setParam (param (h, "Slope"), (float) (((int) slope->convertFrom0to1 (slope->getValue()) + 1) % 9));
        }
        return repaint();
    }
    if (m.isAltDown())   // bypass on/off
    {
        setParam (param (h, "Byp"), reverb.bandState (h.post, h.band).bypassed ? 0.0f : 1.0f);
        return repaint();
    }
    if (m.isCommandDown())   // add to or take out of the selection
    {
        selection ^= bit (h);
        lastClicked = h;
        return repaint();
    }
    if (m.isShiftDown() && lastClicked.band >= 0 && lastClicked.post == h.post)   // a range of bands
    {
        for (int b = juce::jmin (lastClicked.band, h.band); b <= juce::jmax (lastClicked.band, h.band); ++b)
            if (reverb.bandState (h.post, b).on)
                selection |= bit ({ h.post, b });
    }
    else if ((selection & bit (h)) == 0)
        selection = bit (h);
    lastClicked = h;
    startDrag (h, e.position);
}

// Every selected band moves with the mouse, by the same amount (in octaves, and in dB or decay steps).
void ReverbDisplay::startDrag (Hit primary, juce::Point<float> from)
{
    dragging = primary;
    dragFrom = from;
    dragBands.clear();
    for (int post = 0; post < 2; ++post)
        for (int b = 0; b < 6; ++b)
        {
            const Hit h { post == 1, b };
            if ((selection & bit (h)) == 0 || ! reverb.bandState (h.post, b).on)
                continue;
            auto value = [this, h] (const char* f) { const auto* p = param (h, f); return (double) p->convertFrom0to1 (p->getValue()); };
            dragBands.push_back ({ h, value ("Freq"), h.post ? value ("Gain") : std::log2 (value ("Factor") / 100.0), value ("Q") });
            for (const char* f : { "Freq", h.post ? "Gain" : "Factor", "Q" })
                param (h, f)->beginChangeGesture();
        }
}

void ReverbDisplay::mouseDrag (const juce::MouseEvent& e)
{
    const auto r = plot();
    if (selecting)
    {
        selectRect = juce::Rectangle<float> (selectFrom, e.position);
        const auto p = reverb.currentParams (reverb.lastBpm.load());
        selection = rectangleBase;
        for (int post = 0; post < 2; ++post)
            for (int b = 0; b < 6; ++b)
            {
                const Hit h { post == 1, b };
                if (reverb.bandState (h.post, b).on && selectRect.contains (dotOf (p, h)))
                    selection |= bit (h);
            }
        return repaint();
    }
    if (dragging.band < 0)
        return;

    float dx = e.position.x - dragFrom.x, dy = e.position.y - dragFrom.y;
    if (e.mods.isShiftDown())   // fine
    {
        dx *= 0.15f;
        dy *= 0.15f;
    }
    if (e.mods.isAltDown())   // only along one axis
        (std::abs (dx) > std::abs (dy) ? dy : dx) = 0.0f;
    const double octaves = dx / r.getWidth() * std::log2 (maxFreq / minFreq);
    for (const auto& d : dragBands)
    {
        if (e.mods.isCommandDown())   // Ctrl: up and down changes the width (Q) of every selected band
        {
            setParam (param (d.h, "Q"), (float) juce::jlimit (0.1, 10.0, d.q * std::pow (2.0, -dy / 60.0)));
            continue;
        }
        double f = d.freq * std::pow (2.0, octaves);
        if (piano)   // snap to the nearest note
            f = 440.0 * std::pow (2.0, std::round (12.0 * std::log2 (f / 440.0)) / 12.0);
        setParam (param (d.h, "Freq"), (float) juce::jlimit (20.0, 20000.0, f));
        if (d.h.post)
            setParam (param (d.h, "Gain"), (float) juce::jlimit (-30.0, 30.0, d.value - dy / (r.getHeight() * 0.5) * gainRange));
        else
            setParam (param (d.h, "Factor"), (float) (100.0 * std::pow (2.0, juce::jlimit (-2.0, 2.0, d.value - 2.0 * dy / (r.getHeight() * 0.5)))));
    }
    repaint();
}

void ReverbDisplay::mouseUp (const juce::MouseEvent&)
{
    for (const auto& d : dragBands)
        for (const char* f : { "Freq", d.h.post ? "Gain" : "Factor", "Q" })
            param (d.h, f)->endChangeGesture();
    dragBands.clear();
    dragging = {};
    selecting = false;
    repaint();
}

void ReverbDisplay::mouseDoubleClick (const juce::MouseEvent& e)
{
    const auto h = hitTest (e.position);
    if (h.band >= 0)
        return editValues (h);
    if (plot().contains (e.position))
        addBand (e.position, -1);
}

// A new band in the EQ being edited, at a point. type -1: chosen by the place (near the edges a shelf or a cut).
// Returns the band (band -1: all six are used).
ReverbDisplay::Hit ReverbDisplay::addBand (juce::Point<float> at, int type, bool takeValue)
{
    for (int b = 0; b < 6; ++b)
    {
        const Hit h { editingPost, b };
        if (reverb.bandState (h.post, b).on)
            continue;
        const auto r = plot();
        const float edge = (at.x - r.getX()) / r.getWidth();
        if (type < 0)
        {
            type = 0;
            if (edge < 0.06f)
                type = editingPost ? (int) tp::PostBand::lowCut : (int) tp::DecayBand::lowShelf;
            else if (edge > 0.94f)
                type = editingPost ? (int) tp::PostBand::highCut : (int) tp::DecayBand::highShelf;
        }
        setParam (param (h, "Type"), (float) type);
        setParam (param (h, "Freq"), (float) freqAt (at.x));
        if (editingPost)
            setParam (param (h, "Gain"), takeValue ? (float) gainAt (at.y) : 0.0f);
        else
            setParam (param (h, "Factor"), takeValue ? (float) (factorAt (at.y) * 100.0) : 100.0f);
        setParam (param (h, "Q"), editingPost ? 0.7071f : 1.0f);
        setParam (param (h, "Byp"), 0.0f);
        setParam (param (h, "On"), 1.0f);
        repaint();
        return h;
    }
    return {};
}

// Is the point on the curve of the EQ being edited (within a few pixels)?
bool ReverbDisplay::nearCurve (juce::Point<float> at) const
{
    const auto p = reverb.currentParams (reverb.lastBpm.load());
    const double f = freqAt (at.x);
    float y;
    if (editingPost)
        y = yOfGain (tp::ReverbEngine::postEqResponse (p, f, 48000.0));
    else
    {
        auto plain = p;
        for (auto& b : plain.decayEq)
            b.enabled = false;
        y = yOfFactor (tp::ReverbEngine::targetDecay (p, f) / tp::ReverbEngine::targetDecay (plain, f));
    }
    return std::abs (y - at.y) < 5.0f;
}

void ReverbDisplay::showMenu (Hit h)
{
    const auto p = reverb.currentParams (reverb.lastBpm.load());
    juce::PopupMenu menu, slopeMenu, placeMenu;
    const int type = (int) param (h, "Type")->convertFrom0to1 (param (h, "Type")->getValue());
    const int count = h.post ? 5 : 4;
    for (int t = 0; t < count; ++t)
        menu.addItem (1 + t, h.post ? postTypes[t] : decayTypes[t], true, t == type);
    if (h.post)
    {
        const auto& b = p.postEq[(size_t) h.band];
        for (int s = 0; s < 9; ++s)
            slopeMenu.addItem (100 + s, juce::String (slopeNames[s]) + " dB/oct", isCut (type), b.slope == juce::String (slopeNames[s]).getIntValue());
        for (int s = 0; s < 5; ++s)
            placeMenu.addItem (200 + s, places[s], true, b.placement == s);
        menu.addSeparator();
        menu.addSubMenu ("Slope", slopeMenu, isCut (type));
        menu.addSubMenu ("Placement", placeMenu);
    }
    menu.addSeparator();
    menu.addItem (997, "Enter values...");
    menu.addItem (998, "Bypass", true, reverb.bandState (h.post, h.band).bypassed);
    menu.addItem (999, (selection & bit (h)) != 0 && juce::BigInteger (selection).countNumberOfSetBits() > 1 ? "Delete selected bands" : "Delete band");
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(),
                        [safe = juce::Component::SafePointer<ReverbDisplay> (this), h] (int id)
                        {
                            if (safe == nullptr)
                                return;
                            auto& d = *safe;
                            if (id >= 1 && id <= 5)
                                d.setParam (d.param (h, "Type"), (float) (id - 1));
                            else if (id >= 100 && id < 109)
                                d.setParam (d.param (h, "Slope"), (float) (id - 100));
                            else if (id >= 200 && id < 205)
                                d.setParam (d.param (h, "Place"), (float) (id - 200));
                            else if (id == 997)
                                d.editValues (h);
                            else if (id == 998)
                                d.setParam (d.param (h, "Byp"), d.reverb.bandState (h.post, h.band).bypassed ? 0.0f : 1.0f);
                            else if (id == 999)
                            {
                                if ((d.selection & bit (h)) == 0)
                                    d.selection = bit (h);
                                d.deleteSelected();
                            }
                            d.repaint();
                        });
}

void ReverbDisplay::deleteSelected()
{
    for (int post = 0; post < 2; ++post)
        for (int b = 0; b < 6; ++b)
            if ((selection & bit ({ post == 1, b })) != 0)
            {
                setParam (param ({ post == 1, b }, "On"), 0.0f);
                setParam (param ({ post == 1, b }, "Byp"), 0.0f);
            }
    selection = 0;
    repaint();
}

// Typed values for one band: frequency (Hz, "1k" or a note such as "A4"), decay (%) or gain (dB, also "2x"), Q.
void ReverbDisplay::editValues (Hit h)
{
    auto text = [this, h] (const char* f) { const auto* p = param (h, f); return p->getCurrentValueAsText(); };
    const juce::StringArray names { "Frequency", h.post ? "Gain (dB)" : "Decay (%)", "Q" };
    const juce::StringArray values { text ("Freq"), text (h.post ? "Gain" : "Factor"), text ("Q") };
    auto box = std::make_unique<BandValues> (names, values,
                                             [safe = juce::Component::SafePointer<ReverbDisplay> (this), h] (const juce::StringArray& v)
                                             {
                                                 if (safe == nullptr)
                                                     return;
                                                 auto& d = *safe;
                                                 for (int i = 0; i < 3; ++i)
                                                 {
                                                     auto* p = d.param (h, i == 0 ? "Freq" : i == 2 ? "Q" : (h.post ? "Gain" : "Factor"));
                                                     d.setParam (p, gt::parseValue (v[i], *p));
                                                 }
                                                 d.repaint();
                                             });
    const auto p = reverb.currentParams (reverb.lastBpm.load());
    const auto dot = dotOf (p, h).toInt();
    juce::CallOutBox::launchAsynchronously (std::move (box), localAreaToGlobal (juce::Rectangle<int> (dot.x - 6, dot.y - 6, 12, 12)), nullptr);
}

bool ReverbDisplay::keyPressed (const juce::KeyPress& key)
{
    if ((key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey) && selection != 0)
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

void ReverbDisplay::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    const auto h = dragging.band >= 0 ? dragging : hitTest (e.position);
    if (h.band < 0)
        return;
    const float step = e.mods.isShiftDown() ? 0.4f : 2.0f;   // Shift: fine
    // every selected band when the mouse is on one of them, else just this band
    const int bands = (selection & bit (h)) != 0 ? selection : bit (h);
    for (int post = 0; post < 2; ++post)
        for (int b = 0; b < 6; ++b)
            if ((bands & bit ({ post == 1, b })) != 0)
                if (auto* q = param ({ post == 1, b }, "Q"))
                    setParam (q, juce::jlimit (0.1f, 10.0f, q->convertFrom0to1 (q->getValue()) * std::exp (wheel.deltaY * step)));
    repaint();
}
