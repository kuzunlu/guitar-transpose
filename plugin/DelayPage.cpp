#include "DelayPage.h"

#include "Theme.h"

using namespace gt;

namespace
{
constexpr int rowHeight = 25;

juce::String sid (const char* prefix, int i, const char* field)
{
    return juce::String (prefix) + juce::String (i + 1) + field;
}
} // namespace

juce::Component* DelayPage::Cell::control() const
{
    if (slider != nullptr)
        return slider.get();
    if (combo != nullptr)
        return combo.get();
    return toggle.get();
}

DelayPage::DelayPage (TransposeProcessor& p)
    : proc (p), delay (p.delaySection()), echoView (p), filterView (p), modPanel (p), meter (p, TransposeProcessor::levelDelay)
{
    auto& state = proc.state();
    sectionPresets.setTooltip ("Delay presets\nSave or load only the Delay's settings (with its modulation); the other sections stay.");
    sectionPresets.onClick = [this] { gt::showSectionPresetMenu (proc, sectionPresets, "Delay"); };
    addAndMakeVisible (sectionPresets);
    addAndMakeVisible (meter);

    // ---- header
    addHeaderToggle (delayOn, "delayOn", "Delay on/off\nThe delay comes after the Doubler (before or after the Reverb: see the order on the "
                                          "right). When it is off it uses no CPU; switched on again it starts empty.");
    addHeaderToggle (freeze, "dlFreeze", "Freeze\nLets no new sound in and repeats what is in the delay forever. Click and hold: frozen "
                                         "only while you hold the mouse.");
    freeze.setTriggeredOnMouseDown (true);
    freeze.addMouseListener (this, false);
    addHeaderToggle (reverse, "dlReverse", "Reverse\nEvery echo plays backwards.");
    addHeaderToggle (lockMix, "dlLockMix", "Lock Mix\nKeeps the Mix where it is when you load a preset. New instances start with the setting "
                                           "you chose last.");
    lockMix.onClick = [this] { proc.presets().setDelayLockMixDefault (lockMix.getToggleState()); };

    mode.addItemList (state.getParameter ("dlMode")->getAllValueStrings(), 1);
    mode.setTooltip ("Mode\nSingle: one echo time (L/R offset for width). Dual: its own time on each side. Ping-Pong: the echoes "
                     "bounce between the sides (ping time, then pong time). Rhythm: a pattern of taps (edit it in the view: Taps).");
    modeAttachment = std::make_unique<ComboAttachment> (state, "dlMode", mode);
    addAndMakeVisible (mode);

    for (int i = 0; i < tp::DelayEngine::styleCount; ++i)
        style.addItem (tp::DelayEngine::style (i).name, i + 1);
    style.setTooltip ("Style\nThe sound of the echoes: tapes, analog pedals, digital units, choruses, radios, distortion, diffusion. "
                      "A style sets the Style and Tone tabs; change them to make your own.");
    style.onChange = [this] { applyStyle (style.getSelectedId() - 1); };
    styleAttachment = std::make_unique<juce::ParameterAttachment> (*state.getParameter ("dlStyle"),
                                                                   [this] (float v) { style.setSelectedId ((int) v + 1, juce::dontSendNotification); });
    styleAttachment->sendInitialUpdate();
    addAndMakeVisible (style);

    tapButton.setTooltip ("Tap tempo\nClick a few times in time: the delay time follows (when it is not synced).");
    tapButton.onClick = [this] { tapTempo(); };
    addAndMakeVisible (tapButton);

    order.addItemList (state.getParameter ("fxOrder")->getAllValueStrings(), 1);
    order.setTooltip ("Order\nDelay, then Reverb: the echoes go into the room. Reverb, then Delay: the room is repeated.");
    orderAttachment = std::make_unique<ComboAttachment> (state, "fxOrder", order);
    addAndMakeVisible (order);

    analyzer.addItemList ({ "Analyzer: Post", "Analyzer: Pre+Post", "Analyzer: Off" }, 1);
    analyzer.setTooltip ("Analyzer\nPost: the spectrum of the sound coming out. Pre+Post: also the sound going in (dim). Off: no spectrum.");
    analyzerAttachment = std::make_unique<juce::ParameterAttachment> (*state.getParameter ("dlAnalyzer"),
                                                                      [this] (float v)
                                                                      {
                                                                          analyzer.setSelectedId ((int) v + 1, juce::dontSendNotification);
                                                                          filterView.setAnalyzer ((int) v);
                                                                      });
    analyzer.onChange = [this] { analyzerAttachment->setValueAsCompleteGesture ((float) (analyzer.getSelectedId() - 1)); };
    analyzerAttachment->sendInitialUpdate();
    addAndMakeVisible (analyzer);

    viewOn.setTooltip ("View on/off\nThe echo and filter views. Off: nothing is drawn or measured, so they use no CPU.");
    viewAttachment = std::make_unique<juce::ParameterAttachment> (*state.getParameter ("dlView"),
                                                                  [this] (float v)
                                                                  {
                                                                      viewOn.setToggleState (v > 0.5f, juce::dontSendNotification);
                                                                      echoView.setViewOn (v > 0.5f);
                                                                      filterView.setViewOn (v > 0.5f);
                                                                  });
    viewOn.onClick = [this] { viewAttachment->setValueAsCompleteGesture (viewOn.getToggleState() ? 1.0f : 0.0f); };
    viewAttachment->sendInitialUpdate();
    addAndMakeVisible (viewOn);

    addAndMakeVisible (echoView);
    addAndMakeVisible (filterView);
    tapsMode.setClickingTogglesState (true);
    tapsMode.setTooltip ("Taps\nShows the taps instead of the echoes: edit the pattern of extra echoes inside one delay time.");
    tapsMode.onClick = [this] { echoView.setTapMode (tapsMode.getToggleState()); patterns.setVisible (tapsMode.getToggleState()); };
    addAndMakeVisible (tapsMode);
    patterns.setTooltip ("Patterns\nReady patterns, random, space evenly, ramps, pan shapes, repeats, and pattern files.");
    patterns.onClick = [this] { echoView.showPatternMenu(); };
    addChildComponent (patterns);

    // ---- the controls, on six small tabs
    addTab ("Time", "Time and feedback");
    addSlider ("dlTime", "Time", "Delay time\n1 ms ... 4 s. Short times give flanging (0-10 ms), chorus and doubling (10-50 ms) and "
                                 "slapback (100-200 ms). In Dual and Ping-Pong mode: the left line / the ping.");
    addCombo ("dlSync", "Sync", "Sync\nLocks the time to the song tempo: a note value. Off: the Time in ms.");
    addCombo ("dlNote", "Note", "Note\nStraight, dotted (1.5 x) or triplet (2/3) note values.");
    addSlider ("dlSyncOffset", "Offset", "Sync offset\nStretches the synced time, 50 ... 200 %. Echoes ahead of or behind the beat.");
    addToggle ("dlLink", "Link times", "Link times\nThe second time follows the first.");
    nextColumn();
    addSlider ("dlTime2", "Time 2", "Second time\nDual: the right line. Ping-Pong: the pong (it comes after the ping).");
    addCombo ("dlSync2", "Sync 2", "Second sync\nThe second time locked to the tempo.");
    addCombo ("dlNote2", "Note 2", "Second note\nStraight, dotted or triplet.");
    addSlider ("dlLROffset", "L/R offset", "L/R offset\nSingle and Rhythm: the right side later (or the left, negative), up to 50 ms. "
                                           "Small values widen the echo; large ones loosen it.");
    addToggle ("dlStartRight", "Ping starts right", "Ping-Pong start\nThe first echo on the right instead of the left.");
    nextColumn();
    addSlider ("dlFeedback", "Feedback", "Feedback\nHow many repeats: 0 ... 200 %. Above 100 % the repeats grow into the limiter (self-oscillation).");
    addSlider ("dlCross", "Cross", "Cross feedback\n0 %: each side repeats itself. 50 %: both sides equally. 100 %: each side feeds the other.");
    addSlider ("dlFbBalance", "FB balance", "Feedback balance\nMore repeats on the left (negative) or the right side.");
    addToggle ("dlInvertL", "Invert left", "Invert left\nFlips the polarity of the left feedback (hollow, phasey repeats).");
    addToggle ("dlInvertR", "Invert right", "Invert right\nFlips the polarity of the right feedback.");
    nextColumn();
    addSlider ("dlGroove", "Groove", "Groove\nEvery other repeat earlier (shuffle, left) or later (swing, right), up to a triplet feel.");
    addSlider ("dlFeel", "Feel", "Feel\nAll echoes ahead of the beat (rushing, left) or behind it (dragging, right), up to 50 ms.");
    addSlider ("dlAccent", "Accent", "Accent\nRepeats alternate loud and soft: right = the 1st, 3rd ... are louder; left = the 2nd, 4th ...");
    addToggle ("dlPrime", "Prime numbers", "Prime numbers\nNudges every time a little so the repeats never ring at one pitch. Good for "
                                          "short times, chorus, flanging and reverb-like sounds.");
    addCombo ("dlChannels", "Channels", "Channels\nLeft/Right, or Mid/Side: the middle goes through the first line and the sides through the second.");
    nextColumn();
    addCombo ("dlTimeChange", "Time change", "Time change\nTape: moving the time bends the pitch, like a tape echo. Fade: a short crossfade, no bend.");
    addSlider ("dlGlide", "Glide", "Glide\nTape: about how long a time change takes (slow = a long pitch swoop).");

    addTab ("Taps", "The taps and the Rhythm pattern");
    addCombo ("dlLength", "Length", "Pattern length\nRhythm mode, synced: the pattern is 1 ... 8 beats long (the Note sets dotted or triplet).");
    addCombo ("dlGrid", "Grid", "Grid\nThe grid taps snap to in the tap view (synced). Shift while dragging: no snapping.");
    addToggle ("dlMainOn", "Main tap", "Main tap\nThe line's own echo (the bar at 100 % in the tap view).");
    addSlider ("dlMainLevel", "Main level", "Main tap level");
    addSlider ("dlMainPan", "Main pan", "Main tap pan\nMoves the main echo to one side.");
    nextColumn();
    addCombo ("dlShape", "Shape", "Shape\nA level curve over the taps: decay, rise, swell, dip, or a cluster of peaks.");
    addSlider ("dlShapeAmount", "Shape amt", "Shape amount\nHow much of the shape is applied.");
    addSlider ("dlWarp", "Warp", "Warp\nBunches the taps towards the start (left) or the end (right) of the pattern.");

    addTab ("Style", "The Style editor");
    addCombo ("dlSatType", "Saturation", "Saturation type\nClean, Tape, Warm (tube), Pump, Dirt, and four limiters (Hard, Soft, Warm, Bright).");
    addSlider ("dlLoopSat", "Loop sat", "Loop saturation\nOn every repeat: the repeats get warmer and more compressed as they go round.");
    addSlider ("dlOutSat", "Output sat", "Output saturation\nOnce, on the echoes coming out.");
    addSlider ("dlDrive", "Drive", "Drive\nHow hard the echoes hit the saturation (the level stays).");
    addSlider ("dlNoise", "Noise", "Noise\nHiss on every repeat, like tape or an old analog delay.");
    nextColumn();
    addCombo ("dlOversampling", "Oversampling", "Oversampling\nRuns the saturation 2, 4 or 8 times faster, so hard drive does not "
                                                "fold harsh, out-of-tune overtones back down (aliasing). More costs more CPU. "
                                                "Each step adds a fraction of a millisecond the delay makes up for itself.");
    nextColumn();
    addSlider ("dlLowCut", "Low cut", "Low cut\nTakes lows off every repeat: the repeats get thinner as they go.");
    addSlider ("dlHighCut", "High cut", "High cut\nTakes highs off every repeat: the repeats get darker, like analog and tape echoes.");
    addSlider ("dlFlutter", "Flutter", "Flutter\nFast, small, random pitch movement (tape flutter).");
    addSlider ("dlDiffusion", "Diffusion", "Diffusion\nBlurs the echoes: short times become a room, long ones a plate or hall. Too much rings metallic.");
    addSlider ("dlDiffSize", "Diff. size", "Diffusion size\nSmall: subtle, even phasing. Large: more like a reverb.");
    nextColumn();
    addSlider ("dlWobble", "Wobble", "Wobble\nSlow pitch movement, like the wow of a tape machine. A lot of it mangles the sound.");
    addSlider ("dlWobbleRate", "Wobble rate", "Wobble rate\nHow fast it moves.");
    addCombo ("dlWobbleShape", "Wobble shape", "Wobble shape\nTriangle, sine, square, random walk (smooth) or random steps.");
    addSlider ("dlWobbleSpread", "Spread", "Wobble spread\nLeft: every line wobbles at its own rate. Right: the same rate, out of phase "
                                         "(at 100 % the right side goes down while the left goes up): chorus.");
    nextColumn();
    addToggle ("dlWobbleLoop", "Wobble repeats", "Wobble on the feedback\nThe first echo and every repeat wobble (it builds up).");
    addToggle ("dlWobbleOut", "Wobble output", "Wobble on the output\nThe echoes coming out wobble once (vibrato, chorus).");
    addToggle ("dlDiffPost", "Diffusion after", "Diffusion after\nOn: every echo is blurred the same. Off: in the loop, every repeat more.");

    addTab ("Tone", "The tone EQ of the repeats");
    addSlider ("dlLowFreq", "Low freq", "Low shelf frequency");
    addSlider ("dlLowGain", "Low gain", "Low gain\nThe lows of the first echo.");
    addSlider ("dlLowDecay", "Low decay", "Low decay\nChanges the lows again on every repeat: negative = thinner and thinner, positive = fuller.");
    nextColumn();
    addSlider ("dlMidFreq", "Mid freq", "Mid frequency");
    addSlider ("dlMidGain", "Mid gain", "Mid gain\nThe mids of the first echo.");
    addSlider ("dlMidDecay", "Mid decay", "Mid decay\nChanges the mids again on every repeat.");
    addSlider ("dlMidQ", "Mid Q", "Mid width (Q)");
    nextColumn();
    addSlider ("dlHighFreq", "High freq", "High shelf frequency");
    addSlider ("dlHighGain", "High gain", "High gain\nThe highs of the first echo.");
    addSlider ("dlHighDecay", "High decay", "High decay\nChanges the highs again on every repeat: negative = darker and darker, positive = brighter.");

    addTab ("Effects", "Lo-fi, dynamics, pitch, ducking and the filter options");
    addSlider ("dlLofi", "Lo-Fi", "Lo-Fi\nLower sample rate and fewer bits on every repeat: from a little grit to total destruction.");
    addSlider ("dlDynamics", "Dynamics", "Dynamics\nRight: compresses the echoes (to heavy pumping). Left: a gate/expander that cuts the quiet tails.");
    addSlider ("dlDucking", "Ducking", "Ducking\nThe echoes get quieter while you play and come up in the gaps. Up to 24 dB.");
    addSlider ("dlDuckRelease", "Duck release", "Duck release\nHow fast the echoes come back after you stop.");
    nextColumn();
    addSlider ("dlPitch", "Pitch", "Pitch\nShifts the echoes up to an octave down or up. In the loop every repeat climbs again. Times are "
                                   "at least 45 ms while it is on.");
    addToggle ("dlPitchMirror", "Mirror right", "Pitch mirror\nThe right side shifts the other way (a small shift gives a wide chorus).");
    addToggle ("dlPitchPost", "Pitch after", "Pitch after\nOn: once on the echoes coming out. Off: in the loop, again on every repeat.");
    nextColumn();
    addCombo ("dlRouting", "Filter routing", "Filter routing\nSerial: one after the other. Parallel: side by side, mixed. Per channel: "
                                             "filters 1, 3, 5 on the left line, 2, 4, 6 on the right.");
    addToggle ("dlFiltersPost", "Filters after", "Filters after\nOn: once on the echoes coming out. Off: in the loop, again on every repeat.");
    addToggle ("dlAutoMute", "Auto mute", "Auto mute self-oscillation\nResonant filters calm down after a second of silence at the input.");

    addTab ("Output", "Mix, levels, width and balance");
    addSlider ("dlMix", "Mix", "Mix\nUp to 50 % the guitar stays full and the echoes come up; above it the guitar gets quieter. 100 % on a send track.");
    addSlider ("dlWet", "Wet level", "Wet level\nThe level of the echoes.");
    addSlider ("dlWidth", "Width", "Width\n0 %: mono echoes. 100 %: normal. Above 100 %: extra wide.");
    addSlider ("dlBalance", "Balance", "Balance\nThe echoes louder on the left or the right.");
    nextColumn();
    auto& input = addSlider ("dlInput", "Input", "Input level\nThe level going into the delay section.");
    addSlider ("dlInputPan", "Input pan", "Input pan\nLeft/right balance going in.");
    auto& output = addSlider ("dlOutput", "Output", "Output level\nThe level coming out of the delay section.");
    addSlider ("dlOutputPan", "Output pan", "Output pan\nLeft/right balance coming out.");
    nextColumn();
    addToggle ("dlTrails", "Trails", "Trails\nWhen the delay is switched off (or the plugin bypassed), the echoes ring out instead of "
                                     "stopping. It uses CPU until they are silent.");
    juce::ignoreUnused (input, output);

    addAndMakeVisible (modPanel);
    addAndMakeVisible (overlay);
    showTab (0);
    startTimerHz (30);
}

