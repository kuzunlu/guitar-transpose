#include "DelayModPanel.h"

#include "KnobLayout.h"
#include "Theme.h"

#include <map>

using namespace gt;
namespace mod = tp::mod;

namespace
{
juce::String sid (const char* prefix, int i, const char* field)
{
    return juce::String (prefix) + juce::String (i + 1) + field;
}

void setParam (juce::AudioProcessorValueTreeState& state, const juce::String& id, float value)
{
    if (auto* p = state.getParameter (id))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (value));
        p->endChangeGesture();
    }
}

float getParam (juce::AudioProcessorValueTreeState& state, const juce::String& id)
{
    const auto* p = state.getParameter (id);
    return p == nullptr ? 0.0f : p->convertFrom0to1 (p->getValue());
}

// A grid of small knobs, lists and switches, each linked to a parameter.
class ControlGrid final : public juce::Component
{
public:
    explicit ControlGrid (juce::AudioProcessorValueTreeState& s) : state (s) {}

    void addKnob (const juce::String& id, const juce::String& name, const juce::String& tip)
    {
        auto& c = add (name, tip, 1);
        c.knob = std::make_unique<FineSlider> (juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow);
        c.knob->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 68, 18);
        c.knob->setTooltip (tip);
        c.sliderAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, id, *c.knob);
        c.knob->setParameter (*state.getParameter (id));
        addAndMakeVisible (*c.knob);
    }
    void addCombo (const juce::String& id, const juce::String& name, const juce::String& tip, int span = 2)
    {
        auto& c = add (name, tip, span);
        c.combo = std::make_unique<juce::ComboBox>();
        c.combo->addItemList (state.getParameter (id)->getAllValueStrings(), 1);
        c.combo->setTooltip (tip);
        c.comboAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (state, id, *c.combo);
        addAndMakeVisible (*c.combo);
    }
    void addToggle (const juce::String& id, const juce::String& name, const juce::String& tip, int span = 1)
    {
        auto& c = add ({}, tip, span);
        c.toggle = std::make_unique<juce::ToggleButton> (name);
        c.toggle->setTooltip (tip);
        c.buttonAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, id, *c.toggle);
        addAndMakeVisible (*c.toggle);
    }
    int columns() const
    {
        int n = 0;
        for (const auto& c : cells)
            n += c->span;
        return (n + rows - 1) / rows;
    }
    void resized() override
    {
        int col = 0, row = 0;
        for (auto& c : cells)
        {
            if (col + c->span > perRow)
            {
                col = 0;
                ++row;
            }
            auto r = juce::Rectangle<int> (col * cellWidth, row * cellHeight, c->span * cellWidth, cellHeight).reduced (2, 1);
            col += c->span;
            if (c->toggle != nullptr)
            {
                c->toggle->setBounds (r.withSizeKeepingCentre (r.getWidth(), 24));
                continue;
            }
            c->label.setBounds (r.removeFromTop (16));
            if (c->knob != nullptr)
                c->knob->setBounds (r);
            else
                c->combo->setBounds (r.withSizeKeepingCentre (r.getWidth(), 22));
        }
    }
    int perRow = 4, rows = 3, cellWidth = 72, cellHeight = 70;

private:
    struct Cell
    {
        juce::Label label;
        std::unique_ptr<FineSlider> knob;
        std::unique_ptr<juce::ComboBox> combo;
        std::unique_ptr<juce::ToggleButton> toggle;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> sliderAttachment;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> comboAttachment;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> buttonAttachment;
        int span = 1;
    };
    Cell& add (const juce::String& name, const juce::String& tip, int span)
    {
        auto& c = *cells.emplace_back (std::make_unique<Cell>());
        c.span = span;
        c.label.setText (name, juce::dontSendNotification);
        c.label.setJustificationType (juce::Justification::centred);
        c.label.setFont (juce::FontOptions (14.0f));
        c.label.setColour (juce::Label::textColourId, theme::text);
        c.label.setTooltip (tip);
        addAndMakeVisible (c.label);
        return c;
    }
    juce::AudioProcessorValueTreeState& state;
    std::vector<std::unique_ptr<Cell>> cells;
};

// ---------------------------------------------------------------- source list rows

class SourceRow final : public juce::Component, public juce::SettableTooltipClient
{
public:
    SourceRow (DelaySection& d, int src, bool xyPad, bool sliderMode, std::function<void (int)> onSelect, std::function<void (int)> onMenu)
        : delay (d), source (src), xy (xyPad), slider (sliderMode), selectFn (std::move (onSelect)), menuFn (std::move (onMenu))
    {
        setTooltip ("Click: edit this source. Drag its dot onto a control to modulate it. Right-click: rename, reset, remove.");
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (2.0f, 1.0f);
        g.setColour (selected ? theme::panelLight : theme::panel);
        g.fillRoundedRectangle (r, 4.0f);
        const auto colour = delayui::sourceColour (source);
        for (int h = 0; h < handles(); ++h)
        {
            const auto c = handle (h);
            const int out = source + (slider ? 1 : h);
            g.setColour (colour);
            g.fillEllipse (c);
            const float v = delay.sourceValue[(size_t) (out - 1)].load();
            g.setColour (theme::background);
            g.fillEllipse (c.reduced (4.0f + 3.0f * (1.0f - juce::jlimit (0.0f, 1.0f, std::abs (v)))));
            if (xy && ! slider)
            {
                g.setColour (theme::textDim);
                g.setFont (juce::FontOptions (9.0f));
                g.drawText (h == 0 ? "X" : "Y", c.translated (0.0f, 11.0f), juce::Justification::centred);
            }
        }
        g.setColour (theme::text);
        g.setFont (juce::FontOptions (14.5f));
        auto name = delay.sourceName (source);
        if (xy)
            name = name.upToLastOccurrenceOf (" ", false, false);
        g.drawText (name, r.withTrimmedLeft (handles() * 18.0f + 10.0f), juce::Justification::centredLeft);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
            return menuFn (source);
        dragHandle = -1;
        for (int h = 0; h < handles(); ++h)
            if (handle (h).expanded (3.0f).contains (e.position))
                dragHandle = h;
        selectFn (source);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (e.getDistanceFromDragStart() < 4)
            return;
        auto* container = juce::DragAndDropContainer::findParentDragContainerFor (this);
        if (container == nullptr || container->isDragAndDropActive())
            return;
        const int out = source + (slider ? 1 : juce::jmax (0, dragHandle));
        juce::Image image (juce::Image::ARGB, 18, 18, true);
        {
            juce::Graphics g (image);
            g.setColour (delayui::sourceColour (source));
            g.fillEllipse (1.0f, 1.0f, 16.0f, 16.0f);
        }
        container->startDragging ("dlsrc:" + juce::String (out), this, juce::ScaledImage (image), true);
    }

    bool selected = false;
    int sourceId() const { return source; }

private:
    int handles() const { return xy && ! slider ? 2 : 1; }
    juce::Rectangle<float> handle (int h) const { return { 8.0f + 18.0f * (float) h, (float) getHeight() * 0.5f - 7.0f, 14.0f, 14.0f }; }

    DelaySection& delay;
    int source;
    bool xy, slider;
    int dragHandle = -1;
    std::function<void (int)> selectFn, menuFn;
};

// ---------------------------------------------------------------- XLFO: the step editor

