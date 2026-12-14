#include "CompressorPage.h"

#include "KnobLayout.h"
#include "Theme.h"

using namespace gt;

namespace
{
constexpr int rowHeight = 34;
constexpr int tabCompression = 0, tabSideChain = 1, tabOutput = 2;
} // namespace

// ================================================================================================ Learn

CompressorLearnButton::CompressorLearnButton (TransposeProcessor& p) : juce::TextButton ("Learn"), proc (p), comp (p.compressorSection())
{
    setTooltip ("Learn\nPick how much the loudest notes should be turned down, then play for 10 seconds the way you will "
                "play the part. It sets Threshold so the loudest notes lose that much, and Gain so the level stays "
                "about the same (not while Auto gain is on). It sets them once, then never changes anything by itself. "
                "Click again to stop early.");
}

CompressorLearnButton::~CompressorLearnButton()
{
    comp.learning = false;
}

void CompressorLearnButton::clicked()
{
    if (comp.learning.load())
        return finish();
    juce::PopupMenu menu;
    menu.addSectionHeader ("Turn the loudest notes down by");
    menu.addItem (3, "3 dB (light)");
    menu.addItem (6, "6 dB (medium)");
    menu.addItem (10, "10 dB (heavy)");
    juce::Component::SafePointer<CompressorLearnButton> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this),
                        [safe] (int db)
                        {
                            if (safe != nullptr && db > 0)
                                safe->start (db);
                        });
}

void CompressorLearnButton::start (double reductionDb)
{
    reduction = reductionDb;
    comp.learning = false;
    drain();   // old levels out
    levels.clear();
    comp.learning = true;
    setButtonText ("0 %");
    startTimerHz (10);
}

void CompressorLearnButton::drain()
{
    const auto scope = comp.learnFifo.read (comp.learnFifo.getNumReady());
    for (int k = 0; k < scope.blockSize1; ++k)
        levels.push_back (comp.learnLevels[(size_t) (scope.startIndex1 + k)]);
    for (int k = 0; k < scope.blockSize2; ++k)
        levels.push_back (comp.learnLevels[(size_t) (scope.startIndex2 + k)]);
}

void CompressorLearnButton::timerCallback()
{
    drain();
    const auto wanted = (size_t) juce::roundToInt (CompressorSection::learnSeconds / CompressorSection::learnWindowSeconds);
    if (levels.size() >= wanted)
        return finish();
    setButtonText (juce::String ((int) (100 * levels.size() / wanted)) + " %");
}

void CompressorLearnButton::finish()
{
    stopTimer();
    comp.learning = false;
    drain();
    setButtonText ("Learn");
    const auto params = comp.currentParams();
    const auto r = CompressorSection::learn (params, levels, reduction);
    levels.clear();
    auto message = r.message;
    if (r.ok)
    {
        auto set = [this] (const char* id, float value)
        {
            auto* p = proc.state().getParameter (id);
            p->beginChangeGesture();
            p->setValueNotifyingHost (p->convertTo0to1 (value));
            p->endChangeGesture();
        };
        set ("cpThreshold", r.thresholdDb);
        if (params.autoGain == tp::CompressorParams::autoGainOff)
            set ("cpGain", r.gainDb);
        else
            message = "Threshold " + juce::String (r.thresholdDb, 1) + " dB. Gain left as it is, because Auto gain is on.";
    }
    lastMessage = message;
    if (tellUser)
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::NoIcon, "Compressor Learn", message);
}

// ================================================================================================ page

juce::Component* CompressorPage::Cell::control() const
{
    if (slider != nullptr)
        return slider.get();
    if (combo != nullptr)
        return combo.get();
    return toggle.get();
}

