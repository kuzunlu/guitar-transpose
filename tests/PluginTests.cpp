// Tests of the whole plugin, as a host would run it: every section together, the order switch, Trails, the safety
// limiter, the tail length, modulation reaching the Reverb, saved state (new and old), section presets, mono tracks,
// other sample rates and block sizes, and long silent tails.
// A new instance loads the user's Default preset, so every test first puts every setting back to its default. Preset
// files are only written to a temporary folder.

#include "IrImport.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include "OutputEqView.h"
#include "PluginEditor.h"
#include "PluginProcessor.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>

namespace
{
struct Juce
{
    juce::ScopedJuceInitialiser_GUI gui;
};

// A plugin with every setting at its default, prepared like a host does.
struct Plugin
{
    Juce juce;
    std::unique_ptr<TransposeProcessor> proc = std::make_unique<TransposeProcessor>();
    double fs;
    int block;

    explicit Plugin(double sampleRate = 48000.0, int blockSize = 512, int channels = 2) : fs(sampleRate), block(blockSize)
    {
        for (auto* p : proc->getParameters())
            p->setValueNotifyingHost(p->getDefaultValue());
        proc->state().state.removeChild(proc->state().state.getChildWithName("DelayMod"), nullptr);
        proc->midiLearn().clear(-1);         // the user's saved MIDI links (in memory only; nothing is saved)
        proc->midiLearn().setEnabled(true);
        proc->history().clear();
        proc->setPlayConfigDetails(channels, channels, fs, block);
        proc->prepareToPlay(fs, block);
    }

    void set(const juce::String& id, float value)
    {
        auto* p = proc->state().getParameter(id);
        REQUIRE(p != nullptr);
        p->setValueNotifyingHost(p->convertTo0to1(value));
    }
    float get(const juce::String& id) { return proc->state().getRawParameterValue(id)->load(); }

    // Runs a signal through in blocks (both channels the same, or channel 0 only on a mono track).
    juce::AudioBuffer<float> run(const std::vector<float>& in, int blockSize = 0)
    {
        if (blockSize <= 0)
            blockSize = block;
        const int channels = proc->getTotalNumOutputChannels();
        juce::AudioBuffer<float> out(channels, (int) in.size());
        juce::MidiBuffer midi;
        for (int start = 0; start < (int) in.size(); start += blockSize)
        {
            const int n = std::min(blockSize, (int) in.size() - start);
            juce::AudioBuffer<float> b(channels, n);
            for (int ch = 0; ch < channels; ++ch)
                for (int i = 0; i < n; ++i)
                    b.setSample(ch, i, in[(size_t) (start + i)]);
            proc->processBlock(b, midi);
            for (int ch = 0; ch < channels; ++ch)
                out.copyFrom(ch, start, b, ch, 0, n);
        }
        return out;
    }
};

std::vector<float> noise(double seconds, double fs, float amplitude = 0.3f, uint32_t seed = 1)
{
    std::vector<float> x((size_t) (seconds * fs));
    for (auto& v : x)
    {
        seed = seed * 1664525u + 1013904223u;
        v = amplitude * ((float) (seed >> 8) / 8388608.0f - 1.0f);
    }
    return x;
}

std::vector<float> impulse(double seconds, double fs, float amplitude = 0.5f)
{
    std::vector<float> x((size_t) (seconds * fs), 0.0f);
    x[0] = amplitude;
    return x;
}

double energy(const juce::AudioBuffer<float>& b, double fromSec, double toSec, double fs)
{
    double e = 0.0;
    for (int ch = 0; ch < b.getNumChannels(); ++ch)
        for (int i = (int) (fromSec * fs); i < std::min(b.getNumSamples(), (int) (toSec * fs)); ++i)
            e += (double) b.getSample(ch, i) * b.getSample(ch, i);
    return e;
}

bool finite(const juce::AudioBuffer<float>& b)
{
    for (int ch = 0; ch < b.getNumChannels(); ++ch)
        for (int i = 0; i < b.getNumSamples(); ++i)
            if (! std::isfinite(b.getSample(ch, i)))
                return false;
    return true;
}

float peak(const juce::AudioBuffer<float>& b)
{
    float m = 0.0f;
    for (int ch = 0; ch < b.getNumChannels(); ++ch)
        m = std::max(m, b.getMagnitude(ch, 0, b.getNumSamples()));
    return m;
}
} // namespace

TEST_CASE("Plugin: with every section off, the sound passes through untouched (only delayed by the reported latency)")
{
    Plugin p;
    const auto x = noise(0.5, p.fs);
    const auto out = p.run(x);
    const int latency = p.proc->getLatencySamples();
    INFO("latency " << latency);
    CHECK(latency == 0);
    float diff = 0.0f;
    for (int i = latency; i < out.getNumSamples(); ++i)
        diff = std::max(diff, std::abs(out.getSample(0, i) - x[(size_t) (i - latency)]));
    CHECK(diff == 0.0f);
}

TEST_CASE("Plugin: the order switch puts the Delay before or after the Reverb")
{
    for (int order : { 0, 1 })
    {
        Plugin p;
        p.set("delayOn", 1.0f);
        p.set("dlOutput", 12.0f);   // the delay makes it 4 x louder
        p.set("reverbOn", 1.0f);
        p.set("rvMix", 0.0f);       // the reverb passes it on unchanged
        p.set("fxOrder", (float) order);
        p.run(noise(0.3, p.fs, 0.1f));
        const float reverbIn = p.proc->sectionLevels[TransposeProcessor::levelReverb].in.load();
        const float delayIn = p.proc->sectionLevels[TransposeProcessor::levelDelay].in.load();
        INFO("order " << order << ": delay in " << delayIn << ", reverb in " << reverbIn);
        if (order == 0)
            CHECK(reverbIn > 3.0f * delayIn);   // the reverb gets the delay's louder output
        else
            CHECK(delayIn < 0.2f);              // the delay gets the reverb's (unchanged) output, not the louder one
    }
}

TEST_CASE("Plugin: Live transpose is 2 ms late down, 7 ms up, and in tune (in both Modes)")
{
    const float mode = GENERATE(0.0f, 1.0f);   // Mode only changes the Doubler
    for (float semitones : { -2.0f, -5.0f, 3.0f })
    {
        Plugin p;
        p.set("mode", mode);
        p.set("transpose", semitones);
        std::vector<float> x((size_t) (p.fs * 2.0));
        for (size_t i = 0; i < x.size(); ++i)
            x[i] = 0.3f * (float) std::sin(2.0 * juce::MathConstants<double>::pi * 196.0 * (double) i / p.fs);
        const auto out = p.run(x);
        // the transpose engine's latency only: the Doubler is off, so its 12 samples (PLAN 16) do not count
        CHECK(p.proc->getLatencySamples() == (semitones > 0 ? 336 : 96));

        double first = -1.0, last = -1.0;
        int count = 0;
        const float* y = out.getReadPointer(1);   // the right side: the same as the left
        for (int i = (int) p.fs; i < (int) (p.fs * 1.8); ++i)
            if (y[i - 1] < 0.0f && y[i] >= 0.0f)
            {
                const double t = (i - 1) + y[i - 1] / (double) (y[i - 1] - y[i]);
                if (first < 0.0)
                    first = t;
                last = t;
                ++count;
            }
        const double freq = (count - 1) * p.fs / (last - first);
        const double cents = 1200.0 * std::log2(freq / (196.0 * std::pow(2.0, semitones / 12.0)));
        INFO(semitones << " st: " << freq << " Hz, " << cents << " cents");
        CHECK(std::abs(cents) < 1.0);
        CHECK(finite(out));
    }
}

TEST_CASE("Plugin: Transpose Mix keeps the dry whole up to 50 % and the shifted sound whole from 50 %, like the Delay")
{
    std::vector<float> x(48000);
    for (size_t i = 0; i < x.size(); ++i)
        x[i] = 0.3f * (float) std::sin(2.0 * juce::MathConstants<double>::pi * 196.0 * (double) i / 48000.0);
    auto at = [&x](float mix)
    {
        Plugin p;
        p.set("transpose", -2.0f);
        p.set("mix", mix);
        return p.run(x);
    };
    const auto wet = at(100.0f), dry = at(0.0f), quarter = at(25.0f), threeQuarters = at(75.0f);
    double worst = 0.0;
    for (int i = 4800; i < (int) x.size(); ++i)   // after the fade-in
    {
        worst = std::max(worst, std::abs((double) quarter.getSample(0, i) - (dry.getSample(0, i) + 0.5 * wet.getSample(0, i))));
        worst = std::max(worst, std::abs((double) threeQuarters.getSample(0, i) - (0.5 * dry.getSample(0, i) + wet.getSample(0, i))));
    }
    CHECK(worst < 1e-4);
}

