#pragma once

#include "BlockParameters.h"

namespace eg
{
struct DelayPreset
{
    const char* name;
    float freeTimeMs, feedback, mix, tone, modulation, lowCutHz;
    const char* mode;
    const char* sync;

    void applyTo (BlockParameters& params, const std::function<void (int)>& onEdit) const
    {
        auto set = [&] (const char* key, float value)
        {
            const int index = params.indexOf (key);
            jassert (index >= 0);
            if (params.get (index) != value)
            {
                params.set (index, value);
                onEdit (index);
            }
        };
        auto choice = [&] (const char* key, const char* label)
        {
            const auto value = params.spec (params.indexOf (key)).choices.indexOf (label);
            jassert (value >= 0);
            set (key, (float) value);
        };
        set ("engineModel", 0.0f);
        set ("time", freeTimeMs);
        set ("feedback", feedback);
        set ("mix", mix);
        set ("tone", tone);
        set ("modulation", modulation);
        set ("lowcut", lowCutHz);
        choice ("mode", mode);
        choice ("sync", sync);
        // Recall the same rhythm, wet level and bass cut in the current built-in delay.
        if (params.indexOf ("gyeolVoice") >= 0)
        {
            choice ("gyeolVoice", "Digital");
            choice ("gyeolSync", sync);
            set ("gyeolTime", freeTimeMs);
            set ("gyeolRepeats", feedback);
            set ("gyeolMix", mix);
            set ("gyeolTone", tone);
            set ("gyeolLowCut", lowCutHz);
            set ("gyeolWeave", modulation);
        }
    }
};

// Free time provides a useful starting point if the player later turns beat sync off.
inline constexpr DelayPreset delayPresets[] {
    // Name                         Free ms   Fdbk  Mix  Tone  Mod  Low Cut Hz  Mode       Sync
    { "앰비언트 점8분 · 느린 곡",      625,     24,   60,  76,    4,    220,      "Stereo", "1/8 dotted" },
    { "앰비언트 점8분 · 빠른 곡",      352,     16,   64,  85,    0,    270,      "Stereo", "1/8 dotted" },
    { "발라드 · 느린 곡",            882,     29,   22,  38,    9,      0,      "Stereo", "1/4" },
    { "한국 찬양 · 빠른 곡",          208,     22,   24,  68,    2,      0,      "Stereo", "1/8" }
};
}
