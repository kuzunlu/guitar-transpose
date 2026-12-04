#include "ReverbPage.h"

#include "DelayModPanel.h"
#include "Theme.h"

using namespace gt;

namespace
{
constexpr int rowHeight = 32;
const juce::StringArray syncItems { "Off", "1/4", "1/8", "1/16", "1/32" };
} // namespace

ReverbPage::ReverbPage (TransposeProcessor& p) : proc (p), display (p), meter (p, TransposeProcessor::levelReverb)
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
                                   "Ducking and Auto Gate still work. Click and hold: frozen only while you hold the mouse.");
    freeze.setTriggeredOnMouseDown (true);   // on at once; a long hold switches it off again on release
    freeze.addMouseListener (this, false);
    addToggle (gate, "rvGate", "Auto Gate\nCuts the reverb after the playing stops, after the Gate Hold time. "
                               "It finds its threshold by itself. Good on drums and tight rhythm parts.");
    addToggle (lockMix, "rvLockMix", "Lock Mix\nKeeps the Mix where it is when you load a preset. New instances start "
                                     "with the setting you chose last.");
    lockMix.onClick = [this] { proc.presets().setLockMixDefault (lockMix.getToggleState()); };

    style.addItemList (state.getParameter ("rvStyle")->getAllValueStrings(), 1);
    style.setTooltip ("Style\n"
                      "Modern: natural, realistic rooms and halls, from a small ambience to a cathedral.\n"
                      "Vintage: the early digital reverbs, always moving a little, strongest in big spaces and long decays.\n"
                      "Plate: a vintage plate, fast and dense from the first moment, bright and slightly metallic.\n"
                      "Chamber: a hard-walled echo chamber, dense and smooth, with strong early reflections.\n"
                      "Spring: the spring tank of a guitar amp. Every pick comes back as a chirp (\"drip\"). Distance softens it.\n"
                      "Shimmer: a big hall whose tail climbs in pitch. Set it with Shimmer and Shim. pitch.");
    styleComboAttachment = std::make_unique<ComboAttachment> (state, "rvStyle", style);
    addAndMakeVisible (style);
    styleAttachment = std::make_unique<juce::ParameterAttachment> (*state.getParameter ("rvStyle"), [this] (float) { updateStyleButtons(); });

    editDecay.setTooltip ("Edit the Decay Rate EQ\nDouble-click in the view adds a blue band: it makes the reverb ring longer "
                          "(up) or shorter (down) around a frequency.");
    editPost.setTooltip ("Edit the Post EQ\nDouble-click in the view adds a yellow band: it shapes the tone of the reverb. "
                         "Double-click near the left or right edge for a low or high cut.");
    for (auto* b : { &editDecay, &editPost })
    {
        b->setClickingTogglesState (true);
        b->setRadioGroupId (17);
        addAndMakeVisible (b);
    }
    editDecay.setToggleState (true, juce::dontSendNotification);
    editDecay.onClick = [this] { display.setEditingPost (false); updateStyleButtons(); };
    editPost.onClick = [this] { display.setEditingPost (true); updateStyleButtons(); };

    range.addItemList ({ "+-9 dB", "+-18 dB", "+-30 dB" }, 1);
    range.setSelectedId (2, juce::dontSendNotification);
    range.setTooltip ("Post EQ scale\nThe range of the dB scale on the right of the view.");
    range.onChange = [this] { display.setGainRange (range.getSelectedId() == 1 ? 9.0f : range.getSelectedId() == 3 ? 30.0f : 18.0f); };
    addAndMakeVisible (range);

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

    // four columns, five rows each
    auto& spaceRow = addSlider ("rvSpace", "Space", "Space\nThe size of the room and how long it rings, together: from a small "
                                                    "ambience (0.2 s) to a cathedral (10 s). The view shows the decay time it gives. "
                                                    "Click the word Space for rooms to jump to.");
    spaceRow.label.addMouseListener (this, false);
    spaceLabel = &spaceRow.label;
    addSlider ("rvDecay", "Decay", "Decay Rate\nMakes the reverb ring shorter or longer than Space sets: 25 % ... 400 %.");
    addSlider ("rvPredelay", "Predelay", "Predelay\nThe gap before the reverb starts. A little keeps the guitar clear in front.");
    addCombo ("rvPredelaySync", "Pre sync", syncItems, "Predelay sync\nLocks the predelay to the song tempo. Off = the Predelay time in ms.");
    addSlider ("rvPredelayOffset", "Pre offset", "Predelay offset\nScales the synced predelay: 150 % = dotted, 67 % = triplet.");

    addSlider ("rvCharacter", "Character", "Character\n0 %: clean and still. 50 %: some movement, stronger early reflections. "
                                           "100 %: lush, chorus-like.");
    addSlider ("rvThickness", "Thickness", "Thickness\nLow: airy and sparse. High: dense, with a little saturation.");
    addSlider ("rvDistance", "Distance", "Distance\nHow far the guitar is from you in the room. Close: clear early reflections. "
                                         "Far: a slow build-up and a softer tail.");
    addSlider ("rvBrightness", "Brightness", "Brightness\nHow fast the highs die out. Low: dark and warm. High: bright and open.");
    addSlider ("rvWidth", "Width", "Stereo Width\n0 %: mono. 50 %: both sides hear both inputs. 100 %: left and right stay apart. "
                                   "Above 100 %: extra wide.");

    addSlider ("rvMix", "Mix", "Mix\nHow much reverb against the dry guitar. 100 % when the plugin sits on a send track.");
    addSlider ("rvDucking", "Ducking", "Ducking\nThe reverb gets quieter while you play and blooms in the gaps, so fast parts "
                                       "stay clear. Up to 24 dB.");
    addSlider ("rvGateHold", "Gate hold", "Gate hold\nHow long the Auto Gate stays open after the playing stops.");
    addCombo ("rvGateSync", "Gate sync", syncItems, "Gate sync\nLocks the gate hold time to the song tempo. Off = Gate hold in ms.");
    shimmerRow = &addSlider ("rvShimmer", "Shimmer", "Shimmer (Shimmer style)\nHow much of the tail is pitched and fed back in, "
                                                     "so it climbs higher and higher.");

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
    if (e.eventComponent == &freeze)
    {
        freezePressed = juce::Time::getMillisecondCounter();
        freezeWasOn = ! freeze.getToggleState();   // the button has already switched on mouse down
    }
    else
        for (auto& row : rows)
            if (row != nullptr && e.eventComponent == &row->label)
            {
                if (e.mods.isPopupMenu())   // right-click a name: modulation
                    return delayui::modulationMenu (proc, row->label, row->id);
                if (const auto slots = delayui::slotsOf (proc.delaySection(), row->id); ! slots.empty() && e.eventComponent != spaceLabel)
                {
                    juce::CallOutBox::launchAsynchronously (delayui::slotList (proc, slots), row->label.getScreenBounds(), nullptr);
                    return;
                }
                if (e.eventComponent == spaceLabel)
                    showSpaceMenu();
                return;
            }
}

