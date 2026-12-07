#pragma once

#include "Commands.h"

#include <bitset>

namespace eg
{

/** Per-preset footswitch layouts. Each mode keeps its own ordered assignments. */
class PerformanceLayout
{
public:
    enum class Mode { scene, stomp, hybrid };
    static constexpr int numModes = 3, maxSlots = numScenes;

    PerformanceLayout()
    {
        for (int i = 0; i < numModes; ++i)
        {
            const auto m = (Mode) i;
            auto defaults = defaultActions (m);
            defaults.resize (defaultSceneCount);
            rows[(size_t) i] = std::move (defaults);
        }
    }

    Mode getMode() const noexcept { return mode; }
    void setMode (Mode next) noexcept { mode = next; }
    const std::vector<Command>& getSlots() const noexcept { return rows[(size_t) mode]; }

    std::bitset<numScenes> getAssignedScenes() const noexcept
    {
        std::bitset<numScenes> result;
        for (const auto& slots : rows)
            for (const auto& command : slots)
                if (command.type == Command::Type::selectScene)
                    result[(size_t) command.index] = true;
        return result;
    }

    void resize (int count)
    {
        auto& slots = rows[(size_t) mode];
        const auto defaults = defaultActions (mode);
        while ((int) slots.size() < count)
        {
            const auto i = slots.size();
            slots.push_back (i < defaults.size() ? defaults[i] : Command());
        }
        slots.resize ((size_t) count);
    }

    void assign (int index, Command command) { rows[(size_t) mode][(size_t) index] = command; }

    static bool accepts (Mode mode, Command command)
    {
        using T = Command::Type;
        switch (command.type)
        {
            case T::none:             return true;
            case T::selectScene:      return mode != Mode::stomp && juce::isPositiveAndBelow (command.index, numScenes);
            case T::toggleBlock:       return mode != Mode::scene && juce::isPositiveAndBelow (command.index, numBlocks);
            case T::toggleAmp:         return mode != Mode::scene && command.index == 0;
            case T::toggleAmpChannel:  return mode != Mode::scene && juce::isPositiveAndBelow (command.index, 2);
            default:                  return false;
        }
    }

    static std::vector<Command> availableActions (Mode mode)
    {
        using T = Command::Type;
        std::vector<Command> result { {} };
        if (mode != Mode::stomp)
            for (int i = 0; i < numScenes; ++i)
                result.push_back ({ T::selectScene, i });
        if (mode != Mode::scene)
        {
            for (int i = 0; i < numBlocks; ++i)
                result.push_back ({ T::toggleBlock, i });
            result.push_back ({ T::toggleAmp });
            result.push_back ({ T::toggleAmpChannel, 0 });
            result.push_back ({ T::toggleAmpChannel, 1 });
        }
        return result;
    }

    juce::ValueTree toValueTree() const
    {
        juce::ValueTree tree ("Performance");
        tree.setProperty ("version", 2, nullptr);
        tree.setProperty ("mode", (int) mode, nullptr);
        for (int i = 0; i < numModes; ++i)
        {
            juce::ValueTree layout ("Layout");
            layout.setProperty ("mode", i, nullptr);
            for (const auto& command : rows[(size_t) i])
            {
                juce::ValueTree slot ("Slot");
                slot.setProperty ("action", command.toId(), nullptr);
                layout.addChild (slot, -1, nullptr);
            }
            tree.addChild (layout, -1, nullptr);
        }
        return tree;
    }

    static PerformanceLayout fromValueTree (const juce::ValueTree& tree,
                                            std::bitset<numScenes> configuredScenes = (1u << defaultSceneCount) - 1,
                                            bool factoryDefault = false)
    {
        PerformanceLayout result;
        auto& defaultSceneSlots = result.rows[(size_t) Mode::scene];
        for (int i = 0; i < defaultSceneCount; ++i)
            if (! configuredScenes[(size_t) i])
            {
                defaultSceneSlots[(size_t) i] = {};
                if (i < builtInSceneCount)
                    result.rows[(size_t) Mode::hybrid][(size_t) i] = {};
            }
        for (int i = builtInSceneCount; i < numScenes; ++i)
            if (configuredScenes[(size_t) i])
            {
                if (i >= (int) defaultSceneSlots.size())
                    defaultSceneSlots.resize ((size_t) i + 1);
                defaultSceneSlots[(size_t) i] = { Command::Type::selectScene, i };
            }

        for (const auto& layout : tree)
        {
            const auto index = (int) layout.getProperty ("mode", -1);
            if (! layout.hasType ("Layout") || ! juce::isPositiveAndBelow (index, numModes))
                continue;

            const auto m = (Mode) index;
            std::vector<Command> parsed;
            for (const auto& slot : layout)
            {
                if ((int) parsed.size() == maxSlots)
                    break;
                if (! slot.hasType ("Slot"))
                    continue;
                const auto command = Command::fromId (slot.getProperty ("action").toString());
                parsed.push_back (accepts (m, command) ? command : Command());
            }
            // Older presets could have a full A-H row filled in automatically.
            bool isOldDefault = false;
            if (! tree.hasProperty ("version") && parsed.size() == defaultSceneCount)
            {
                if (m == Mode::scene)
                {
                    isOldDefault = true;
                    for (int i = 0; isOldDefault && i < defaultSceneCount; ++i)
                        isOldDefault = parsed[(size_t) i] == Command { Command::Type::selectScene, i };
                }
                else if (m == Mode::hybrid)
                {
                    isOldDefault = parsed == defaultActions (m);
                }
            }
            if (factoryDefault && (int) tree.getProperty ("version", 0) < 2 && m == Mode::scene
                && parsed.size() == defaultSceneCount)
            {
                const auto stockFour = [] (const std::vector<Command>& slots)
                {
                    for (int i = 0; i < defaultSceneCount; ++i)
                        if (slots[(size_t) i] != (i < builtInSceneCount ? Command { Command::Type::selectScene, i } : Command {}))
                            return false;
                    return true;
                };
                isOldDefault |= stockFour (parsed);
            }
            if (! parsed.empty() && ! isOldDefault)
                result.rows[(size_t) index] = std::move (parsed);
        }
        const auto index = (int) tree.getProperty ("mode", 0);
        if (juce::isPositiveAndBelow (index, numModes))
            result.mode = (Mode) index;
        return result;
    }

private:
    static std::vector<Command> defaultActions (Mode mode)
    {
        using T = Command::Type;
        using B = BlockId;
        if (mode == Mode::scene)
        {
            std::vector<Command> scenes;
            for (int i = 0; i < defaultSceneCount; ++i)
                scenes.push_back ({ T::selectScene, i });
            return scenes;
        }

        std::vector<Command> actions;
        if (mode == Mode::hybrid)
        {
            for (int i = 0; i < builtInSceneCount; ++i)
                actions.push_back ({ T::selectScene, i });
            for (const auto block : { B::kst, B::modulation, B::delay, B::reverb })
                actions.push_back ({ T::toggleBlock, (int) block });
        }
        else
        {
            for (const auto block : { B::gate, B::compressor, B::str, B::kst, B::klt, B::modulation, B::delay, B::reverb,
                                      B::dbd, B::cpd, B::jry, B::kot, B::oct })
                actions.push_back ({ T::toggleBlock, (int) block });
            actions.push_back ({ T::toggleAmp });
            actions.push_back ({ T::toggleAmpChannel, 0 });
            actions.push_back ({ T::toggleAmpChannel, 1 });
        }
        return actions;
    }

    Mode mode = Mode::scene;
    std::array<std::vector<Command>, numModes> rows;
};

} // namespace eg
