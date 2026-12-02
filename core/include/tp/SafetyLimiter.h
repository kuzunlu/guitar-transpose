#pragma once

#include <algorithm>
#include <cmath>

namespace tp
{

// The last thing before the output: never lets a sample above the ceiling through (-0.3 dBFS), and turns broken
// samples (not a number, infinite) into silence. Below the ceiling it does nothing. The gain drops at once when a
// peak would go over and comes back over about 150 ms.
class SafetyLimiter
{
public:
    static constexpr float ceiling = 0.966f;   // -0.3 dBFS

    void prepare(double sampleRate)
    {
        recover = static_cast<float>(1.0 - std::exp(-1.0 / (0.15 * sampleRate)));
        reset();
    }
    void reset() { gain = 1.0f; }

    // Stereo, in place. Returns the lowest gain used in this block (1 = nothing done).
    float process(float* left, float* right, int numSamples)
    {
        float lowest = 1.0f;
        for (int i = 0; i < numSamples; ++i)
        {
            if (! std::isfinite(left[i]) || ! std::isfinite(right[i]))
            {
                left[i] = right[i] = 0.0f;
                continue;
            }
            const float peak = std::max(std::abs(left[i]), std::abs(right[i]));
            const float needed = peak > ceiling ? ceiling / peak : 1.0f;
            gain = std::min(needed, gain + (1.0f - gain) * recover);
            left[i] *= gain;
            if (right != left)   // a mono track passes the same channel twice
                right[i] *= gain;
            lowest = std::min(lowest, gain);
        }
        return lowest;
    }

private:
    float gain = 1.0f, recover = 0.001f;
};

} // namespace tp
