#include "ReverbPage.h"

#include "DelayModPanel.h"
#include "KnobLayout.h"
#include "Theme.h"

using namespace gt;

namespace
{
constexpr int rowHeight = 32;
const juce::StringArray syncItems { "Off", "1/4", "1/8", "1/16", "1/32" };
} // namespace

ReverbPage::ReverbPage (TransposeProcessor& p)
    : proc (p), display (p),
      outputEq (p, "rv", p.reverbSection().eqTap,
                "EQ\nShapes the reverb sound, never your dry guitar. Behind the curves: the spectrum of the reverb, after "
                "this EQ."),
      meter (p, TransposeProcessor::levelReverb)
{
    auto& state = proc.state();
    addToggle (trails, "rvTrails", "Trails\nWhen the reverb is switched off (or the plugin bypassed), the room rings out instead of "
                                   "stopping. It uses CPU until the tail is silent.");
    sectionPresets.setTooltip ("Reverb presets\nSave or load only the Reverb's settings; the other sections stay.");
    sectionPresets.onClick = [this] { gt::showSectionPresetMenu (proc, sectionPresets, "Reverb"); };
    addAndMakeVisible (sectionPresets);

    addToggle (reverbOn, "reverbOn", "Reverb on/off\nThe reverb comes after the Doubler (every take shares one room). "
                                     "When it is off it uses no CPU; switched on again it starts with an empty room.");
    addToggle (freeze, "rvFreeze", "Freeze\nHolds the reverb tail forever and lets no new sound in. Character, Brightness, "
                                   "Ducking and Auto Gate still work. Click again to let it go.");
    freeze.setTriggeredOnMouseDown (true);   // on at once
    addToggle (gate, "rvGate", "Auto Gate\nCuts the reverb after the playing stops, after the Gate Hold time. "
                               "It finds its threshold by itself. Good on drums and tight rhythm parts.");

    style.addItemList (state.getParameter ("rvStyle")->getAllValueStrings(), 1);
    style.setTooltip ("Style\n"
                      "Modern: natural, realistic rooms and halls, from a small ambience to a cathedral.\n"
                      "Vintage: the early digital reverbs, always moving, lush and wide. Set it with Type, Era and Movement.\n"
                      "Plate: a vintage plate, fast and dense from the first moment, bright and slightly metallic.\n"
                      "Chamber: a hard-walled echo chamber, dense and smooth, with strong early reflections.\n"
                      "Spring: the spring tank of a guitar amp. Every pick comes back as a chirp (\"drip\"). Distance softens it.\n"
                      "Shimmer: a big hall whose tail climbs in pitch. Set it with Shimmer and Shim. pitch.\n"
                      "Cloud: a huge, soft space that swells up slowly behind the guitar. Always long.\n"
                      "Reverse: every note swells up and then stops. Space and Decay set how long the swell is.");
    styleComboAttachment = std::make_unique<ComboAttachment> (state, "rvStyle", style);
    addAndMakeVisible (style);
    styleAttachment = std::make_unique<juce::ParameterAttachment> (*state.getParameter ("rvStyle"), [this] (float v) { updateStyleControls ((int) v); });

    gt::setUpEqButton (eqButton, "reverb", [this] (bool on) { showOutputEq (on); });
    addAndMakeVisible (eqButton);
    addToggle (eqPower, outeq::onId ("rv"), gt::eqPowerTip);
    addChildComponent (outputEq);

    piano.setTooltip ("Piano\nShows a piano under the view. While it shows, bands you drag snap to notes.");
    piano.onClick = [this] { display.setPiano (piano.getToggleState()); resized(); };
    addAndMakeVisible (piano);

    viewOn.setTooltip ("View on/off\nThe live picture of the reverb. Off: nothing is drawn or measured, so it uses no CPU.");
    viewAttachment = std::make_unique<juce::ParameterAttachment> (*state.getParameter ("rvView"),
                                                                  [this] (float v)
                                                                  {
                                                                      viewOn.setToggleState (v > 0.5f, juce::dontSendNotification);
                                                                      display.setViewOn (v > 0.5f);
                                                                  });
    viewOn.onClick = [this] { viewAttachment->setValueAsCompleteGesture (viewOn.getToggleState() ? 1.0f : 0.0f); };
    viewAttachment->sendInitialUpdate();
    addAndMakeVisible (viewOn);

    addAndMakeVisible (display);

    // the analyzer mode sits in the view's top-right corner
    analyzer.addItemList ({ "Analyzer: Post", "Analyzer: Pre+Post", "Analyzer: Off" }, 1);
    analyzer.setTooltip ("Analyzer\nPost: the spectrum of the sound coming out. Pre+Post: also the sound going in (dim), so you "
                         "see what the reverb adds. Off: no spectrum (the curves stay).");
    analyzerAttachment = std::make_unique<juce::ParameterAttachment> (*state.getParameter ("rvAnalyzer"),
                                                                      [this] (float v)
                                                                      {
                                                                          analyzer.setSelectedId ((int) v + 1, juce::dontSendNotification);
                                                                          display.setAnalyzer ((int) v);
                                                                      });
    analyzer.onChange = [this] { analyzerAttachment->setValueAsCompleteGesture ((float) (analyzer.getSelectedId() - 1)); };
    analyzerAttachment->sendInitialUpdate();
    addAndMakeVisible (analyzer);

    // groups of knobs that sit side by side
    addSlider ("rvSpace", "Space", "Space\nThe size of the room and how long it rings, together: from a small ambience (0.2 s) "
                                   "to a cathedral (10 s). The view shows the decay time it gives.");
    addSlider ("rvDecay", "Decay", "Decay Rate\nMakes the reverb ring shorter or longer than Space sets: 25 % ... 400 %.");
    addSlider ("rvPredelay", "Predelay", "Predelay\nThe gap before the reverb starts. A little keeps the guitar clear in front.");
    addCombo ("rvPredelaySync", "Pre sync", syncItems, "Predelay sync\nLocks the predelay to the song tempo. Off = the Predelay time in ms.");
    addSlider ("rvPredelayOffset", "Pre offset", "Predelay offset\nScales the synced predelay: 150 % = dotted, 67 % = triplet.");

    group = 1;
    addSlider ("rvCharacter", "Character", "Character\n0 %: clean and still. 50 %: some movement, stronger early reflections. "
                                           "100 %: lush, chorus-like.");
    addSlider ("rvThickness", "Thickness", "Thickness\nLow: airy and sparse. High: dense, with a little saturation.");
    addSlider ("rvDistance", "Distance", "Distance\nHow far the guitar is from you in the room. Close: clear early reflections. "
                                         "Far: a slow build-up and a softer tail.");
    addSlider ("rvBrightness", "Brightness", "Brightness\nHow fast the highs die out. Low: dark and warm. High: bright and open.");
    addSlider ("rvWidth", "Width", "Stereo Width\n0 %: mono. 50 %: both sides hear both inputs. 100 %: left and right stay apart. "
                                   "Above 100 %: extra wide.");

    group = 2;
    auto items = [&state] (const char* id) { return state.getParameter (id)->getAllValueStrings(); };
    vintageRows[0] = &addCombo ("rvVintageType", "Type", items ("rvVintageType"),
                                "Type (Vintage style)\nHall: big and lush, it opens slowly. Plate: dense from the first moment. Room: strong "
                                "reflections and a shorter tail. Classic: the only Vintage of versions before 0.8.");
    vintageRows[1] = &addCombo ("rvEra", "Era", items ("rvEra"),
                                "Era (Vintage style)\nDark: the first machines, warm, no highs above 8.5 kHz, a little grain in the tail. "
                                "Bright: the next ones, open and slightly rough. Clean: today, no grain.");

    group = 3;
    addSlider ("rvMix", "Mix", "Mix\nHow much reverb against the dry guitar. 100 % when the plugin sits on a send track.");
    addSlider ("rvDucking", "Ducking", "Ducking\nThe reverb gets quieter while you play and blooms in the gaps, so fast parts "
                                       "stay clear. Up to 24 dB.");
    addSlider ("rvGateHold", "Gate hold", "Gate hold\nHow long the Auto Gate stays open after the playing stops.");
    addCombo ("rvGateSync", "Gate sync", syncItems, "Gate sync\nLocks the gate hold time to the song tempo. Off = Gate hold in ms.");
    shimmerRow = &addSlider ("rvShimmer", "Shimmer", "Shimmer (Shimmer style)\nHow much of the tail is pitched and fed back in, "
                                                     "so it climbs higher and higher.");

    group = 4;
    auto& input = addSlider ("rvInput", "Input", "Input level\nThe level going into the reverb section. Alt+drag: the Output "
                                                 "moves the other way, so the loudness stays.");
    addSlider ("rvInputPan", "Input pan", "Input pan\nLeft/right balance going into the reverb section.");
    auto& output = addSlider ("rvOutput", "Output", "Output level\nThe level coming out of the reverb section. Alt+drag: the "
                                                    "Input moves the other way.");
    link (input.slider, "rvOutput");
    link (output.slider, "rvInput");
    addSlider ("rvOutputPan", "Output pan", "Output pan\nLeft/right balance coming out of the reverb section.");
    pitchRow = &addCombo ("rvShimmerPitch", "Shim. pitch", state.getParameter ("rvShimmerPitch")->getAllValueStrings(),
                          "Shimmer pitch (Shimmer style)\nHow far the tail is pitched on every pass, in semitones. "
                          "+12 = an octave up, +7 = a fifth.");
    vintageRows[2] = &addCombo ("rvMovement", "Movement", items ("rvMovement"),
                                "Movement (Vintage style)\nChorus: even waves, a sweet swirl. Random: no pattern, the pitch stays "
                                "calmer; good for piano-like chords and long notes. Character sets how much.");

    styleAttachment->sendInitialUpdate();
    addAndMakeVisible (meter);
    addAndMakeVisible (overlay);
}