DelayPage::~DelayPage() = default;

juce::ToggleButton& DelayPage::addHeaderToggle (juce::ToggleButton& b, const juce::String& id, const juce::String& tip)
{
    b.setTooltip (tip);
    buttonAttachments.push_back (std::make_unique<ButtonAttachment> (proc.state(), id, b));
    addAndMakeVisible (b);
    return b;
}

DelayPage::Cell& DelayPage::add (const juce::String& id, const juce::String& name, const juce::String& tip)
{
    if (buildRow >= rowsPerColumn)
        nextColumn();
    auto& c = *cells.emplace_back (std::make_unique<Cell>());
    c.id = id;
    c.tab = buildTab;
    c.column = buildColumn;
    c.row = buildRow++;
    c.target = delay.targetIndex (id);
    c.label.setText (name, juce::dontSendNotification);
    c.label.setColour (juce::Label::textColourId, theme::textDim);
    c.label.setTooltip (tip + (c.target >= 0 ? "\n\nModulation: drag a source onto it. Click the name: its slots. Right-click the name: add or remove." : ""));
    c.label.addMouseListener (this, false);
    addAndMakeVisible (c.label);
    return c;
}

DelayPage::Cell& DelayPage::addSlider (const juce::String& id, const juce::String& name, const juce::String& tip)
{
    auto& c = add (id, name, tip);
    c.slider = std::make_unique<FineSlider> (juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight);
    c.slider->setTextBoxStyle (juce::Slider::TextBoxRight, false, 58, 20);
    c.slider->setTooltip (tip);
    c.sliderAttachment = std::make_unique<SliderAttachment> (proc.state(), id, *c.slider);
    c.slider->setParameter (*proc.state().getParameter (id));
    addAndMakeVisible (*c.slider);
    return c;
}

