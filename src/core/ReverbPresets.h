#pragma once

#include "AmbientReverb.h"
#include "BlockParameters.h"

namespace eg
{
struct ReverbPreset
{
    const char* name;
    ReverbMode mode;
    float decay, damping, mix, predelay, lowCut, highCut, width, modulation, bloom, shimmer, diffusion;

    template <typename OnEdit>
    void applyTo (BlockParameters& params, OnEdit&& onEdit) const
    {
        const auto set = [&] (const char* key, float value)
        {
            const auto index = params.indexOf (key);
            jassert (index >= 0);
            if (params.get (index) == value) return;
            params.set (index, value);
            onEdit (index);
        };
        set ("engineModel", 0.0f);
        set ("decay", decay);
        set ("damping", damping);
        set ("mix", mix);
        set ("predelay", predelay);
        set ("lowcut", lowCut);
        set ("highcut", highCut);
        set ("width", width);
        set ("modulation", modulation);
        set ("bloom", bloom);
        set ("shimmer", shimmer);
        set ("diffusion", diffusion);
        set ("mode", (float) mode);
    }
};

inline constexpr ReverbPreset reverbPresets[] {
    { "Wide Cloud",      ReverbMode::cloud,   80, 37, 42,  36, 145, 7600, 100, 33, 420, 45, 90 },
    { "Slow Bloom",      ReverbMode::bloom,   61, 47, 45,  14, 180, 6700, 100, 28, 500, 45, 82 },
    { "Octave Shimmer",  ReverbMode::shimmer, 77, 26, 44,  25, 170, 9600, 100, 33, 420, 62, 82 },
};
} // namespace eg