void ReverbPage::Overlay::paint (juce::Graphics& g)
{
    for (auto& row : page.rows)
        if (row != nullptr && ! row->isCombo)
            delayui::paintMarks (g, page.proc.delaySection(), row->id, row->label.getBounds(), &row->slider);
}

ReverbPage::~ReverbPage() = default;

// Alt+drag on one slider moves the other one the opposite way (input and output level).
void ReverbPage::link (juce::Slider& moved, const juce::String& otherId)
{
    auto* other = proc.state().getParameter (otherId);
    moved.onDragStart = [&moved, other, this]
    {
        linkStart = { moved.getValue(), other->convertFrom0to1 (other->getValue()) };
        linking = juce::ModifierKeys::currentModifiers.isAltDown();
        if (linking)
            other->beginChangeGesture();   // so the host and Undo see one gesture
    };
    moved.onValueChange = [&moved, other, this]
    {
        if (linking && juce::ModifierKeys::currentModifiers.isAnyMouseButtonDown())
            other->setValueNotifyingHost (other->convertTo0to1 ((float) (linkStart.second - (moved.getValue() - linkStart.first))));
    };
    moved.onDragEnd = [other, this]
    {
        if (linking)
            other->endChangeGesture();
        linking = false;
    };
}

void ReverbPage::mouseDown (const juce::MouseEvent& e)
{
    for (auto& row : rows)
        if (row != nullptr && e.eventComponent == &row->label)
        {
            if (e.mods.isPopupMenu())   // right-click a name: modulation
                return delayui::modulationMenu (proc, row->label, row->id);
            if (const auto slots = delayui::slotsOf (proc.delaySection(), row->id); ! slots.empty())
                juce::CallOutBox::launchAsynchronously (delayui::slotList (proc, slots), row->label.getScreenBounds(), nullptr);
            return;
        }
}

