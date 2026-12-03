#include "StudioRender.h"

#include "tp/OfflineEngine.h"
#include "tp/ToneMatch.h"

namespace
{
juce::PropertiesFile::Options settingsOptions()   // the same file as Presets and MIDI Learn
{
    juce::PropertiesFile::Options o;
    o.applicationName = "Guitar Tools";
    o.folderName = "Kursat";
    o.filenameSuffix = ".settings";
    o.osxLibrarySubFolder = "Application Support";
    return o;
}
} // namespace

StudioRender::StudioRender() : juce::Thread ("Studio render"), prefs (settingsOptions()) {}

StudioRender::~StudioRender()
{
    stopThread (10000);   // the engine checks for this between steps
}

bool StudioRender::isAudioFile (const juce::String& path)
{
    for (const char* ext : { ".wav", ".aif", ".aiff", ".flac" })
        if (path.endsWithIgnoreCase (ext))
            return true;
    return false;
}

juce::File StudioRender::outputFolder() const
{
    if (folderOverride != juce::File())
        return folderOverride;
    prefs.reload();   // another instance may have changed it
    const auto chosen = prefs.getValue ("renderFolder");
    if (chosen.isNotEmpty() && juce::File (chosen).isDirectory())
        return juce::File (chosen);
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Kursat/Guitar Tools/Renders");
}

void StudioRender::setOutputFolder (const juce::File& folder)
{
    prefs.reload();
    prefs.setValue ("renderFolder", folder.getFullPathName());
    prefs.saveIfNeeded();
}

bool StudioRender::start (const juce::File& file, const Settings& s)
{
    if (isThreadRunning())
        return false;
    {
        const juce::ScopedLock sl (lock);
        source = file;
        settings = s;
        output = juce::File();
        message.clear();
    }
    progressValue = 0.0f;
    startThread (juce::Thread::Priority::low);
    return true;
}

void StudioRender::cancel()
{
    signalThreadShouldExit();
}

juce::File StudioRender::result() const
{
    const juce::ScopedLock sl (lock);
    return output;
}

juce::String StudioRender::error() const
{
    const juce::ScopedLock sl (lock);
    return message;
}

void StudioRender::run()
{
    juce::File src;
    Settings s;
    {
        const juce::ScopedLock sl (lock);
        src = source;
        s = settings;
    }
    auto fail = [this] (const juce::String& why)
    {
        const juce::ScopedLock sl (lock);
        message = why;
    };

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (src));
    if (reader == nullptr)
        return fail ("This file cannot be read. Use a WAV, AIFF or FLAC file.");
    const double fs = reader->sampleRate;
    const int channels = (int) juce::jlimit (1u, 2u, reader->numChannels);
    if (reader->lengthInSamples <= 0 || fs <= 0.0)
        return fail ("This file is empty.");
    if ((double) reader->lengthInSamples > maxMinutes * 60.0 * fs)
        return fail ("This recording is longer than " + juce::String (maxMinutes, 0) + " minutes. Cut it into parts first.");
    const int length = (int) reader->lengthInSamples;
    juce::AudioBuffer<float> audio (channels, length);
    reader->read (&audio, 0, length, 0, true, true);

    // A mono DI on two channels is rendered once.
    bool same = channels == 1;
    if (channels == 2)
    {
        same = true;
        for (int i = 0; i < length && same; ++i)
            same = audio.getSample (0, i) == audio.getSample (1, i);
    }
    const int renders = same ? 1 : channels;
    for (int ch = 0; ch < renders; ++ch)
    {
        const std::vector<float> x (audio.getReadPointer (ch), audio.getReadPointer (ch) + length);
        const auto y = tp::OfflineEngine::render (x, fs, s.semitones, [this, ch, renders] (double p)
        {
            progressValue = (float) ((ch + p) / renders);
            return ! threadShouldExit();
        });
        if (y.empty())
            return fail (threadShouldExit() ? "Stopped." : "The render failed.");
        audio.copyFrom (ch, 0, y.data(), length);
    }
    if (same && channels == 2)
        audio.copyFrom (1, 0, audio, 0, 0, length);

    tp::ToneMatch tone;
    tone.prepare (fs, channels);
    tone.setParams (std::pow (2.0, s.semitones / 12.0), s.toneAmount, s.pickupHz, s.resonance);
    tone.process (audio.getArrayOfWritePointers(), length);

    const auto folder = outputFolder();
    if (! folder.createDirectory())
        return fail ("Cannot create the folder " + folder.getFullPathName());
    const int whole = (int) std::lround (std::trunc (s.semitones));
    const int cents = (int) std::lround ((s.semitones - whole) * 100.0);
    juce::String shift = (whole > 0 ? "+" : "") + juce::String (whole) + " st";
    if (cents != 0)
        shift << " " << (cents > 0 ? "+" : "") << cents << " c";
    const auto file = folder.getChildFile (src.getFileNameWithoutExtension() + " " + shift + ".wav").getNonexistentSibling();
    juce::WavAudioFormat wav;
    auto fileStream = std::make_unique<juce::FileOutputStream> (file);
    if (! fileStream->openedOk())
        return fail ("Cannot write " + file.getFullPathName());
    std::unique_ptr<juce::OutputStream> stream (std::move (fileStream));
    const auto options = juce::AudioFormatWriterOptions{}.withSampleRate (fs).withNumChannels (channels).withBitsPerSample (32)
                             .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);
    auto writer = wav.createWriterFor (stream, options);
    if (writer == nullptr || ! writer->writeFromAudioSampleBuffer (audio, 0, length))
        return fail ("Cannot write " + file.getFullPathName());
    writer.reset();
    progressValue = 1.0f;
    const juce::ScopedLock sl (lock);
    output = file;
}
