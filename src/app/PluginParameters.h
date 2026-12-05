#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace eg
{

/** Helpers for showing a hosted plug-in's parameters as knobs on a block card.

    A card knob refers to a parameter by the plug-in's own stable parameter ID (falls back to
    the index for plug-ins without IDs), so presets keep working when a plug-in update adds
    parameters. For MIDI learn and scenes the knob is addressed as "vst<slot>:<id>". */
namespace PluginParameters
{
    inline juce::String idOf (const juce::AudioProcessorParameter& p)
    {
        if (auto* hosted = dynamic_cast<const juce::HostedAudioProcessorParameter*> (&p))
            if (hosted->getParameterID().isNotEmpty())
                return hosted->getParameterID();

        return juce::String (p.getParameterIndex());
    }

    inline juce::AudioProcessorParameter* find (juce::AudioPluginInstance* plugin, const juce::String& id)
    {
        if (plugin == nullptr)
            return nullptr;

        for (auto* p : plugin->getParameters())
            if (idOf (*p) == id)
                return p;

        return nullptr;
    }

    inline juce::String knobKey (int slot, const juce::String& id)  { return "vst" + juce::String (slot) + ":" + id; }

    inline bool parseKnobKey (const juce::String& key, int& slot, juce::String& id)
    {
        if (! key.startsWith ("vst") || ! key.containsChar (':'))
            return false;

        slot = key.substring (3).upToFirstOccurrenceOf (":", false, false).getIntValue();
        id = key.fromFirstOccurrenceOf (":", false, false);
        return id.isNotEmpty();
    }

    /** Sets a parameter from the message thread as one host gesture (shows up in the editor). */
    inline void set (juce::AudioProcessorParameter& p, float normalised)
    {
        p.beginChangeGesture();
        p.setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, normalised));
        p.endChangeGesture();
    }
}

} // namespace eg