ReverbPage::Row& ReverbPage::addSlider (const juce::String& id, const juce::String& name, const juce::String& tip)
{
    auto& row = *rows.emplace_back (std::make_unique<Row>());
    row.group = group;
    row.label.setText (name, juce::dontSendNotification);
    row.label.setColour (juce::Label::textColourId, theme::textDim);
    row.label.setTooltip (tip);
    knobs::makeKnob (row.slider);
    row.slider.setTooltip (tip);
    row.sliderAttachment = std::make_unique<SliderAttachment> (proc.state(), id, row.slider);
    row.slider.setParameter (*proc.state().getParameter (id));
    row.id = id;
    if (proc.delaySection().targetIndex (id) >= 0)
    {
        row.label.addMouseListener (this, false);
        row.label.setTooltip (tip + "\n\nModulation: right-click the name (sources are added in the Delay tab). Click the name: its slots.");
    }
    addAndMakeVisible (row.label);
    addAndMakeVisible (row.slider);
    return row;
}

ReverbPage::Row& ReverbPage::addCombo (const juce::String& id, const juce::String& name, const juce::StringArray& items, const juce::String& tip)
{
    auto& row = *rows.emplace_back (std::make_unique<Row>());
    row.isCombo = true;
    row.id = id;
    row.group = group;
    row.label.setText (name, juce::dontSendNotification);
    row.label.setColour (juce::Label::textColourId, theme::textDim);
    row.label.setTooltip (tip);
    row.combo.addItemList (items, 1);
    row.combo.setTooltip (tip);
    row.comboAttachment = std::make_unique<ComboAttachment> (proc.state(), id, row.combo);
    addAndMakeVisible (row.label);
    addAndMakeVisible (row.combo);
    return row;
}