DelayPage::Cell& DelayPage::addCombo (const juce::String& id, const juce::String& name, const juce::String& tip)
{
    auto& c = add (id, name, tip);
    c.combo = std::make_unique<juce::ComboBox>();
    c.combo->addItemList (proc.state().getParameter (id)->getAllValueStrings(), 1);
    c.combo->setTooltip (tip);
    c.comboAttachment = std::make_unique<ComboAttachment> (proc.state(), id, *c.combo);
    addAndMakeVisible (*c.combo);
    return c;
}

DelayPage::Cell& DelayPage::addToggle (const juce::String& id, const juce::String& name, const juce::String& tip)
{
    auto& c = add (id, {}, tip);
    c.toggle = std::make_unique<juce::ToggleButton> (name);
    c.toggle->setTooltip (tip);
    c.buttonAttachment = std::make_unique<ButtonAttachment> (proc.state(), id, *c.toggle);
    addAndMakeVisible (*c.toggle);
    return c;
}

void DelayPage::nextColumn()
{
    ++buildColumn;
    buildRow = 0;
}

void DelayPage::addTab (const juce::String& name, const juce::String& tip)
{
    buildTab = (int) tabButtons.size();
    buildColumn = buildRow = 0;
    auto& b = *tabButtons.emplace_back (std::make_unique<juce::TextButton> (name));
    b.setTooltip (tip);
    b.setClickingTogglesState (true);
    b.setRadioGroupId (18);
    const int index = buildTab;
    b.onClick = [this, index] { showTab (index); };
    addAndMakeVisible (b);
}

