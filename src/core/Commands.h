#pragma once

#include "BuiltInEffects.h"
#include "Scene.h"

namespace eg
{

/** A user action, independent of how it was triggered (keyboard now, MIDI foot controller
    later). Input layers translate their events into Commands; Rig executes them. */
struct Command
{
    enum class Type
    {
        none,
        selectPreset,      // index = position (0-based) within the displayed bank or song
        nextPreset,
        previousPreset,
        bankUp,
        bankDown,
        midiProgram,       // incoming unbound PC, an absolute preset in bank mode
        toggleBlock,       // index = BlockId
        toggleAmp,         // whole dual-amp section
        toggleAmpChannel,  // index = 0 (Amp A) or 1 (Amp B)
        selectScene,       // index = 0..3
        toggleMute,
        tapTempo,
        toggleMetronome,
        toggleTuner,
        looperRecordPlay,  // record -> play -> overdub -> play ...
        looperStop,
        looperClear,
        toggleStageView    // big live screen (UI state, kept in the Rig like the tuner)
    };

    Type type = Type::none;
    int index = 0;
    int midiBank = -1;    // unbound PC only, -1 until Bank Select arrives on that channel

    bool operator== (const Command& other) const noexcept
    {
        return type == other.type && index == other.index && midiBank == other.midiBank;
    }
    bool operator!= (const Command& other) const noexcept { return ! operator== (other); }

    /** Stable text id used in settings files, e.g. "toggleBlock:delay", "selectScene:B". */
    juce::String toId() const
    {
        switch (type)
        {
            case Type::selectPreset:   return "selectPreset:" + juce::String (index + 1);
            case Type::nextPreset:     return "nextPreset";
            case Type::previousPreset: return "previousPreset";
            case Type::bankUp:         return "bankUp";
            case Type::bankDown:       return "bankDown";
            case Type::midiProgram:    break;
            case Type::toggleBlock:    return "toggleBlock:" + getBlockInfo ((BlockId) index).key;
            case Type::toggleAmp:      return "toggleAmp";
            case Type::toggleAmpChannel: return index == 0 ? "toggleAmpA" : "toggleAmpB";
            case Type::selectScene:    return "selectScene:" + sceneLetter (index);
            case Type::toggleMute:     return "toggleMute";
            case Type::tapTempo:         return "tapTempo";
            case Type::toggleMetronome:  return "toggleMetronome";
            case Type::toggleTuner:      return "toggleTuner";
            case Type::looperRecordPlay: return "looperRecordPlay";
            case Type::looperStop:       return "looperStop";
            case Type::looperClear:      return "looperClear";
            case Type::toggleStageView:  return "toggleStageView";
            case Type::none:           break;
        }

        return {};
    }

    static Command fromId (const juce::String& id)
    {
        const auto name = id.upToFirstOccurrenceOf (":", false, false);
        const auto arg = id.fromFirstOccurrenceOf (":", false, false);

        if (name == "selectPreset")   return { Type::selectPreset, arg.getIntValue() - 1 };
        if (name == "nextPreset")     return { Type::nextPreset, 0 };
        if (name == "previousPreset") return { Type::previousPreset, 0 };
        if (name == "bankUp")         return { Type::bankUp, 0 };
        if (name == "bankDown")       return { Type::bankDown, 0 };
        if (name == "toggleAmp")      return { Type::toggleAmp, 0 };
        if (name == "toggleAmpA")     return { Type::toggleAmpChannel, 0 };
        if (name == "toggleAmpB")     return { Type::toggleAmpChannel, 1 };
        if (name == "toggleMute")     return { Type::toggleMute, 0 };
        if (name == "tapTempo")         return { Type::tapTempo, 0 };
        if (name == "toggleMetronome")  return { Type::toggleMetronome, 0 };
        if (name == "toggleTuner")      return { Type::toggleTuner, 0 };
        if (name == "looperRecordPlay") return { Type::looperRecordPlay, 0 };
        if (name == "looperStop")       return { Type::looperStop, 0 };
        if (name == "looperClear")      return { Type::looperClear, 0 };
        if (name == "toggleStageView")  return { Type::toggleStageView, 0 };
        if (name == "selectScene" && arg.length() == 1 && juce::isPositiveAndBelow ((int) (arg[0] - 'A'), numScenes))
            return { Type::selectScene, (int) (arg[0] - 'A') };

        if (name == "toggleBlock")
            for (int i = 0; i < numBlocks; ++i)
                if (getBlockInfo (blockIdFromIndex (i)).key == arg)
                    return { Type::toggleBlock, i };

        return {};
    }

    juce::String describe() const
    {
        switch (type)
        {
            case Type::selectPreset:   return "Preset " + juce::String (index + 1);
            case Type::nextPreset:     return "Next preset";
            case Type::previousPreset: return "Previous preset";
            case Type::bankUp:         return "Bank / song up";
            case Type::bankDown:       return "Bank / song down";
            case Type::midiProgram:    break;
            case Type::toggleBlock:    return getBlockInfo ((BlockId) index).name + " ON/OFF";
            case Type::toggleAmp:      return "Amp section ON/OFF";
            case Type::toggleAmpChannel: return index == 0 ? "Amp A ON/OFF" : "Amp B ON/OFF";
            case Type::selectScene:    return "Scene " + sceneLetter (index);
            case Type::toggleMute:     return "Mute";
            case Type::tapTempo:         return "Tap tempo";
            case Type::toggleMetronome:  return "Metronome ON/OFF";
            case Type::toggleTuner:      return "Tuner";
            case Type::looperRecordPlay: return "Looper record / play / overdub";
            case Type::looperStop:       return "Looper stop";
            case Type::looperClear:      return "Looper clear";
            case Type::toggleStageView:  return "Stage view";
            case Type::none:           break;
        }

        return {};
    }

    /** Every command that can be bound to a key (or, later, a MIDI message). */
    static std::vector<Command> allBindable()
    {
        std::vector<Command> all;

        for (int i = 0; i < 8; ++i)
            all.push_back ({ Type::selectPreset, i });

        all.push_back ({ Type::previousPreset, 0 });
        all.push_back ({ Type::nextPreset, 0 });
        all.push_back ({ Type::bankDown, 0 });
        all.push_back ({ Type::bankUp, 0 });

        for (int i = 0; i < numScenes; ++i)
            all.push_back ({ Type::selectScene, i });

        for (int i = 0; i < numBlocks; ++i)
            all.push_back ({ Type::toggleBlock, i });

        all.push_back ({ Type::toggleAmp, 0 });
        all.push_back ({ Type::toggleAmpChannel, 0 });
        all.push_back ({ Type::toggleAmpChannel, 1 });
        all.push_back ({ Type::toggleMute, 0 });

        for (auto t : { Type::tapTempo, Type::toggleMetronome, Type::toggleTuner,
                        Type::looperRecordPlay, Type::looperStop, Type::looperClear, Type::toggleStageView })
            all.push_back ({ t, 0 });

        return all;
    }
};

} // namespace eg
