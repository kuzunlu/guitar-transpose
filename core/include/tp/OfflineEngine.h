#pragma once

#include <functional>
#include <vector>

namespace tp
{

// The Studio transpose (PLAN.md 5.8): it works on a whole recorded DI track at once, after it was played, not in
// real time. Ported from class Offline in reference/tp_offline.py. It sees everything, so nothing is guessed:
//   1. it finds the picks and the hand mutes, and the partials (long centred window, peaks linked into tracks);
//   2. it fits a level curve to every partial, in rounds, never across a pick or a mute;
//   3. it plays every partial again at the new pitch, splitting partials that beat so the beat slows down like on
//      a real tuned-down guitar, and sends what is left (attacks, noise) through the varispeed, re-synced at picks.
// Deterministic: the same input and shift always give the same output.
class OfflineEngine
{
public:
    // Called now and then with 0 ... 1; return false to stop (the result is then empty).
    using Progress = std::function<bool(double)>;

    // The shifted signal, the same length as the input and lined up with it (no delay).
    static std::vector<float> render(const std::vector<float>& x, double sampleRate, double semitones,
                                     const Progress& progress = {});

    // As the reference: the output is latency() samples late. For tests and tools/render.
    static std::vector<double> process(const std::vector<double>& x, double sampleRate, double semitones,
                                       const Progress& progress = {});
    static int latency(double sampleRate, double semitones);
};

} // namespace tp