void DelayPage::showTab (int tab)
{
    currentTab = tab;
    for (size_t i = 0; i < tabButtons.size(); ++i)
    {
        auto& b = *tabButtons[i];
        b.setToggleState ((int) i == tab, juce::dontSendNotification);
        b.setColour (juce::TextButton::buttonColourId, theme::panelLight);
        b.setColour (juce::TextButton::buttonOnColourId, theme::accent.withAlpha (0.85f));
        b.setColour (juce::TextButton::textColourOnId, theme::onAccent);
        b.setColour (juce::TextButton::textColourOffId, theme::text);
    }
    for (auto& c : cells)
    {
        c->label.setVisible (c->tab == tab);
        c->control()->setVisible (c->tab == tab);
    }
    overlay.repaint();
}

// ---------------------------------------------------------------- live state

void DelayPage::timerCallback()
{
    updateEnabled();
    if (isShowing())
        overlay.repaint();
}

// Controls that do nothing in the current mode are dimmed.
void DelayPage::updateEnabled()
{
    auto get = [this] (const char* id) { return (int) proc.state().getRawParameterValue (id)->load(); };
    const int m = get ("dlMode"), sync = get ("dlSync"), sync2 = get ("dlSync2"), link = get ("dlLink"), timeChange = get ("dlTimeChange");
    const int signature = m * 1000 + (sync > 0 ? 100 : 0) + (sync2 > 0 ? 10 : 0) + link * 2 + timeChange;
    if (signature == enabledSignature)
        return;
    enabledSignature = signature;
    const bool two = (m == tp::DelayParams::dual || m == tp::DelayParams::pingPong) && link == 0;
    const bool rhythm = m == tp::DelayParams::rhythm;
    for (auto& c : cells)
    {
        bool on = true;
        if (c->id == "dlTime")
            on = sync == 0 || rhythm;
        else if (c->id == "dlTime2")
            on = two && sync2 == 0;
        else if (c->id == "dlSync2" || c->id == "dlNote2")
            on = two;
        else if (c->id == "dlSyncOffset")
            on = sync > 0 || (two && sync2 > 0);
        else if (c->id == "dlLROffset")
            on = m == tp::DelayParams::single || rhythm;
        else if (c->id == "dlStartRight")
            on = m == tp::DelayParams::pingPong;
        else if (c->id == "dlLink")
            on = m == tp::DelayParams::dual || m == tp::DelayParams::pingPong;
        else if (c->id == "dlLength")
            on = rhythm && sync > 0;
        else if (c->id == "dlGlide")
            on = timeChange == 0;
        c->control()->setEnabled (on);
        c->label.setAlpha (on ? 1.0f : 0.45f);
    }
}

