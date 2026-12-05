#pragma once

#include "BuiltInEffects.h"

#include <juce_data_structures/juce_data_structures.h>

#include <array>
#include <optional>

namespace eg
{

/** One scene inside a preset: which blocks are on, whether the amp is in, and per-scene
    parameter values ("overrides"): e.g. a longer delay time only in the "Lead" scene, and
    always the pedal-internal footswitches (a drive's drive/boost, Amp A/B) - those are
    remembered per scene automatically.

    Scenes never touch hosted plug-ins' states, so switching scenes never reloads a plug-in:
    the same amp model stays loaded and only the stomp ON/OFF ramps (and overridden
    parameters) change.
*/
struct Scene
{
    struct ParamOverride
    {
        juce::String unit;      // block key ("delay", "kst", ...) or "amp"
        juce::String paramId;
        float value;
    };

    juce::String name;
    std::array<bool, numBlocks> blockOn {};
    bool ampOn = true;
    std::optional<float> levelDb;
    std::vector<ParamOverride> overrides;

    const ParamOverride* findOverride (const juce::String& unit, const juce::String& paramId) const
    {
        for (const auto& o : overrides)
            if (o.unit == unit && o.paramId == paramId)
                return &o;

        return nullptr;
    }

    void setOverride (const juce::String& unit, const juce::String& paramId, float value)
    {
        for (auto& o : overrides)
            if (o.unit == unit && o.paramId == paramId)
            {
                o.value = value;
                return;
            }

        overrides.push_back ({ unit, paramId, value });
    }

    juce::ValueTree toValueTree() const
    {
        juce::ValueTree tree ("Scene");
        tree.setProperty ("name", name, nullptr);
        tree.setProperty ("amp", ampOn, nullptr);
        if (levelDb)
            tree.setProperty ("level", *levelDb, nullptr);

        for (int i = 0; i < numBlocks; ++i)
            tree.setProperty (juce::Identifier (getBlockInfo (blockIdFromIndex (i)).key), blockOn[(size_t) i], nullptr);

        for (const auto& o : overrides)
        {
            juce::ValueTree p ("Override");
            p.setProperty ("block", o.unit, nullptr);
            p.setProperty ("param", o.paramId, nullptr);
            p.setProperty ("value", o.value, nullptr);
            tree.appendChild (p, nullptr);
        }

        return tree;
    }

    static Scene fromValueTree (const juce::ValueTree& tree, const juce::String& fallbackName)
    {
        Scene s;
        s.name = tree.getProperty ("name", fallbackName).toString();
        s.ampOn = tree.getProperty ("amp", true);
        if (tree.hasProperty ("level"))
            s.levelDb = (float) tree.getProperty ("level");

        for (int i = 0; i < numBlocks; ++i)
            s.blockOn[(size_t) i] = tree.getProperty (juce::Identifier (getBlockInfo (blockIdFromIndex (i)).key), false);

        for (const auto& child : tree)
        {
            if (! child.hasType ("Override"))
                continue;

            s.overrides.push_back ({ child.getProperty ("block").toString(), child.getProperty ("param").toString(),
                                     (float) child.getProperty ("value") });
        }

        return s;
    }
};

constexpr int builtInSceneCount = 4;
constexpr int defaultSceneCount = 8;
constexpr int numScenes = 16;

inline juce::String sceneLetter (int index) { return juce::String::charToString ((juce::juce_wchar) ('A' + index)); }

/** STR supplies the edge-of-breakup base tone in every starting scene. */
inline std::array<Scene, numScenes> createDefaultScenes()
{
    auto make = [] (const char* name, std::initializer_list<BlockId> on)
    {
        Scene s;
        s.name = name;
        s.blockOn[(size_t) BlockId::str] = true;

        for (auto id : on)
            s.blockOn[(size_t) id] = true;

        return s;
    };

    using B = BlockId;
    std::array<Scene, numScenes> result { make ("Clean",   { B::compressor, B::reverb }),
                                        make ("Crunch",  { B::compressor, B::kst, B::delay }),
                                        make ("Ambient", { B::compressor, B::modulation, B::delay, B::reverb }),
                                        make ("Lead",    { B::compressor, B::kst, B::delay, B::reverb }) };
    for (int i = builtInSceneCount; i < numScenes; ++i)
    {
        result[(size_t) i] = result[0];
        result[(size_t) i].name = "Scene " + sceneLetter (i);
    }
    return result;
}

} // namespace eg