CompressorPage::CompressorPage (TransposeProcessor& p)
    : proc (p), display (p), eqView (p), meter (p, TransposeProcessor::levelCompressor)
{
    auto& state = proc.state();

    compOn.setTooltip ("Compressor on/off\nThe first section: it evens out the level before everything else. Off, it uses no "
                       "CPU and adds no delay.");
    onAttachment = std::make_unique<ButtonAttachment> (state, "compOn", compOn);
    addAndMakeVisible (compOn);

    headerCombo (style, styleAttachment, "cpStyle",
                 "Style\nHow the compressor reacts. Each one is a different kind of compressor:\n"
                 "Clean: clear and exact, very little colour. Versatile: punchy with slow attack, smooth with fast.\n"
                 "Smooth: gentle glue. Punch: the attack and release shapes of analog gear.\n"
                 "Upward: lifts quiet sounds instead of turning loud ones down. Multiband Max: three bands (lows, mids, highs).\n"
                 "Tube Opto, Vari-Mu, Classic, Opto: the classic hardware kinds (soft, tube-like, or slow to let go).\n"
                 "Vocal, Mastering, Bus, Pumping: for those jobs. Expander: makes quiet parts quieter (hum and noise "
                 "between notes). Pedal: like a guitar compressor pedal (squash and sustain).");
    headerCombo (maxLookahead, maxLookaheadAttachment, "cpMaxLookahead",
                 "Max lookahead\nHow far ahead the Lookahead control may look. Off = no delay. Any other value adds that much "
                 "delay while the compressor is on (Ableton makes up for it). Only needed so that nothing at all gets over "
                 "the threshold.");
    headerCombo (oversampling, oversamplingAttachment, "cpOversampling",
                 "Oversampling\nRuns the compressor at a higher rate so fast changes and Character do not make harsh, "
                 "out-of-tune high tones (aliasing). Off is fine without Character. 2x-4x with Character. 16x-32x only "
                 "for rendering (a lot of CPU). Adds a little delay while the compressor is on.");
    maxLookaheadLabel.setText ("Max lookahead", juce::dontSendNotification);
    oversamplingLabel.setText ("Oversampling", juce::dontSendNotification);
    for (auto* l : { &maxLookaheadLabel, &oversamplingLabel })
    {
        l->setColour (juce::Label::textColourId, theme::textDim);
        l->setJustificationType (juce::Justification::centredRight);
        addAndMakeVisible (l);
    }

    addAndMakeVisible (learn);
    sectionPresets.setTooltip ("Compressor presets\nSave or load only the Compressor's settings; the other sections stay.");
    sectionPresets.onClick = [this] { gt::showSectionPresetMenu (proc, sectionPresets, "Compressor"); };
    addAndMakeVisible (sectionPresets);
    viewOn.setTooltip ("View on/off\nThe live picture of the compressor. Off: nothing is drawn or measured, so it uses no CPU.");
    viewAttachment = std::make_unique<juce::ParameterAttachment> (*state.getParameter ("cpView"),
                                                                  [this] (float v)
                                                                  {
                                                                      viewOn.setToggleState (v > 0.5f, juce::dontSendNotification);
                                                                      display.setViewOn (v > 0.5f);
                                                                  });
    viewOn.onClick = [this] { viewAttachment->setValueAsCompleteGesture (viewOn.getToggleState() ? 1.0f : 0.0f); };
    viewAttachment->sendInitialUpdate();
    addAndMakeVisible (viewOn);
    addAndMakeVisible (meter);
    addAndMakeVisible (display);
    addChildComponent (eqView);

    // ---- Compression
    addTab ("Compression", "Compression\nThe curve and how fast it reacts, the Upward stage, and Character.");
    addSlider ("cpThreshold", "Threshold", "Threshold\nLevels above this are turned down. Lower = more of the playing gets compressed.");
    addSlider ("cpRatio", "Ratio", "Ratio\nHow much is turned down above the threshold. 4:1 = 4 dB over comes out as 1 dB over. "
                                   "At the top (inf) nothing gets over: a limiter.");
    addSlider ("cpKnee", "Knee", "Knee\nHow gently it starts. 0 = all at once at the threshold. Wider = a soft start, more natural.");
    addSlider ("cpRange", "Range", "Range\nThe most it will ever turn the sound down (or up), in dB.");
    addToggle ("cpAutoRelease", "Auto release", "Auto release\nAfter a short peak it lets go at the Release time; after long "
                                                "compression it lets go slower, so it pumps less.");
    nextColumn();
    addSlider ("cpAttack", "Attack", "Attack\nHow fast it turns down once a note is too loud (the time to do 63 % of it). Slow "
                                     "attack lets the pick through: punchier. Fast attack: smoother, flatter.");
    addSlider ("cpRelease", "Release", "Release\nHow fast it comes back up after the note gets quieter (63 % of the way).");
    addSlider ("cpHold", "Hold", "Hold\nWaits this long after a peak before it starts to come back up.");
    addSlider ("cpLookahead", "Lookahead", "Lookahead\nLets it see a loud note coming, so it is ready when it arrives. Only up to "
                                           "Max lookahead (in the header); Off there = no lookahead.");
    nextColumn();
    addSlider ("cpUpThreshold", "Up thresh.", "Up threshold\nThe Upward stage: quiet sounds under this level are lifted. "
                                              "Works with every style.");
    addSlider ("cpUpRatio", "Up ratio", "Up ratio\nHow much quiet sounds are lifted. 1:1 = the Upward stage is off. 2:1 = "
                                        "10 dB under the up threshold comes out 5 dB under. Careful: it lifts noise too.");
    addSlider ("cpFloor", "Floor", "Floor\nKeeps the hiss between notes from getting louder. While your guitar is quieter than "
                                   "this level, the compressor gives it no make-up gain and no upward lift, so hiss comes out "
                                   "at the level it went in. Set it just above your amp sim's hiss. At the bottom: off.");
    nextColumn();
    addCombo ("cpCharacter", "Character", "Character\nAdds colour (harmonics). Tube: warm, even harmonics. Diode: harder, odd "
                                          "harmonics. Bright: like Tube, but the highs saturate first. Tape: soft and round.");
    addSlider ("cpDrive", "Drive", "Drive\nHow hard Character is pushed. Quiet sounds stay clean.");
    addToggle ("cpCharacterPre", "Character first", "Character first\nOn: the colour comes before the compression. Off: after it.");

    // ---- Side chain
    addTab ("Side chain", "Side chain\nWhat the compressor listens to: the EQ, the source, and the stereo link.");
    buildColumn = 2;   // the EQ view takes the left side
    addCombo ("cpSource", "Source", "Source\nInternal: it listens to the guitar.\nExternal: to the side-chain input (pick a "
                                    "track in Ableton's Sidechain chooser on this device), for example a kick drum.\n"
                                    "Tempo: to pulses on the beat, for a pumping sound.\nMIDI: to MIDI notes held on this track.");
    addCombo ("cpTempoSync", "Tempo note", "Tempo note\nWith Source Tempo: one pulse every this note value.");
    addSlider ("cpTempoOffset", "Tempo scale", "Tempo scale\nStretches the pulse spacing: 150 % = dotted, 67 % = triplet.");
    addSlider ("cpTempoLength", "Pulse length", "Pulse length\nWith Source Tempo: how long each pulse lasts, as a part of the spacing.");
    addSlider ("cpScLevel", "SC level", "Side-chain level\nMakes the side chain louder or quieter, so it gets over the threshold more or less.");
    nextColumn();
    addSlider ("cpLink", "Stereo link", "Stereo link\n100 %: both sides are turned down together (the image stays). 0 %: each "
                                        "side on its own.");
    addCombo ("cpChannels", "Channels", "Channels\nStereo: both sides. Mid: only the middle. Side: only the sides. Mid > Side: the "
                                        "middle decides, the sides are turned down. Side > Mid: the other way. Mid/Side: each on its own.");
    addToggle ("cpAudition", "Audition", "Audition\nPlays what the compressor listens to (after the side-chain EQ), so you can set "
                                         "the EQ. Remember to switch it off.");

    // ---- Output
    addTab ("Output", "Output\nMake-up gain, Auto gain, parallel compression, levels and pans.");
    addSlider ("cpGain", "Gain", "Gain\nTurns the compressed sound up or down (make-up). Works on top of Auto gain.");
    addCombo ("cpAutoGain", "Auto gain", "Auto gain\nOff: only the Gain control.\nStatic: a fixed make-up worked out from the curve.\n"
                                         "Dynamic: measures how loud it goes in and comes out (over about 3 seconds) and "
                                         "makes them match; it holds still while you do not play.");
    addSlider ("cpMix", "Mix", "Mix\nHow much compressed sound against the original. Above 100 % the compression gets stronger.");
    addSlider ("cpDry", "Dry level", "Dry level\nAdds the original sound on top (parallel compression). At the bottom: off.");
    addToggle ("cpAutoThreshold", "Auto threshold", "Auto threshold\nThe threshold moves with how loud you play on average, so it "
                                                    "compresses about the same when you play softer or harder.");
    nextColumn();
    addSlider ("cpInput", "Input", "Input level\nThe level going into the compressor.");
    addSlider ("cpInputPan", "Input pan", "Input pan\nThe balance going in.");
    addSlider ("cpOutput", "Output", "Output level\nThe level coming out of the section.");
    addSlider ("cpOutputPan", "Output pan", "Output pan\nThe balance coming out.");
    addToggle ("cpDelta", "Delta", "Delta\nPlays only what the compressor takes away, so you can hear what it does. Remember to "
                                   "switch it off.");

    showTab (tabCompression);
}

