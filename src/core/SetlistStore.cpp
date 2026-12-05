#include "SetlistStore.h"

namespace eg
{

using namespace juce;

namespace
{
constexpr auto songListHeader = "# EG Engine song list 1";
}

SetlistStore::SetlistStore (File listDirectory, String suffix)
    : directory (std::move (listDirectory)), extension (std::move (suffix))
{
    directory.createDirectory();
}

String SetlistStore::legalName (const String& name)
{
    return File::createLegalFileName (name.removeCharacters ("\r\n").trim());
}

StringArray SetlistStore::getNames() const
{
    StringArray names;

    for (const auto& f : directory.findChildFiles (File::findFiles, false, "*" + extension))
        names.add (f.getFileNameWithoutExtension());

    names.sortNatural();
    return names;
}

std::optional<StringArray> SetlistStore::loadSongs (const String& name) const
{
    auto lines = load (name);
    if (lines[0] != songListHeader)
        return std::nullopt;
    lines.remove (0);
    return lines;
}

bool SetlistStore::saveSongs (const String& name, const StringArray& songNames) const
{
    StringArray lines { songListHeader };
    lines.addArray (songNames);
    return save (name, lines);
}

bool SetlistStore::exists (const String& name) const
{
    return legalName (name).isNotEmpty() && fileFor (name).existsAsFile();
}

StringArray SetlistStore::load (const String& name) const
{
    StringArray lines;

    if (exists (name))
    {
        lines.addLines (fileFor (name).loadFileAsString());
        lines.trim();
        lines.removeEmptyStrings();
    }

    return lines;
}

bool SetlistStore::save (const String& name, const StringArray& presetFileNames) const
{
    if (legalName (name).isEmpty())
        return false;

    return fileFor (name).replaceWithText (presetFileNames.joinIntoString ("\n"));
}

bool SetlistStore::remove (const String& name) const
{
    const auto f = fileFor (name);
    return legalName (name).isNotEmpty() && (! f.exists() || f.moveToTrash());
}

} // namespace eg