TEST_CASE("Plugin: Studio render turns a recorded DI file into a transposed one, lined up with it")
{
    Plugin p;
    const auto folder = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("GuitarToolsRenderTests");
    folder.deleteRecursively();
    folder.createDirectory();
    auto& job = p.proc->studioRender();
    job.folderOverride = folder;

    // a mono DI: one plucked note
    const double fs = 48000.0;
    juce::AudioBuffer<float> di(1, (int) (fs * 2.0));
    di.clear();
    for (int i = (int) (0.5 * fs); i < di.getNumSamples(); ++i)
    {
        const double t = i / fs - 0.5;
        di.setSample(0, i, (float) (0.4 * std::exp(-2.0 * t) * std::sin(2.0 * juce::MathConstants<double>::pi * 110.0 * t)));
    }
    const auto source = folder.getChildFile("My DI.wav");
    {
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream>(source);
        auto writer = wav.createWriterFor(stream, juce::AudioFormatWriterOptions{}.withSampleRate(fs).withNumChannels(1).withBitsPerSample(24));
        REQUIRE(writer != nullptr);
        writer->writeFromAudioSampleBuffer(di, 0, di.getNumSamples());
    }

    REQUIRE(job.start(source, { -2.0, 0.0, 3500.0, 1.2 }));
    CHECK_FALSE(job.start(source, { -2.0, 0.0, 3500.0, 1.2 }));   // one at a time
    for (int i = 0; i < 600 && job.running(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    REQUIRE_FALSE(job.running());
    INFO(job.error());
    REQUIRE(job.result().existsAsFile());
    CHECK(job.result().getFileName() == "My DI -2 st.wav");
    CHECK(job.result().isAChildOf(folder));

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(job.result()));
    REQUIRE(reader != nullptr);
    CHECK(reader->lengthInSamples == di.getNumSamples());
    CHECK(reader->numChannels == 1);
    CHECK(reader->sampleRate == fs);
    juce::AudioBuffer<float> out(1, (int) reader->lengthInSamples);
    reader->read(&out, 0, out.getNumSamples(), 0, true, false);
    // in tune (zero crossings) and nothing before the note
    double first = -1.0, last = -1.0;
    int count = 0;
    for (int i = (int) (0.8 * fs); i < (int) (1.6 * fs); ++i)
        if (out.getSample(0, i - 1) < 0.0f && out.getSample(0, i) >= 0.0f)
        {
            const double t = (i - 1) + out.getSample(0, i - 1) / (double) (out.getSample(0, i - 1) - out.getSample(0, i));
            if (first < 0.0)
                first = t;
            last = t;
            ++count;
        }
    const double cents = 1200.0 * std::log2((count - 1) * fs / (last - first) / (110.0 * std::pow(2.0, -2.0 / 12.0)));
    INFO(cents << " cents");
    CHECK(std::abs(cents) < 1.0);
    CHECK(out.getMagnitude(0, 0, (int) (0.49 * fs)) < 1e-3f);

    // a file that is not audio
    const auto text = folder.getChildFile("notes.wav");
    text.replaceWithText("not audio");
    REQUIRE(job.start(text, { -2.0, 0.0, 3500.0, 1.2 }));
    for (int i = 0; i < 100 && job.running(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    CHECK(job.error().isNotEmpty());
    CHECK_FALSE(job.result().existsAsFile());
    folder.deleteRecursively();
}

TEST_CASE("Plugin: Trails let the echoes and the room ring out when a section is switched off or bypassed")
{
    const bool useBypass = GENERATE(false, true);
    for (const char* section : { "delay", "reverb" })
        for (bool trails : { false, true })
        {
            Plugin p;
            const bool isDelay = juce::String(section) == "delay";
            p.set(isDelay ? "delayOn" : "reverbOn", 1.0f);
            if (isDelay)
            {
                p.set("dlTime", 100.0f);
                p.set("dlFeedback", 60.0f);
                p.set("dlMix", 50.0f);
                p.set("dlTrails", trails ? 1.0f : 0.0f);
            }
            else
            {
                p.set("rvSpace", 70.0f);
                p.set("rvMix", 50.0f);
                p.set("rvTrails", trails ? 1.0f : 0.0f);
            }
            p.run(std::vector<float>((size_t) (p.fs * 0.1), 0.0f));   // a section switched on fades in first
            p.run(impulse(0.05, p.fs));
            // switch it off (or bypass the plugin) right after the note
            if (useBypass)
                p.set("bypass", 1.0f);
            else
                p.set(isDelay ? "delayOn" : "reverbOn", 0.0f);
            const auto after = p.run(std::vector<float>((size_t) (p.fs * 1.0), 0.0f));
            const double tail = energy(after, 0.2, 1.0, p.fs);
            INFO(section << (useBypass ? ", bypassed" : ", switched off") << (trails ? ", trails" : ", no trails") << ": tail energy " << tail);
            if (trails)
                CHECK(tail > 1e-4);
            else
                CHECK(tail == 0.0);
            CHECK(finite(after));
        }
}

TEST_CASE("Plugin: with Trails, a section stops once its tail is silent")
{
    Plugin p;
    p.set("delayOn", 1.0f);
    p.set("dlTime", 50.0f);
    p.set("dlFeedback", 30.0f);
    p.set("dlNoise", 30.0f);   // tape hiss on every repeat must not keep it going for ever
    p.set("dlTrails", 1.0f);
    p.run(impulse(0.05, p.fs));
    p.set("delayOn", 0.0f);
    p.run(std::vector<float>((size_t) (p.fs * 0.2), 0.0f));
    CHECK(p.proc->delaySection().isRunning());    // still ringing out
    p.run(std::vector<float>((size_t) (p.fs * 3.0), 0.0f));   // the echoes and the hiss die out
    CHECK(! p.proc->delaySection().isRunning());  // stopped: no CPU
    // switched on again, a new note is repeated as usual
    p.set("delayOn", 1.0f);
    p.run(std::vector<float>((size_t) (p.fs * 0.1), 0.0f));
    const auto out = p.run(impulse(0.2, p.fs));
    const int latency = p.proc->getLatencySamples();
    // the default style (Studio Tape) softens the click a little: its echo peaks near 50 ms
    float echo = 0.0f;
    for (int i = latency + (int) (0.045 * p.fs); i < latency + (int) (0.06 * p.fs); ++i)
        echo = std::max(echo, std::abs(out.getSample(0, i)));
    INFO("first echo after switching on again " << echo);
    CHECK(echo > 0.05f);
    CHECK(finite(out));
}

TEST_CASE("Plugin: with Trails, the reverb stops once its tail is silent")
{
    Plugin p;
    p.set("reverbOn", 1.0f);
    p.set("rvSpace", 40.0f);
    p.set("rvTrails", 1.0f);
    p.run(impulse(0.05, p.fs));
    p.set("reverbOn", 0.0f);
    p.run(std::vector<float>((size_t) (p.fs * 0.2), 0.0f));
    CHECK(p.proc->reverbSection().isRunning());
    p.run(std::vector<float>((size_t) (p.fs * 12.0), 0.0f));
    CHECK(! p.proc->reverbSection().isRunning());
}

TEST_CASE("Plugin: Feedback goes up to 100 %, no more")
{
    Plugin p;
    p.set("dlFeedback", 200.0f);
    CHECK(p.get("dlFeedback") == 100.0f);
}

TEST_CASE("Plugin: the safety limiter keeps full feedback under -0.3 dB, and can be switched off")
{
    for (bool limiter : { true, false })
    {
        Plugin p;
        p.set("delayOn", 1.0f);
        p.set("dlTime", 30.0f);
        p.set("dlFeedback", 100.0f);
        p.set("dlMix", 100.0f);
        p.set("dlOutput", 12.0f);
        p.set("safetyLimiter", limiter ? 1.0f : 0.0f);
        const auto out = p.run(noise(2.0, p.fs, 0.8f));
        INFO((limiter ? "limiter on" : "limiter off") << ": peak " << peak(out));
        CHECK(finite(out));
        if (limiter)
            CHECK(peak(out) <= tp::SafetyLimiter::ceiling + 1e-6f);
        else
            CHECK(peak(out) > 1.0f);
    }
}

TEST_CASE("Plugin: the tail length follows the reverb and the delay")
{
    Plugin p;
    CHECK(p.proc->getTailLengthSeconds() == 0.0);
    p.set("reverbOn", 1.0f);
    p.set("rvSpace", 50.0f);
    const double reverb = p.proc->getTailLengthSeconds();
    CHECK(reverb > 0.5);
    CHECK(reverb < 15.0);
    p.set("delayOn", 1.0f);
    p.set("dlTime", 500.0f);
    p.set("dlFeedback", 50.0f);
    const double both = p.proc->getTailLengthSeconds();
    // 0.5 s x 1.34 x (log(0.001) / log(0.5) + 1) = 7.35 s of repeats on top
    CHECK(std::abs(both - reverb - 7.35) < 0.05);
    p.set("dlFreeze", 1.0f);
    CHECK(p.proc->getTailLengthSeconds() == 60.0);
}

TEST_CASE("Plugin: an XLFO from the Delay tab moves the Reverb, even with the Delay off")
{
    Plugin p;
    p.set("reverbOn", 1.0f);
    p.set("rvMix", 50.0f);
    p.set("dlLfo1On", 1.0f);
    p.set("dlLfo1Rate", 2.0f);
    p.proc->delaySection().setSlotRouting(0, 1, "rvMix");
    p.set("dlSlot1Amount", 100.0f);
    float lowest = 1.0f, highest = 0.0f;
    juce::MidiBuffer midi;
    for (int b = 0; b < (int) (p.fs * 1.0 / p.block); ++b)
    {
        juce::AudioBuffer<float> buf(2, p.block);
        buf.clear();
        p.proc->processBlock(buf, midi);
        const float mix = p.proc->reverbSection().currentParams(120.0, true).mix;
        lowest = std::min(lowest, mix);
        highest = std::max(highest, mix);
    }
    INFO("the reverb's Mix went from " << lowest << " to " << highest);
    CHECK(lowest < 0.05f);    // 50 % - 100 % of the range, clamped at 0
    CHECK(highest > 0.95f);
    CHECK(p.proc->reverbSection().currentParams(120.0, false).mix == 0.5f);   // the setting itself stays
}

TEST_CASE("Plugin: saved state comes back exactly, with the modulation's data")
{
    Plugin a;
    a.set("delayOn", 1.0f);
    a.set("dlMode", 2.0f);
    a.set("dlTime", 333.0f);
    a.set("dlFlt3On", 1.0f);
    a.set("dlFlt3Freq", 1234.0f);
    a.set("dlTap5On", 1.0f);
    a.set("dlTap5Pos", 42.0f);
    a.set("dlOversampling", 3.0f);
    a.set("reverbOn", 1.0f);
    a.set("rvStyle", 4.0f);
    a.set("dlLfo2On", 1.0f);
    a.proc->delaySection().setSlotRouting(7, 2, "dlFlt3Freq");
    a.proc->delaySection().setStep(1, 3, { 0.75f, tp::mod::square, 0.25f, true });
    a.proc->delaySection().setSourceName(2, "Wah");

    juce::MemoryBlock saved;
    a.proc->getStateInformation(saved);
    Plugin b;
    b.proc->setStateInformation(saved.getData(), (int) saved.getSize());

    for (auto* param : a.proc->getParameters())
    {
        auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(param);
        INFO(ranged->getParameterID());
        CHECK(b.proc->getParameters()[param->getParameterIndex()]->getValue() == param->getValue());
    }
    auto& d = b.proc->delaySection();
    CHECK(d.slotSource(7) == 2);
    CHECK(d.slotTargetId(7) == "dlFlt3Freq");
    CHECK(d.step(1, 3) == tp::mod::Step { 0.75f, tp::mod::square, 0.25f, true });
    CHECK(d.sourceName(2) == "Wah");

    // and both sound the same
    const auto x = noise(0.5, a.fs);
    a.proc->reset();
    a.proc->prepareToPlay(a.fs, a.block);
    const auto outA = a.run(x), outB = b.run(x);
    float diff = 0.0f;
    for (int i = 0; i < outA.getNumSamples(); ++i)
        diff = std::max(diff, std::abs(outA.getSample(0, i) - outB.getSample(0, i)));
    INFO("largest difference " << diff);
    CHECK(diff < 1e-6f);
}

TEST_CASE("Plugin: a project saved by 0.2.0 (no Delay settings) opens with the Delay off and its defaults")
{
    Plugin p;
    // what 0.2.0 saved: the state tree with only the parameters it had
    juce::XmlElement old("TransposeState");
    auto add = [&old](const char* id, double v)
    {
        auto* e = old.createNewChildElement("PARAM");
        e->setAttribute("id", id);
        e->setAttribute("value", v);
    };
    add("reverbOn", 1.0);
    add("rvSpace", 77.0);
    add("rvStyle", 5.0);
    add("doubler", 1.0);
    juce::MemoryBlock block;
    juce::AudioProcessor::copyXmlToBinary(old, block);
    p.proc->setStateInformation(block.getData(), (int) block.getSize());
    CHECK(p.get("reverbOn") == 1.0f);
    CHECK(p.get("rvSpace") == 77.0f);
    CHECK(p.get("rvStyle") == 5.0f);
    CHECK(p.get("delayOn") == 0.0f);
    CHECK(p.get("dlTime") == 375.0f);
    CHECK(p.get("safetyLimiter") == 1.0f);
    CHECK(p.get("toneMatch") == 0.0f);   // saved before Tone match: it keeps its sound
    CHECK(p.get("compOn") == 0.0f);      // saved before the Compressor
    CHECK(p.get("cpFloor") == -100.0f);  // saved before the Floor: off, so it keeps its sound
    CHECK(Plugin().get("cpFloor") == -60.0f);   // a new instance starts with it on
    CHECK(p.get("cpMaxLookahead") == 0.0f);
    CHECK(p.get("cpOversampling") == 0.0f);
    CHECK(p.proc->delaySection().slotSource(0) == 0);
    const auto out = p.run(noise(0.5, p.fs));
    CHECK(finite(out));
}

TEST_CASE("Plugin: a project saved before 0.8.0 keeps its Vintage reverb; a new Vintage starts with the Hall")
{
    auto open = [](double style)
    {
        juce::XmlElement old("TransposeState");
        for (const auto& [id, v] : { std::pair { "reverbOn", 1.0 }, std::pair { "rvStyle", style } })
        {
            auto* e = old.createNewChildElement("PARAM");
            e->setAttribute("id", id);
            e->setAttribute("value", v);
        }
        juce::MemoryBlock block;
        juce::AudioProcessor::copyXmlToBinary(old, block);
        auto p = std::make_unique<Plugin>();
        p->proc->setStateInformation(block.getData(), (int) block.getSize());
        return p;
    };
    const auto vintage = open(1.0);
    CHECK(vintage->get("rvVintageType") == 3.0f);   // Classic, Clean, Chorus: the sound it had
    CHECK(vintage->get("rvEra") == 2.0f);
    CHECK(vintage->get("rvMovement") == 0.0f);
    const auto modern = open(0.0);   // it had no Vintage sound to keep
    CHECK(modern->get("rvVintageType") == 0.0f);
    CHECK(modern->get("rvEra") == 1.0f);

    // saved now, the settings come back as they are
    modern->set("rvStyle", 1.0f);
    modern->set("rvVintageType", 2.0f);
    modern->set("rvEra", 0.0f);
    modern->set("rvMovement", 1.0f);
    juce::MemoryBlock now;
    modern->proc->getStateInformation(now);
    Plugin again;
    again.proc->setStateInformation(now.getData(), (int) now.getSize());
    CHECK(again.get("rvVintageType") == 2.0f);
    CHECK(again.get("rvEra") == 0.0f);
    CHECK(again.get("rvMovement") == 1.0f);
}

TEST_CASE("Plugin: a project saved by 0.5.1 opens with the Reverb's Post EQ moved into its EQ, with its slots and MIDI links")
{
    Plugin p;
    juce::XmlElement old("TransposeState");
    auto add = [&old](const juce::String& id, double v)
    {
        auto* e = old.createNewChildElement("PARAM");
        e->setAttribute("id", id);
        e->setAttribute("value", v);
    };
    add("reverbOn", 1.0);
    // Post EQ band 1: a 24 dB/oct low cut (its Q was stored but did nothing); band 3: a dip on the mid
    for (const auto& [field, value] : { std::pair { "On", 1.0 }, { "Type", 3.0 }, { "Freq", 150.0 }, { "Q", 0.71 }, { "Slope", 3.0 } })
        add(juce::String("rvEq1") + field, value);
    for (const auto& [field, value] : { std::pair { "On", 1.0 }, { "Type", 0.0 }, { "Freq", 2500.0 }, { "Gain", -4.0 }, { "Q", 1.5 }, { "Place", 3.0 } })
        add(juce::String("rvEq3") + field, value);
    auto* mod = old.createNewChildElement("DelayMod");
    mod->setAttribute("s0src", 1);
    mod->setAttribute("s0dst", "rvEq3Freq");   // an XLFO moved the Post EQ's band 3
    auto* links = old.createNewChildElement("MIDI");
    links->setAttribute("links", "20:rvEq3Gain");
    links->setAttribute("enabled", 1);
    juce::MemoryBlock block;
    juce::AudioProcessor::copyXmlToBinary(old, block);
    p.proc->setStateInformation(block.getData(), (int) block.getSize());

    CHECK(p.get("rvOq1On") == 1.0f);
    CHECK(p.get("rvOq1Type") == (float) tp::OutputEqBand::lowCut);
    CHECK(p.get("rvOq1Freq") == 150.0f);
    CHECK(p.get("rvOq1Slope") == 3.0f);
    CHECK(std::abs(p.get("rvOq1Q") - 0.7071f) < 0.001f);   // a plain cut, as it sounded
    CHECK(p.get("rvOq3On") == 1.0f);
    CHECK(p.get("rvOq3Gain") == -4.0f);
    CHECK(std::abs(p.get("rvOq3Q") - 1.5f) < 0.001f);
    CHECK(p.get("rvOq3Place") == 3.0f);
    CHECK(p.get("rvOq2On") == 0.0f);
    CHECK(p.proc->delaySection().slotTargetId(0) == "rvOq3Freq");
    CHECK(p.proc->midiLearn().toTree().getProperty("links").toString() == "20:rvOq3Gain");
    // and the EQ is really on the reverb sound
    const auto params = p.proc->reverbSection().currentParams(120.0);
    CHECK(params.outputEq[0].enabled);
    CHECK(params.outputEq[2].placement == tp::OutputEqBand::mid);
}

TEST_CASE("Plugin: a project saved by 0.5.1 with the Delay's \"Filters after\" on gets those filters in the Delay's EQ")
{
    auto open = [](bool filtersAfter)
    {
        auto p = std::make_unique<Plugin>();
        juce::XmlElement old("TransposeState");
        auto add = [&old](const juce::String& id, double v)
        {
            auto* e = old.createNewChildElement("PARAM");
            e->setAttribute("id", id);
            e->setAttribute("value", v);
        };
        add("delayOn", 1.0);
        add("dlFiltersPost", filtersAfter ? 1.0 : 0.0);
        add("dlRouting", 2.0);   // per channel: filter 1 on the left line, filter 2 on the right
        for (const auto& [field, value] : { std::pair { "On", 1.0 }, { "Shape", 0.0 }, { "Freq", 3000.0 }, { "Slope", 2.0 }, { "Q", 0.7071 } })
            add(juce::String("dlFlt1") + field, value);   // a 24 dB/oct low pass
        for (const auto& [field, value] : { std::pair { "On", 1.0 }, { "Shape", 3.0 }, { "Freq", 800.0 }, { "Gain", 5.0 }, { "Q", 2.0 } })
            add(juce::String("dlFlt2") + field, value);   // a bell
        juce::MemoryBlock block;
        juce::AudioProcessor::copyXmlToBinary(old, block);
        p->proc->setStateInformation(block.getData(), (int) block.getSize());
        return p;
    };

    auto moved = open(true);
    auto& p = *moved;
    CHECK(p.get("dlOq1On") == 1.0f);
    CHECK(p.get("dlOq1Type") == (float) tp::OutputEqBand::highCut);
    CHECK(p.get("dlOq1Freq") == 3000.0f);
    CHECK(p.get("dlOq1Slope") == 3.0f);   // 24 dB/oct in the EQ's list
    CHECK(p.get("dlOq1Place") == (float) tp::OutputEqBand::left);
    CHECK(p.get("dlOq2On") == 1.0f);
    CHECK(p.get("dlOq2Type") == (float) tp::OutputEqBand::bell);
    CHECK(p.get("dlOq2Gain") == 5.0f);
    CHECK(std::abs(p.get("dlOq2Q") - 2.0f) < 0.001f);
    CHECK(p.get("dlOq2Place") == (float) tp::OutputEqBand::right);
    CHECK(p.get("dlFlt1On") == 0.0f);   // no longer in the loop as well
    CHECK(p.get("dlFlt2On") == 0.0f);

    auto kept = open(false);   // the filters were in the loop: they stay there
    CHECK(kept->get("dlFlt1On") == 1.0f);
    CHECK(kept->get("dlFlt2On") == 1.0f);
    CHECK(kept->get("dlOq1On") == 0.0f);
}

TEST_CASE("Plugin: a Reverb section preset saved by 0.5.1 loads its Post EQ into the Reverb's EQ")
{
    Plugin p;
    const auto folder = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("GuitarToolsPluginTests");
    folder.deleteRecursively();
    p.proc->presets().folderOverride = folder;
    juce::XmlElement old("GuitarToolsSection");
    old.setAttribute("section", "Reverb");
    old.setAttribute("name", "Old room");
    for (const auto& [id, value] : { std::pair { "rvSpace", 44.0 }, { "rvEq2On", 1.0 }, { "rvEq2Type", 2.0 }, { "rvEq2Freq", 800.0 },
                                     { "rvEq2Gain", 3.0 } })
    {
        auto* e = old.createNewChildElement("Param");
        e->setAttribute("id", id);
        e->setAttribute("value", value);
    }
    const auto file = folder.getChildFile("Old room.gtsection");
    REQUIRE(folder.createDirectory());
    REQUIRE(old.writeTo(file));
    REQUIRE(p.proc->presets().loadSection(file));
    CHECK(p.get("rvSpace") == 44.0f);
    CHECK(p.get("rvOq2On") == 1.0f);
    CHECK(p.get("rvOq2Type") == (float) tp::OutputEqBand::highShelf);
    CHECK(p.get("rvOq2Freq") == 800.0f);
    CHECK(p.get("rvOq2Gain") == 3.0f);
    folder.deleteRecursively();
}

TEST_CASE("Plugin: Tone match is a fixed EQ, old presets load without it, and Learn sets the pickup once")
{
    std::vector<float> x((size_t) (48000 * 1.5));
    for (size_t i = 0; i < x.size(); ++i)   // a few overtones of a held note
        for (int k = 1; k <= 12; ++k)
            x[i] += 0.3f / (float) k * (float) std::sin(2.0 * juce::MathConstants<double>::pi * 110.0 * k * (double) i / 48000.0);

    SECTION("the same settings always give the same sound; 0 % leaves it alone")
    {
        auto render = [&x](float amount)
        {
            Plugin p;
            p.set("transpose", -3.0f);
            p.set("toneMatch", amount);
            return p.run(x);
        };
        const auto a = render(100.0f), b = render(100.0f), off = render(0.0f);
        double diff = 0.0, change = 0.0;
        for (int i = 0; i < a.getNumSamples(); ++i)
        {
            diff = std::max(diff, (double) std::abs(a.getSample(0, i) - b.getSample(0, i)));
            change = std::max(change, (double) std::abs(a.getSample(0, i) - off.getSample(0, i)));
        }
        CHECK(diff == 0.0);
        CHECK(change > 1e-3);   // and it does something
    }
    SECTION("a preset saved before Tone match loads with it off")
    {
        Plugin p;
        const auto folder = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("GuitarToolsPluginTests");
        folder.deleteRecursively();
        p.proc->presets().folderOverride = folder;
        juce::XmlElement root("GuitarToolsPreset");
        root.setAttribute("name", "Old");
        auto* tree = root.createNewChildElement("TransposeState");
        auto* e = tree->createNewChildElement("PARAM");
        e->setAttribute("id", "transpose");
        e->setAttribute("value", -2.0);
        const auto file = folder.getChildFile("User").getChildFile("Old.gtpreset");
        file.getParentDirectory().createDirectory();
        REQUIRE(root.writeTo(file));
        REQUIRE(p.proc->presets().load(file));
        CHECK(p.get("transpose") == -2.0f);
        CHECK(p.get("toneMatch") == 0.0f);
        folder.deleteRecursively();
    }
    SECTION("Learn listens, sets Pickup and Resonance, and then stops")
    {
        Plugin p;
        auto& learner = p.proc->toneLearner();
        learner.start();
        CHECK(learner.listening());
        std::vector<float> long_((size_t) (48000 * 22.0));
        for (size_t i = 0; i < long_.size(); ++i)
            long_[i] = x[i % x.size()];
        p.run(long_);
        CHECK(learner.done());
        CHECK(learner.result().ok);
    }
}

TEST_CASE("Plugin: section presets change only their own section")
{
    Plugin p;
    const auto folder = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("GuitarToolsPluginTests");
    folder.deleteRecursively();
    p.proc->presets().folderOverride = folder;

    p.set("dlTime", 222.0f);
    p.set("dlMix", 61.0f);
    p.set("rvSpace", 33.0f);
    p.set("dlOq3On", 1.0f);
    p.set("dlOq3Freq", 700.0f);
    p.proc->delaySection().setSlotRouting(3, 1, "dlTime");
    REQUIRE(p.proc->presets().saveSection("Delay", "Test delay"));
    REQUIRE(p.proc->presets().sectionPresets("Delay").size() == 1);

    p.set("dlTime", 900.0f);
    p.set("dlMix", 10.0f);
    p.set("rvSpace", 80.0f);
    p.set("dlOq3On", 0.0f);
    p.set("dlOq3Freq", 3000.0f);
    p.proc->delaySection().setSlotRouting(3, 0, {});
    REQUIRE(p.proc->presets().loadSection(p.proc->presets().sectionPresets("Delay")[0]));
    CHECK(p.get("dlTime") == 222.0f);
    CHECK(p.get("dlMix") == 61.0f);
    CHECK(p.get("dlOq3On") == 1.0f);   // the Output EQ is part of the section
    CHECK(p.get("dlOq3Freq") == 700.0f);
    CHECK(p.get("rvSpace") == 80.0f);   // the Reverb is not touched
    CHECK(p.proc->delaySection().slotSource(3) == 1);
    CHECK(p.proc->delaySection().slotTargetId(3) == "dlTime");

    // a preset is a snapshot of everything, the Mix and the View switch too
    p.set("dlView", 0.0f);
    REQUIRE(p.proc->presets().saveSection("Delay", "Test view off"));
    p.set("dlMix", 15.0f);
    p.set("dlView", 1.0f);
    p.proc->presets().loadSection(p.proc->presets().sectionPresets("Delay")[0]);
    CHECK(p.get("dlMix") == 61.0f);
    CHECK(p.get("dlView") == 1.0f);
    p.proc->presets().loadSection(p.proc->presets().sectionPresets("Delay")[1]);
    CHECK(p.get("dlView") == 0.0f);

    // a Reverb preset leaves the Delay alone
    REQUIRE(p.proc->presets().saveSection("Reverb", "Test room"));
    p.set("dlTime", 500.0f);
    p.set("rvSpace", 10.0f);
    p.proc->presets().loadSection(p.proc->presets().sectionPresets("Reverb")[0]);
    CHECK(p.get("rvSpace") == 80.0f);
    CHECK(p.get("dlTime") == 500.0f);
    folder.deleteRecursively();
}

TEST_CASE("Plugin: every factory preset plays without a problem")
{
    Plugin p;
    const auto folder = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("GuitarToolsPluginTests");
    folder.deleteRecursively();
    p.proc->presets().folderOverride = folder;
    const auto list = p.proc->presets().list();   // writes the factory presets into the temporary folder
    REQUIRE(! list.empty());
    for (const auto& e : list)
    {
        INFO(e.name.toStdString());
        REQUIRE(p.proc->presets().load(e.file));
        const auto out = p.run(noise(0.3, p.fs));
        CHECK(finite(out));
        CHECK(peak(out) < 4.0f);
    }
    folder.deleteRecursively();
}

TEST_CASE("Plugin: every section on, at every sample rate and with uneven block sizes")
{
    const double fs = GENERATE(44100.0, 48000.0, 96000.0, 192000.0);
    Plugin p(fs, 1024);
    for (const char* id : { "transposeOn", "doubler", "delayOn", "reverbOn", "dlLfo1On", "compOn", "envFilterOn", "tremOn" })
        p.set(id, 1.0f);
    p.set("cpOversampling", 2.0f);
    p.set("cpMaxLookahead", 2.0f);
    p.set("cpLookahead", 2.0f);
    p.set("transpose", -2.0f);
    p.set("dlOversampling", 3.0f);
    p.set("dlFeedback", 80.0f);
    p.set("dlMode", 3.0f);
    p.set("dlTap1On", 1.0f);
    p.proc->delaySection().setSlotRouting(0, 1, "dlFlt1Freq");
    p.set("dlFlt1On", 1.0f);
    const auto x = noise(1.0, fs, 0.3f);
    juce::AudioBuffer<float> out(2, (int) x.size());
    juce::MidiBuffer midi;
    // a host may send any block size up to the one it promised
    const int sizes[] = { 1024, 1, 37, 512, 333, 2, 1000 };
    int start = 0, k = 0;
    while (start < (int) x.size())
    {
        const int n = std::min(sizes[k++ % 7], (int) x.size() - start);
        juce::AudioBuffer<float> b(2, n);
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < n; ++i)
                b.setSample(ch, i, x[(size_t) (start + i)]);
        p.proc->processBlock(b, midi);
        for (int ch = 0; ch < 2; ++ch)
            out.copyFrom(ch, start, b, ch, 0, n);
        start += n;
    }
    INFO(fs << " Hz: peak " << peak(out));
    CHECK(finite(out));
    CHECK(peak(out) <= tp::SafetyLimiter::ceiling + 1e-6f);
    CHECK(energy(out, 0.5, 1.0, fs) > 1.0);
}

TEST_CASE("Plugin: the Delay and Reverb give the same sound for any block size")
{
    const double fs = GENERATE(44100.0, 96000.0);
    const auto x = noise(1.0, fs, 0.3f);
    juce::AudioBuffer<float> reference;
    for (int block : { 512, 1, 37, 4096 })
    {
        Plugin p(fs, 4096);
        p.set("delayOn", 1.0f);
        p.set("reverbOn", 1.0f);
        p.set("dlFeedback", 70.0f);
        p.set("dlStyle", 4.0f);
        const auto out = p.run(x, block);
        if (block == 512)
        {
            reference = out;
            continue;
        }
        float diff = 0.0f;
        for (int i = 0; i < out.getNumSamples(); ++i)
            diff = std::max(diff, std::abs(out.getSample(0, i) - reference.getSample(0, i)));
        INFO(fs << " Hz, block " << block << ": largest difference " << diff);
        CHECK(diff < 1e-5f);
    }
}

TEST_CASE("Plugin: a mono track plays (the Doubler, Delay and Reverb need stereo and stay out)")
{
    Plugin p(48000.0, 512, 1);
    for (const char* id : { "doubler", "delayOn", "reverbOn", "envFilterOn", "tremOn" })
        p.set(id, 1.0f);
    const auto out = p.run(noise(0.5, p.fs));
    CHECK(out.getNumChannels() == 1);
    CHECK(finite(out));
}

TEST_CASE("Plugin: long silent tails do not slow the plugin down")
{
    // Two plugins with the same settings: one keeps playing noise, the other's tails fade towards nothing. Very small
    // numbers in a fading tail can make a processor 3 to 10 times slower; timing on a desktop is noisy (other
    // programs, the CPU's clock), so they are measured in turns and the fastest of five runs is compared.
    Plugin playing, fading;
    for (auto* p : { &playing, &fading })
    {
        p->set("delayOn", 1.0f);
        p->set("dlFeedback", 95.0f);
        p->set("reverbOn", 1.0f);
        p->set("rvSpace", 100.0f);
        p->set("rvDecay", 400.0f);
    }
    auto timeOf = [](Plugin& p, const std::vector<float>& x)
    {
        const auto t0 = std::chrono::steady_clock::now();
        p.run(x);
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    };
    const auto loudInput = noise(1.0, fading.fs, 0.5f);
    const std::vector<float> silence((size_t) (fading.fs * 1.0), 0.0f);
    timeOf(fading, loudInput);
    timeOf(fading, std::vector<float>((size_t) (fading.fs * 20.0), 0.0f));
    double loud = 1e9, quiet = 1e9;
    for (int i = 0; i < 5; ++i)
    {
        loud = std::min(loud, timeOf(playing, loudInput));
        quiet = std::min(quiet, timeOf(fading, silence));
    }
    std::printf("1 s of noise: %.3f s, 1 s of fading tail: %.3f s (fastest of five)\n", loud, quiet);
    CHECK(quiet < 3.0 * loud);
}

// ---------------------------------------------------------------- MIDI, tempo, undo, IR, rate changes

namespace
{
void pump(int ms)
{
    juce::MessageManager::getInstance()->runDispatchLoopUntil(ms);
}

// A host's song position: a tempo, where the song is, playing or not.
struct Head final : public juce::AudioPlayHead
{
    double bpm = 120.0, ppq = 0.0;
    bool playing = false;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo info;
        info.setBpm(bpm);
        info.setPpqPosition(ppq);
        info.setIsPlaying(playing);
        return info;
    }
};

// The Delay without colour: clean saturation, no wobble, hiss or tone changes, no oversampling, echoes only.
void cleanDelay(Plugin& p)
{
    for (auto [id, v] : std::initializer_list<std::pair<const char*, float>> {
             { "delayOn", 1.0f }, { "dlSatType", 0.0f }, { "dlLoopSat", 0.0f }, { "dlOutSat", 0.0f }, { "dlWobble", 0.0f },
             { "dlFlutter", 0.0f }, { "dlNoise", 0.0f }, { "dlLowCut", 20.0f }, { "dlHighCut", 20000.0f }, { "dlLowGain", 0.0f },
             { "dlLowDecay", 0.0f }, { "dlMidGain", 0.0f }, { "dlMidDecay", 0.0f }, { "dlHighGain", 0.0f }, { "dlHighDecay", 0.0f },
             { "dlOversampling", 0.0f }, { "dlMix", 100.0f }, { "dlFeedback", 0.0f } })
        p.set(id, v);
}

// Where the loudest sample is after the plugin's latency, in ms.
double loudestMs(Plugin& p, const juce::AudioBuffer<float>& out)
{
    const int latency = p.proc->getLatencySamples();
    int best = latency;
    for (int i = latency; i < out.getNumSamples(); ++i)
        if (std::abs(out.getSample(0, i)) > std::abs(out.getSample(0, best)))
            best = i;
    return (best - latency) * 1000.0 / p.fs;
}

juce::AudioBuffer<float> runWithMidi(Plugin& p, int samples, const juce::MidiBuffer& midi)
{
    juce::AudioBuffer<float> b(2, samples);
    b.clear();
    juce::MidiBuffer m(midi);
    p.proc->processBlock(b, m);
    return b;
}
} // namespace

TEST_CASE("Plugin: MIDI notes open a MIDI-triggered envelope, and close it")
{
    Plugin p;
    p.set("dlEg1On", 1.0f);
    p.set("dlEg1Trigger", 1.0f);
    p.set("dlEg1Attack", 10.0f);
    p.set("dlEg1Decay", 50.0f);
    p.set("dlEg1Sustain", 60.0f);
    p.set("dlEg1Release", 100.0f);
    const auto out = (size_t) tp::mod::firstEg;
    juce::MidiBuffer on, off, none;
    on.addEvent(juce::MidiMessage::noteOn(1, 60, (juce::uint8) 100), 0);
    off.addEvent(juce::MidiMessage::noteOff(1, 60), 0);
    runWithMidi(p, 512, on);
    for (int i = 0; i < 20; ++i)
        runWithMidi(p, 512, none);   // about 0.2 s: past the attack and decay
    CHECK(std::abs(p.proc->delaySection().sourceValue[out].load() - 0.6f) < 0.01f);
    runWithMidi(p, 512, off);
    for (int i = 0; i < 20; ++i)
        runWithMidi(p, 512, none);
    CHECK(p.proc->delaySection().sourceValue[out].load() == 0.0f);
}

TEST_CASE("Plugin: MIDI controllers and pitch bend drive the MIDI sources")
{
    Plugin p;
    p.set("dlMidi1On", 1.0f);
    p.set("dlMidi1Input", 4.0f);   // a controller
    p.set("dlMidi1CC", 74.0f);
    p.set("dlMidi2On", 1.0f);
    p.set("dlMidi2Input", 1.0f);   // pitch bend
    juce::MidiBuffer m;
    m.addEvent(juce::MidiMessage::controllerEvent(1, 74, 100), 10);
    m.addEvent(juce::MidiMessage::pitchWheel(1, 0), 20);
    runWithMidi(p, 512, m);
    CHECK(std::abs(p.proc->delaySection().sourceValue[(size_t) tp::mod::firstMidi].load() - 100.0f / 127.0f) < 1e-4f);
    CHECK(std::abs(p.proc->delaySection().sourceValue[(size_t) tp::mod::firstMidi + 1].load() + 1.0f) < 1e-4f);
}

TEST_CASE("Plugin: a MIDI program change with a bank select reaches the preset loader")
{
    Plugin p;
    int got = -1;
    p.proc->midiLearn().onProgramChange = [&got](int n) { got = n; };
    juce::MidiBuffer m;
    m.addEvent(juce::MidiMessage::controllerEvent(1, 0, 1), 0);
    m.addEvent(juce::MidiMessage::programChange(1, 5), 1);
    runWithMidi(p, 512, m);
    pump(200);
    CHECK(got == 1 * 128 + 5);
}

TEST_CASE("Plugin: MIDI Learn links a CC to the control touched last, and the CC moves it")
{
    Plugin p;
    auto& learn = p.proc->midiLearn();
    learn.setLearning(true);
    auto* feedback = p.proc->state().getParameter("dlFeedback");
    feedback->beginChangeGesture();   // the user touches Feedback
    feedback->endChangeGesture();
    juce::MidiBuffer m;
    m.addEvent(juce::MidiMessage::controllerEvent(1, 20, 0), 0);
    runWithMidi(p, 512, m);
    learn.setLearning(false);
    pump(100);
    juce::MidiBuffer move;
    move.addEvent(juce::MidiMessage::controllerEvent(1, 20, 127), 0);
    runWithMidi(p, 512, move);
    pump(200);
    CHECK(p.get("dlFeedback") == 100.0f);   // CC 127: the top of the range
    learn.clear(-1);
}

TEST_CASE("Plugin: synced times follow the song tempo")
{
    for (double bpm : { 120.0, 90.0 })
    {
        Plugin p;
        Head head;
        head.bpm = bpm;
        p.proc->setPlayHead(&head);
        cleanDelay(p);
        p.set("dlSync", 5.0f);   // 1/4
        const auto out = p.run(impulse(1.0, p.fs));
        const double expected = 60000.0 / bpm;
        INFO(bpm << " bpm: echo at " << loudestMs(p, out) << " ms, expected " << expected);
        CHECK(std::abs(loudestMs(p, out) - expected) < 0.05);
        p.set("dlNote", 1.0f);   // dotted
        p.run(std::vector<float>((size_t) (p.fs * 1.5), 0.0f));   // Tape mode glides to the new time first
        const auto dotted = p.run(impulse(1.2, p.fs));
        CHECK(std::abs(loudestMs(p, dotted) - 1.5 * expected) < 0.05);
        p.proc->setPlayHead(nullptr);
    }
}

TEST_CASE("Plugin: a synced XLFO follows the song position, and the reverb's synced predelay the tempo")
{
    Plugin p;
    Head head;
    head.playing = true;
    head.ppq = 2.0;   // half a bar in
    p.proc->setPlayHead(&head);
    p.set("dlLfo1On", 1.0f);
    p.set("dlLfo1Sync", 5.0f);   // 1 bar
    p.set("reverbOn", 1.0f);
    p.set("rvPredelaySync", 2.0f);   // 1/8
    runWithMidi(p, 64, {});
    CHECK(std::abs(p.proc->delaySection().sourceValue[0].load() + 1.0f) < 0.01f);   // the default wave is at its low point
    CHECK(std::abs(p.proc->reverbSection().currentParams(p.proc->reverbSection().lastBpm.load()).predelayMs - 250.0f) < 0.01f);
    p.proc->setPlayHead(nullptr);
}

TEST_CASE("Plugin: Undo, Redo and A/B bring back the modulation's data too")
{
    Plugin p;
    auto& d = p.proc->delaySection();
    auto& h = p.proc->history();
    h.clear();
    d.setSlotRouting(2, 1, "dlTime");
    d.setStep(0, 1, { -0.5f, tp::mod::linear, 0.0f, false });
    h.snapshot();
    CHECK(h.canUndo());
    h.undo();
    CHECK(d.slotSource(2) == 0);
    CHECK(d.step(0, 1).value == -1.0f);   // back to the default wave
    h.redo();
    CHECK(d.slotTargetId(2) == "dlTime");
    CHECK(d.step(0, 1).value == -0.5f);

    // A holds the routing, B gets a different one
    h.switchTo(1);
    d.setSlotRouting(2, 0, {});
    h.snapshot();
    h.switchTo(0);
    CHECK(d.slotTargetId(2) == "dlTime");
    h.switchTo(1);
    CHECK(d.slotSource(2) == 0);
}

TEST_CASE("Plugin: an impulse response sets the reverb, and a sine sweep is refused")
{
    Plugin p;
    const auto folder = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("GuitarToolsPluginTests");
    folder.createDirectory();
    auto write = [&](const juce::File& f, const juce::AudioBuffer<float>& b)
    {
        f.deleteFile();
        juce::WavAudioFormat wav;
        auto stream = f.createOutputStream();
        if (auto writer = std::unique_ptr<juce::AudioFormatWriter>(wav.createWriterFor(stream.release(), p.fs, 2, 24, {}, 0)))
            writer->writeFromAudioSampleBuffer(b, 0, b.getNumSamples());
    };
    // our own reverb's impulse response, with known settings
    tp::ReverbParams original;
    original.mix = 1.0f;
    original.space = 0.6f;
    tp::ReverbEngine engine;
    engine.prepare(p.fs, 512);
    engine.setParams(original);
    juce::AudioBuffer<float> ir(2, (int) (p.fs * 6));
    ir.clear();
    ir.setSample(0, 0, 1.0f);
    ir.setSample(1, 0, 1.0f);
    for (int start = 0; start < ir.getNumSamples(); start += 512)
    {
        float* ch[] = { ir.getWritePointer(0, start), ir.getWritePointer(1, start) };
        engine.process(ch, ch, std::min(512, ir.getNumSamples() - start));
    }
    const auto file = folder.getChildFile("ir.wav");
    write(file, ir);
    CHECK(IrImport::apply(file, p.proc->state()).isEmpty());
    CHECK(p.get("reverbOn") == 1.0f);
    const auto got = p.proc->reverbSection().currentParams(120.0);
    INFO("decay at 1 kHz: original " << tp::ReverbEngine::targetDecay(original, 1000.0) << " s, imported " << tp::ReverbEngine::targetDecay(got, 1000.0) << " s");
    CHECK(std::abs(tp::ReverbEngine::targetDecay(got, 1000.0) / tp::ReverbEngine::targetDecay(original, 1000.0) - 1.0) < 0.15);

    juce::AudioBuffer<float> sweep(2, (int) (p.fs * 4));
    for (int i = 0; i < sweep.getNumSamples(); ++i)
    {
        const double t = i / p.fs, k = std::log(1000.0);
        const auto v = (float) (0.5 * std::sin(2.0 * juce::MathConstants<double>::pi * 20.0 * 4.0 / k * (std::exp(t / 4.0 * k) - 1.0)));
        sweep.setSample(0, i, v);
        sweep.setSample(1, i, v);
    }
    const auto sweepFile = folder.getChildFile("sweep.wav");
    write(sweepFile, sweep);
    CHECK(IrImport::apply(sweepFile, p.proc->state()).isNotEmpty());
    folder.deleteRecursively();
}

TEST_CASE("Plugin: the host changes the sample rate in the middle of a session")
{
    Plugin p(48000.0, 512);
    cleanDelay(p);
    p.set("dlTime", 100.0f);
    p.set("reverbOn", 1.0f);
    p.set("rvMix", 0.0f);
    p.run(noise(0.5, p.fs));
    for (double rate : { 96000.0, 44100.0 })
    {
        p.fs = rate;
        p.block = 256;
        p.proc->prepareToPlay(rate, 256);
        const auto out = p.run(impulse(0.4, rate));
        INFO(rate << " Hz: echo at " << loudestMs(p, out) << " ms");
        CHECK(std::abs(loudestMs(p, out) - 100.0) < 0.05);
        CHECK(finite(out));
    }
}

// ---------------------------------------------------------------- the Compressor (PLAN 19)

namespace
{
std::vector<float> sine(double seconds, double fs, double dbfs, double freq = 1000.0)
{
    std::vector<float> x((size_t) (seconds * fs));
    const double a = std::pow(10.0, dbfs / 20.0);
    for (size_t i = 0; i < x.size(); ++i)
        x[i] = (float) (a * std::sin(2.0 * juce::MathConstants<double>::pi * freq * (double) i / fs));
    return x;
}

// The highest sample of channel 0 between two times, in dBFS.
double peakDb(const juce::AudioBuffer<float>& b, double fromSec, double toSec, double fs)
{
    const int from = (int) (fromSec * fs), to = std::min(b.getNumSamples(), (int) (toSec * fs));
    return juce::Decibels::gainToDecibels((double) b.getMagnitude(0, from, to - from), -200.0);
}

// The Compressor as a plain curve: on, Clean, hard knee, fast times.
void plainCompressor(Plugin& p, float threshold, float ratio)
{
    p.set("compOn", 1.0f);
    p.set("cpThreshold", threshold);
    p.set("cpRatio", ratio);
    p.set("cpKnee", 0.0f);
    p.set("cpAttack", 0.1f);
    p.set("cpRelease", 20.0f);
}

// Runs main (both channels) and a side-chain signal through a plugin whose side-chain input is on, in blocks, with
// MIDI events (sample, message) and, if given, a playing song position that moves on with every block.
juce::AudioBuffer<float> runWithSideChain(Plugin& p, const std::vector<float>& main, const std::vector<float>& side,
                                          const std::vector<std::pair<int, juce::MidiMessage>>& events = {}, Head* head = nullptr)
{
    const int total = p.proc->getTotalNumInputChannels();
    juce::AudioBuffer<float> out(2, (int) main.size());
    for (int start = 0; start < (int) main.size(); start += p.block)
    {
        const int n = std::min(p.block, (int) main.size() - start);
        juce::AudioBuffer<float> b(std::max(2, total), n);
        for (int i = 0; i < n; ++i)
        {
            b.setSample(0, i, main[(size_t) (start + i)]);
            b.setSample(1, i, main[(size_t) (start + i)]);
            for (int ch = 2; ch < total; ++ch)
                b.setSample(ch, i, side.empty() ? 0.0f : side[(size_t) (start + i)]);
        }
        juce::MidiBuffer midi;
        for (const auto& [at, msg] : events)
            if (at >= start && at < start + n)
                midi.addEvent(msg, at - start);
        if (head != nullptr)
            head->ppq = start / p.fs * head->bpm / 60.0;
        p.proc->processBlock(b, midi);
        for (int ch = 0; ch < 2; ++ch)
            out.copyFrom(ch, start, b, ch, 0, n);
    }
    return out;
}

void enableSideChain(Plugin& p)
{
    auto layout = p.proc->getBusesLayout();
    layout.inputBuses.getReference(1) = juce::AudioChannelSet::stereo();
    REQUIRE(p.proc->setBusesLayout(layout));
    REQUIRE(p.proc->getTotalNumInputChannels() == 4);
    p.proc->prepareToPlay(p.fs, p.block);
}
} // namespace

TEST_CASE("Plugin: a section adds latency only while it is on; off or bypassed, the plugin has none")
{
    Plugin p;
    auto latency = [&p]
    {
        p.run(noise(0.02, p.fs));   // the latency follows the settings at the next block
        return p.proc->getLatencySamples();
    };
    CHECK(latency() == 0);   // Transpose is on but at 0 st: it does nothing
    p.set("cpMaxLookahead", 3.0f);   // 5 ms
    p.set("cpOversampling", 2.0f);   // 4x
    CHECK(latency() == 0);           // the Compressor is off
    p.set("compOn", 1.0f);
    const int compressor = latency();
    INFO("compressor " << compressor);
    CHECK(compressor == p.proc->compressorSection().engineLatency());
    CHECK(compressor > 240);         // 5 ms and the filters
    p.set("transpose", -2.0f);
    const int withTranspose = latency();
    CHECK(withTranspose > compressor);
    p.set("doubler", 1.0f);
    const int all = latency();
    CHECK(all > withTranspose);
    p.set("bypass", 1.0f);
    CHECK(latency() == 0);
    p.set("bypass", 0.0f);
    CHECK(latency() == all);
    p.set("transposeOn", 0.0f);
    p.set("doubler", 0.0f);
    CHECK(latency() == compressor);
    p.set("compOn", 0.0f);
    CHECK(latency() == 0);
}

TEST_CASE("Plugin: the Compressor on but not compressing passes the sound on, delayed by its latency")
{
    Plugin p;
    p.set("compOn", 1.0f);
    p.set("cpRatio", 1.0f);
    p.set("cpMaxLookahead", 3.0f);
    p.set("cpOversampling", 2.0f);   // 4x
    std::vector<float> tones((size_t) p.fs);
    for (size_t i = 0; i < tones.size(); ++i)
        tones[i] = (float) (0.2 * std::sin(2.0 * juce::MathConstants<double>::pi * 1000.0 * (double) i / p.fs)
                            + 0.1 * std::sin(2.0 * juce::MathConstants<double>::pi * 3100.0 * (double) i / p.fs));
    p.run(noise(0.1, p.fs));
    const int latency = p.proc->getLatencySamples();
    auto out = p.run(tones);
    float diff = 0.0f;
    for (int i = (int) (0.2 * p.fs); i < out.getNumSamples(); ++i)
        diff = std::max(diff, std::abs(out.getSample(0, i) - tones[(size_t) (i - latency)]));
    INFO("largest difference with 4x oversampling " << diff);
    CHECK(diff < 1e-4f);   // the filters' ripple (measured 2e-5, -84 dB); one sample out of line would be 0.04

    // without oversampling the compressor at ratio 1 is exact
    p.set("cpOversampling", 0.0f);
    p.run(noise(0.1, p.fs));
    const int latency1x = p.proc->getLatencySamples();
    CHECK(latency1x == 240);
    out = p.run(tones);
    diff = 0.0f;
    for (int i = (int) (0.2 * p.fs); i < out.getNumSamples(); ++i)
        diff = std::max(diff, std::abs(out.getSample(0, i) - tones[(size_t) (i - latency1x)]));
    CHECK(diff < 1e-6f);
}

TEST_CASE("Plugin: switching a section or the bypass fades without a click, though the latency changes")
{
    // A smooth wave bends very little from one sample to the next (its second difference is tiny); a click, a jump
    // between two time lines, is a sudden bend many times larger.
    for (const char* control : { "compOn", "transposeOn", "doubler", "bypass" })
    {
        Plugin p;
        const std::string name(control);
        plainCompressor(p, -30.0f, 10.0f);   // about 20 dB less
        p.set("cpMaxLookahead", 3.0f);       // with latency
        p.set("cpOversampling", 2.0f);
        p.set("compOn", name == "compOn" ? 0.0f : 1.0f);
        p.set("transpose", -2.0f);
        p.set("transposeOn", name == "transposeOn" ? 0.0f : 1.0f);
        p.set("doubler", name == "doubler" ? 0.0f : 1.0f);
        const float off = name == "bypass" ? 1.0f : 0.0f;
        p.set(control, off);

        const auto x = sine(3.0, p.fs, -6.0, 200.0);
        const int third = (int) x.size() / 3;
        auto part = [&](int k) { return std::vector<float>(x.begin() + k * third, x.begin() + (k + 1) * third); };
        const auto a = p.run(part(0));
        const int latencyOff = p.proc->getLatencySamples();
        p.set(control, 1.0f - off);
        const auto b = p.run(part(1));
        const int latencyOn = p.proc->getLatencySamples();
        p.set(control, off);
        const auto c = p.run(part(2));
        CHECK(p.proc->getLatencySamples() == latencyOff);
        CHECK(latencyOn > latencyOff);
        if (name == "compOn" || name == "bypass")
            CHECK(! p.proc->compressorSection().isRunning());   // faded out: no CPU

        std::vector<float> out;
        for (const auto* buf : { &a, &b, &c })
            out.insert(out.end(), buf->getReadPointer(0), buf->getReadPointer(0) + buf->getNumSamples());
        float bend = 0.0f;
        size_t at = 0;
        for (size_t i = (size_t) (0.1 * p.fs); i + 1 < out.size(); ++i)   // after the start
        {
            const float d2 = std::abs(out[i + 1] - 2.0f * out[i] + out[i - 1]);
            if (d2 > bend)
            {
                bend = d2;
                at = i;
            }
        }
        const double w = 2.0 * juce::MathConstants<double>::pi * 200.0 / p.fs;
        const float smooth = (float) (std::pow(10.0, -6.0 / 20.0) * w * w);   // the input's own largest bend
        INFO(control << ": latency " << latencyOff << " -> " << latencyOn << ", largest bend " << bend << " at "
                     << (double) at / p.fs << " s, the input's own " << smooth);
        CHECK(bend < 10.0f * smooth);
    }
}

TEST_CASE("Plugin: the Compressor's controls reach it in their own units")
{
    Plugin p;
    plainCompressor(p, -18.0f, 4.0f);
    const auto x = sine(1.0, p.fs, -6.0);
    // above the threshold the level rises 4 times slower: -18 + 12 / 4 = -15 dBFS
    CHECK(std::abs(peakDb(p.run(x), 0.8, 1.0, p.fs) + 15.0) < 0.05);
    p.set("cpGain", 3.0f);
    CHECK(std::abs(peakDb(p.run(x), 0.8, 1.0, p.fs) + 12.0) < 0.05);
    // Auto gain Static adds half of the change at 0 dBFS for a hard knee: (0 + 18) (1 - 1/4) / 2 = 6.75 dB
    p.set("cpGain", 0.0f);
    p.set("cpAutoGain", 1.0f);
    const auto params = p.proc->compressorSection().currentParams();
    CHECK(std::abs(tp::CompressorEngine::autoGainDb(params) - 6.75) < 1e-6);
    p.run(x);   // its make-up glides in
    CHECK(std::abs(peakDb(p.run(x), 0.8, 1.0, p.fs) - (-15.0 + 6.75)) < 0.05);

    // the rest of the mapping
    p.set("cpRatio", 100.0f);
    p.set("cpUpRatio", 3.0f);
    p.set("cpAttack", 0.005f);
    p.set("cpLookahead", 7.0f);
    p.set("cpMaxLookahead", 3.0f);   // 5 ms: the lookahead stops there
    p.set("cpMix", 150.0f);
    p.set("cpLink", 40.0f);
    p.set("cpSc2On", 1.0f);
    p.set("cpSc2Byp", 1.0f);
    p.set("cpSc6On", 1.0f);
    p.set("cpSc6Slope", 8.0f);
    p.set("cpSource", 3.0f);
    const auto q = p.proc->compressorSection().currentParams();
    CHECK(q.ratio == tp::CompressorParams::infinity);
    CHECK(q.upRatio == 3.0f);
    CHECK(q.attackMs == 0.005f);
    CHECK(q.lookaheadMs == 5.0f);
    CHECK(q.mix == 1.5f);
    CHECK(q.stereoLink == 0.4f);
    CHECK(! q.sideChainEq[1].enabled);   // bypassed
    CHECK(q.sideChainEq[5].enabled);
    CHECK(q.sideChainEq[5].type == tp::CompressorBand::highCut);
    CHECK(q.sideChainEq[5].slope == 96);
    CHECK(std::abs(q.sideChainEq[0].q - 0.7071f) < 1e-3f);   // the default stays a plain Butterworth cut
    CHECK(q.source == tp::CompressorParams::trigger);   // MIDI
    CHECK(q.autoGain == tp::CompressorParams::autoGainStatic);
}

TEST_CASE("Plugin: the Compressor's External source listens to the side-chain input")
{
    Plugin p;
    enableSideChain(p);
    plainCompressor(p, -20.0f, 10.0f);
    const auto quiet = sine(1.0, p.fs, -30.0), loud = sine(1.0, p.fs, 0.0, 300.0);
    // Internal: the quiet guitar is under the threshold, nothing changes
    CHECK(std::abs(peakDb(runWithSideChain(p, quiet, loud), 0.5, 1.0, p.fs) + 30.0) < 0.05);
    // External: the loud side chain is 20 dB over, so the guitar is 20 (1 - 1/10) = 18 dB quieter
    p.set("cpSource", 1.0f);
    CHECK(std::abs(peakDb(runWithSideChain(p, quiet, loud), 0.5, 1.0, p.fs) + 48.0) < 0.1);
    // and a silent side chain leaves it alone
    CHECK(std::abs(peakDb(runWithSideChain(p, quiet, {}), 0.5, 1.0, p.fs) + 30.0) < 0.05);
}

TEST_CASE("Plugin: MIDI notes and tempo pulses drive the Compressor")
{
    SECTION("notes held")
    {
        Plugin p;
        plainCompressor(p, -20.0f, 100.0f);   // infinity: a held note (0 dBFS) takes 20 dB off
        p.set("cpSource", 3.0f);
        const auto x = sine(1.5, p.fs, -20.0);
        const auto out = runWithSideChain(p, x, {},
                                          { { (int) (0.5 * p.fs), juce::MidiMessage::noteOn(1, 40, 0.8f) },
                                            { (int) (0.6 * p.fs), juce::MidiMessage::noteOn(3, 47, 0.8f) },
                                            { (int) (0.8 * p.fs), juce::MidiMessage::noteOff(1, 40) },
                                            { (int) (1.0 * p.fs), juce::MidiMessage::noteOff(3, 47) } });
        CHECK(std::abs(peakDb(out, 0.3, 0.5, p.fs) + 20.0) < 0.05);
        CHECK(std::abs(peakDb(out, 0.6, 1.0, p.fs) + 40.0) < 0.1);   // one note still held after 0.8 s
        CHECK(std::abs(peakDb(out, 1.2, 1.5, p.fs) + 20.0) < 0.05);
    }
    SECTION("tempo pulses, with the song playing and stopped")
    {
        for (bool playing : { true, false })
        {
            Plugin p;
            Head head;
            head.bpm = 120.0;
            head.playing = playing;
            p.proc->setPlayHead(&head);
            plainCompressor(p, -20.0f, 100.0f);
            p.set("cpSource", 2.0f);   // 1/4 notes, pulses a quarter of the beat long: on for 0 ... 0.125 s of every 0.5 s
            const auto out = runWithSideChain(p, sine(2.0, p.fs, -20.0), {}, {}, &head);
            INFO((playing ? "playing" : "stopped"));
            const double late = p.proc->getLatencySamples() / p.fs;   // the output comes this much after the input
            for (double beat : { 1.0 + late, 1.5 + late })
            {
                CHECK(std::abs(peakDb(out, beat + 0.02, beat + 0.12, p.fs) + 40.0) < 0.1);
                CHECK(std::abs(peakDb(out, beat + 0.3, beat + 0.5, p.fs) + 20.0) < 0.05);
            }
            p.proc->setPlayHead(nullptr);
        }
    }
}

TEST_CASE("Plugin: the Compressor works on a mono track")
{
    Plugin p(48000.0, 512, 1);
    plainCompressor(p, -18.0f, 4.0f);
    const auto out = p.run(sine(1.0, p.fs, -6.0));
    CHECK(out.getNumChannels() == 1);
    CHECK(std::abs(peakDb(out, 0.8, 1.0, p.fs) + 15.0) < 0.05);
}

TEST_CASE("Plugin: the Compressor gives the same sound for any block size")
{
    const auto x = noise(1.0, 48000.0, 0.3f);
    juce::AudioBuffer<float> reference;
    for (int block : { 512, 1, 37, 4096 })
    {
        Plugin p(48000.0, 4096);
        plainCompressor(p, -30.0f, 4.0f);
        p.set("cpStyle", 7.0f);          // Vari-Mu: the feedback loop
        p.set("cpOversampling", 2.0f);
        p.set("cpMaxLookahead", 2.0f);
        p.set("cpLookahead", 2.0f);
        p.set("cpAutoGain", 2.0f);       // Dynamic
        p.set("cpUpRatio", 2.0f);
        const auto out = p.run(x, block);
        if (block == 512)
        {
            reference = out;
            continue;
        }
        float diff = 0.0f;
        for (int i = 0; i < out.getNumSamples(); ++i)
            diff = std::max(diff, std::abs(out.getSample(0, i) - reference.getSample(0, i)));
        INFO("block " << block << ": largest difference " << diff);
        CHECK(diff < 1e-5f);
    }
}

TEST_CASE("Plugin: Compressor section presets change only the Compressor")
{
    Plugin p;
    const auto folder = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("GuitarToolsPluginTests");
    folder.deleteRecursively();
    p.proc->presets().folderOverride = folder;

    p.set("cpThreshold", -33.0f);
    p.set("cpMix", 70.0f);
    p.set("rvSpace", 33.0f);
    REQUIRE(p.proc->presets().saveSection("Compressor", "Test comp"));
    REQUIRE(p.proc->presets().sectionPresets("Compressor").size() == 1);
    p.set("cpThreshold", -10.0f);
    p.set("cpMix", 20.0f);
    p.set("rvSpace", 80.0f);
    p.set("compOn", 1.0f);
    REQUIRE(p.proc->presets().loadSection(p.proc->presets().sectionPresets("Compressor")[0]));
    CHECK(p.get("cpThreshold") == -33.0f);
    CHECK(p.get("cpMix") == 70.0f);
    CHECK(p.get("rvSpace") == 80.0f);   // the Reverb is not touched
    CHECK(p.get("compOn") == 1.0f);     // nor is the section's on switch

    p.set("cpMix", 15.0f);
    p.proc->presets().loadSection(p.proc->presets().sectionPresets("Compressor")[0]);
    CHECK(p.get("cpMix") == 70.0f);
    folder.deleteRecursively();
}

// ---------------------------------------------------------------- the window

namespace
{
template <typename T>
T* findChild(juce::Component* root)
{
    for (auto* c : root->getChildren())
    {
        if (auto* t = dynamic_cast<T*>(c))
            return t;
        if (auto* t = findChild<T>(c))
            return t;
    }
    return nullptr;
}

juce::Button* findButton(juce::Component* root, const juce::String& text)
{
    for (auto* c : root->getChildren())
    {
        if (auto* b = dynamic_cast<juce::Button*>(c); b != nullptr && b->getButtonText() == text)
            return b;
        if (auto* b = findButton(c, text))
            return b;
    }
    return nullptr;
}

// The editor in a real (off-screen) window, so its views run and mouse events reach it as from a real mouse.
struct Window
{
    Plugin& plugin;
    std::unique_ptr<juce::AudioProcessorEditor> editor;
    juce::int64 time = juce::Time::currentTimeMillis();

    explicit Window(Plugin& p) : plugin(p), editor(p.proc->createEditor())
    {
        editor->setTopLeftPosition(-4000, -4000);
        editor->addToDesktop(juce::ComponentPeer::windowIsTemporary);
        editor->setVisible(true);
        pump(50);
    }
    ~Window()
    {
        editor->removeFromDesktop();
        editor.reset();
    }

    void showTab(int tab)
    {
        findChild<juce::TabbedButtonBar>(editor.get())->setCurrentTabIndex(tab);
        pump(50);
    }

    // a mouse event at a point of a component (its own coordinates)
    void mouse(juce::Component& c, juce::Point<int> at, juce::ModifierKeys mods)
    {
        const auto pos = editor->getLocalPoint(&c, at).toFloat();
        editor->getPeer()->handleMouseEvent(juce::MouseInputSource::InputSourceType::mouse, pos, mods,
                                            juce::MouseInputSource::defaultPressure, juce::MouseInputSource::defaultOrientation, time);
        time += 20;
        pump(5);
    }
    void click(juce::Component& c, juce::Point<int> at, juce::ModifierKeys keys = {})
    {
        mouse(c, at, keys);
        mouse(c, at, keys.withFlags(juce::ModifierKeys::leftButtonModifier));
        mouse(c, at, keys);
    }
    void doubleClick(juce::Component& c, juce::Point<int> at)
    {
        click(c, at);
        click(c, at);
        time += 500;   // so the next click is not a third one
    }
    void drag(juce::Component& from, juce::Point<int> a, juce::Component& to, juce::Point<int> b, juce::ModifierKeys keys = {})
    {
        mouse(from, a, keys);
        mouse(from, a, keys.withFlags(juce::ModifierKeys::leftButtonModifier));
        const auto start = editor->getLocalPoint(&from, a), end = editor->getLocalPoint(&to, b);
        for (int i = 1; i <= 12; ++i)
        {
            const auto p = start + (end - start) * i / 12;
            mouse(*editor, p, keys.withFlags(juce::ModifierKeys::leftButtonModifier));
        }
        mouse(*editor, end, keys);
        time += 500;
    }
};
} // namespace

TEST_CASE("Plugin window: open while audio runs on another thread, on every tab, with the views and modulation live")
{
    Plugin p;
    for (const char* id : { "doubler", "delayOn", "reverbOn", "dlLfo1On", "dlEg1On", "dlXy1On", "compOn", "cpSc1On", "envFilterOn", "tremOn" })
        p.set(id, 1.0f);
    p.proc->delaySection().setSlotRouting(0, 1, "dlFlt1Freq");
    p.proc->delaySection().setSlotRouting(1, 1, "rvSpace");
    p.set("dlFlt1On", 1.0f);
    Window w(p);
    std::atomic<bool> stop { false };
    std::atomic<int> blocks { 0 };
    bool allFinite = true;
    std::thread audio([&]
    {
        const auto x = noise(0.02, p.fs, 0.3f);
        juce::AudioBuffer<float> b(2, 512);
        juce::MidiBuffer midi;
        while (! stop.load())
        {
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < 512; ++i)
                    b.setSample(ch, i, x[(size_t) (i % (int) x.size())]);
            p.proc->processBlock(b, midi);
            allFinite = allFinite && finite(b);
            ++blocks;
        }
    });
    for (int tab : { MainView::tabCompressor, MainView::tabFilter, MainView::tabTranspose, MainView::tabTremolo, MainView::tabDelay,
                     MainView::tabReverb, MainView::tabDelay })
    {
        w.showTab(tab);
        pump(600);
    }
    w.showTab(MainView::tabCompressor);   // and the Compressor's small tabs
    for (const char* name : { "Side chain", "Output", "Compression" })
    {
        findButton(w.editor.get(), name)->triggerClick();
        pump(300);
    }
    w.showTab(MainView::tabDelay);
    if (auto* taps = findButton(w.editor.get(), "Taps"))   // the tap view and the Style tab too
        taps->triggerClick();
    if (auto* style = findButton(w.editor.get(), "Style"))
        style->triggerClick();
    pump(600);
    stop = true;
    audio.join();
    INFO(blocks.load() << " blocks while the window ran");
    CHECK(blocks.load() > 50);
    CHECK(allFinite);
}