void CompressorPage::headerCombo (juce::ComboBox& box, std::unique_ptr<ComboAttachment>& attachment, const juce::String& id,
                                  const juce::String& tip)
{
    box.addItemList (proc.state().getParameter (id)->getAllValueStrings(), 1);
    box.setTooltip (tip);
    attachment = std::make_unique<ComboAttachment> (proc.state(), id, box);
    addAndMakeVisible (box);
}

void CompressorPage::addTab (const juce::String& name, const juce::String& tip)
{
    buildTab = (int) tabButtons.size();
    buildColumn = buildRow = 0;
    auto& b = *tabButtons.emplace_back (std::make_unique<juce::TextButton> (name));
    b.setTooltip (tip);
    b.setClickingTogglesState (true);
    b.setRadioGroupId (19);
    const int index = buildTab;
    b.onClick = [this, index] { showTab (index); };
    addAndMakeVisible (b);
}

void CompressorPage::nextColumn()
{
    ++buildColumn;
    buildRow = 0;
}

CompressorPage::Cell& CompressorPage::add (const juce::String& name, const juce::String& tip)
{
    if (buildRow >= rowsPerColumn)
        nextColumn();
    auto& c = *cells.emplace_back (std::make_unique<Cell>());
    c.tab = buildTab;
    c.column = buildColumn;
    c.row = buildRow++;
    c.label.setText (name, juce::dontSendNotification);
    c.label.setColour (juce::Label::textColourId, theme::textDim);
    c.label.setTooltip (tip);
    addAndMakeVisible (c.label);
    return c;
}

