// Saves a picture of the real editor while a test guitar part plays through the doubler.
// No window is shown and no audio device is opened. Used to check the UI layout.
// Build: cmake -S . -B build\Shots -G Ninja -DCMAKE_BUILD_TYPE=Release -DTP_SCREENSHOTS=ON
//        cmake --build build\Shots --target GuitarToolsScreenshot
// Run:   build\Shots\...\GuitarToolsScreenshot.exe <output folder>

#include "IrImport.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include "PluginEditor.h"
#include "PluginProcessor.h"

#include <cmath>

namespace
{
void pump (int ms)
{
    juce::MessageManager::getInstance()->runDispatchLoopUntil (ms);
}

void set (TransposeProcessor& p, const juce::String& id, float value)
{
    auto* param = p.state().getParameter (id);
    param->setValueNotifyingHost (param->convertTo0to1 (value));
}

// Plucked notes every 250 ms with a pick noise burst (like tests/DoublerEngineTests.cpp).
float pluck (int n, double fs)
{
    static const double roots[] = { 82.4, 110.0, 98.0, 123.5 };
    const int spacing = (int) (0.25 * fs);
    const int note = n / spacing, start = note * spacing;
    const double t = (n - start) / fs, f = roots[note % 4];
    double v = 0.0;
    for (int h = 1; h <= 12; ++h)
        v += 0.3 / h * std::sin (2.0 * juce::MathConstants<double>::pi * f * h * t);
    v *= std::exp (-t / 0.15);
    if (n - start < (int) (0.002 * fs))
        v += 0.3 * (juce::Random::getSystemRandom().nextFloat() * 2.0 - 1.0);
    return (float) v;
}

// IR import round trip: our own reverb's impulse response with known settings, imported again. Prints the decay
// per octave of the original and of the imported settings, and checks that a sine sweep is refused.
void irCheck (TransposeProcessor& proc, const juce::File& outDir)
{
    constexpr double fs = 48000.0;
    tp::ReverbParams original;
    original.mix = 1.0f;
    original.space = 0.6f;
    original.brightness = 0.4f;
    original.decayEq[0] = { true, tp::DecayBand::bell, 500.0f, 0.6f, 1.0f };
    tp::ReverbEngine engine;
    engine.prepare (fs, 512);
    engine.setParams (original);
    juce::AudioBuffer<float> ir (2, (int) (fs * 7));
    ir.clear();
    ir.setSample (0, 0, 1.0f);
    ir.setSample (1, 0, 1.0f);
    for (int start = 0; start < ir.getNumSamples(); start += 512)
    {
        const int n = std::min (512, ir.getNumSamples() - start);
        float* ch[] = { ir.getWritePointer (0, start), ir.getWritePointer (1, start) };
        engine.process (ch, ch, n);
    }
    auto write = [&] (const juce::File& f, const juce::AudioBuffer<float>& b)
    {
        f.deleteFile();
        juce::WavAudioFormat wav;
        auto stream = f.createOutputStream();
        if (auto writer = std::unique_ptr<juce::AudioFormatWriter> (wav.createWriterFor (stream.release(), fs, 2, 24, {}, 0)))
            writer->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
    };
    const auto file = outDir.getChildFile ("roundtrip_ir.wav");
    write (file, ir);
    const auto error = IrImport::apply (file, proc.state());
    std::printf ("IR import: %s\n", error.isEmpty() ? "ok" : error.toRawUTF8());
    const auto got = proc.reverbSection().currentParams (120.0);
    std::printf ("  space %.2f (original %.2f), decay rate %.2f, brightness %.2f (original %.2f), distance %.2f, predelay %.1f ms\n",
                 got.space, original.space, got.decayRate, got.brightness, original.brightness, got.distance, got.predelayMs);
    for (double f : { 125.0, 250.0, 500.0, 1000.0, 2000.0, 4000.0, 8000.0 })
        std::printf ("  %5.0f Hz: original %.2f s, imported %.2f s\n", f, tp::ReverbEngine::targetDecay (original, f),
                     tp::ReverbEngine::targetDecay (got, f));
    for (int b = 0; b < 6; ++b)
        std::printf ("  EQ band %d: %s %.0f Hz %+.1f dB\n", b + 1, got.outputEq[(size_t) b].enabled ? "on " : "off",
                     got.outputEq[(size_t) b].freq, got.outputEq[(size_t) b].gainDb);

    juce::AudioBuffer<float> sweep (2, (int) (fs * 4));
    for (int i = 0; i < sweep.getNumSamples(); ++i)
    {
        const double t = i / fs, phase = 2.0 * juce::MathConstants<double>::pi * 20.0 * 4.0 / std::log (1000.0) * (std::exp (t / 4.0 * std::log (1000.0)) - 1.0);
        sweep.setSample (0, i, (float) (0.5 * std::sin (phase)));
        sweep.setSample (1, i, (float) (0.5 * std::sin (phase)));
    }
    const auto sweepFile = outDir.getChildFile ("sweep.wav");
    write (sweepFile, sweep);
    const auto sweepError = IrImport::apply (sweepFile, proc.state());
    std::printf ("sweep: %s\n", sweepError.isEmpty() ? "ACCEPTED (wrong)" : sweepError.toRawUTF8());
}

juce::TabbedButtonBar* findTabs (juce::Component* root)
{
    for (auto* c : root->getChildren())
    {
        if (auto* t = dynamic_cast<juce::TabbedButtonBar*> (c))
            return t;
        if (auto* t = findTabs (c))   // the editor holds the main view, which holds the tabs
            return t;
    }
    return nullptr;
}

juce::Button* findButton (juce::Component* root, const juce::String& text)
{
    for (auto* c : root->getChildren())
    {
        if (auto* b = dynamic_cast<juce::Button*> (c); b != nullptr && b->getButtonText() == text)
            return b;
        if (auto* b = findButton (c, text))
            return b;
    }
    return nullptr;
}

// A button on the tab that shows (the Delay and the Reverb both have an "EQ" button).
juce::Button* findShowingButton (juce::Component* root, const juce::String& text)
{
    for (auto* c : root->getChildren())
    {
        if (auto* b = dynamic_cast<juce::Button*> (c); b != nullptr && b->isShowing() && b->getButtonText() == text)
            return b;
        if (auto* b = findShowingButton (c, text))
            return b;
    }
    return nullptr;
}

void shoot (TransposeProcessor& proc, juce::Component& editor, const juce::File& file)
{
    constexpr double fs = 48000.0;
    constexpr int block = 256;
    juce::AudioBuffer<float> buffer (2, block);
    juce::MidiBuffer midi;
    int n = 0;
    for (int b = 0; b < (int) (3.2 * fs / block); ++b)
    {
        for (int i = 0; i < block; ++i, ++n)
            buffer.setSample (0, i, pluck (n, fs)), buffer.setSample (1, i, buffer.getSample (0, i));
        proc.processBlock (buffer, midi);
        if (b % 8 == 0)
            pump (1);
    }
    pump (100);
    file.deleteFile();
    juce::FileOutputStream out (file);
    // at the normal size (1080 x 740), whatever window size the user's settings give the editor
    const float scale = (float) MainView::width / (float) juce::jmax (1, editor.getWidth());
    juce::PNGImageFormat().writeImageToStream (editor.createComponentSnapshot (editor.getLocalBounds(), true, scale), out);
    std::printf ("saved %s\n", file.getFullPathName().toRawUTF8());
}
} // namespace

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI gui;
    const juce::File outDir (argc > 1 ? juce::String (argv[1]) : juce::File::getCurrentWorkingDirectory().getFullPathName());
    outDir.createDirectory();

    TransposeProcessor proc;
    proc.setPlayConfigDetails (2, 2, 48000.0, 256);
    proc.prepareToPlay (48000.0, 256);
    std::unique_ptr<juce::AudioProcessorEditor> editor (proc.createEditor());
    // All displays, including the opening Doubler and its meters, require a visible peer.
    editor->setTopLeftPosition (-4000, -4000);
    editor->addToDesktop (juce::ComponentPeer::windowIsTemporary);
    editor->setVisible (true);

    set (proc, "doubler", 1.0f);
    set (proc, "takes", 0.0f);
    shoot (proc, *editor, outDir.getChildFile ("double.png"));

    set (proc, "takes", 2.0f);
    shoot (proc, *editor, outDir.getChildFile ("quad.png"));

    set (proc, "mode", 1.0f);
    shoot (proc, *editor, outDir.getChildFile ("studio.png"));

    set (proc, "doubler", 0.0f);
    shoot (proc, *editor, outDir.getChildFile ("off.png"));

    // the Reverb tab, with a few bands in both EQs
    set (proc, "mode", 0.0f);
    set (proc, "doubler", 1.0f);
    set (proc, "reverbOn", 1.0f);
    set (proc, "rvMix", 40.0f);
    set (proc, "rvSpace", 62.0f);
    set (proc, "rvDk1On", 1.0f);
    set (proc, "rvDk1Factor", 160.0f);
    set (proc, "rvDk4On", 1.0f);
    set (proc, "rvDk4Factor", 50.0f);
    if (auto* tabs = findTabs (editor.get()))
        tabs->setCurrentTabIndex (MainView::tabReverb);
    shoot (proc, *editor, outDir.getChildFile ("reverb.png"));

    // Vintage style: its Type, Era and Movement work
    set (proc, "rvStyle", 1.0f);
    shoot (proc, *editor, outDir.getChildFile ("reverb-vintage.png"));

    // Spring style, Decay EQ band 4 bypassed
    set (proc, "rvStyle", 4.0f);
    set (proc, "rvDk4Byp", 1.0f);
    shoot (proc, *editor, outDir.getChildFile ("reverb-spring.png"));

    // the Delay tab: Space Tape style, two filters, an XLFO moving filter 2
    set (proc, "rvStyle", 0.0f);
    set (proc, "rvDk4Byp", 0.0f);
    set (proc, "delayOn", 1.0f);
    set (proc, "dlMix", 40.0f);
    set (proc, "dlFeedback", 55.0f);
    set (proc, "dlMode", 2.0f);   // ping-pong
    set (proc, "dlTime2", 250.0f);
    set (proc, "dlLink", 0.0f);
    set (proc, "dlFlt1On", 1.0f);
    set (proc, "dlFlt1Freq", 150.0f);
    set (proc, "dlFlt2On", 1.0f);
    set (proc, "dlFlt2Shape", 2.0f);
    set (proc, "dlFlt2Freq", 1200.0f);
    set (proc, "dlFlt2Q", 3.0f);
    set (proc, "dlFlt6On", 1.0f);
    set (proc, "dlFlt6Freq", 5000.0f);
    set (proc, "dlLfo1On", 1.0f);
    set (proc, "dlLfo1Rate", 0.7f);
    proc.delaySection().setSlotRouting (0, 1, "dlFlt2Freq");
    set (proc, "dlSlot1Amount", 35.0f);
    proc.delaySection().setSlotRouting (1, 1, "dlFeedback");
    set (proc, "dlSlot2Amount", 20.0f);
    if (auto* tabs = findTabs (editor.get()))
        tabs->setCurrentTabIndex (MainView::tabDelay);
    pump (200);
    shoot (proc, *editor, outDir.getChildFile ("delay.png"));

    // Rhythm mode with a tap pattern, in the tap view, on the Style tab
    set (proc, "dlMode", 3.0f);
    set (proc, "dlTime", 600.0f);
    const float pattern[][3] = { { 25.0f, -6.0f, -60.0f }, { 37.5f, -3.0f, 60.0f }, { 62.5f, -9.0f, -30.0f }, { 75.0f, -4.0f, 30.0f } };
    for (int k = 0; k < 4; ++k)
    {
        set (proc, "dlTap" + juce::String (k + 1) + "On", 1.0f);
        set (proc, "dlTap" + juce::String (k + 1) + "Pos", pattern[k][0]);
        set (proc, "dlTap" + juce::String (k + 1) + "Level", pattern[k][1]);
        set (proc, "dlTap" + juce::String (k + 1) + "Pan", pattern[k][2]);
    }
    if (auto* b = findButton (editor.get(), "Taps"))
        b->triggerClick();
    if (auto* b = findButton (editor.get(), "Style"))
        b->triggerClick();
    pump (200);
    shoot (proc, *editor, outDir.getChildFile ("delay-taps.png"));

    // an envelope generator selected, and an XY pad
    set (proc, "dlEg1On", 1.0f);
    set (proc, "dlXy1On", 1.0f);
    proc.delaySection().setSlotRouting (2, 1 + tp::mod::firstEg, "dlWet");
    if (auto* b = findButton (editor.get(), "Taps"))
        b->triggerClick();
    if (auto* b = findButton (editor.get(), "Time"))
        b->triggerClick();
    pump (200);
    shoot (proc, *editor, outDir.getChildFile ("delay-eg.png"));

    // the Reverb moved by the Delay tab's XLFO (modulation marks by Space and Mix)
    proc.delaySection().setSlotRouting (3, 1, "rvSpace");
    proc.delaySection().setSlotRouting (4, 1 + tp::mod::firstEg, "rvMix");
    if (auto* tabs = findTabs (editor.get()))
        tabs->setCurrentTabIndex (MainView::tabReverb);
    pump (200);
    shoot (proc, *editor, outDir.getChildFile ("reverb-mod.png"));

    // the Studio render tab, before a file is dropped
    set (proc, "transpose", -2.0f);
    if (auto* tabs = findTabs (editor.get()))
        tabs->setCurrentTabIndex (MainView::tabStudio);
    pump (200);
    shoot (proc, *editor, outDir.getChildFile ("studio-render.png"));

    // the Compressor tab
    set (proc, "transpose", 0.0f);
    set (proc, "delayOn", 0.0f);
    set (proc, "reverbOn", 0.0f);
    set (proc, "doubler", 0.0f);
    set (proc, "compOn", 1.0f);
    set (proc, "cpStyle", 9.0f);   // Opto
    set (proc, "cpThreshold", -26.0f);
    set (proc, "cpRatio", 4.0f);
    set (proc, "cpKnee", 12.0f);
    set (proc, "cpAttack", 5.0f);
    set (proc, "cpRelease", 150.0f);
    set (proc, "cpUpThreshold", -50.0f);
    set (proc, "cpUpRatio", 1.5f);
    set (proc, "cpAutoGain", 2.0f);
    if (auto* tabs = findTabs (editor.get()))
        tabs->setCurrentTabIndex (MainView::tabCompressor);
    pump (200);
    shoot (proc, *editor, outDir.getChildFile ("compressor.png"));

    // its Side chain tab: a low cut and a bell on the mid
    set (proc, "cpSc1On", 1.0f);
    set (proc, "cpSc1Freq", 120.0f);
    set (proc, "cpSc1Slope", 3.0f);
    set (proc, "cpSc3On", 1.0f);
    set (proc, "cpSc3Freq", 2500.0f);
    set (proc, "cpSc3Gain", 6.0f);
    set (proc, "cpSc3Q", 1.5f);
    set (proc, "cpSc3Place", 3.0f);
    if (auto* b = findButton (editor.get(), "Side chain"))
        b->triggerClick();
    pump (200);
    shoot (proc, *editor, outDir.getChildFile ("compressor-sidechain.png"));

    // the Delay's EQ: a low cut, a dip, a lift on one side and a high cut
    set (proc, "compOn", 0.0f);
    set (proc, "delayOn", 1.0f);
    set (proc, "dlMode", 2.0f);
    set (proc, "dlTime", 375.0f);
    const std::tuple<int, int, float, float, int> delayBands[] = { { 1, 3, 120.0f, 0.0f, 0 }, { 3, 0, 500.0f, -6.0f, 0 },
                                                                   { 5, 0, 3000.0f, 5.0f, 2 }, { 8, 4, 7000.0f, 0.0f, 0 } };
    for (const auto& [band, type, freq, gain, place] : delayBands)
    {
        const juce::String n = "dlOq" + juce::String (band);
        set (proc, n + "On", 1.0f);
        set (proc, n + "Type", (float) type);
        set (proc, n + "Freq", freq);
        set (proc, n + "Gain", gain);
        set (proc, n + "Place", (float) place);
    }
    if (auto* tabs = findTabs (editor.get()))
        tabs->setCurrentTabIndex (MainView::tabDelay);
    pump (50);   // the tab switches a moment later
    if (auto* b = findShowingButton (editor.get(), "EQ"))
        b->triggerClick();
    pump (200);
    shoot (proc, *editor, outDir.getChildFile ("delay-eq.png"));
    if (auto* b = findShowingButton (editor.get(), "EQ"))   // back to the echo and filter views
        b->triggerClick();

    // the Reverb's EQ: a low cut and a wide dip
    set (proc, "delayOn", 0.0f);
    set (proc, "reverbOn", 1.0f);
    set (proc, "rvOq1On", 1.0f);
    set (proc, "rvOq1Type", 3.0f);
    set (proc, "rvOq1Freq", 200.0f);
    set (proc, "rvOq1Slope", 3.0f);
    set (proc, "rvOq4On", 1.0f);
    set (proc, "rvOq4Freq", 1500.0f);
    set (proc, "rvOq4Gain", -5.0f);
    set (proc, "rvOq4Q", 0.5f);
    if (auto* tabs = findTabs (editor.get()))
        tabs->setCurrentTabIndex (MainView::tabReverb);
    pump (50);
    if (auto* b = findShowingButton (editor.get(), "EQ"))
        b->triggerClick();
    pump (200);
    shoot (proc, *editor, outDir.getChildFile ("reverb-eq.png"));
    if (auto* b = findShowingButton (editor.get(), "EQ"))
        b->triggerClick();

    // the Tremolo tab: Standard with the right side a quarter cycle ahead, then Harmonic
    set (proc, "reverbOn", 0.0f);
    set (proc, "tremOn", 1.0f);
    set (proc, "tmDepth", 70.0f);
    set (proc, "tmRate", 4.0f);
    set (proc, "tmStereo", 90.0f);
    if (auto* tabs = findTabs (editor.get()))
        tabs->setCurrentTabIndex (MainView::tabTremolo);
    pump (200);
    shoot (proc, *editor, outDir.getChildFile ("tremolo.png"));
    set (proc, "tmType", 3.0f);
    set (proc, "tmStereo", 0.0f);
    set (proc, "tmDepth", 85.0f);
    pump (200);
    shoot (proc, *editor, outDir.getChildFile ("tremolo-harmonic.png"));

    // the Fuzz tab: Velvet with a clear bloom
    set (proc, "tremOn", 0.0f);
    set (proc, "fuzzOn", 1.0f);
    set (proc, "fzBloom", 80.0f);
    set (proc, "fzBloomTime", 200.0f);
    if (auto* tabs = findTabs (editor.get()))
        tabs->setCurrentTabIndex (MainView::tabFuzz);
    pump (200);
    shoot (proc, *editor, outDir.getChildFile ("fuzz.png"));
    set (proc, "fuzzOn", 0.0f);

    // the Envelope filter tab: the classic resonant low pass, opened by the picks
    set (proc, "envFilterOn", 1.0f);
    set (proc, "efResonance", 70.0f);
    set (proc, "efFrom", 300.0f);
    set (proc, "efTo", 2500.0f);
    set (proc, "efSens", -6.0f);
    if (auto* tabs = findTabs (editor.get()))
        tabs->setCurrentTabIndex (MainView::tabFilter);
    pump (200);
    shoot (proc, *editor, outDir.getChildFile ("envelope-filter.png"));
    editor->removeFromDesktop();

    editor.reset();
    irCheck (proc, outDir);
    return 0;
}