TEST_CASE("Plugin window: the mouse adds a tap, drags it, adds a filter, and drags a source onto a control")
{
    Plugin p;
    Window w(p);
    w.showTab(MainView::tabDelay);
    auto* echo = findChild<DelayEchoView>(w.editor.get());
    auto* filters = findChild<DelayFilterView>(w.editor.get());
    REQUIRE(echo != nullptr);
    REQUIRE(filters != nullptr);

    // the tap view: a double-click makes a tap where it was clicked
    findButton(w.editor.get(), "Taps")->triggerClick();
    pump(50);
    REQUIRE(echo->isTapMode());
    const auto area = echo->getLocalBounds();
    w.doubleClick(*echo, { area.getX() + area.getWidth() / 2, area.getY() + area.getHeight() / 2 });
    CHECK(p.get("dlTap1On") == 1.0f);
    const float pos = p.get("dlTap1Pos"), level = p.get("dlTap1Level");
    INFO("tap at " << pos << " %, " << level << " dB");
    CHECK(std::abs(pos - 50.0f) < 6.0f);
    // dragging it down makes it quieter
    const float before = p.get("dlTap1Level");
    // where the view draws the tap's dot (its plot: 38 px in from the left, 22 from the right, 6 from the top, 20 from
    // the bottom; -60 ... +6 dB from the bottom up)
    const float plotW = (float) area.getWidth() - 60.0f, plotH = (float) area.getHeight() - 26.0f;
    const auto dot = juce::Point<int>(juce::roundToInt(38.0f + plotW * pos / 100.0f),
                                      juce::roundToInt(6.0f + plotH - plotH * (before + 60.0f) / 66.0f));
    w.drag(*echo, dot, *echo, dot + juce::Point<int>(0, 40));
    CHECK(p.get("dlTap1Level") < before - 3.0f);

    // the filter view: a double-click in the middle makes a bell
    const auto f = filters->getLocalBounds();
    w.doubleClick(*filters, { f.getCentreX(), f.getCentreY() - 20 });
    CHECK(p.get("dlFlt1On") == 1.0f);
    CHECK(p.get("dlFlt1Shape") == 3.0f);
    CHECK(p.get("dlFlt1Gain") > 1.0f);

    // modulation: add XLFO 1, then drag its dot onto the Feedback slider
    p.set("dlLfo1On", 1.0f);
    pump(200);
    auto* panel = findChild<DelayModPanel>(w.editor.get());
    REQUIRE(panel != nullptr);
    findButton(w.editor.get(), "Time")->triggerClick();
    pump(50);
    juce::Slider* feedbackSlider = nullptr;
    std::function<void(juce::Component*)> scan = [&](juce::Component* root)
    {
        for (auto* c : root->getChildren())
        {
            if (auto* s = dynamic_cast<juce::Slider*>(c); s != nullptr && s->isShowing() && s->getTooltip().startsWith("Feedback\n"))
                feedbackSlider = s;
            scan(c);
        }
    };
    scan(w.editor.get());
    REQUIRE(feedbackSlider != nullptr);
    // the source list's first row: its dot sits 15 px in from the panel's left edge, under the "Modulation" title
    const juce::Point<int> sourceDot(8 + 2 + 8 + 7, 6 + 24 + 4 + 13);
    w.drag(*panel, sourceDot, *feedbackSlider, feedbackSlider->getLocalBounds().getCentre());
    pump(100);
    int routed = -1;
    for (int k = 0; k < tp::mod::slotCount; ++k)
        if (p.proc->delaySection().slotTargetId(k) == "dlFeedback")
            routed = k;
    CHECK(routed >= 0);
    if (routed >= 0)
        CHECK(p.proc->delaySection().slotSource(routed) == 1);
}