juce::ToggleButton& ReverbPage::addToggle (juce::ToggleButton& b, const juce::String& id, const juce::String& tip)
{
    b.setTooltip (tip);
    buttonAttachments.push_back (std::make_unique<ButtonAttachment> (proc.state(), id, b));
    addAndMakeVisible (b);
    return b;
}

// style: from the change itself; the stored value may still be the old one
void ReverbPage::updateStyleControls (int newStyle)
{
    // the Shimmer controls only work in the Shimmer style
    const bool shimmer = newStyle == tp::ReverbParams::shimmer, vintage = newStyle == tp::ReverbParams::vintage;
    for (auto* row : { shimmerRow, pitchRow })
    {
        row->slider.setEnabled (shimmer);
        row->combo.setEnabled (shimmer);
        row->label.setAlpha (shimmer ? 1.0f : 0.45f);
    }
    for (auto* row : vintageRows)   // and these only in Vintage
    {
        row->combo.setEnabled (vintage);
        row->label.setAlpha (vintage ? 1.0f : 0.45f);
    }
    repaint();
}

void ReverbPage::paint (juce::Graphics& g)
{
    g.setColour (theme::panel);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 8.0f);
}

void ReverbPage::visibilityChanged()
{
    display.visibilityChanged();
    meter.visibilityChanged();
    outputEq.visibilityChanged();
}

// The EQ takes the display's place; the display's own options wait.
void ReverbPage::showOutputEq (bool show)
{
    outputEq.setVisible (show);
    display.setVisible (! show);
    analyzer.setVisible (! show);
    piano.setEnabled (! show);
    meter.toFront (false);
}

void ReverbPage::resized()
{
    auto r = getLocalBounds().reduced (14, 10);

    header = r.removeFromTop (30);
    auto h = header;   // left: on, style, switches; right: the EQ and view options (about 1000 px in all)
    reverbOn.setBounds (h.removeFromLeft (104));
    h.removeFromLeft (8);
    style.setBounds (h.removeFromLeft (110).reduced (0, 2));
    h.removeFromLeft (16);
    freeze.setBounds (h.removeFromLeft (74));
    gate.setBounds (h.removeFromLeft (96));
    trails.setBounds (h.removeFromLeft (70));
    sectionPresets.setBounds (h.removeFromLeft (64).reduced (0, 2));
    viewOn.setBounds (h.removeFromRight (62));
    eqButton.setBounds (h.removeFromRight (52).reduced (0, 1));
    eqPower.setBounds (h.removeFromRight (32).reduced (0, 1));   // right against the EQ button
    h.removeFromRight (10);
    piano.setBounds (h.removeFromRight (66));

    r.removeFromTop (8);
    const auto controls = r.removeFromBottom (5 * rowHeight);
    r.removeFromBottom (8);
    display.setBounds (r);
    outputEq.setBounds (r);
    analyzer.setBounds (r.getRight() - 196, r.getY() + 6, 150, 24);
    meter.setBounds (r.getRight() - 330, r.getY() + 8, 124, 20);

    std::vector<knobs::Item> items;
    for (auto& row : rows)
        if (row != nullptr)
            items.push_back ({ &row->label, row->isCombo ? (juce::Component*) &row->combo : &row->slider,
                               row->isCombo ? knobs::Item::combo : knobs::Item::knob, row->group });
    knobs::layout (items, controls);
    overlay.setBounds (getLocalBounds());
    overlay.toFront (false);
}