class StepView final : public juce::Component, public juce::SettableTooltipClient
{
public:
    StepView (TransposeProcessor& p, int index) : proc (p), delay (p.delaySection()), lfo (index)
    {
        setTooltip ("Steps\nDrag a step up or down (the selected steps move together). Ctrl+click: select several, Shift+click: "
                    "a range. Double-click: back to 0. Right-click: curve, glide, random. The line is what the XLFO sends; "
                    "the bright mark shows where it is now.");
    }

    int steps() const { return juce::jlimit (1, mod::maxSteps, (int) getParam (proc.state(), sid ("dlLfo", lfo, "Steps"))); }
    int selection = 1;   // a bit per step

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        g.setColour (theme::background);
        g.fillRoundedRectangle (r, 6.0f);
        r = r.reduced (4.0f);
        const int n = steps();
        const float w = r.getWidth() / (float) n;
        mod::Xlfo x = current();
        for (int i = 0; i < n; ++i)
        {
            const float v = x.step[(size_t) i].value;
            const auto cell = juce::Rectangle<float> (r.getX() + w * (float) i, r.getY(), w, r.getHeight()).reduced (1.0f, 0.0f);
            const float y0 = r.getCentreY(), y1 = r.getCentreY() - v * r.getHeight() * 0.5f;
            const bool sel = (selection & (1 << i)) != 0;
            g.setColour (delayui::sourceColour (1).withAlpha (sel ? 0.55f : 0.25f));
            g.fillRect (cell.withTop (juce::jmin (y0, y1)).withBottom (juce::jmax (y0, y1)));
            if (x.step[(size_t) i].random)
            {
                g.setColour (theme::textDim);
                g.setFont (juce::FontOptions (10.0f));
                g.drawText ("?", cell.withHeight (14.0f), juce::Justification::centred);
            }
        }
        g.setColour (theme::outline);
        g.drawHorizontalLine (juce::roundToInt (r.getCentreY()), r.getX(), r.getRight());
        juce::Path wave;
        for (int px = 0; px <= (int) r.getWidth(); ++px)
        {
            const float y = r.getCentreY() - mod::Sources::xlfoShape (x, px / r.getWidth()) * r.getHeight() * 0.5f;
            if (px == 0)
                wave.startNewSubPath (r.getX(), y);
            else
                wave.lineTo (r.getX() + (float) px, y);
        }
        g.setColour (delayui::sourceColour (1));
        g.strokePath (wave, juce::PathStrokeType (1.5f));
        // where the XLFO is now
        double pos = delay.lfoPosition[(size_t) lfo].load() + x.phase;
        pos -= std::floor (pos);
        g.setColour (theme::text.withAlpha (0.7f));
        g.drawVerticalLine (juce::roundToInt (r.getX() + r.getWidth() * (float) pos), r.getY(), r.getBottom());
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        const int i = stepAt (e.position.x);
        if (e.mods.isPopupMenu())
            return menu (i);
        if (e.mods.isCommandDown())
            selection ^= 1 << i;
        else if (e.mods.isShiftDown())
        {
            for (int k = juce::jmin (last, i); k <= juce::jmax (last, i); ++k)
                selection |= 1 << k;
        }
        else if ((selection & (1 << i)) == 0)
            selection = 1 << i;
        last = i;
        if (selection == 0)
            selection = 1 << i;
        start.clear();
        for (int k = 0; k < steps(); ++k)
            start.push_back (delay.step (lfo, k).value);
        // a click on a step sets it to where you clicked; the others keep their distance
        const float target = valueAt (e.position.y);
        delta = target - start[(size_t) i];
        apply();
        repaint();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        const int i = last;
        delta = valueAt (e.position.y) - start[(size_t) i];
        if (e.mods.isShiftDown())
            delta *= 0.2f;
        apply();
        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override { proc.history().snapshot(); }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        const int i = stepAt (e.position.x);
        auto s = delay.step (lfo, i);
        s.value = 0.0f;
        delay.setStep (lfo, i, s);
        proc.history().snapshot();
        repaint();
    }

    void setForSelected (std::function<void (mod::Step&)> change)
    {
        for (int k = 0; k < steps(); ++k)
            if ((selection & (1 << k)) != 0)
            {
                auto s = delay.step (lfo, k);
                change (s);
                delay.setStep (lfo, k, s);
            }
        proc.history().snapshot();
        repaint();
    }

    mod::Xlfo current() const
    {
        mod::Xlfo x;
        x.steps = steps();
        x.balance = getParam (proc.state(), sid ("dlLfo", lfo, "Balance")) / 100.0f;
        x.glide = getParam (proc.state(), sid ("dlLfo", lfo, "Glide")) / 100.0f;
        x.phase = getParam (proc.state(), sid ("dlLfo", lfo, "Phase")) / 100.0f;
        x.snap = getParam (proc.state(), sid ("dlLfo", lfo, "Snap")) > 0.5f;
        for (int k = 0; k < mod::maxSteps; ++k)
            x.step[(size_t) k] = delay.step (lfo, k);
        return x;
    }

private:
    int stepAt (float px) const
    {
        const auto r = getLocalBounds().toFloat().reduced (4.0f);
        return juce::jlimit (0, steps() - 1, (int) ((px - r.getX()) / r.getWidth() * (float) steps()));
    }
    float valueAt (float py) const
    {
        const auto r = getLocalBounds().toFloat().reduced (4.0f);
        return juce::jlimit (-1.0f, 1.0f, (r.getCentreY() - py) / (r.getHeight() * 0.5f));
    }
    void apply()
    {
        for (int k = 0; k < steps(); ++k)
            if ((selection & (1 << k)) != 0)
            {
                auto s = delay.step (lfo, k);
                s.value = juce::jlimit (-1.0f, 1.0f, start[(size_t) k] + delta);
                delay.setStep (lfo, k, s);
            }
    }
    void menu (int i)
    {
        if ((selection & (1 << i)) == 0)
            selection = 1 << i;
        const auto s = delay.step (lfo, i);
        juce::PopupMenu m, curves;
        const char* names[] = { "Linear", "Square", "Square root", "Sine" };
        for (int c = 0; c < 4; ++c)
            curves.addItem (10 + c, names[c], true, s.curve == c);
        m.addSubMenu ("Curve to the next step", curves);
        m.addItem (1, "No glide (hold, then jump)", true, s.glide == 0.0f);
        m.addItem (2, "Half glide", true, s.glide == 0.5f);
        m.addItem (3, "Full glide", true, s.glide == 1.0f);
        m.addItem (4, "Random value every time", true, s.random);
        m.addItem (5, "Value to 0");
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(),
                         [safe = juce::Component::SafePointer<StepView> (this)] (int id)
                         {
                             if (safe == nullptr || id == 0)
                                 return;
                             safe->setForSelected ([id] (mod::Step& st)
                                                   {
                                                       if (id >= 10)
                                                           st.curve = id - 10;
                                                       else if (id <= 3)
                                                           st.glide = id == 1 ? 0.0f : id == 2 ? 0.5f : 1.0f;
                                                       else if (id == 4)
                                                           st.random = ! st.random;
                                                       else
                                                           st.value = 0.0f;
                                                   });
                         });
    }

    TransposeProcessor& proc;
    DelaySection& delay;
    int lfo, last = 0;
    std::vector<float> start;
    float delta = 0.0f;
};