std::vector<int> DelayPage::slotsOf (const juce::String& id)
{
    std::vector<int> list;
    for (int k = 0; k < tp::mod::slotCount; ++k)
        if (delay.slotSource (k) > 0 && delay.slotTargetId (k) == id)
            list.push_back (k);
    return list;
}

void DelayPage::Overlay::paint (juce::Graphics& g)
{
    auto& d = page.delay;
    for (auto& c : page.cells)
    {
        if (c->tab != page.currentTab || c->target < 0)
            continue;
        auto* control = c->control();
        const auto area = control->getBounds().getUnion (c->label.getBounds()).toFloat();
        if (page.dragActive)   // while a source is dragged, every control it can move lights up
        {
            g.setColour (theme::accent.withAlpha (c.get() == page.dragHover ? 0.9f : 0.25f));
            g.drawRoundedRectangle (area.reduced (1.0f), 4.0f, c.get() == page.dragHover ? 2.0f : 1.0f);
        }
        const auto slots = page.slotsOf (c->id);
        if (slots.empty())
            continue;
        // a dot per slot, in its source's colour, by the name
        float x = (float) c->label.getX() + 2.0f;
        for (int k : slots)
        {
            g.setColour (delayui::sourceColour (d.slotSource (k)));
            g.fillEllipse (x, (float) c->label.getBounds().getCentreY() - 3.0f, 6.0f, 6.0f);
            x += 7.0f;
        }
        // where modulation moves it right now
        if (c->slider != nullptr && d.modulated[(size_t) c->target].load())
        {
            auto* p = d.targets()[(size_t) c->target].parameter;
            const float pos = (float) c->slider->getPositionOfValue (p->convertFrom0to1 (d.modulatedValue[(size_t) c->target].load()));
            const float px = (float) c->slider->getX() + pos, cy = (float) c->slider->getBounds().getCentreY();
            g.setColour (theme::accent);
            g.fillRect (px - 1.0f, cy - 7.0f, 2.0f, 14.0f);
        }
    }
}