TEST_CASE("Plugin: Compressor Learn sets Threshold and Gain from what it heard")
{
    tp::CompressorParams params;
    params.ratio = 4.0f;
    params.kneeDb = 0.0f;
    SECTION("the worked example: every peak at -10 dBFS, 6 dB off, ratio 4:1, hard knee")
    {
        // (-10 - T) (1 - 1/4) = 6, so T = -18; every peak loses 6 dB, so the Gain is +6
        const auto r = CompressorSection::learn(params, std::vector<float>(1000, -10.0f), 6.0);
        REQUIRE(r.ok);
        CHECK(r.thresholdDb == -18.0f);
        CHECK(r.gainDb == 6.0f);
        // the Input level counts: 6 dB more going in moves the threshold up by 6 dB
        params.inputDb = 6.0f;
        CHECK(CompressorSection::learn(params, std::vector<float>(1000, -10.0f), 6.0).thresholdDb == -12.0f);
    }
    SECTION("the loudest notes are the 95th percentile, and silence does not count")
    {
        std::vector<float> levels(1000, -30.0f);
        for (size_t i = 0; i < 100; ++i)
            levels[i] = -10.0f;   // the loudest 10 %
        levels.insert(levels.end(), 2000, -80.0f);   // silence between the notes
        const auto r = CompressorSection::learn(params, levels, 6.0);
        REQUIRE(r.ok);
        CHECK(r.thresholdDb == -18.0f);
        // the quiet notes (-30) are under the threshold; the loud ones lose 6 dB: Gain = 6 x 10 % = 0.6
        CHECK(r.gainDb == 0.6f);
    }
    SECTION("it says why when it cannot")
    {
        CHECK(! CompressorSection::learn(params, std::vector<float>(50, -10.0f), 6.0).ok);   // half a second
        params.style = tp::CompressorParams::expander;
        CHECK(! CompressorSection::learn(params, std::vector<float>(1000, -10.0f), 6.0).ok);
        params.style = tp::CompressorParams::clean;
        params.ratio = 1.0f;
        const auto r = CompressorSection::learn(params, std::vector<float>(1000, -10.0f), 6.0);
        CHECK(! r.ok);
        CHECK(r.message.isNotEmpty());
    }
    SECTION("the button listens for 10 seconds of playing and sets the controls once")
    {
        Plugin p;
        p.set("cpKnee", 0.0f);
        Window w(p);
        w.showTab(MainView::tabCompressor);
        auto* button = findChild<CompressorLearnButton>(w.editor.get());
        REQUIRE(button != nullptr);
        button->tellUser = false;
        button->start(6.0);
        p.run(sine(10.5, p.fs, -10.0));   // a steady note: every 10 ms peak is -10 dBFS
        button->finish();
        INFO(button->lastMessage);
        CHECK(p.get("cpThreshold") == -18.0f);
        CHECK(p.get("cpGain") == 6.0f);
        CHECK(! p.proc->compressorSection().learning.load());
        // with Auto gain on it leaves the Gain alone
        p.set("cpGain", 0.0f);
        p.set("cpAutoGain", 2.0f);
        button->start(3.0);
        p.run(sine(10.5, p.fs, -10.0));
        button->finish();
        CHECK(p.get("cpThreshold") == -14.0f);   // (-10 - T) 0.75 = 3
        CHECK(p.get("cpGain") == 0.0f);
    }
}