class XlfoEditor final : public juce::Component
{
public:
    XlfoEditor (TransposeProcessor& p, int index) : proc (p), lfo (index), view (p, index), grid (p.state())
    {
        addAndMakeVisible (view);
        auto id = [index] (const char* f) { return sid ("dlLfo", index, f); };
        grid.addKnob (id ("Rate"), "Rate", "Rate\nCycles per second when it is not synced (0.02 ... 500 Hz).");
        grid.addCombo (id ("Sync"), "Sync", "Sync\nLocks one cycle to a length of the song (16 bars ... 1/64). Free: the Rate in Hz.");
        grid.addKnob (id ("Offset"), "Offset", "Offset\nSynced: stretches the cycle, 0.5 ... 2 x (1.5 = dotted, 0.67 = triplet).");
        grid.addKnob (id ("Balance"), "Balance", "Balance\nThe first half of the steps shorter (left) or longer (right) than the second half.");
        grid.addKnob (id ("Phase"), "Phase", "Phase\nWhere the cycle starts (also after a MIDI retrigger).");
        grid.addKnob (id ("Glide"), "Glide", "Glide\nAdded to every step's glide: -100 % = hard steps, +100 % = all smooth.");
        grid.addCombo (id ("Midi"), "MIDI", "MIDI sync\nRetrigger: every note starts the cycle again. Legato: only the first note of a phrase.");
        grid.addKnob (id ("Steps"), "Steps", "Steps\nHow many steps the cycle has (1 ... 16).");
        grid.addToggle (id ("Snap"), "Snap", "Snap\nStep values on semitones: on a Pitch target at 100 % it plays notes (an arpeggiator).", 1);
        addAndMakeVisible (grid);
        for (auto* b : { &addStep, &removeStep })
        {
            addAndMakeVisible (b);
            b->setTooltip (b == &addStep ? "Add a step after the selected one" : "Remove the selected steps");
        }
        addStep.onClick = [this] { changeSteps (true); };
        removeStep.onClick = [this] { changeSteps (false); };
    }

    void resized() override
    {
        auto r = getLocalBounds();
        grid.perRow = 4;
        grid.rows = 3;
        grid.setBounds (r.removeFromRight (grid.perRow * grid.cellWidth).withHeight (grid.rows * grid.cellHeight));
        r.removeFromRight (6);
        auto bottom = r.removeFromBottom (24);
        addStep.setBounds (bottom.removeFromLeft (30));
        bottom.removeFromLeft (4);
        removeStep.setBounds (bottom.removeFromLeft (30));
        r.removeFromBottom (4);
        view.setBounds (r);
    }

    void tick() { view.repaint(); }

private:
    void changeSteps (bool add)
    {
        auto& delay = proc.delaySection();
        const int n = view.steps();
        std::vector<mod::Step> s;
        for (int k = 0; k < n; ++k)
            s.push_back (delay.step (lfo, k));
        int sel = -1;
        for (int k = n - 1; k >= 0 && sel < 0; --k)
            if ((view.selection & (1 << k)) != 0)
                sel = k;
        if (add && n < mod::maxSteps)
            s.insert (s.begin() + (sel >= 0 ? sel + 1 : n), sel >= 0 ? s[(size_t) sel] : mod::Step {});
        else if (! add && n > 1)
        {
            for (int k = n - 1; k >= 0 && (int) s.size() > 1; --k)
                if ((view.selection & (1 << k)) != 0)
                    s.erase (s.begin() + k);
            if ((int) s.size() == n)
                s.pop_back();
        }
        else
            return;
        for (size_t k = 0; k < s.size(); ++k)
            delay.setStep (lfo, (int) k, s[k]);
        setParam (proc.state(), sid ("dlLfo", lfo, "Steps"), (float) s.size());
        view.selection = 1 << juce::jlimit (0, (int) s.size() - 1, add ? sel + 1 : sel - 1);
        proc.history().snapshot();
        view.repaint();
    }

    TransposeProcessor& proc;
    int lfo;
    StepView view;
    ControlGrid grid;
    juce::TextButton addStep { "+" }, removeStep { "-" };
};

// ---------------------------------------------------------------- envelope generator

class EnvelopeView final : public juce::Component, public juce::SettableTooltipClient
{
public:
    EnvelopeView (TransposeProcessor& p, int index) : proc (p), eg (index)
    {
        setTooltip ("Envelope\nDrag the dots: attack time, decay time and sustain level, release time. The bright dot is the "
                    "envelope now.");
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        g.setColour (theme::background);
        g.fillRoundedRectangle (r, 6.0f);
        r = r.reduced (6.0f);
        const auto pts = points (r);
        juce::Path path;
        path.startNewSubPath (r.getX(), r.getBottom());
        path.lineTo (pts[0]);
        path.lineTo (pts[1]);
        path.lineTo (pts[2]);
        path.lineTo (pts[3]);
        path.lineTo (pts[4]);
        const auto colour = delayui::sourceColour (1 + mod::firstEg);
        g.setColour (colour.withAlpha (0.15f));
        juce::Path area (path);
        area.closeSubPath();
        g.fillPath (area);
        g.setColour (colour);
        g.strokePath (path, juce::PathStrokeType (1.5f));
        for (int i : { 1, 2, 4 })
            g.fillEllipse (pts[(size_t) i].x - 4.0f, pts[(size_t) i].y - 4.0f, 8.0f, 8.0f);
        const float now = proc.delaySection().sourceValue[(size_t) (mod::firstEg + eg)].load();
        const bool neutral = getParam (proc.state(), id ("Neutral")) > 0.5f;
        const float level = neutral ? now + getParam (proc.state(), id ("Sustain")) / 100.0f : now;
        g.setColour (theme::text);
        g.fillEllipse (r.getRight() - 8.0f, r.getBottom() - level * r.getHeight() - 4.0f, 8.0f, 8.0f);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        const auto pts = points (getLocalBounds().toFloat().reduced (6.0f));
        dragging = -1;
        for (int i : { 1, 2, 4 })
            if (pts[(size_t) i].getDistanceFrom (e.position) < 9.0f)
                dragging = i;
        if (dragging >= 0)
            for (const char* f : { "Attack", "Decay", "Sustain", "Release" })
                proc.state().getParameter (id (f))->beginChangeGesture();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragging < 0)
            return;
        const auto r = getLocalBounds().toFloat().reduced (6.0f);
        const auto pts = points (r);
        auto msAt = [&] (float x, float from) { return juce::jlimit (0.0f, 5000.0f, (x - from) / (r.getWidth() / 4.0f) * 1000.0f); };
        auto setNow = [this] (const char* f, float v)
        {
            auto* p = proc.state().getParameter (id (f));
            p->setValueNotifyingHost (p->convertTo0to1 (v));
        };
        if (dragging == 1)
            setNow ("Attack", toTime (msAt (e.position.x, pts[0].x)));
        else if (dragging == 2)
        {
            setNow ("Decay", toTime (msAt (e.position.x, pts[1].x)));
            setNow ("Sustain", juce::jlimit (0.0f, 100.0f, (r.getBottom() - e.position.y) / r.getHeight() * 100.0f));
        }
        else
            setNow ("Release", juce::jmin (10000.0f, toTime (msAt (e.position.x, pts[3].x))));
        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (dragging >= 0)
            for (const char* f : { "Attack", "Decay", "Sustain", "Release" })
                proc.state().getParameter (id (f))->endChangeGesture();
        dragging = -1;
    }

