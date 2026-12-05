#pragma once

#include <juce_data_structures/juce_data_structures.h>

#include <optional>

namespace eg
{

/** Presets on disk: one "<name>.egpreset" XML file per preset in a folder the app owns,
    plus "bank.txt" holding the order. Recovery copies live in a separate subfolder.
    Message thread only.
*/
class PresetStore
{
public:
    explicit PresetStore (juce::File presetDirectory);

    const juce::File& getDirectory() const noexcept { return directory; }

    /** Re-reads the folder: keeps the saved order, appends new files, drops missing ones. */
    void rescan();

    int size() const noexcept                         { return entries.size(); }
    juce::String getName (int index) const            { return isPositiveAndBelowSize (index) ? entries[index].name : juce::String(); }
    juce::String getFileName (int index) const        { return isPositiveAndBelowSize (index) ? entries[index].fileName : juce::String(); }
    int indexOfFileName (const juce::String&) const;

    std::optional<juce::ValueTree> load (int index) const;
    bool saveRecoveryPoint (int index, const juce::ValueTree&) const;
    bool hasRecoveryPoints (int index) const;
    juce::Array<juce::File> getRecoveryPoints (int index) const;
    std::optional<juce::ValueTree> loadRecoveryPoint (int index, const juce::File&) const;

    /** Writes the preset. With overwriteIndex it replaces that file (keeping its bank position),
        otherwise it creates a new file at the end of the bank. Returns the bank index, or -1. */
    int save (juce::ValueTree preset, const juce::String& name, std::optional<int> overwriteIndex = std::nullopt);

    /** Moves the preset file to the recycle bin (recoverable) and removes it from the bank. */
    bool remove (int index);

    bool move (int fromIndex, int toIndex);

    static constexpr auto fileSuffix = ".egpreset";

private:
    struct Entry { juce::String fileName, name; };

    bool isPositiveAndBelowSize (int index) const noexcept { return index >= 0 && index < entries.size(); }
    juce::File fileFor (const Entry& e) const               { return directory.getChildFile (e.fileName); }
    juce::File recoveryDirectory (int index) const;
    juce::String uniqueFileName (const juce::String& name) const;
    bool writeBank() const;

    juce::File directory;
    juce::Array<Entry> entries;
};

} // namespace eg