TEST_CASE("Plugin window: the side-chain EQ adds a band with a double-click, drags it, and bypasses it")
{
    Plugin p;
    Window w(p);
    w.showTab(MainView::tabCompressor);
    findButton(w.editor.get(), "Side chain")->triggerClick();
    pump(50);
    auto* eq = findChild<CompressorEqView>(w.editor.get());
    REQUIRE(eq != nullptr);
    REQUIRE(eq->isShowing());
    const auto plot = eq->getLocalBounds().toFloat().reduced(8.0f).withTrimmedBottom(12.0f);

    // the middle of the width is 20 Hz x 1000^0.5 = 632 Hz; a quarter of the height up is +15 dB
    const juce::Point<int> at { (int) plot.getCentreX(), (int) (plot.getCentreY() - plot.getHeight() / 4.0f) };
    w.doubleClick(*eq, at);
    CHECK(p.get("cpSc1On") == 1.0f);
    CHECK(p.get("cpSc1Type") == (float) tp::CompressorBand::bell);
    CHECK(std::abs(p.get("cpSc1Freq") / 632.5f - 1.0f) < 0.02f);
    CHECK(std::abs(p.get("cpSc1Gain") - 15.0f) < 0.5f);

    // a third of the width to the right is 10 times the frequency
    const auto dot = eq->dotOf(0).toInt();
    w.drag(*eq, dot, *eq, dot + juce::Point<int>((int) (plot.getWidth() / 3.0f), 0));
    CHECK(std::abs(p.get("cpSc1Freq") / 6325.0f - 1.0f) < 0.03f);
    CHECK(std::abs(p.get("cpSc1Gain") - 15.0f) < 0.5f);

    // JUCE reads the keys from its own key state, not from the mouse event
    juce::ModifierKeys::currentModifiers = juce::ModifierKeys(juce::ModifierKeys::altModifier);
    w.click(*eq, eq->dotOf(0).toInt(), juce::ModifierKeys::altModifier);
    juce::ModifierKeys::currentModifiers = juce::ModifierKeys();
    CHECK(p.get("cpSc1Byp") == 1.0f);
    CHECK(! p.proc->compressorSection().currentParams().sideChainEq[0].enabled);

    // near the left edge: a low cut, in the next free band
    w.doubleClick(*eq, { (int) plot.getX() + 2, (int) plot.getCentreY() });
    CHECK(p.get("cpSc2On") == 1.0f);
    CHECK(p.get("cpSc2Type") == (float) tp::CompressorBand::lowCut);
}