private:
    juce::String id (const char* f) const { return sid ("dlEg", eg, f); }
    // times are drawn on a square-root scale, a quarter of the width = 1 s
    static float toX (float ms) { return std::sqrt (ms / 1000.0f); }
    static float toTime (float drawnMs) { const float x = drawnMs / 1000.0f; return x * x * 1000.0f; }
    std::array<juce::Point<float>, 5> points (juce::Rectangle<float> r) const
    {
        auto& s = proc.state();
        const float q = r.getWidth() / 4.0f;
        float x = r.getX() + q * toX (getParam (s, id ("Delay")));
        const float sustain = getParam (s, id ("Sustain")) / 100.0f;
        std::array<juce::Point<float>, 5> p;
        p[0] = { x, r.getBottom() };
        x += q * toX (getParam (s, id ("Attack")));
        p[1] = { x, r.getY() };
        x += q * toX (getParam (s, id ("Decay")));
        p[2] = { x, r.getBottom() - sustain * r.getHeight() };
        x += q * 0.35f + q * toX (getParam (s, id ("Hold")));
        p[3] = { x, p[2].y };
        x += q * toX (getParam (s, id ("Release")));
        p[4] = { juce::jmin (x, r.getRight()), r.getBottom() };
        return p;
    }

    TransposeProcessor& proc;
    int eg, dragging = -1;
};

class EgEditor final : public juce::Component
{
public:
    EgEditor (TransposeProcessor& p, int index) : view (p, index), grid (p.state())
    {
        addAndMakeVisible (view);
        auto id = [index] (const char* f) { return sid ("dlEg", index, f); };
        grid.addCombo (id ("Trigger"), "Trigger", "Trigger\nInput: the playing opens it (above the Threshold). MIDI: notes open it.");
        grid.addKnob (id ("Threshold"), "Threshold", "Threshold\nThe input level that opens the envelope.");
        grid.addKnob (id ("Delay"), "Delay", "Delay\nThe wait before the attack starts.");
        grid.addKnob (id ("Attack"), "Attack", "Attack\nHow long it takes to rise.");
        grid.addKnob (id ("Decay"), "Decay", "Decay\nHow long it takes to fall to the sustain level.");
        grid.addKnob (id ("Sustain"), "Sustain", "Sustain\nThe level while the note or the playing lasts.");
        grid.addKnob (id ("Hold"), "Hold", "Hold\nHow long it stays after the note ends, before the release.");
        grid.addKnob (id ("Release"), "Release", "Release\nHow long it takes to fall to zero after that.");
        grid.addKnob (id ("ASlope"), "A curve", "Attack curve\nLeft: fast start (logarithmic). Right: slow start (exponential).");
        grid.addKnob (id ("DSlope"), "D curve", "Decay curve\nLeft: fast start. Right: slow start.");
        grid.addKnob (id ("RSlope"), "R curve", "Release curve\nLeft: fast start. Right: slow start.");
        grid.addToggle (id ("Neutral"), "Neutral", "Neutral sustain\nThe output is 0 at the sustain level: the attack goes above it, the release below.");
        addAndMakeVisible (grid);
    }
    void resized() override
    {
        auto r = getLocalBounds();
        grid.perRow = 5;
        grid.rows = 3;
        grid.setBounds (r.removeFromRight (grid.perRow * grid.cellWidth).withHeight (grid.rows * grid.cellHeight));
        r.removeFromRight (6);
        view.setBounds (r);
    }
    void tick() { view.repaint(); }

private:
    EnvelopeView view;
    ControlGrid grid;
};

// ---------------------------------------------------------------- follower, MIDI and XY

class LevelBar final : public juce::Component
{
public:
    LevelBar (DelaySection& d, int out) : delay (d), output (out) {}
    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        g.setColour (theme::background);
        g.fillRoundedRectangle (r, 4.0f);
        const float v = delay.sourceValue[(size_t) output].load();
        g.setColour (delayui::sourceColour (output + 1));
        if (v >= 0.0f)
            g.fillRect (r.reduced (3.0f).withTop (r.getBottom() - 3.0f - (r.getHeight() - 6.0f) * juce::jlimit (0.0f, 1.0f, v)));
        else
            g.fillRect (r.reduced (3.0f).withHeight ((r.getHeight() - 6.0f) * juce::jlimit (0.0f, 1.0f, -v)));
    }

private:
    DelaySection& delay;
    int output;
};

class SimpleEditor final : public juce::Component
{
public:
    SimpleEditor (TransposeProcessor& p, int kind, int index)
        : grid (p.state()), bar (p.delaySection(), kind == 2 ? mod::firstEf + index : mod::firstMidi + index)
    {
        if (kind == 2)
        {
            auto id = [index] (const char* f) { return sid ("dlEf", index, f); };
            grid.addKnob (id ("Attack"), "Attack", "Attack\nHow fast it follows a rise in level.");
            grid.addKnob (id ("Release"), "Release", "Release\nHow fast it follows a fall in level.");
            grid.addKnob (id ("Gain"), "Gain", "Gain\nRaises or lowers the input before it is read (-60 ... 0 dB of input = 0 ... 1).");
            grid.addCombo (id ("Mode"), "Mode", "Mode\nEnvelope: the level. Transient: only short bursts, like picks and drum hits.");
        }
        else
        {
            auto id = [index] (const char* f) { return sid ("dlMidi", index, f); };
            grid.addCombo (id ("Input"), "Input", "MIDI input\nWhat moves it: velocity, pitch bend, mod wheel, aftertouch, any controller (CC) "
                                                  "or the note number. Send MIDI to this track (MIDI To = this track).");
            grid.addKnob (id ("CC"), "CC", "Controller number\nWith Input = Controller: which CC (64 = sustain pedal).");
            grid.addCombo (id ("Response"), "Response", "Response curve\nHow the MIDI value maps to the output.");
        }
        addAndMakeVisible (grid);
        addAndMakeVisible (bar);
    }
    void resized() override
    {
        auto r = getLocalBounds();
        bar.setBounds (r.removeFromRight (24).withTrimmedBottom (r.getHeight() - 120));
        r.removeFromRight (8);
        grid.perRow = 4;
        grid.rows = 2;
        grid.cellWidth = 72;
        grid.setBounds (r.withHeight (grid.rows * grid.cellHeight).withWidth (grid.perRow * grid.cellWidth));
    }
    void tick() { bar.repaint(); }

private:
    ControlGrid grid;
    LevelBar bar;
};