// ---------------------------------------------------------------- mouse

void DelayPage::mouseDown (const juce::MouseEvent& e)
{
    if (e.eventComponent == &freeze)
    {
        freezePressed = juce::Time::getMillisecondCounter();
        freezeWasOn = ! freeze.getToggleState();   // the button has already switched on mouse down
        return;
    }
    for (auto& c : cells)
        if (e.eventComponent == &c->label && c->target >= 0)
        {
            if (e.mods.isPopupMenu())
                return modulationMenu (*c);
            const auto slots = slotsOf (c->id);
            if (! slots.empty())
                juce::CallOutBox::launchAsynchronously (delayui::slotList (proc, slots), c->label.getScreenBounds(), nullptr);
            return;
        }
}

// A long press on Freeze (it switched on) freezes only while held.
void DelayPage::mouseUp (const juce::MouseEvent& e)
{
    if (e.eventComponent == &freeze && ! freezeWasOn && freeze.getToggleState() && juce::Time::getMillisecondCounter() - freezePressed > 400)
        freeze.setToggleState (false, juce::sendNotificationSync);
}

void DelayPage::modulationMenu (Cell& cell)
{
    juce::PopupMenu menu, sources;
    for (int s = 1; s <= tp::mod::outputs; ++s)
    {
        const int i = s - 1;
        juce::String on;
        if (i < tp::mod::firstEg)
            on = sid ("dlLfo", i, "On");
        else if (i < tp::mod::firstEf)
            on = sid ("dlEg", i - tp::mod::firstEg, "On");
        else if (i < tp::mod::firstMidi)
            on = sid ("dlEf", i - tp::mod::firstEf, "On");
        else if (i < tp::mod::firstXy)
            on = sid ("dlMidi", i - tp::mod::firstMidi, "On");
        else
            on = sid ("dlXy", (i - tp::mod::firstXy) / 2, "On");
        if (proc.state().getRawParameterValue (on)->load() > 0.5f)
            sources.addItem (s, delay.sourceName (s));
    }
    menu.addSubMenu ("Modulate with", sources, sources.getNumItems() > 0);
    if (sources.getNumItems() == 0)
        menu.addItem (-1, "(add a source with + in the modulation panel first)", false);
    const auto slots = slotsOf (cell.id);
    menu.addItem (1000, "Show its slots", ! slots.empty());
    menu.addItem (1001, "Remove its modulation", ! slots.empty());
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&cell.label),
                        [safe = juce::Component::SafePointer<DelayPage> (this), id = cell.id, &cell] (int r)
                        {
                            if (safe == nullptr || r <= 0)
                                return;
                            if (r == 1000)
                                juce::CallOutBox::launchAsynchronously (delayui::slotList (safe->proc, safe->slotsOf (id)), cell.label.getScreenBounds(), nullptr);
                            else if (r == 1001)
                            {
                                for (int k : safe->slotsOf (id))
                                    safe->delay.setSlotRouting (k, 0, {});
                                safe->proc.history().snapshot();
                            }
                            else
                                safe->addSlot (r, id);
                        });
}