// A long press on Freeze (it switched on) freezes only while held.
void ReverbPage::mouseUp (const juce::MouseEvent& e)
{
    if (e.eventComponent == &freeze && ! freezeWasOn && freeze.getToggleState()
        && juce::Time::getMillisecondCounter() - freezePressed > 400)
        freeze.setToggleState (false, juce::sendNotificationSync);
}

void ReverbPage::showSpaceMenu()
{
    juce::PopupMenu menu;
    const char* names[] = { "Small ambience (0.2 s)", "Small room", "Room", "Studio", "Chamber", "Hall", "Large hall", "Church", "Cathedral (10 s)" };
    const float values[] = { 0.0f, 15.0f, 28.0f, 38.0f, 48.0f, 60.0f, 72.0f, 85.0f, 100.0f };
    for (int i = 0; i < 9; ++i)
        menu.addItem (1 + i, names[i]);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (spaceLabel),
                        [this, values] (int id)
                        {
                            if (id < 1)
                                return;
                            auto* p = proc.state().getParameter ("rvSpace");
                            p->beginChangeGesture();
                            p->setValueNotifyingHost (p->convertTo0to1 (values[id - 1]));
                            p->endChangeGesture();
                        });
}

ReverbPage::Row& ReverbPage::addSlider (const juce::String& id, const juce::String& name, const juce::String& tip)
{
    auto& row = *rows.emplace_back (std::make_unique<Row>());
    row.label.setText (name, juce::dontSendNotification);
    row.label.setColour (juce::Label::textColourId, theme::textDim);
    row.label.setTooltip (tip);
    row.slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 68, 22);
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

