#pragma once

#include <juce_core/juce_core.h>
#include <optional>

namespace eg
{

/** Ordered references stored in one file per setlist or song. Message thread only. */
class SetlistStore
{
public:
    explicit SetlistStore (juce::File listDirectory, juce::String extension = ".setlist");

    const juce::File& getDirectory() const noexcept { return directory; }

    /** Names of all setlists, alphabetical. */
    juce::StringArray getNames() const;
    bool exists (const juce::String& name) const;

    /** Preset filenames in a song or legacy setlist. */
    juce::StringArray load (const juce::String& name) const;
    bool save (const juce::String& name, const juce::StringArray& presetFileNames) const;

    /** Nullopt denotes a legacy flat setlist. */
    std::optional<juce::StringArray> loadSongs (const juce::String& name) const;
    bool saveSongs (const juce::String& name, const juce::StringArray& songNames) const;

    /** Moves the setlist file to the recycle bin. */
    bool remove (const juce::String& name) const;

    static juce::String legalName (const juce::String&);

private:
    juce::File fileFor (const juce::String& name) const { return directory.getChildFile (legalName (name) + extension); }

    juce::File directory;
    juce::String extension;
};

} // namespace eg