class XyPad final : public juce::Component, public juce::SettableTooltipClient
{
public:
    XyPad (TransposeProcessor& p, int index) : proc (p), xy (index)
    {
        setTooltip ("XY pad\nDrag the dot. Shift: one direction. Ctrl+click: back to the middle. MIDI Learn works on X and Y.");
    }
    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        g.setColour (theme::background);
        g.fillRoundedRectangle (r, 6.0f);
        r = r.reduced (8.0f);
        g.setColour (theme::outline);
        g.drawRect (r, 1.0f);
        const bool slider = getParam (proc.state(), id ("Mode")) > 0.5f;
        const float x = slider ? 0.5f : getParam (proc.state(), id ("X")) / 100.0f, y = getParam (proc.state(), id ("Y")) / 100.0f;
        const auto c = juce::Point<float> (r.getX() + r.getWidth() * x, r.getBottom() - r.getHeight() * y);
        const auto colour = delayui::sourceColour (1 + mod::firstXy + 2 * xy);
        g.setColour (colour.withAlpha (0.3f));
        if (! slider)
            g.drawVerticalLine (juce::roundToInt (c.x), r.getY(), r.getBottom());
        g.drawHorizontalLine (juce::roundToInt (c.y), r.getX(), r.getRight());
        g.setColour (colour);
        g.fillEllipse (c.x - 7.0f, c.y - 7.0f, 14.0f, 14.0f);
    }
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isCommandDown())
        {
            setParam (proc.state(), id ("X"), 50.0f);
            setParam (proc.state(), id ("Y"), 50.0f);
            return repaint();
        }
        from = e.position;
        for (const char* f : { "X", "Y" })
            proc.state().getParameter (id (f))->beginChangeGesture();
        mouseDrag (e);
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        const auto r = getLocalBounds().toFloat().reduced (8.0f);
        auto pos = e.position;
        if (e.mods.isShiftDown())
            (std::abs (pos.x - from.x) > std::abs (pos.y - from.y) ? pos.y : pos.x) = (std::abs (pos.x - from.x) > std::abs (pos.y - from.y) ? from.y : from.x);
        auto setNow = [this] (const char* f, float v)
        {
            auto* p = proc.state().getParameter (id (f));
            p->setValueNotifyingHost (p->convertTo0to1 (juce::jlimit (0.0f, 100.0f, v)));
        };
        if (getParam (proc.state(), id ("Mode")) < 0.5f)
            setNow ("X", (pos.x - r.getX()) / r.getWidth() * 100.0f);
        setNow ("Y", (r.getBottom() - pos.y) / r.getHeight() * 100.0f);
        repaint();
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (e.mods.isCommandDown())
            return;
        for (const char* f : { "X", "Y" })
            proc.state().getParameter (id (f))->endChangeGesture();
    }

private:
    juce::String id (const char* f) const { return sid ("dlXy", xy, f); }
    TransposeProcessor& proc;
    int xy;
    juce::Point<float> from;
};

class XyEditor final : public juce::Component
{
public:
    XyEditor (TransposeProcessor& p, int index) : pad (p, index), grid (p.state())
    {
        addAndMakeVisible (pad);
        auto id = [index] (const char* f) { return sid ("dlXy", index, f); };
        grid.addCombo (id ("Mode"), "Mode", "Mode\nXY: two outputs (X and Y). Slider: one output.");
        grid.addCombo (id ("Range"), "Range", "Range\nUnipolar: 0 ... 1. Bipolar: -1 ... 1 (the middle is 0).");
        grid.addKnob (id ("X"), "X", "X\nThe pad's left-right position (can be automated and MIDI learned).");
        grid.addKnob (id ("Y"), "Y", "Y\nThe pad's up-down position (can be automated and MIDI learned).");
        addAndMakeVisible (grid);
    }
    void resized() override
    {
        auto r = getLocalBounds();
        pad.setBounds (r.removeFromLeft (r.getHeight()));
        r.removeFromLeft (8);
        grid.perRow = 4;
        grid.rows = 2;
        grid.setBounds (r.withHeight (grid.rows * grid.cellHeight).withWidth (grid.perRow * grid.cellWidth));
    }
    void tick() { pad.repaint(); }

private:
    XyPad pad;
    ControlGrid grid;
};

// ---------------------------------------------------------------- slot rows

class SlotRow final : public juce::Component
{
public:
    SlotRow (TransposeProcessor& p, int slotIndex, bool showSource) : proc (p), delay (p.delaySection()), slot (slotIndex)
    {
        const auto amountId = sid ("dlSlot", slot, "Amount"), onId = sid ("dlSlot", slot, "On");
        on.setTooltip ("Slot on/off");
        onAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (p.state(), onId, on);
        amount.setTextBoxStyle (juce::Slider::TextBoxRight, false, 46, 18);
        amount.setTooltip ("Amount\nHow far the source moves the target: -100 ... 100 % of its range.");
        amountAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (p.state(), amountId, amount);
        amount.setParameter (*p.state().getParameter (amountId));
        juce::String text = delayui::targetName (delay, delay.slotTargetId (slot));
        if (showSource)
            text = delay.sourceName (delay.slotSource (slot)) + " > " + text;
        target.setButtonText (text);
        target.setTooltip ("Target\nClick to choose another control to move.");
        target.onClick = [this] { chooseTarget(); };
        invert.setTooltip ("Invert\nTurns the amount the other way.");
        invert.onClick = [this] { setParam (proc.state(), sid ("dlSlot", slot, "Amount"), -getParam (proc.state(), sid ("dlSlot", slot, "Amount"))); };
        remove.setTooltip ("Remove this slot");
        remove.onClick = [this]
        {
            delay.setSlotRouting (slot, 0, {});
            proc.history().snapshot();
        };
        for (juce::Component* c : { (juce::Component*) &on, (juce::Component*) &target, (juce::Component*) &amount, (juce::Component*) &invert,
                                    (juce::Component*) &remove })
            addAndMakeVisible (c);
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (0, 2);
        on.setBounds (r.removeFromLeft (24));
        remove.setBounds (r.removeFromRight (22));
        invert.setBounds (r.removeFromRight (24));
        amount.setBounds (r.removeFromRight (118));
        target.setBounds (r.reduced (2, 0));
    }

private:
    void chooseTarget()
    {
        delayui::targetMenu (delay).showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&target),
                                                   [safe = juce::Component::SafePointer<SlotRow> (this)] (int id)
                                                   {
                                                       if (safe == nullptr || id == 0)
                                                           return;
                                                       auto& d = safe->delay;
                                                       d.setSlotRouting (safe->slot, d.slotSource (safe->slot), delayui::targetIdFromMenu (d, id));
                                                       safe->proc.history().snapshot();
                                                   });
    }

    TransposeProcessor& proc;
    DelaySection& delay;
    int slot;
    juce::ToggleButton on;
    juce::TextButton target, invert { "+/-" }, remove { "x" };
    FineSlider amount { juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> onAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> amountAttachment;
};
} // namespace

// ---------------------------------------------------------------- shared helpers

juce::Colour delayui::sourceColour (int source)
{
    const int i = source - 1;
    if (i < mod::firstEg)
        return juce::Colour (0xffb07cff);   // XLFO: purple
    if (i < mod::firstEf)
        return juce::Colour (0xffff8a3d);   // EG: orange
    if (i < mod::firstMidi)
        return juce::Colour (0xff3ecf6e);   // EF: green
    if (i < mod::firstXy)
        return juce::Colour (0xffff5fa2);   // MIDI: pink
    return juce::Colour (0xff4aa3ff);       // XY: blue
}

juce::String delayui::targetName (DelaySection& delay, const juce::String& id)
{
    if (id.isEmpty())
        return "(choose a target)";
    for (int k = 0; k < mod::slotCount; ++k)
        if (id == sid ("dlSlot", k, "Amount"))
            return "Slot " + juce::String (k + 1) + " amount";
    for (const auto& t : delay.targets())
        if (t.id == id)
        {
            const auto name = t.parameter->getName (60);
            return name.startsWith ("Delay ") ? name.substring (6) : name;
        }
    return id;
}