void DelayPage::addSlot (int source, const juce::String& id)
{
    const int k = delay.freeSlot();
    if (k < 0)
        return;
    for (auto [field, value] : { std::pair<const char*, float> { "Amount", 50.0f }, { "On", 1.0f } })
    {
        auto* p = proc.state().getParameter (sid ("dlSlot", k, field));
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (value));
        p->endChangeGesture();
    }
    delay.setSlotRouting (k, source, id);
    proc.history().snapshot();
    modPanel.select (source);
    modPanel.refresh();
}

// A style sets the Style and Tone controls in one undo step.
void DelayPage::applyStyle (int index)
{
    if (index < 0)
        return;
    tp::DelayParams p;
    tp::DelayEngine::applyStyle (p, index);
    const std::pair<const char*, float> values[] = {
        { "dlSatType", (float) p.saturation }, { "dlLoopSat", 100.0f * p.loopSaturation }, { "dlOutSat", 100.0f * p.outSaturation },
        { "dlLowCut", p.lowCutHz }, { "dlHighCut", p.highCutHz }, { "dlLowFreq", p.toneLow.freq }, { "dlLowGain", p.toneLow.gainDb },
        { "dlLowDecay", p.toneLow.decayDb }, { "dlMidFreq", p.toneMid.freq }, { "dlMidGain", p.toneMid.gainDb },
        { "dlMidDecay", p.toneMid.decayDb }, { "dlMidQ", p.toneMid.q }, { "dlHighFreq", p.toneHigh.freq }, { "dlHighGain", p.toneHigh.gainDb },
        { "dlHighDecay", p.toneHigh.decayDb }, { "dlWobble", 100.0f * p.wobbleDepth }, { "dlWobbleRate", p.wobbleRateHz },
        { "dlWobbleShape", (float) p.wobbleShape }, { "dlWobbleSpread", 100.0f * p.wobbleSpread }, { "dlWobbleLoop", p.wobbleLoop ? 1.0f : 0.0f },
        { "dlWobbleOut", p.wobbleOut ? 1.0f : 0.0f }, { "dlFlutter", 100.0f * p.flutter }, { "dlDiffusion", 100.0f * p.diffusion },
        { "dlDiffSize", 100.0f * p.diffusionSize }, { "dlDiffPost", p.diffusionPost ? 1.0f : 0.0f }, { "dlNoise", 100.0f * p.noise },
        { "dlLofi", 100.0f * p.lofi }, { "dlStyle", (float) index },
    };
    for (const auto& [id, value] : values)
    {
        auto* param = proc.state().getParameter (id);
        param->beginChangeGesture();
        param->setValueNotifyingHost (param->convertTo0to1 (value));
        param->endChangeGesture();
    }
}

void DelayPage::tapTempo()
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (! taps.empty() && now - taps.back() > 2000.0)
        taps.clear();
    taps.push_back (now);
    if (taps.size() > 5)
        taps.erase (taps.begin());
    if (taps.size() < 2 || proc.state().getRawParameterValue ("dlSync")->load() > 0.5f)
        return;
    const double ms = (taps.back() - taps.front()) / (double) (taps.size() - 1);
    auto* p = proc.state().getParameter ("dlTime");
    p->beginChangeGesture();
    p->setValueNotifyingHost (p->convertTo0to1 ((float) juce::jlimit (1.0, 4000.0, ms)));
    p->endChangeGesture();
}

// ---------------------------------------------------------------- drag and drop of modulation sources

