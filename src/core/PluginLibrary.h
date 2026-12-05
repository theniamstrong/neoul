#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <optional>

namespace eg
{

/** Owns plug-in format handling and the list of known (scanned) plug-ins.
    Message-thread only. Nothing here runs on the audio thread.
*/
class PluginLibrary
{
public:
    PluginLibrary();

    juce::AudioPluginFormatManager& getFormatManager() noexcept { return formatManager; }
    juce::KnownPluginList& getKnownPlugins() noexcept           { return knownPlugins; }
    const juce::KnownPluginList& getKnownPlugins() const noexcept { return knownPlugins; }

    /** Returns the first known plug-in whose name contains the given text (case-insensitive). */
    std::optional<juce::PluginDescription> findNamed (const juce::String& part) const;

    /** Reads plug-in descriptions straight from a .vst3 bundle/file (scans that file only)
        and adds them to the known list. */
    juce::Array<juce::PluginDescription> addPluginFile (const juce::File& vst3File);

    /** Scans the default VST3 folders in-process. Used by the console checker; the GUI uses
        JUCE's PluginListComponent, which has crash protection via a dead-man's-pedal file. */
    void scanDefaultVst3Locations (const juce::File& deadMansPedal);

    std::unique_ptr<juce::AudioPluginInstance> createInstance (const juce::PluginDescription&,
                                                               double sampleRate, int blockSize,
                                                               juce::String& error);

    void createInstanceAsync (const juce::PluginDescription&, double sampleRate, int blockSize,
                              juce::AudioPluginFormat::PluginCreationCallback);

    //== State helpers =============================================================
    static juce::MemoryBlock getState (juce::AudioPluginInstance&);
    static void setState (juce::AudioPluginInstance&, const juce::MemoryBlock&);

    static juce::String toBase64 (const juce::MemoryBlock&);
    static juce::MemoryBlock fromBase64 (const juce::String&);

    static bool isNamed (const juce::PluginDescription&, const juce::String& part);

private:
    juce::AudioPluginFormat* getVst3Format() const;

    juce::AudioPluginFormatManager formatManager;
    juce::KnownPluginList knownPlugins;
};

} // namespace eg