namespace
{
juce::String categoryOf (const juce::String& id)
{
    if (id.startsWith ("rv"))
        return "Reverb";
    if (id.startsWith ("dlTap") || id.startsWith ("dlMain") || id.startsWith ("dlShape") || id == "dlWarp")
        return "Taps";
    if (id.startsWith ("dlFlt"))
        return "Filters";
    if (id.startsWith ("dlLfo") || id.startsWith ("dlEg"))
        return "Modulation sources";
    if (id == "dlLowCut" || id == "dlHighCut" || id.startsWith ("dlSat") || id == "dlLoopSat" || id == "dlOutSat" || id == "dlDrive"
        || id.startsWith ("dlWobble") || id == "dlFlutter" || id.startsWith ("dlDiff") || id == "dlNoise")
        return "Style";
    if (id.startsWith ("dlLow") || id.startsWith ("dlMid") || id.startsWith ("dlHigh"))
        return "Tone";
    if (id == "dlLofi" || id == "dlDynamics" || id.startsWith ("dlPitch") || id.startsWith ("dlDuck") || id == "dlFreeze" || id == "dlReverse")
        return "Effects";
    if (id == "dlMix" || id == "dlWet" || id == "dlWidth" || id == "dlBalance" || id.startsWith ("dlInput") || id.startsWith ("dlOutput"))
        return "Output";
    return "Time and feedback";
}
} // namespace

juce::PopupMenu delayui::targetMenu (DelaySection& delay)
{
    const juce::StringArray order { "Time and feedback", "Taps", "Style", "Tone", "Effects", "Filters", "Output", "Modulation sources", "Reverb" };
    std::map<juce::String, juce::PopupMenu> groups;
    const auto& targets = delay.targets();
    for (size_t i = 0; i < targets.size(); ++i)
        groups[categoryOf (targets[i].id)].addItem (1 + (int) i, targetName (delay, targets[i].id));
    juce::PopupMenu menu, slots;
    for (const auto& name : order)
        menu.addSubMenu (name, groups[name]);
    for (int k = 0; k < mod::slotCount; ++k)
        slots.addItem (10000 + k, "Slot " + juce::String (k + 1) + " amount (nested)");
    menu.addSubMenu ("Another slot's amount", slots);
    return menu;
}

std::unique_ptr<juce::Component> delayui::slotList (TransposeProcessor& proc, const std::vector<int>& slots)
{
    struct List final : public juce::Component
    {
        std::vector<std::unique_ptr<SlotRow>> rows;
        void resized() override
        {
            for (size_t i = 0; i < rows.size(); ++i)
                rows[i]->setBounds (0, (int) i * 28, getWidth(), 28);
        }
    };
    auto list = std::make_unique<List>();
    for (int k : slots)
        list->addAndMakeVisible (*list->rows.emplace_back (std::make_unique<SlotRow> (proc, k, true)));
    list->setSize (380, juce::jmax (28, (int) slots.size() * 28));
    return list;
}

std::vector<int> delayui::slotsOf (DelaySection& delay, const juce::String& id)
{
    std::vector<int> list;
    for (int k = 0; k < mod::slotCount; ++k)
        if (delay.slotSource (k) > 0 && delay.slotTargetId (k) == id)
            list.push_back (k);
    return list;
}

void delayui::modulationMenu (TransposeProcessor& proc, juce::Component& near, const juce::String& id)
{
    auto& delay = proc.delaySection();
    juce::PopupMenu menu, sources;
    for (int s = 1; s <= mod::outputs; ++s)
    {
        const int i = s - 1;
        const juce::String on = i < mod::firstEg     ? sid ("dlLfo", i, "On")
                                : i < mod::firstEf   ? sid ("dlEg", i - mod::firstEg, "On")
                                : i < mod::firstMidi ? sid ("dlEf", i - mod::firstEf, "On")
                                : i < mod::firstXy   ? sid ("dlMidi", i - mod::firstMidi, "On")
                                                     : sid ("dlXy", (i - mod::firstXy) / 2, "On");
        if (proc.state().getRawParameterValue (on)->load() > 0.5f)
            sources.addItem (s, delay.sourceName (s));
    }
    menu.addSubMenu ("Modulate with", sources, sources.getNumItems() > 0);
    if (sources.getNumItems() == 0)
        menu.addItem (-1, "(add a source with + in the Delay tab's modulation panel first)", false);
    const auto slots = slotsOf (delay, id);
    menu.addItem (1000, "Show its slots", ! slots.empty());
    menu.addItem (1001, "Remove its modulation", ! slots.empty());
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&near),
                        [&proc, id, safe = juce::Component::SafePointer<juce::Component> (&near)] (int r)
                        {
                            auto& d = proc.delaySection();
                            if (r <= 0)
                                return;
                            if (r == 1000 && safe != nullptr)
                                juce::CallOutBox::launchAsynchronously (slotList (proc, slotsOf (d, id)), safe->getScreenBounds(), nullptr);
                            else if (r == 1001)
                                for (int k : slotsOf (d, id))
                                    d.setSlotRouting (k, 0, {});
                            else if (r < 1000)
                            {
                                const int k = d.freeSlot();
                                if (k < 0)
                                    return;
                                setParam (proc.state(), sid ("dlSlot", k, "Amount"), 50.0f);
                                setParam (proc.state(), sid ("dlSlot", k, "On"), 1.0f);
                                d.setSlotRouting (k, r, id);
                            }
                            proc.history().snapshot();
                        });
}

void delayui::paintMarks (juce::Graphics& g, DelaySection& delay, const juce::String& id, juce::Rectangle<int> label, juce::Slider* slider)
{
    const auto slots = slotsOf (delay, id);
    if (slots.empty())
        return;
    float x = (float) label.getX() + 2.0f;
    for (int k : slots)
    {
        g.setColour (sourceColour (delay.slotSource (k)));
        g.fillEllipse (x, (float) label.getCentreY() - 3.0f, 6.0f, 6.0f);
        x += 7.0f;
    }
    const int t = delay.targetIndex (id);
    if (slider != nullptr && t >= 0 && t < (int) delay.targets().size() && delay.modulated[(size_t) t].load())
    {
        auto* p = delay.targets()[(size_t) t].parameter;
        knobs::paintModulation (g, *slider, p->convertFrom0to1 (delay.modulatedValue[(size_t) t].load()));
    }
}

juce::String delayui::targetIdFromMenu (DelaySection& delay, int itemId)
{
    if (itemId >= 10000)
        return sid ("dlSlot", itemId - 10000, "Amount");
    const auto& targets = delay.targets();
    return itemId >= 1 && itemId <= (int) targets.size() ? targets[(size_t) itemId - 1].id : juce::String();
}

// ---------------------------------------------------------------- the panel

