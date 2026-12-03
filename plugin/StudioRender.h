#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_data_structures/juce_data_structures.h>

#include <atomic>

// Studio transpose (PLAN.md 5.8): renders a recorded DI file with tp::OfflineEngine, on a background thread, and
// writes the result as a new WAV (32-bit float, same rate and channels, lined up with the original) in the folder
// the user chose (Documents/Kursat/Guitar Tools/Renders until then). Tone match is applied with the given
// settings. Owned by the processor, so a render goes on when the window is closed. Not real time: it takes about as
// long as the recording.
class StudioRender final : private juce::Thread
{
public:
    struct Settings
    {
        double semitones = 0.0;
        double toneAmount = 0.0, pickupHz = 3500.0, resonance = 1.2;   // Tone match (0 ... 1)
    };
    static constexpr double maxMinutes = 8.0;   // longer recordings would need too much memory

    StudioRender();
    ~StudioRender() override;

    // Message thread. False if a render is already running.
    bool start (const juce::File& source, const Settings& settings);
    void cancel();
    bool running() const { return isThreadRunning(); }
    float progress() const { return progressValue.load(); }
    juce::File result() const;     // the file written by the last render that worked
    juce::String error() const;    // why the last render failed (empty if it did not)
    juce::File outputFolder() const;
    void setOutputFolder (const juce::File& folder);   // remembered in the settings file, for every instance

    static bool isAudioFile (const juce::String& path);
    juce::File folderOverride;     // tests only: write here instead of Documents

private:
    void run() override;

    mutable juce::PropertiesFile prefs;
    juce::CriticalSection lock;
    juce::File source, output;
    juce::String message;
    Settings settings;
    std::atomic<float> progressValue { 0.0f };
};
