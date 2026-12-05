#include "PluginLibrary.h"

namespace eg
{

using namespace juce;

PluginLibrary::PluginLibrary()
{
    // VST3 is the only external format this app hosts.
    formatManager.addFormat (std::make_unique<VST3PluginFormat>());
}

AudioPluginFormat* PluginLibrary::getVst3Format() const
{
    for (auto* format : formatManager.getFormats())
        if (format->getName() == "VST3")
            return format;

    return nullptr;
}

bool PluginLibrary::isNamed (const PluginDescription& d, const String& part)
{
    return part.isNotEmpty() && (d.name.containsIgnoreCase (part) || d.descriptiveName.containsIgnoreCase (part));
}

std::optional<PluginDescription> PluginLibrary::findNamed (const String& part) const
{
    for (const auto& d : knownPlugins.getTypes())
        if (isNamed (d, part))
            return d;

    return std::nullopt;
}

Array<PluginDescription> PluginLibrary::addPluginFile (const File& vst3File)
{
    Array<PluginDescription> added;

    if (auto* format = getVst3Format())
    {
        OwnedArray<PluginDescription> found;
        knownPlugins.scanAndAddFile (vst3File.getFullPathName(), false, found, *format);

        for (auto* d : found)
            added.add (*d);
    }

    return added;
}

void PluginLibrary::scanDefaultVst3Locations (const File& deadMansPedal)
{
    if (auto* format = getVst3Format())
    {
        PluginDirectoryScanner scanner (knownPlugins, *format, format->getDefaultLocationsToSearch(),
                                        true, deadMansPedal, false);
        String name;

        while (scanner.scanNextFile (true, name))
        {}
    }
}

std::unique_ptr<AudioPluginInstance> PluginLibrary::createInstance (const PluginDescription& d,
                                                                    double sampleRate, int blockSize,
                                                                    String& error)
{
    return formatManager.createPluginInstance (d, sampleRate, blockSize, error);
}

void PluginLibrary::createInstanceAsync (const PluginDescription& d, double sampleRate, int blockSize,
                                         AudioPluginFormat::PluginCreationCallback callback)
{
    formatManager.createPluginInstanceAsync (d, sampleRate, blockSize, std::move (callback));
}

MemoryBlock PluginLibrary::getState (AudioPluginInstance& p)
{
    MemoryBlock state;
    p.getStateInformation (state);
    return state;
}

void PluginLibrary::setState (AudioPluginInstance& p, const MemoryBlock& state)
{
    if (state.getSize() > 0)
        p.setStateInformation (state.getData(), (int) state.getSize());
}

String PluginLibrary::toBase64 (const MemoryBlock& block)
{
    return block.toBase64Encoding();
}

MemoryBlock PluginLibrary::fromBase64 (const String& text)
{
    MemoryBlock block;
    block.fromBase64Encoding (text);
    return block;
}

} // namespace eg