CompressorPage::Cell& CompressorPage::addSlider (const juce::String& id, const juce::String& name, const juce::String& tip)
{
    auto& c = add (name, tip);
    c.slider = std::make_unique<FineSlider> (juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow);
    knobs::makeKnob (*c.slider);
    c.slider->setTooltip (tip);
    c.sliderAttachment = std::make_unique<SliderAttachment> (proc.state(), id, *c.slider);
    c.slider->setParameter (*proc.state().getParameter (id));
    addAndMakeVisible (*c.slider);
    return c;
}

CompressorPage::Cell& CompressorPage::addCombo (const juce::String& id, const juce::String& name, const juce::String& tip)
{
    auto& c = add (name, tip);
    c.combo = std::make_unique<juce::ComboBox>();
    c.combo->addItemList (proc.state().getParameter (id)->getAllValueStrings(), 1);
    c.combo->setTooltip (tip);
    c.comboAttachment = std::make_unique<ComboAttachment> (proc.state(), id, *c.combo);
    addAndMakeVisible (*c.combo);
    return c;
}

CompressorPage::Cell& CompressorPage::addToggle (const juce::String& id, const juce::String& name, const juce::String& tip)
{
    auto& c = add ({}, tip);
    c.toggle = std::make_unique<juce::ToggleButton> (name);
    c.toggle->setTooltip (tip);
    c.buttonAttachment = std::make_unique<ButtonAttachment> (proc.state(), id, *c.toggle);
    addAndMakeVisible (*c.toggle);
    return c;
}

void CompressorPage::showTab (int tab)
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
    eqView.setVisible (tab == tabSideChain);
}

void CompressorPage::visibilityChanged()
{
    display.visibilityChanged();
    eqView.visibilityChanged();
    meter.visibilityChanged();
}

void CompressorPage::paint (juce::Graphics& g)
{
    g.setColour (theme::panel);
    g.fillRoundedRectangle (header.toFloat(), 8.0f);
}

void CompressorPage::resized()
{
    auto r = getLocalBounds();
    header = r.removeFromTop (40);
    auto h = header.reduced (10, 6);
    compOn.setBounds (h.removeFromLeft (136));
    h.removeFromLeft (8);
    style.setBounds (h.removeFromLeft (140));
    h.removeFromLeft (8);
    learn.setBounds (h.removeFromLeft (70));
    h.removeFromLeft (6);
    sectionPresets.setBounds (h.removeFromLeft (76));
    h.removeFromLeft (8);
    viewOn.setBounds (h.removeFromLeft (64));
    meter.setBounds (h.removeFromLeft (110).reduced (0, 2));
    oversampling.setBounds (h.removeFromRight (70));
    oversamplingLabel.setBounds (h.removeFromRight (86));
    h.removeFromRight (6);
    maxLookahead.setBounds (h.removeFromRight (70));
    maxLookaheadLabel.setBounds (h.removeFromRight (104));

    r.removeFromTop (8);
    auto tabsRow = r.removeFromBottom (rowsPerColumn * rowHeight + 40);
    display.setBounds (r.withTrimmedBottom (8));

    auto buttons = tabsRow.removeFromTop (28);
    for (auto& b : tabButtons)
    {
        b->setBounds (buttons.removeFromLeft (120));
        buttons.removeFromLeft (6);
    }
    tabsRow.removeFromTop (8);
    const int columns = 4;
    const int columnWidth = tabsRow.getWidth() / columns;
    eqView.setBounds (tabsRow.withWidth (columnWidth * 2 - 12));
    // each tab's knob rows; a tab that starts in a later column (Side chain, beside the EQ view) starts there
    for (int tab = 0; tab < (int) tabButtons.size(); ++tab)
    {
        std::vector<knobs::Item> items;
        int firstColumn = columns;
        for (auto& c : cells)
            if (c->tab == tab)
            {
                items.push_back ({ c->toggle != nullptr ? nullptr : &c->label, c->control(),
                                   c->slider != nullptr ? knobs::Item::knob : c->combo != nullptr ? knobs::Item::combo : knobs::Item::toggle,
                                   c->column });
                firstColumn = juce::jmin (firstColumn, c->column);
            }
        knobs::layout (items, tabsRow.withTrimmedLeft (firstColumn * columnWidth));
    }
}
