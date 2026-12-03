// Tests of the whole plugin, as a host would run it: every section together, the order switch, Trails, the safety
// limiter, the tail length, modulation reaching the Reverb, saved state (new and old), section presets, mono tracks,
// other sample rates and block sizes, and long silent tails.
// A new instance loads the user's Default preset, so every test first puts every setting back to its default. Preset
// files are only written to a temporary folder.

#include "IrImport.h"
#include <juce_audio_formats/juce_audio_formats.h>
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
        // the transpose engine's latency plus the doubler's fixed 12 samples (PLAN 16)
        if (mode == 0.0f)
            CHECK(p.proc->getLatencySamples() == (semitones > 0 ? 336 : 96) + 12);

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

TEST_CASE("Plugin: the safety limiter keeps 200 % feedback under -0.3 dB, and can be switched off")
{
    for (bool limiter : { true, false })
    {
        Plugin p;
        p.set("delayOn", 1.0f);
        p.set("dlTime", 30.0f);
        p.set("dlFeedback", 200.0f);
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
    CHECK(p.proc->delaySection().slotSource(0) == 0);
    const auto out = p.run(noise(0.5, p.fs));
    CHECK(finite(out));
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
    p.proc->delaySection().setSlotRouting(3, 1, "dlTime");
    REQUIRE(p.proc->presets().saveSection("Delay", "Test delay"));
    REQUIRE(p.proc->presets().sectionPresets("Delay").size() == 1);

    p.set("dlTime", 900.0f);
    p.set("dlMix", 10.0f);
    p.set("rvSpace", 80.0f);
    p.proc->delaySection().setSlotRouting(3, 0, {});
    REQUIRE(p.proc->presets().loadSection(p.proc->presets().sectionPresets("Delay")[0]));
    CHECK(p.get("dlTime") == 222.0f);
    CHECK(p.get("dlMix") == 61.0f);
    CHECK(p.get("rvSpace") == 80.0f);   // the Reverb is not touched
    CHECK(p.proc->delaySection().slotSource(3) == 1);
    CHECK(p.proc->delaySection().slotTargetId(3) == "dlTime");

    // Lock Mix keeps the Mix when a section preset loads
    p.set("dlMix", 15.0f);
    p.set("dlLockMix", 1.0f);
    p.proc->presets().loadSection(p.proc->presets().sectionPresets("Delay")[0]);
    CHECK(p.get("dlMix") == 15.0f);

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
    for (const char* id : { "transposeOn", "doubler", "delayOn", "reverbOn", "dlLfo1On" })
        p.set(id, 1.0f);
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
    for (const char* id : { "doubler", "delayOn", "reverbOn" })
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
    CHECK(p.get("dlFeedback") == 200.0f);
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
    for (const char* id : { "doubler", "delayOn", "reverbOn", "dlLfo1On", "dlEg1On", "dlXy1On" })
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
    for (int tab : { 0, 1, 2, 1 })
    {
        w.showTab(tab);
        pump(600);
    }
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
    w.showTab(1);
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