TEST_CASE("Plugin window: the opening tab and meters run before the first tab change")
{
    Plugin p;
    Window w(p);
    p.set("doubler", 1.0f);
    REQUIRE(p.proc->doublerViewWanted.load());
    p.run(noise(0.1, p.fs));
    pump(150);
    CHECK(p.proc->viewFifo.getNumReady() == 0);
    CHECK(p.proc->sectionLevels[TransposeProcessor::levelDoubler].in.load() == 0.0f);
    CHECK(p.proc->sectionLevels[TransposeProcessor::levelTranspose].in.load() == 0.0f);
    w.editor->setVisible(false);
    CHECK_FALSE(p.proc->doublerViewWanted.load());
    w.editor->setVisible(true);
    CHECK(p.proc->doublerViewWanted.load());
    w.showTab(MainView::tabDelay);
    CHECK_FALSE(p.proc->doublerViewWanted.load());
}

TEST_CASE("Plugin window: every Delay source can be reached, even the last XY pad")
{
    Plugin p;
    Window w(p);
    w.showTab(MainView::tabDelay);
    for (auto id : { "dlLfo1On", "dlLfo2On", "dlLfo3On", "dlLfo4On", "dlEg1On", "dlEg2On",
                     "dlEf1On", "dlEf2On", "dlMidi1On", "dlMidi2On", "dlXy1On", "dlXy2On",
                     "dlXy3On", "dlXy4On", "dlXy5On", "dlXy6On" })
        p.set(id, 1.0f);
    pump(150);
    auto* panel = findChild<DelayModPanel>(w.editor.get());
    REQUIRE(panel != nullptr);
    juce::Viewport* sources = nullptr;
    for (auto* c : panel->getChildren())
        if (c->getName() == "Modulation sources")
            sources = dynamic_cast<juce::Viewport*>(c);
    REQUIRE(sources != nullptr);
    auto* list = sources->getViewedComponent();
    REQUIRE(list != nullptr);
    REQUIRE(list->getNumChildComponents() == 16);
    for (auto* row : list->getChildren())
    {
        CHECK(row->getHeight() >= 24);
        sources->setViewPosition(0, row->getY());
        CHECK(sources->getViewArea().contains(row->getBounds()));
    }
    auto* last = list->getChildComponent(15);
    w.click(*last, last->getLocalBounds().getCentre());
    pump(60);
    CHECK(sources->getViewArea().contains(list->getChildComponent(15)->getBounds()));
    findButton(panel, "XY only")->triggerClick();
    pump(100);
    CHECK(list->getNumChildComponents() == 6);
}

TEST_CASE("Plugin window: knob values show units and keep typed shortcuts")
{
    Plugin p;
    gt::FineSlider slider;
    for (auto id : { "transpose", "fine", "pickupFreq", "output", "timing", "timingJitter", "cpAttack", "dlLfo1Rate" })
    {
        auto& param = *p.proc->state().getParameter(id);
        juce::AudioProcessorValueTreeState::SliderAttachment attachment(p.proc->state(), id, slider);
        slider.setParameter(param);
        auto text = slider.getTextFromValue(slider.getValue());
        CAPTURE(id, text);
        CHECK(text.endsWith(param.getLabel()));
        if (param.getLabel() == "cents")
        {
            CHECK(slider.getTextFromValue(-1.0) == "-1 cent");
            CHECK(slider.getValueFromText("1 cent") == 1.0);
        }
        CHECK(std::abs(slider.getValueFromText(text) - slider.getValue()) < 0.001);
        if (param.getLabel() == "dB")
            CHECK(std::abs(slider.getValueFromText("2x") - 6.0206) < 0.001);
        if (param.getLabel() == "Hz")
            CHECK(slider.getValueFromText("A4") == 440.0);
    }
}