DelayPage::Cell* DelayPage::cellAt (juce::Point<int> pos)
{
    for (auto& c : cells)
        if (c->tab == currentTab && c->target >= 0 && c->control()->getBounds().getUnion (c->label.getBounds()).contains (pos))
            return c.get();
    return nullptr;
}

bool DelayPage::isInterestedInDragSource (const SourceDetails& details)
{
    return details.description.toString().startsWith ("dlsrc:");
}

void DelayPage::itemDragEnter (const SourceDetails&)
{
    dragActive = true;
    overlay.repaint();
}

void DelayPage::itemDragMove (const SourceDetails& details)
{
    // over a small tab: show it, so any control can be reached
    for (size_t i = 0; i < tabButtons.size(); ++i)
        if (tabButtons[i]->getBounds().contains (details.localPosition) && (int) i != currentTab)
            showTab ((int) i);
    dragHover = cellAt (details.localPosition);
    overlay.repaint();
}

void DelayPage::itemDragExit (const SourceDetails&)
{
    dragActive = false;
    dragHover = nullptr;
    overlay.repaint();
}

void DelayPage::itemDropped (const SourceDetails& details)
{
    dragActive = false;
    dragHover = nullptr;
    const int source = details.description.toString().fromFirstOccurrenceOf (":", false, false).getIntValue();
    if (auto* c = cellAt (details.localPosition); c != nullptr && source > 0)
        addSlot (source, c->id);
    overlay.repaint();
}

// ---------------------------------------------------------------- layout

void DelayPage::paint (juce::Graphics& g)
{
    g.setColour (theme::panel);
    g.fillRoundedRectangle (controlsArea.toFloat().expanded (6.0f, 4.0f), 8.0f);
}

void DelayPage::visibilityChanged()
{
    echoView.visibilityChanged();
    filterView.visibilityChanged();
    meter.visibilityChanged();
}

void DelayPage::resized()
{
    auto r = getLocalBounds().reduced (2, 0);
    header = r.removeFromTop (28);
    auto h = header;
    delayOn.setBounds (h.removeFromLeft (78));
    mode.setBounds (h.removeFromLeft (104).reduced (0, 2));
    h.removeFromLeft (6);
    style.setBounds (h.removeFromLeft (150).reduced (0, 2));
    h.removeFromLeft (10);
    freeze.setBounds (h.removeFromLeft (72));
    reverse.setBounds (h.removeFromLeft (80));
    lockMix.setBounds (h.removeFromLeft (88));
    tapButton.setBounds (h.removeFromLeft (46).reduced (0, 2));
    viewOn.setBounds (h.removeFromRight (62));
    analyzer.setBounds (h.removeFromRight (150).reduced (0, 2));
    h.removeFromRight (6);
    order.setBounds (h.removeFromRight (160).reduced (0, 2));

    r.removeFromTop (6);
    auto views = r.removeFromTop (186);
    auto echoArea = views.removeFromLeft (views.getWidth() / 2 - 3);
    views.removeFromLeft (6);
    echoView.setBounds (echoArea);
    filterView.setBounds (views);
    tapsMode.setBounds (echoArea.getX() + 22, echoArea.getY() + 4, 50, 20);
    patterns.setBounds (echoArea.getX() + 76, echoArea.getY() + 4, 66, 20);

    r.removeFromTop (8);
    auto tabRow = r.removeFromTop (24);
    for (auto& b : tabButtons)
        b->setBounds (tabRow.removeFromLeft (82).reduced (1, 0));
    meter.setBounds (tabRow.removeFromRight (130).reduced (0, 2));
    tabRow.removeFromRight (10);
    sectionPresets.setBounds (tabRow.removeFromRight (100));
    r.removeFromTop (6);
    controlsArea = r.removeFromTop (rowsPerColumn * rowHeight).reduced (6, 0);
    const int columnWidth = controlsArea.getWidth() / columns;
    for (auto& c : cells)
    {
        auto cell = juce::Rectangle<int> (controlsArea.getX() + c->column * columnWidth, controlsArea.getY() + c->row * rowHeight,
                                          columnWidth - 10, rowHeight);
        if (c->toggle != nullptr)
        {
            c->label.setBounds (cell.removeFromLeft (16));
            c->toggle->setBounds (cell);
            continue;
        }
        c->label.setBounds (cell.removeFromLeft (76));
        c->control()->setBounds (c->combo != nullptr ? cell.removeFromLeft (118).reduced (0, 2) : cell.reduced (0, 3));
    }
    r.removeFromTop (12);
    modPanel.setBounds (r);
    overlay.setBounds (getLocalBounds());
    overlay.toFront (false);
}
