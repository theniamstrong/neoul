#pragma once

#include "BuiltInEffects.h"

namespace eg
{
inline const char* spatialPedal (BlockId id) noexcept
{
    switch (id)
    {
        case BlockId::reverb:     return "sai";
        case BlockId::delay:      return "gyeol";
        case BlockId::modulation: return "narae";
        default:                  return "";
    }
}

/** The pedal's name as the player sees it (UTF-8). */
inline const char* spatialName (BlockId id) noexcept
{
    switch (id)
    {
        case BlockId::reverb:     return "\xec\x82\xac\xec\x9d\xb4";   // 사이
        case BlockId::delay:      return "\xea\xb2\xb0";   // 결
        case BlockId::modulation: return "\xeb\x82\x98\xeb\x9e\x98";   // 나래
        default:                  return "";
    }
}

/** Since 2026-12-05 the delay, reverb and modulation slots have only neoul's own pedals as their built-in sound
    (user: "나래, 사이, 결만 내장 공간계로 남겨줘"); the older effects and their engineModel switch are retired. */
inline bool usesSpatialPedal (const BlockParameters& params)
{
    return params.indexOf ("engineModel") >= 0;
}

void addSpatialParameters (BlockId, std::vector<ParameterSpec>&);
juce::ValueTree restoredSpatialParameters (BlockId, const juce::ValueTree&, juce::ValueTree scenes = {});
std::unique_ptr<BuiltInEffect> withSpatialPedal (BlockId, const BlockParameters&, std::unique_ptr<BuiltInEffect> legacy);
}