DelayModPanel::DelayModPanel (TransposeProcessor& p) : proc (p), delay (p.delaySection())
{
    title.setText ("Modulation", juce::dontSendNotification);
    title.setFont (juce::FontOptions (14.0f, juce::Font::bold));
    title.setColour (juce::Label::textColourId, theme::text);
    addAndMakeVisible (title);
    addButton.setTooltip ("Add a modulation source");
    addButton.onClick = [this] { showAddMenu(); };
    addAndMakeVisible (addButton);
    xyOnlyButton.setClickingTogglesState (true);
    xyOnlyButton.setTooltip ("XY only\nHides every source except the XY pads and sliders.");
    xyOnlyButton.onClick = [this] { xyOnly = xyOnlyButton.getToggleState(); refresh(); };
    addAndMakeVisible (xyOnlyButton);
    sourceView.setName ("Modulation sources");
    sourceView.setViewedComponent (&sourceList, false);
    sourceView.setScrollBarsShown (true, false);
    sourceView.setScrollOnDragMode (juce::Viewport::ScrollOnDragMode::never);
    addAndMakeVisible (sourceView);
    slotTitle.setColour (juce::Label::textColourId, theme::textDim);
    addAndMakeVisible (slotTitle);
    allSlots.setClickingTogglesState (true);
    allSlots.setTooltip ("All slots\nShows the slots of every source, not only the selected one.");
    allSlots.onClick = [this] { rebuildSlots(); };
    addAndMakeVisible (allSlots);
    addSlot.setTooltip ("Add a slot for the selected source: choose what it moves.");
    addSlot.onClick = [this]
    {
        if (selected <= 0)
            return;
        delayui::targetMenu (delay).showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&addSlot),
                                                   [safe = juce::Component::SafePointer<DelayModPanel> (this)] (int id)
                                                   {
                                                       if (safe == nullptr || id == 0)
                                                           return;
                                                       const int k = safe->delay.freeSlot();
                                                       if (k < 0)
                                                           return;
                                                       int src = safe->selected;
                                                       if (safe->kindOf (src) == 4 && getParam (safe->proc.state(), safe->onId (src).replace ("On", "Mode")) > 0.5f)
                                                           src = 1 + mod::firstXy + 2 * ((src - 1 - mod::firstXy) / 2) + 1;   // a slider: its Y
                                                       setParam (safe->proc.state(), sid ("dlSlot", k, "Amount"), 50.0f);
                                                       setParam (safe->proc.state(), sid ("dlSlot", k, "On"), 1.0f);
                                                       safe->delay.setSlotRouting (k, src, delayui::targetIdFromMenu (safe->delay, id));
                                                       safe->proc.history().snapshot();
                                                   });
    };
    addAndMakeVisible (addSlot);
    slotView.setViewedComponent (&slotList, false);
    slotView.setScrollBarsShown (true, false);
    addAndMakeVisible (slotView);
    refresh();
    startTimerHz (30);
}

DelayModPanel::~DelayModPanel() = default;

int DelayModPanel::kindOf (int source) const
{
    const int i = source - 1;
    return i < mod::firstEg ? 0 : i < mod::firstEf ? 1 : i < mod::firstMidi ? 2 : i < mod::firstXy ? 3 : 4;
}

juce::String DelayModPanel::onId (int source) const
{
    const int i = source - 1;
    switch (kindOf (source))
    {
        case 0: return sid ("dlLfo", i, "On");
        case 1: return sid ("dlEg", i - mod::firstEg, "On");
        case 2: return sid ("dlEf", i - mod::firstEf, "On");
        case 3: return sid ("dlMidi", i - mod::firstMidi, "On");
        default: return sid ("dlXy", (i - mod::firstXy) / 2, "On");
    }
}

unsigned int DelayModPanel::signature()
{
    // Selection updates the editor directly. Track only changes that require new rows.
    unsigned int h = 0;
    for (int s = 1; s <= mod::outputs; ++s)
    {
        h = h * 31 + (getParam (proc.state(), onId (s)) > 0.5f ? 1 : 0);
        if (kindOf (s) == 4)
            h = h * 3 + (int) getParam (proc.state(), onId (s).replace ("On", "Mode"));
        h = h * 31 + delay.sourceName (s).hashCode();
    }
    for (int k = 0; k < mod::slotCount; ++k)
        h = h * 31 + delay.slotSource (k) * 977 + delay.slotTargetId (k).hashCode();
    return h;
}

void DelayModPanel::refresh()
{
    if (selected > 0 && (getParam (proc.state(), onId (selected)) < 0.5f || (xyOnly && kindOf (selected) != 4)))
        selected = 0;
    if (selected == 0)
        for (int s = 1; s <= mod::outputs && selected == 0; ++s)
            if (getParam (proc.state(), onId (s)) > 0.5f && (! xyOnly || kindOf (s) == 4))
                selected = kindOf (s) == 4 ? 1 + mod::firstXy + 2 * ((s - 1 - mod::firstXy) / 2) : s;
    lastSignature = signature();
    rebuildSources();
    rebuildEditor();
    resized();
    repaint();
}

void DelayModPanel::select (int source)
{
    if (kindOf (source) == 4)
        source = 1 + mod::firstXy + 2 * ((source - 1 - mod::firstXy) / 2);
    if (source == selected)
        return;
    selected = source;
    // Keep the row under the mouse alive for the rest of its drag.
    for (auto& c : sourceRows)
    {
        auto& row = static_cast<SourceRow&> (*c);
        row.selected = row.sourceId() == source;
    }
    rebuildEditor();
    resized();
    repaint();
}

void DelayModPanel::timerCallback()
{
    if (signature() != lastSignature)   // also while hidden, so the panel is right when it shows
        refresh();
    if (! isShowing())
        return;
    for (auto& r : sourceRows)
        r->repaint();
    if (auto* x = dynamic_cast<XlfoEditor*> (editor.get()))
        x->tick();
    else if (auto* e = dynamic_cast<EgEditor*> (editor.get()))
        e->tick();
    else if (auto* s = dynamic_cast<SimpleEditor*> (editor.get()))
        s->tick();
    else if (auto* xy = dynamic_cast<XyEditor*> (editor.get()))
        xy->tick();
}

void DelayModPanel::rebuildSources()
{
    sourceRows.clear();
    for (int s = 1; s <= mod::outputs; ++s)
    {
        const int kind = kindOf (s);
        if (kind == 4 && (s - 1 - mod::firstXy) % 2 == 1)
            continue;   // one row per pad
        if (getParam (proc.state(), onId (s)) < 0.5f || (xyOnly && kind != 4))
            continue;
        const bool slider = kind == 4 && getParam (proc.state(), onId (s).replace ("On", "Mode")) > 0.5f;
        auto row = std::make_unique<SourceRow> (delay, s, kind == 4, slider, [this] (int src) { select (src); },
                                                [this] (int src)
                                                {
                                                    juce::PopupMenu m;
                                                    m.addItem (1, "Rename...");
                                                    m.addItem (2, "Reset to defaults");
                                                    m.addItem (3, "Remove (and its slots)");
                                                    m.showMenuAsync (juce::PopupMenu::Options().withMousePosition(),
                                                                     [safe = juce::Component::SafePointer<DelayModPanel> (this), src] (int id)
                                                                     {
                                                                         if (safe == nullptr || id == 0)
                                                                             return;
                                                                         auto& panel = *safe;
                                                                         const auto prefix = panel.onId (src).dropLastCharacters (2);
                                                                         if (id == 1)
                                                                         {
                                                                             auto* w = new juce::AlertWindow ("Rename", "A name for this source:", juce::MessageBoxIconType::NoIcon);
                                                                             w->addTextEditor ("name", panel.delay.sourceName (src));
                                                                             w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
                                                                             w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
                                                                             w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w, src] (int r)
                                                                                                 {
                                                                                                     if (r == 1 && safe != nullptr)
                                                                                                     {
                                                                                                         safe->delay.setSourceName (src, w->getTextEditorContents ("name"));
                                                                                                         if (safe->kindOf (src) == 4)
                                                                                                             safe->delay.setSourceName (src + 1, w->getTextEditorContents ("name"));
                                                                                                         safe->proc.history().snapshot();
                                                                                                     }
                                                                                                 }),
                                                                                                 true);
                                                                             return;
                                                                         }
                                                                         // every parameter of the source back to its default
                                                                         for (auto* p : panel.proc.getParameters())
                                                                             if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p))
                                                                                 if (ranged->getParameterID().startsWith (prefix) && ! ranged->getParameterID().endsWith ("On"))
                                                                                     setParam (panel.proc.state(), ranged->getParameterID(), ranged->convertFrom0to1 (ranged->getDefaultValue()));
                                                                         if (panel.kindOf (src) == 0)
                                                                             for (int k = 0; k < mod::maxSteps; ++k)
                                                                                 panel.delay.setStep (src - 1, k, mod::Xlfo().step[(size_t) k]);
                                                                         if (id == 3)
                                                                         {
                                                                             setParam (panel.proc.state(), panel.onId (src), 0.0f);
                                                                             for (int k = 0; k < mod::slotCount; ++k)
                                                                             {
                                                                                 const int s2 = panel.delay.slotSource (k);
                                                                                 if (s2 == src || (panel.kindOf (src) == 4 && s2 == src + 1))
                                                                                     panel.delay.setSlotRouting (k, 0, {});
                                                                             }
                                                                         }
                                                                         panel.proc.history().snapshot();
                                                                     });
                                                });
        row->selected = s == selected;
        sourceList.addAndMakeVisible (*row);
        sourceRows.push_back (std::move (row));
    }
}