TEST_CASE("Plugin window: a view measures only while its tab shows")
{
    Plugin p;
    Window w(p);
    auto& comp = p.proc->compressorSection();
    CHECK(! comp.viewWanted.load());   // the window opens on Transpose & Doubler
    w.showTab(MainView::tabCompressor);
    CHECK(comp.viewWanted.load());
    w.showTab(MainView::tabReverb);
    CHECK(! comp.viewWanted.load());
    CHECK(p.proc->reverbSection().viewWanted.load());
    w.showTab(MainView::tabDelay);
    CHECK(p.proc->delaySection().viewWanted.load());
    CHECK(! p.proc->reverbSection().viewWanted.load());
    w.showTab(MainView::tabCompressor);
    CHECK(! comp.scViewWanted.load());   // the side-chain spectrum: only on its small tab
    findButton(w.editor.get(), "Side chain")->triggerClick();
    pump(50);
    CHECK(comp.scViewWanted.load());
    w.showTab(MainView::tabReverb);
    CHECK(! comp.scViewWanted.load());
    w.showTab(MainView::tabCompressor);
    CHECK(comp.scViewWanted.load());
    findButton(w.editor.get(), "Compression")->triggerClick();
    pump(50);
    CHECK(! comp.scViewWanted.load());
    p.set("cpView", 0.0f);   // the View switch off
    pump(50);
    CHECK(! comp.viewWanted.load());
}

TEST_CASE("Plugin window: a knob goes up when dragged right or up, and down when dragged left or down; a double-click resets it")
{
    Plugin p;
    Window w(p);
    w.showTab(MainView::tabReverb);
    std::function<gt::FineSlider*(juce::Component*)> shown = [&](juce::Component* root) -> gt::FineSlider*
    {
        for (auto* c : root->getChildren())
        {
            if (auto* s = dynamic_cast<gt::FineSlider*>(c); s != nullptr && s->isShowing())
                return s;
            if (auto* s = shown(c))
                return s;
        }
        return nullptr;
    };
    auto* slider = shown(w.editor.get());
    REQUIRE(slider != nullptr);
    CHECK(slider->isRotary());   // every slider is a knob
    slider->setValue(slider->proportionOfLengthToValue(0.5), juce::sendNotificationSync);
    const juce::Point<int> at { slider->getWidth() / 2, (slider->getHeight() - 18) / 2 };   // the knob, above its value box
    auto dragBy = [&](int dx, int dy)
    {
        const double before = slider->valueToProportionOfLength(slider->getValue());
        w.drag(*slider, at, *slider, at + juce::Point<int>(dx, dy));
        return slider->valueToProportionOfLength(slider->getValue()) - before;
    };
    CHECK(dragBy(30, 0) > 0.05);
    CHECK(dragBy(0, -30) > 0.05);
    CHECK(dragBy(-30, 0) < -0.05);
    CHECK(dragBy(0, 30) < -0.05);
    // the same distance moves the same amount either way
    const double right = dragBy(30, 0), up = dragBy(0, -30);
    CHECK(std::abs(right - up) < 0.01);

    // a double-click on the knob: back to its starting value
    w.doubleClick(*slider, at);
    CHECK(slider->getValue() == slider->getDoubleClickReturnValue());
}

TEST_CASE("Plugin window: the EQ button of the Delay and the Reverb shows the EQ in the big view; a double-click adds a band")
{
    Plugin p;
    Window w(p);
    std::function<OutputEqView*(juce::Component*)> shown = [&](juce::Component* root) -> OutputEqView*
    {
        for (auto* c : root->getChildren())
        {
            if (auto* v = dynamic_cast<OutputEqView*>(c); v != nullptr && v->isShowing())
                return v;
            if (auto* v = shown(c))
                return v;
        }
        return nullptr;
    };
    // both pages have an "EQ" button: the one on the tab that shows
    std::function<juce::Button*(juce::Component*)> eqButton = [&](juce::Component* root) -> juce::Button*
    {
        for (auto* c : root->getChildren())
        {
            if (auto* b = dynamic_cast<juce::Button*>(c); b != nullptr && b->isShowing() && b->getButtonText() == "EQ")
                return b;
            if (auto* b = eqButton(c))
                return b;
        }
        return nullptr;
    };
    auto& delayTap = p.proc->delaySection().eqTap;
    auto& reverbTap = p.proc->reverbSection().eqTap;

    w.showTab(MainView::tabDelay);
    CHECK(shown(w.editor.get()) == nullptr);   // the echo and filter views show first
    CHECK(! delayTap.wanted.load());
    REQUIRE(eqButton(w.editor.get()) != nullptr);
    eqButton(w.editor.get())->triggerClick();
    pump(50);
    auto* delayEq = shown(w.editor.get());
    REQUIRE(delayEq != nullptr);
    CHECK(delayTap.wanted.load());
    CHECK(! p.proc->delaySection().viewWanted.load());   // the echo and filter views wait
    const auto middle = delayEq->getLocalBounds().getCentre();
    w.doubleClick(*delayEq, middle);
    CHECK(p.get("dlOq1On") == 1.0f);
    CHECK(p.get("dlOq1Type") == (float) tp::OutputEqBand::bell);
    CHECK(std::abs(std::log2(p.get("dlOq1Freq") / 632.0f)) < 0.2f);   // the middle of 20 Hz ... 20 kHz
    w.drag(*delayEq, delayEq->dotOf(0).toInt(), *delayEq, delayEq->dotOf(0).toInt() + juce::Point<int>(0, -20));
    CHECK(p.get("dlOq1Gain") > 3.0f);   // dragged up: a boost
    CHECK(p.get("rvOq1On") == 0.0f);    // the Reverb's own EQ is not touched

    w.showTab(MainView::tabReverb);
    CHECK(! delayTap.wanted.load());
    CHECK(! reverbTap.wanted.load());   // the reverb view shows first
    CHECK(p.proc->reverbSection().viewWanted.load());
    REQUIRE(eqButton(w.editor.get()) != nullptr);
    eqButton(w.editor.get())->triggerClick();
    pump(50);
    auto* reverbEq = shown(w.editor.get());
    REQUIRE(reverbEq != nullptr);
    CHECK(reverbTap.wanted.load());
    CHECK(! p.proc->reverbSection().viewWanted.load());
    w.doubleClick(*reverbEq, { 12, reverbEq->getHeight() / 2 });   // near the left edge: a low cut
    CHECK(p.get("rvOq1On") == 1.0f);
    CHECK(p.get("rvOq1Type") == (float) tp::OutputEqBand::lowCut);
    eqButton(w.editor.get())->triggerClick();   // again: back to the reverb view
    pump(50);
    CHECK(! reverbTap.wanted.load());
    CHECK(p.proc->reverbSection().viewWanted.load());
}

TEST_CASE("Plugin window: in the EQ a click adds a band, a click on a dot switches it, a double-click removes it; the power button beside the EQ button switches the EQ")
{
    Plugin p;
    Window w(p);
    w.showTab(MainView::tabDelay);
    auto* delay = findChild<DelayPage>(w.editor.get());
    REQUIRE(delay != nullptr);
    auto* eq = findChild<OutputEqView>(delay);
    REQUIRE(eq != nullptr);
    findButton(delay, "EQ")->triggerClick();
    pump(50);
    REQUIRE(eq->isShowing());
    const auto plot = eq->getLocalBounds().toFloat().reduced(8.0f).withTrimmedBottom(12.0f);
    auto enabled = [&p](int band) { return p.proc->delaySection().currentParams(120.0).outputEq[(size_t) band].enabled; };

    // one click on empty space: a band there
    const juce::Point<int> at { (int) plot.getCentreX(), (int) (plot.getCentreY() - plot.getHeight() / 4.0f) };
    w.click(*eq, at);
    w.time += 500;
    CHECK(p.get("dlOq1On") == 1.0f);
    CHECK(p.get("dlOq1Byp") == 0.0f);   // the click that made it does not switch it
    CHECK(enabled(0));

    // a click on its dot: off, and again: on
    w.click(*eq, eq->dotOf(0).toInt());
    w.time += 500;
    CHECK(p.get("dlOq1Byp") == 1.0f);
    CHECK(! enabled(0));
    w.click(*eq, eq->dotOf(0).toInt());
    w.time += 500;
    CHECK(p.get("dlOq1Byp") == 0.0f);

    // a double-click on empty space still makes just one band
    w.doubleClick(*eq, { (int) plot.getX() + (int) plot.getWidth() / 4, (int) plot.getCentreY() });
    CHECK(p.get("dlOq2On") == 1.0f);
    CHECK(p.get("dlOq3On") == 0.0f);

    // a double-click on a dot: gone, and not left switched off
    w.doubleClick(*eq, eq->dotOf(0).toInt());
    CHECK(p.get("dlOq1On") == 0.0f);
    CHECK(p.get("dlOq1Byp") == 0.0f);
    CHECK(p.get("dlOq2On") == 1.0f);

    // the power button beside the EQ button (no name, only the power sign): the whole EQ off, its bands kept, from the
    // echo view too
    gt::PowerButton* power = nullptr;
    for (auto* c : delay->getChildren())
        if (auto* b = dynamic_cast<gt::PowerButton*>(c); b != nullptr && b->getButtonText().isEmpty())
            power = b;
    REQUIRE(power != nullptr);
    findButton(delay, "EQ")->triggerClick();   // back to the echo and filter views
    pump(50);
    CHECK(! eq->isShowing());
    CHECK(power->isShowing());
    CHECK(p.get("dlOqOn") == 1.0f);
    w.click(*power, power->getLocalBounds().getCentre());
    CHECK(p.get("dlOqOn") == 0.0f);
    CHECK(! enabled(1));
    CHECK(p.get("dlOq2On") == 1.0f);
    CHECK(p.get("rvOqOn") == 1.0f);   // the Reverb's EQ is not touched
    w.click(*power, power->getLocalBounds().getCentre());
    CHECK(enabled(1));
}

TEST_CASE("Plugin: a project saved before 0.6.2 opens with both EQs on")
{
    Plugin p;
    p.set("dlOqOn", 0.0f);
    p.set("rvOqOn", 0.0f);
    juce::XmlElement old("TransposeState");
    auto* e = old.createNewChildElement("PARAM");
    e->setAttribute("id", "rvOq1On");
    e->setAttribute("value", 1.0);
    juce::MemoryBlock block;
    juce::AudioProcessor::copyXmlToBinary(old, block);
    p.proc->setStateInformation(block.getData(), (int) block.getSize());
    CHECK(p.get("dlOqOn") == 1.0f);
    CHECK(p.get("rvOqOn") == 1.0f);
    CHECK(p.proc->reverbSection().currentParams(120.0).outputEq[0].enabled);
}

TEST_CASE("Plugin window: opens at the saved size and does not write the settings file")
{
    // only reads the user's settings file: the window may save its size only when someone resizes it
    juce::PropertiesFile::Options o;
    o.applicationName = "Guitar Tools";
    o.folderName = "Kursat";
    o.filenameSuffix = ".settings";
    const auto file = o.getDefaultFile();
    const auto before = file.loadFileAsString();
    const auto saved = juce::jlimit(0.5, 3.0, juce::PropertiesFile(o).getDoubleValue("windowScale", 1.0));

    for (int opening = 0; opening < 2; ++opening)   // closed and opened again, as when the host hides the window
    {
        Plugin p;
        Window w(p);
        CHECK(w.editor->getWidth() == juce::roundToInt(MainView::width * saved));
    }
    CHECK(file.loadFileAsString() == before);
}

// ================================================================================================ Tremolo and Envelope filter (PLAN 21)

TEST_CASE("Plugin: the Tremolo pulses and the Envelope filter filters, with no latency; switched off they leave no trace")
{
    Plugin p;
    p.set("tremOn", 1.0f);
    p.set("tmDepth", 100.0f);
    p.set("tmRate", 4.0f);
    const std::vector<float> steady((size_t) p.fs, 0.25f);
    auto out = p.run(steady);
    CHECK(p.proc->getLatencySamples() == 0);
    float lo = 1.0f, hi = 0.0f;
    for (int i = (int) (0.1 * p.fs); i < out.getNumSamples(); ++i)
    {
        lo = std::min(lo, out.getSample(0, i));
        hi = std::max(hi, out.getSample(0, i));
    }
    CHECK(hi > 0.245f);   // the top of the wave: full volume
    CHECK(lo < 0.01f);    // the bottom: silence at 100 %
    p.set("tremOn", 0.0f);
    p.run(noise(0.1, p.fs));   // the fade out
    CHECK(! p.proc->tremoloSection().isRunning());

    p.set("envFilterOn", 1.0f);
    const auto x = noise(0.5, p.fs);
    out = p.run(x);
    CHECK(p.proc->getLatencySamples() == 0);
    CHECK(p.proc->envelopeFilterSection().isRunning());
    double in = 0.0;
    for (int i = (int) (0.1 * p.fs); i < (int) x.size(); ++i)
        in += 2.0 * x[(size_t) i] * x[(size_t) i];
    CHECK(energy(out, 0.1, 0.5, p.fs) < 0.5 * in);   // a low pass of 250 ... 2500 Hz takes most of the noise away
    p.set("envFilterOn", 0.0f);
    p.run(noise(0.1, p.fs));
    CHECK(! p.proc->envelopeFilterSection().isRunning());
    const auto again = p.run(x);
    float diff = 0.0f;
    for (int i = 0; i < again.getNumSamples(); ++i)
        diff = std::max(diff, std::abs(again.getSample(0, i) - x[(size_t) i]));
    CHECK(diff == 0.0f);
}

TEST_CASE("Plugin: the Tremolo comes before the Delay, so the echoes repeat the pulsing")
{
    Plugin p;
    p.set("tremOn", 1.0f);
    p.set("tmShape", 2.0f);    // Square
    p.set("tmSmooth", 0.0f);
    p.set("tmDepth", 100.0f);
    p.set("tmRate", 1.0f);     // full for 0.5 s, then silent for 0.5 s
    p.set("delayOn", 1.0f);
    p.set("dlTime", 700.0f);
    p.set("dlFeedback", 0.0f);
    p.set("dlMix", 50.0f);
    const auto out = p.run(impulse(1.0, p.fs));
    // the pick passes the tremolo while it is full; its echo comes at 0.7 s, while the tremolo is silent. It is heard
    // only because the tremolo comes first.
    CHECK(energy(out, 0.65, 0.85, p.fs) > 1e-4);
}

TEST_CASE("Plugin: a project saved before 0.6.0 opens with the Tremolo and the Envelope filter off, at their defaults")
{
    Plugin p;
    p.set("tremOn", 1.0f);
    p.set("tmDepth", 90.0f);
    p.set("envFilterOn", 1.0f);
    p.set("efType", 0.0f);
    juce::XmlElement old("TransposeState");
    auto* e = old.createNewChildElement("PARAM");
    e->setAttribute("id", "reverbOn");
    e->setAttribute("value", 1.0);
    juce::MemoryBlock block;
    juce::AudioProcessor::copyXmlToBinary(old, block);
    p.proc->setStateInformation(block.getData(), (int) block.getSize());
    CHECK(p.get("reverbOn") == 1.0f);
    CHECK(p.get("tremOn") == 0.0f);
    CHECK(p.get("tmDepth") == 50.0f);
    CHECK(p.get("envFilterOn") == 0.0f);
    CHECK(p.get("efType") == 1.0f);
}

