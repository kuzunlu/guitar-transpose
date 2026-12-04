#pragma once

#include <memory>

namespace tp
{

// Loudness as EBU R128 / ITU-R BS.1770 measure it (PLAN 19.2), for mono or stereo: Momentary (400 ms), Short-term
// (3 s), Integrated (since reset, with the -70 LUFS absolute gate and the -10 LU relative gate) and True peak (4 x
// oversampled). Values move every 100 ms, the standard's gating step. Real time safe after prepare(); not thread
// safe (the plugin copies the values out).
class LoudnessMeter
{
public:
    LoudnessMeter();
    ~LoudnessMeter();
    LoudnessMeter(LoudnessMeter&&) noexcept;
    LoudnessMeter& operator=(LoudnessMeter&&) noexcept;

    static constexpr double silence = -200.0;   // what a reading is before there is anything to read

    void prepare(double sampleRate, int channels, double maxHours = 4.0);   // Integrated keeps maxHours of blocks
    void reset();                                                          // everything, Integrated included

    void process(const float* const* x, int numSamples);

    double momentary() const;    // LUFS
    double shortTerm() const;    // LUFS
    double integrated() const;   // LUFS
    double truePeak() const;     // dBTP, the highest since reset
    double samplePeak() const;   // dBFS, the highest since reset

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace tp
