#include "StudioPage.h"

#include "PluginProcessor.h"
#include "StudioRender.h"
#include "Theme.h"

namespace theme = gt::theme;

StudioPage::StudioPage (TransposeProcessor& p) : proc (p)
{
    chooseButton.setTooltip ("Choose file\nThe recorded DI track to transpose (WAV, AIFF or FLAC). You can also drop it on this page, "
                             "or drag the clip from Ableton onto it.");
    chooseButton.onClick = [this] { chooseFile(); };
    addAndMakeVisible (chooseButton);

    renderButton.setTooltip ("Render\nTransposes the whole file with the Studio engine: it sees the full recording, so nothing "
                             "is guessed. It takes about as long as the recording. Uses the Transpose, Fine and Tone match "
                             "settings. Click again to stop.");
    renderButton.onClick = [this]
    {
        auto& job = proc.studioRender();
        if (job.running())
        {
            job.cancel();
            return;
        }
        auto value = [this] (const char* id) { return (double) proc.state().getRawParameterValue (id)->load(); };
        StudioRender::Settings s;
        s.semitones = semitones();
        s.toneAmount = value ("toneMatch") / 100.0;
        s.pickupHz = value ("pickupFreq");
        s.resonance = value ("pickupRes");
        job.start (source, s);
        update();
    };
    addAndMakeVisible (renderButton);

    folderButton.setTooltip ("Save to\nThe folder where rendered files are written. Remembered for next time.");
    folderButton.onClick = [this] { chooseFolder(); };
    addAndMakeVisible (folderButton);
    folderLabel.setColour (juce::Label::textColourId, theme::textDim);
    folderLabel.setMinimumHorizontalScale (0.6f);
    addAndMakeVisible (folderLabel);

    showButton.setTooltip ("Show in folder\nOpens the folder with the rendered file.");
    showButton.onClick = [this] { proc.studioRender().result().revealToUser(); };
    addAndMakeVisible (showButton);

    progressBar.setColour (juce::ProgressBar::foregroundColourId, theme::accent);
    addAndMakeVisible (progressBar);
    for (auto* l : { &info, &status })
    {
        l->setColour (juce::Label::textColourId, theme::textDim);
        l->setJustificationType (juce::Justification::topLeft);
        addAndMakeVisible (l);
    }
    info.setText ("Studio transpose for recorded DI tracks. It works on the whole recording at once, not in real time, "
                  "so it can be much more exact than the Live mode: every overtone is followed from its pick to its end "
                  "and played again at the new pitch, and the attacks keep their timing.\n"
                  "Play your part through the Live mode (or dry), then render the DI here and put the result on a track.",
                  juce::dontSendNotification);
    startTimerHz (10);
    update();
}

StudioPage::~StudioPage() = default;

double StudioPage::semitones() const
{
    return proc.state().getRawParameterValue ("transpose")->load() + proc.state().getRawParameterValue ("fine")->load() / 100.0;
}

void StudioPage::setSource (const juce::File& file)
{
    source = file;
    update();
}

void StudioPage::chooseFile()
{
    chooser = std::make_unique<juce::FileChooser> ("Choose the DI recording", source, "*.wav;*.aif;*.aiff;*.flac");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this] (const juce::FileChooser& fc)
                          {
                              if (fc.getResult().existsAsFile())
                                  setSource (fc.getResult());
                          });
}

void StudioPage::chooseFolder()
{
    chooser = std::make_unique<juce::FileChooser> ("Where should rendered files go?", proc.studioRender().outputFolder());
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                          [this] (const juce::FileChooser& fc)
                          {
                              if (fc.getResult().isDirectory())
                              {
                                  proc.studioRender().setOutputFolder (fc.getResult());
                                  update();
                              }
                          });
}

void StudioPage::timerCallback()
{
    update();
}