TEST_CASE("Plugin: a project saved by 0.6.0 opens with LFO smooth at the rounding 0.6.0 had")
{
    Plugin p;
    p.set("efLfoSmooth", 0.0f);
    juce::XmlElement old("TransposeState");
    auto* e = old.createNewChildElement("PARAM");
    e->setAttribute("id", "efLfoShape");
    e->setAttribute("value", 5.0);
    juce::MemoryBlock block;
    juce::AudioProcessor::copyXmlToBinary(old, block);
    p.proc->setStateInformation(block.getData(), (int) block.getSize());
    CHECK(p.get("efLfoShape") == 5.0f);
    CHECK(p.get("efLfoSmooth") == 15.0f);
    CHECK(std::abs(p.proc->envelopeFilterSection().currentParams().lfoSmooth - 0.15f) < 1e-6f);
}

TEST_CASE("Plugin: Tremolo and Envelope filter section presets change only their own section")
{
    Plugin p;
    const auto folder = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("GuitarToolsPluginTests");
    folder.deleteRecursively();
    p.proc->presets().folderOverride = folder;
    auto near = [&p](const char* id, float v) { return std::abs(p.get(id) - v) < 0.01f; };

    p.set("tmDepth", 77.0f);
    p.set("tmType", 3.0f);
    p.set("tmCrossover", 900.0f);
    p.set("efFrom", 400.0f);
    p.set("rvSpace", 33.0f);
    REQUIRE(p.proc->presets().saveSection("Tremolo", "Test tremolo"));
    REQUIRE(p.proc->presets().saveSection("Envelope Filter", "Test filter"));

    p.set("tmDepth", 10.0f);
    p.set("tmType", 0.0f);
    p.set("tmCrossover", 700.0f);
    p.set("efFrom", 100.0f);
    p.set("rvSpace", 80.0f);
    REQUIRE(p.proc->presets().loadSection(p.proc->presets().sectionPresets("Tremolo")[0]));
    CHECK(near("tmDepth", 77.0f));
    CHECK(near("tmType", 3.0f));
    CHECK(near("tmCrossover", 900.0f));
    CHECK(near("efFrom", 100.0f));   // the filter is not touched
    CHECK(near("rvSpace", 80.0f));
    REQUIRE(p.proc->presets().loadSection(p.proc->presets().sectionPresets("Envelope Filter")[0]));
    CHECK(near("efFrom", 400.0f));
    CHECK(near("tmDepth", 77.0f));
    folder.deleteRecursively();
}

TEST_CASE("Plugin window: the Tremolo and Envelope filter tabs; Harmonic's settings show only with Harmonic")
{
    Plugin p;
    p.set("tremOn", 1.0f);
    p.set("envFilterOn", 1.0f);
    Window w(p);
    w.showTab(MainView::tabTremolo);
    CHECK(p.proc->tremoloSection().viewWanted.load());
    CHECK(! p.proc->envelopeFilterSection().viewWanted.load());
    auto* tremolo = findChild<TremoloPage>(w.editor.get());
    REQUIRE(tremolo != nullptr);
    auto* crossover = tremolo->controls().controlFor("tmCrossover");
    REQUIRE(crossover != nullptr);
    CHECK(! crossover->isVisible());   // Type Standard
    p.set("tmType", 3.0f);             // Harmonic
    pump(50);
    CHECK(crossover->isVisible());
    p.run(noise(0.3, p.fs));           // the view draws what the audio sends
    pump(100);

    w.showTab(MainView::tabFilter);
    CHECK(p.proc->envelopeFilterSection().viewWanted.load());
    CHECK(! p.proc->tremoloSection().viewWanted.load());
    auto* filter = findChild<EnvelopeFilterPage>(w.editor.get());
    REQUIRE(filter != nullptr);
    auto* pedal = filter->controls().controlFor("efPedal");
    REQUIRE(pedal != nullptr);
    CHECK(pedal->getAlpha() < 0.5f);   // Control Envelope: the Pedal does nothing, so it is dimmed
    p.set("efControl", 2.0f);          // Pedal
    pump(50);
    CHECK(pedal->getAlpha() == 1.0f);
    auto* smooth = filter->controls().controlFor("efLfoSmooth");
    REQUIRE(smooth != nullptr);
    CHECK(smooth->getAlpha() < 0.5f);  // Control Pedal
    p.set("efControl", 1.0f);          // LFO
    p.set("efLfoShape", 5.0f);         // Random
    pump(50);
    CHECK(smooth->getAlpha() == 1.0f);
    p.run(noise(0.3, p.fs));
    pump(100);
    p.set("efView", 0.0f);
    pump(50);
    CHECK(! p.proc->envelopeFilterSection().viewWanted.load());
}

TEST_CASE("Plugin window: the Reverb's Vintage and Shimmer settings work only in their styles")
{
    Plugin p;
    p.set("reverbOn", 1.0f);
    Window w(p);
    w.showTab(MainView::tabReverb);
    auto* page = findChild<ReverbPage>(w.editor.get());
    REQUIRE(page != nullptr);
    std::vector<juce::Component*> all;
    for (const char* id : { "rvSpace", "rvWidth", "rvVintageType", "rvEra", "rvMovement", "rvShimmer", "rvShimmerPitch", "rvOutputPan" })
    {
        auto* c = page->controlFor(id);
        INFO(id);
        REQUIRE(c != nullptr);
        CHECK(page->getLocalBounds().contains(c->getBounds()));
        for (auto* other : all)
            CHECK(! c->getBounds().intersects(other->getBounds()));
        all.push_back(c);
    }
    for (int style = 0; style < tp::ReverbParams::styles; ++style)
    {
        p.set("rvStyle", (float) style);
        pump(20);
        INFO("style " << style);
        for (const char* id : { "rvVintageType", "rvEra", "rvMovement" })
            CHECK(page->controlFor(id)->isEnabled() == (style == tp::ReverbParams::vintage));
        for (const char* id : { "rvShimmer", "rvShimmerPitch" })
            CHECK(page->controlFor(id)->isEnabled() == (style == tp::ReverbParams::shimmer));
    }
}

// ================================================================================================ Fuzz (PLAN 22)

TEST_CASE("Plugin: the Fuzz adds overtones with no latency; switched off it leaves no trace; it works on a mono track")
{
    for (int channels : { 1, 2 })
    {
        Plugin p(48000.0, 512, channels);
        std::vector<float> x((size_t) p.fs);
        for (size_t i = 0; i < x.size(); ++i)
            x[i] = 0.25f * (float) std::sin(2.0 * juce::MathConstants<double>::pi * 200.0 * (double) i / p.fs);
        // how much of the sound is not the 200 Hz tone itself
        auto overtones = [&](const juce::AudioBuffer<float>& b)
        {
            const int from = (int) (0.5 * p.fs), n = (int) (0.25 * p.fs);
            double c = 0.0, s = 0.0, total = 0.0;
            for (int i = 0; i < n; ++i)
            {
                const double a = 2.0 * juce::MathConstants<double>::pi * 200.0 * i / p.fs, v = b.getSample(0, from + i);
                c += v * std::cos(a);
                s += v * std::sin(a);
                total += v * v;
            }
            return 1.0 - 2.0 * (c * c + s * s) / n / total;
        };
        CHECK(overtones(p.run(x)) < 0.001);
        p.set("fuzzOn", 1.0f);
        const auto out = p.run(x);
        CHECK(p.proc->getLatencySamples() == 0);
        CHECK(p.proc->fuzzSection().isRunning());
        CHECK(overtones(out) > 0.05);
        p.set("fuzzOn", 0.0f);
        p.run(noise(0.1, p.fs));
        CHECK(! p.proc->fuzzSection().isRunning());
        const auto again = p.run(x);
        float diff = 0.0f;
        for (int i = 0; i < again.getNumSamples(); ++i)
            diff = std::max(diff, std::abs(again.getSample(0, i) - x[(size_t) i]));
        CHECK(diff == 0.0f);
    }
}

TEST_CASE("Plugin: a project saved before 0.7.0 opens with the Fuzz off; a Fuzz section preset changes only the Fuzz")
{
    Plugin p;
    p.set("fuzzOn", 1.0f);
    p.set("fzWarmth", 90.0f);
    juce::XmlElement old("TransposeState");
    auto* e = old.createNewChildElement("PARAM");
    e->setAttribute("id", "tremOn");
    e->setAttribute("value", 1.0);
    juce::MemoryBlock block;
    juce::AudioProcessor::copyXmlToBinary(old, block);
    p.proc->setStateInformation(block.getData(), (int) block.getSize());
    CHECK(p.get("tremOn") == 1.0f);
    CHECK(p.get("fuzzOn") == 0.0f);
    CHECK(p.get("fzWarmth") == 45.0f);

    const auto folder = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("GuitarToolsFuzzTests");
    folder.deleteRecursively();
    p.proc->presets().folderOverride = folder;
    p.set("fzVoice", 2.0f);
    p.set("fzStarve", 33.0f);
    REQUIRE(p.proc->presets().saveSection("Fuzz", "Test fuzz"));
    p.set("fzVoice", 0.0f);
    p.set("fzStarve", 0.0f);
    p.set("tmDepth", 88.0f);
    REQUIRE(p.proc->presets().loadSection(p.proc->presets().sectionPresets("Fuzz")[0]));
    CHECK(p.get("fzVoice") == 2.0f);
    CHECK(std::abs(p.get("fzStarve") - 33.0f) < 0.01f);
    CHECK(std::abs(p.get("tmDepth") - 88.0f) < 0.01f);
    folder.deleteRecursively();
}

TEST_CASE("Plugin window: the Fuzz tab")
{
    Plugin p;
    p.set("fuzzOn", 1.0f);
    Window w(p);
    w.showTab(MainView::tabFuzz);
    CHECK(p.proc->fuzzSection().viewWanted.load());
    CHECK(! p.proc->tremoloSection().viewWanted.load());
    auto* page = findChild<FuzzPage>(w.editor.get());
    REQUIRE(page != nullptr);
    // every control is on the page, whole and apart from the others
    std::vector<juce::Component*> all;
    for (const char* id : { "fzFuzz", "fzWarmth", "fzBloom", "fzBloomTime", "fzTouch", "fzClarity", "fzTight", "fzBody", "fzStarve", "fzLoad",
                            "fzTone", "fzMids", "fzSpeaker", "fzInput", "fzGate", "fzMix", "fzOutput" })
    {
        auto* c = page->controls().controlFor(id);
        INFO(id);
        REQUIRE(c != nullptr);
        CHECK(page->controls().getLocalBounds().contains(c->getBounds()));
        for (auto* other : all)
            CHECK(! c->getBounds().intersects(other->getBounds()));
        all.push_back(c);
    }
    auto* bloomTime = page->controls().controlFor("fzBloomTime");
    CHECK(bloomTime->getAlpha() == 1.0f);
    p.set("fzBloom", 0.0f);
    pump(50);
    CHECK(bloomTime->getAlpha() < 0.5f);   // no bloom: its time does nothing
    p.run(noise(0.3, p.fs));               // the view draws what the audio sends
    pump(100);
    w.showTab(MainView::tabTremolo);
    CHECK(! p.proc->fuzzSection().viewWanted.load());
}

// Jumps a knob from one end to the other while a 220 Hz tone plays. Returns the loudest sound at the very top end just after the
// jump (the 4th difference: a click lives there), and the loudest while the knob stands still.
namespace
{
std::pair<float, float> knobClick(const char* sectionOn, const juce::String& id, bool up)
{
    Plugin p(48000.0, 256);
    p.set(sectionOn, 1.0f);
    auto* q = p.proc->state().getParameter(id);
    REQUIRE(q != nullptr);
    q->setValueNotifyingHost(up ? 0.0f : 1.0f);
    std::vector<float> x((size_t) (256 * 188));   // 1 s
    double phase = 0.0;
    auto next = [&]
    {
        for (auto& v : x)
        {
            v = 0.2f * (float) std::sin(phase);
            phase += 2.0 * juce::MathConstants<double>::pi * 220.0 / p.fs;
        }
        return p.run(x);
    };
    const auto before = next();
    q->setValueNotifyingHost(up ? 1.0f : 0.0f);
    const auto after = next();
    auto top = [](const juce::AudioBuffer<float>& b, int from, int to)
    {
        float m = 0.0f;
        const auto* s = b.getReadPointer(0);
        for (int i = std::max(4, from); i < to; ++i)
            m = std::max(m, std::abs(s[i] - 4.0f * s[i - 1] + 6.0f * s[i - 2] - 4.0f * s[i - 3] + s[i - 4]));
        return m;
    };
    const int n = before.getNumSamples();
    return { top(after, 4, 4800), std::max({ top(before, n - 9600, n), top(after, n - 9600, n), 1.0e-4f }) };
}
} // namespace

TEST_CASE("Plugin: knobs that used to click when they jump no longer do")
{
    // measured before 0.7.0: Delay Drive 0.64, Reverb Character 0.084, Delay output saturation 0.057, Reverb Decay 0.045,
    // Brightness 0.019; before 0.8.0: Reverb Space 0.01
    struct Knob { const char* on; const char* id; };
    for (const auto knob : { Knob { "delayOn", "dlDrive" }, Knob { "delayOn", "dlOutSat" }, Knob { "reverbOn", "rvCharacter" },
                             Knob { "reverbOn", "rvDecay" }, Knob { "reverbOn", "rvBrightness" }, Knob { "fuzzOn", "fzMix" },
                             Knob { "reverbOn", "rvSpace" }, Knob { "reverbOn", "rvDistance" }, Knob { "reverbOn", "rvThickness" }, Knob { "delayOn", "dlFlutter" } })
        for (bool up : { true, false })
        {
            const auto [jump, steady] = knobClick(knob.on, knob.id, up);
            INFO(knob.id << (up ? " up: " : " down: ") << jump << ", standing still " << steady);
            CHECK(jump < std::max(0.008f, 3.0f * steady));
        }
}

// Not run by default: the same for every knob of a section, listing the ones that click. One section at a time:
// tp_plugin_tests "[knobs]" -c rv      (cp, ef, fz, tm, dl or rv)
TEST_CASE("Audit: knobs that click", "[.][knobs]")
{
    struct Part { const char* on; const char* prefix; };
    for (const auto part : { Part { "compOn", "cp" }, Part { "envFilterOn", "ef" }, Part { "fuzzOn", "fz" }, Part { "tremOn", "tm" },
                             Part { "delayOn", "dl" }, Part { "reverbOn", "rv" } })
        SECTION(part.prefix)
        {
            std::vector<juce::String> ids;
            {
                Plugin p;
                for (auto* q : p.proc->getParameters())
                    if (auto* f = dynamic_cast<juce::AudioParameterFloat*>(q); f != nullptr && f->paramID.startsWith(part.prefix)
                        && ! f->paramID.containsAnyOf("23456789") && f->isAutomatable())
                        ids.push_back(f->paramID);
            }
            for (const auto& id : ids)
                for (bool up : { true, false })
                    if (const auto [jump, steady] = knobClick(part.on, id, up); jump > 5.0f * steady)
                        std::printf("%-14s %s: %.4f, steady %.4f (%.0f x)\n", id.toRawUTF8(), up ? "up  " : "down", jump, steady, jump / steady);
        }
}