void DelayModPanel::rebuildEditor()
{
    editor.reset();
    if (selected > 0)
    {
        const int i = selected - 1;
        switch (kindOf (selected))
        {
            case 0: editor = std::make_unique<XlfoEditor> (proc, i); break;
            case 1: editor = std::make_unique<EgEditor> (proc, i - mod::firstEg); break;
            case 2: editor = std::make_unique<SimpleEditor> (proc, 2, i - mod::firstEf); break;
            case 3: editor = std::make_unique<SimpleEditor> (proc, 3, i - mod::firstMidi); break;
            default: editor = std::make_unique<XyEditor> (proc, (i - mod::firstXy) / 2); break;
        }
        addAndMakeVisible (*editor);
    }
}

void DelayModPanel::rebuildSlots()
{
    slotRows.clear();
    shownSlots.clear();
    const bool all = allSlots.getToggleState();
    for (int k = 0; k < mod::slotCount; ++k)
    {
        const int s = delay.slotSource (k);
        if (s <= 0 || delay.slotTargetId (k).isEmpty())
            continue;
        const bool mine = s == selected || (kindOf (selected) == 4 && s == selected + 1);
        if (! all && ! mine)
            continue;
        shownSlots.push_back (k);
        auto row = std::make_unique<SlotRow> (proc, k, all || kindOf (selected) == 4);
        slotList.addAndMakeVisible (*row);
        slotRows.push_back (std::move (row));
    }
    auto name = delay.sourceName (selected);
    if (selected > 0 && kindOf (selected) == 4)
        name = name.upToLastOccurrenceOf (" ", false, false);   // the pad, not its X
    slotTitle.setText (selected > 0 ? (all ? "All slots" : "Slots of " + name) : "Add a source with +", juce::dontSendNotification);
    slotList.setSize (juce::jmax (100, slotView.getWidth() - 10), (int) slotRows.size() * 28);
    for (size_t i = 0; i < slotRows.size(); ++i)
        slotRows[i]->setBounds (0, (int) i * 28, slotList.getWidth(), 28);
}

void DelayModPanel::showAddMenu()
{
    juce::PopupMenu menu;
    auto item = [&] (int source, const juce::String& name)
    {
        menu.addItem (source, name, getParam (proc.state(), onId (source)) < 0.5f);
    };
    for (int i = 0; i < mod::xlfos; ++i)
        item (1 + i, "XLFO " + juce::String (i + 1) + " (LFO and step sequencer)");
    menu.addSeparator();
    for (int i = 0; i < mod::egs; ++i)
        item (1 + mod::firstEg + i, "Envelope generator " + juce::String (i + 1));
    for (int i = 0; i < mod::efs; ++i)
        item (1 + mod::firstEf + i, "Envelope follower " + juce::String (i + 1));
    for (int i = 0; i < mod::midis; ++i)
        item (1 + mod::firstMidi + i, "MIDI source " + juce::String (i + 1));
    menu.addSeparator();
    for (int i = 0; i < mod::xys; ++i)
    {
        item (1 + mod::firstXy + 2 * i, "XY pad " + juce::String (i + 1));
        menu.addItem (1000 + i, "Slider " + juce::String (i + 1), getParam (proc.state(), sid ("dlXy", i, "On")) < 0.5f);
    }
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&addButton),
                        [safe = juce::Component::SafePointer<DelayModPanel> (this)] (int id)
                        {
                            if (safe == nullptr || id == 0)
                                return;
                            int source = id;
                            if (id >= 1000)
                            {
                                source = 1 + mod::firstXy + 2 * (id - 1000);
                                setParam (safe->proc.state(), sid ("dlXy", id - 1000, "Mode"), 1.0f);
                            }
                            else if (safe->kindOf (source) == 4)
                                setParam (safe->proc.state(), sid ("dlXy", (source - 1 - mod::firstXy) / 2, "Mode"), 0.0f);
                            setParam (safe->proc.state(), safe->onId (source), 1.0f);
                            if (safe->kindOf (source) != 4)
                            {
                                safe->xyOnly = false;
                                safe->xyOnlyButton.setToggleState (false, juce::dontSendNotification);
                            }
                            safe->selected = source;
                            safe->refresh();
                            for (auto& c : safe->sourceRows)
                                if (static_cast<SourceRow&> (*c).selected)
                                    safe->sourceView.setViewPosition (0, c->getY());
                        });
}

void DelayModPanel::paint (juce::Graphics& g)
{
    g.setColour (theme::panel);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 8.0f);
    g.setColour (theme::outline);
    g.drawVerticalLine (170, 6.0f, (float) getHeight() - 6.0f);
    g.drawVerticalLine (getWidth() - 340, 6.0f, (float) getHeight() - 6.0f);
    if (sourceRows.empty())
    {
        g.setColour (theme::textDim);
        g.setFont (juce::FontOptions (12.0f));
        g.drawFittedText ("No sources yet.\nClick + to add an LFO, an envelope, MIDI or an XY pad, then drag its dot onto a control.",
                          juce::Rectangle<int> (180, 10, getWidth() - 530, getHeight() - 20), juce::Justification::centred, 4);
    }
}

void DelayModPanel::resized()
{
    auto r = getLocalBounds().reduced (8, 6);
    auto left = r.removeFromLeft (156);
    auto head = left.removeFromTop (24);
    title.setBounds (head.removeFromLeft (78));
    addButton.setBounds (head.removeFromRight (26));
    head.removeFromRight (4);
    xyOnlyButton.setBounds (head.removeFromRight (48).reduced (0, 1));
    left.removeFromTop (4);
    sourceView.setBounds (left);
    constexpr int rowHeight = 30;
    const int listHeight = rowHeight * (int) sourceRows.size();
    sourceList.setSize (left.getWidth() - (listHeight > left.getHeight() ? sourceView.getScrollBarThickness() : 0), listHeight);
    auto rows = sourceList.getLocalBounds();
    for (auto& row : sourceRows)
        row->setBounds (rows.removeFromTop (rowHeight));

    r.removeFromLeft (14);
    auto right = r.removeFromRight (326);
    r.removeFromRight (12);
    if (editor != nullptr)
        editor->setBounds (r);

    auto top = right.removeFromTop (24);
    addSlot.setBounds (top.removeFromRight (60).reduced (0, 1));
    top.removeFromRight (4);
    allSlots.setBounds (top.removeFromRight (70).reduced (0, 1));
    slotTitle.setBounds (top);
    right.removeFromTop (4);
    slotView.setBounds (right);
    rebuildSlots();
}
