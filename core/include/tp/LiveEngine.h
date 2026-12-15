#pragma once

#include "tp/Engine.h"

#include <memory>

namespace tp
{

// Our own Live engine (PLAN.md 5.6), ported from class Predictive in reference/tp_ref.py.
// It measures the steady partials, predicts them a few samples ahead as sine waves, plays them back at the new
// pitch, and sends what the prediction does not explain (attacks, noise, new notes) through a varispeed delay line
// that jumps back at each pick (PLAN 5.2). When a clear single note repeats, the delay follows individual
// cycles through bends and vibrato, fading out the prediction. Latency 2 ms down and 7 ms up.
//   Varispeed: the varispeed alone (engine_a in the reference). For tests and the render tool.
// Several channels share one set of decisions (partials, picks, jumps), made on their average (PLAN 4).
class LiveEngine final : public Engine
{
public:
    enum class Kind { Predictive, Varispeed };

    explicit LiveEngine(Kind kind = Kind::Predictive);
    ~LiveEngine() override;

    void prepare(double sampleRate, int maxBlockSize, int numChannels) override;
    void setRatio(double ratio) override;         // applied at the next analysis step
    int latencySamples() const override;
    void process(const float* const* in, float* const* out, int numSamples) override;
    void reset() override;

    int jumpCount() const;                        // varispeed jumps since reset (tests)

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace tp