void StudioPage::update()
{
    auto& job = proc.studioRender();
    const bool running = job.running();
    progress = running ? job.progress() : job.result().existsAsFile() ? 1.0 : 0.0;
    renderButton.setButtonText (running ? "Stop" : "Render");
    renderButton.setEnabled (running || (source.existsAsFile() && std::abs (semitones()) > 1e-9));
    chooseButton.setEnabled (! running);
    folderButton.setEnabled (! running);
    const auto folderText = "Save to: " + job.outputFolder().getFullPathName();
    if (folderLabel.getText() != folderText)
        folderLabel.setText (folderText, juce::dontSendNotification);
    showButton.setVisible (! running && job.result().existsAsFile());

    const double st = semitones();
    juce::String text;
    if (running)
        text = "Rendering " + source.getFileName() + " ...";
    else if (job.error().isNotEmpty())
        text = job.error();
    else if (job.result().existsAsFile())
        text = "Done: " + job.result().getFileName() + "\nDrag it from the box below onto a track in Ableton. It lines up "
               "with the original when both start at the same place.";
    else if (! source.existsAsFile())
        text = "Drop a DI recording on this page, or choose a file.";
    else if (std::abs (st) < 1e-9)
        text = "The shift is zero. Set Transpose or Fine on the Transpose & Doubler tab.";
    else
        text = "Ready: " + source.getFileName() + ", shift " + juce::String (st, 2) + " semitones"
               + (proc.state().getRawParameterValue ("toneMatch")->load() > 0.0f ? ", with Tone match." : ".");
    status.setText (text, juce::dontSendNotification);
    repaint (dropArea);
    repaint (resultArea);
}

void StudioPage::paint (juce::Graphics& g)
{
    g.setColour (theme::panel);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 8.0f);

    g.setColour (theme::text);
    g.setFont (juce::FontOptions (16.0f, juce::Font::bold));
    g.drawText ("Studio render", getLocalBounds().reduced (16, 12).removeFromTop (24), juce::Justification::centredLeft);

    auto drawBox = [&g] (juce::Rectangle<int> r, const juce::String& text, bool active)
    {
        juce::Path p;
        p.addRoundedRectangle (r.toFloat().reduced (1.0f), 8.0f);
        const float dash[] = { 6.0f, 4.0f };
        juce::Path dashed;
        juce::PathStrokeType (1.5f).createDashedStroke (dashed, p, dash, 2);
        g.setColour (active ? theme::accent : theme::textDim);
        g.fillPath (dashed);
        g.setFont (juce::FontOptions (14.0f));
        g.drawFittedText (text, r.reduced (12), juce::Justification::centred, 3);
    };
    drawBox (dropArea, source.existsAsFile() ? "DI: " + source.getFileName() + "\n(drop another file to change it)"
                                             : "Drop the DI recording here\n(WAV, AIFF or FLAC, up to "
                                                   + juce::String (StudioRender::maxMinutes, 0) + " minutes)",
             source.existsAsFile());
    const auto result = proc.studioRender().result();
    if (result.existsAsFile() && ! proc.studioRender().running())
        drawBox (resultArea, "Drag me onto a track:\n" + result.getFileName(), true);
}

void StudioPage::resized()
{
    auto r = getLocalBounds().reduced (16, 12);
    r.removeFromTop (30);
    info.setBounds (r.removeFromTop (64));
    r.removeFromTop (8);
    auto left = r.removeFromLeft (r.getWidth() / 2 - 8);
    r.removeFromLeft (16);
    dropArea = left.removeFromTop (110);
    left.removeFromTop (10);
    auto row = left.removeFromTop (30);
    chooseButton.setBounds (row.removeFromLeft (140));
    row.removeFromLeft (10);
    renderButton.setBounds (row.removeFromLeft (120));
    left.removeFromTop (10);
    progressBar.setBounds (left.removeFromTop (22));
    left.removeFromTop (12);
    auto folderRow = left.removeFromTop (28);
    folderButton.setBounds (folderRow.removeFromRight (100));
    folderRow.removeFromRight (8);
    folderLabel.setBounds (folderRow);

    status.setBounds (r.removeFromTop (64));
    resultArea = r.removeFromTop (110);
    r.removeFromTop (10);
    showButton.setBounds (r.removeFromTop (30).removeFromLeft (140));
}

void StudioPage::mouseUp (const juce::MouseEvent& e)
{
    if (dropArea.contains (e.getPosition()) && ! proc.studioRender().running() && e.mouseWasClicked())
        chooseFile();
}

// The rendered file can be dragged out of the window, onto a track in Ableton.
void StudioPage::mouseDrag (const juce::MouseEvent& e)
{
    const auto result = proc.studioRender().result();
    if (resultArea.contains (e.getMouseDownPosition()) && result.existsAsFile() && ! proc.studioRender().running()
        && e.getDistanceFromDragStart() > 6)
        juce::DragAndDropContainer::performExternalDragDropOfFiles ({ result.getFullPathName() }, false, this);
}
