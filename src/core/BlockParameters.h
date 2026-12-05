#pragma once

#include <juce_data_structures/juce_data_structures.h>

#include <atomic>
#include <memory>
#include <vector>

namespace eg
{

/** Static description of one effect parameter. */
struct ParameterSpec
{
    juce::String id;          // stable key used in presets/scenes - never rename
    juce::String name;
    float minValue = 0.0f, maxValue = 1.0f, defaultValue = 0.0f;
    juce::String unit;        // "dB", "ms", "%", "Hz", or "" ; "choice" uses choices below
    float skewCentre = 0.0f;  // UI skew mid-point (0 = linear)
    juce::StringArray choices;
    bool isSwitch = false;    // on/off footswitch inside a pedal (e.g. KST's boost); remembered per scene

    bool isChoice() const noexcept { return ! choices.isEmpty(); }

    static ParameterSpec choice (juce::String id, juce::String name, juce::StringArray options, int defaultIndex = 0)
    {
        ParameterSpec s { std::move (id), std::move (name), 0.0f, (float) (options.size() - 1), (float) defaultIndex, "" };
        s.choices = std::move (options);
        return s;
    }

    static ParameterSpec footswitch (juce::String id, juce::String name, bool defaultOn)
    {
        auto s = choice (std::move (id), std::move (name), { "Off", "On" }, defaultOn ? 1 : 0);
        s.isSwitch = true;
        return s;
    }
};

/** The live values of one block's parameters.

    Written by the UI/message thread, read by the audio thread once per block.
    Every value is a std::atomic<float>, so no locks are needed on either side and
    the set of parameters never changes after construction (no allocation in the
    audio callback). The same structure is what presets and scenes serialise.
*/
class BlockParameters
{
public:
    explicit BlockParameters (std::vector<ParameterSpec> specsIn)
        : specs (std::move (specsIn)),
          values (std::make_unique<std::atomic<float>[]> (specs.size()))
    {
        for (size_t i = 0; i < specs.size(); ++i)
            values[i].store (specs[i].defaultValue);
    }

    int size() const noexcept                         { return (int) specs.size(); }
    const ParameterSpec& spec (int index) const       { return specs[(size_t) index]; }

    float get (int index) const noexcept              { return values[(size_t) index].load (std::memory_order_relaxed); }

    void set (int index, float value) noexcept
    {
        const auto& s = specs[(size_t) index];
        values[(size_t) index].store (juce::jlimit (s.minValue, s.maxValue, value), std::memory_order_relaxed);
    }

    int indexOf (const juce::String& id) const
    {
        for (size_t i = 0; i < specs.size(); ++i)
            if (specs[i].id == id)
                return (int) i;

        return -1;
    }

    void resetToDefaults() noexcept
    {
        for (int i = 0; i < size(); ++i)
            set (i, specs[(size_t) i].defaultValue);
    }

    /** Calls onChanged (index) for each parameter the reset really changed. */
    template <typename Function>
    void resetToDefaults (Function&& onChanged)
    {
        for (int i = 0; i < size(); ++i)
        {
            const auto before = get (i);
            set (i, specs[(size_t) i].defaultValue);

            if (get (i) != before)
                onChanged (i);
        }
    }

    /** <Params gain="12.0" .../> - unknown ids are ignored on load, missing ones keep their value. */
    juce::ValueTree toValueTree() const
    {
        juce::ValueTree tree ("Params");

        for (int i = 0; i < size(); ++i)
            tree.setProperty (juce::Identifier (specs[(size_t) i].id), get (i), nullptr);

        return tree;
    }

    void fromValueTree (const juce::ValueTree& tree)
    {
        for (int i = 0; i < size(); ++i)
        {
            const juce::Identifier key (specs[(size_t) i].id);

            if (tree.hasProperty (key))
                set (i, (float) tree.getProperty (key));
        }
    }

private:
    std::vector<ParameterSpec> specs;
    std::unique_ptr<std::atomic<float>[]> values;
};

} // namespace eg