void ReverbPage::updateStyleButtons()
{
    // the Shimmer controls only work in the Shimmer style
    const bool shimmer = (int) proc.state().getRawParameterValue ("rvStyle")->load() == tp::ReverbParams::shimmer;
    for (auto* row : { shimmerRow, pitchRow })
    {
        row->slider.setEnabled (shimmer);
        row->combo.setEnabled (shimmer);
        row->label.setAlpha (shimmer ? 1.0f : 0.45f);
    }
    for (auto* b : { &editDecay, &editPost })
    {
        const bool on = b->getToggleState();
        const auto colour = b == &editDecay ? juce::Colour (0xff4aa3ff) : theme::accent;
        b->setColour (juce::TextButton::buttonColourId, on ? colour.withAlpha (0.85f) : theme::panelLight);
        b->setColour (juce::TextButton::buttonOnColourId, colour.withAlpha (0.85f));
        b->setColour (juce::TextButton::textColourOnId, theme::onAccent);
        b->setColour (juce::TextButton::textColourOffId, theme::text);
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
}

void ReverbPage::resized()
{
    auto r = getLocalBounds().reduced (14, 10);

    header = r.removeFromTop (30);
    auto h = header;   // left: on, style, switches; right: EQ choice and view options (about 1000 px in all)
    reverbOn.setBounds (h.removeFromLeft (90));
    h.removeFromLeft (8);
    style.setBounds (h.removeFromLeft (110).reduced (0, 2));
    h.removeFromLeft (16);
    freeze.setBounds (h.removeFromLeft (74));
    gate.setBounds (h.removeFromLeft (96));
    lockMix.setBounds (h.removeFromLeft (92));
    trails.setBounds (h.removeFromLeft (70));
    sectionPresets.setBounds (h.removeFromLeft (64).reduced (0, 2));
    viewOn.setBounds (h.removeFromRight (62));
    piano.setBounds (h.removeFromRight (66));
    range.setBounds (h.removeFromRight (84).reduced (0, 2));
    h.removeFromRight (8);
    editPost.setBounds (h.removeFromRight (80).reduced (0, 1));
    h.removeFromRight (4);
    editDecay.setBounds (h.removeFromRight (96).reduced (0, 1));

    r.removeFromTop (8);
    const auto controls = r.removeFromBottom (5 * rowHeight);
    r.removeFromBottom (8);
    display.setBounds (r);
    analyzer.setBounds (r.getRight() - 196, r.getY() + 6, 150, 24);
    meter.setBounds (r.getRight() - 330, r.getY() + 8, 124, 20);

    const int columns = 4, perColumn = 5;
    const int columnWidth = controls.getWidth() / columns;
    for (int i = 0; i < (int) rows.size(); ++i)
    {
        if (rows[(size_t) i] == nullptr)
            continue;
        auto& row = *rows[(size_t) i];
        auto cell = juce::Rectangle<int> (controls.getX() + (i / perColumn) * columnWidth, controls.getY() + (i % perColumn) * rowHeight,
                                          columnWidth - 14, rowHeight);
        row.label.setBounds (cell.removeFromLeft (78));
        if (row.isCombo)
            row.combo.setBounds (cell.removeFromLeft (110).reduced (0, 4));
        else
            row.slider.setBounds (cell.reduced (0, 4));
    }
    overlay.setBounds (getLocalBounds());
    overlay.toFront (false);
}
