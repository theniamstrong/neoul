#pragma once

#include <algorithm>
#include <cmath>

namespace eg::piano
{
inline constexpr float maxBoostDb = 24.0f;

/** A common gain for both channels keeps left/right balance during loud chords. */
class PeakLimiter
{
public:
    void prepare (double sampleRate) noexcept
    {
        recovery = 1.0f - std::exp (-1.0f / (0.075f * static_cast<float> (sampleRate)));
        gain = 1.0f;
    }

    void process (float* left, float* right, int samples) noexcept
    {
        for (int i = 0; i < samples; ++i)
        {
            const auto l = std::isfinite (left[i]) ? left[i] : 0.0f;
            const auto r = std::isfinite (right[i]) ? right[i] : 0.0f;
            const auto peak = std::max (std::abs (l), std::abs (r));
            constexpr float ceiling = 0.92f;
            const auto target = peak > ceiling ? ceiling / peak : 1.0f;
            gain = std::min (target, gain + recovery * (1.0f - gain));
            left[i] = l * gain;
            right[i] = r * gain;
        }
    }

private:
    float recovery = 0.0f, gain = 1.0f;
};
}
