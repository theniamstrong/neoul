#include "PresetStore.h"

namespace eg
{

using namespace juce;

namespace
{
std::optional<ValueTree> readPreset (const File& file)
{
    if (auto xml = parseXML (file))
        if (auto tree = ValueTree::fromXml (*xml); tree.hasType ("Preset"))
            return tree;

    return std::nullopt;
}
}

PresetStore::PresetStore (File presetDirectory)
    : directory (std::move (presetDirectory))
{
    directory.createDirectory();
    rescan();
}

void PresetStore::rescan()
{
    entries.clear();

    auto readName = [] (const File& f)
    {
        if (auto xml = parseXML (f))
            return xml->getStringAttribute ("name", f.getFileNameWithoutExtension());

        return f.getFileNameWithoutExtension();
    };

    StringArray order;
    order.addLines (directory.getChildFile ("bank.txt").loadFileAsString());
    order.removeEmptyStrings();

    for (const auto& fileName : order)
    {
        const auto f = directory.getChildFile (fileName);

        if (f.existsAsFile() && indexOfFileName (fileName) < 0)
            entries.add ({ fileName, readName (f) });
    }

    auto files = directory.findChildFiles (File::findFiles, false, String ("*") + fileSuffix);
    files.sort();

    for (const auto& f : files)
        if (indexOfFileName (f.getFileName()) < 0)
            entries.add ({ f.getFileName(), readName (f) });

    writeBank();
}

int PresetStore::indexOfFileName (const String& fileName) const
{
    for (int i = 0; i < entries.size(); ++i)
        if (entries.getReference (i).fileName.equalsIgnoreCase (fileName))
            return i;

    return -1;
}

std::optional<ValueTree> PresetStore::load (int index) const
{
    return isPositiveAndBelowSize (index) ? readPreset (fileFor (entries.getReference (index))) : std::nullopt;
}

File PresetStore::recoveryDirectory (int index) const
{
    return isPositiveAndBelowSize (index)
        ? directory.getChildFile ("Recovery").getChildFile (fileFor (entries.getReference (index)).getFileName())
        : File {};
}

bool PresetStore::saveRecoveryPoint (int index, const ValueTree& preset) const
{
    const auto folder = recoveryDirectory (index);
    if (folder == File() || folder.createDirectory().failed())
        return false;
    const auto xml = preset.createXml();
    return xml != nullptr && xml->writeTo (folder.getChildFile (Uuid().toString() + fileSuffix));
}

bool PresetStore::hasRecoveryPoints (int index) const
{
    const auto folder = recoveryDirectory (index);
    return folder.isDirectory()
        && RangedDirectoryIterator (folder, false, String ("*") + fileSuffix, File::findFiles) != RangedDirectoryIterator();
}

Array<File> PresetStore::getRecoveryPoints (int index) const
{
    const auto folder = recoveryDirectory (index);
    if (! folder.isDirectory())
        return {};

    auto files = folder.findChildFiles (File::findFiles, false, String ("*") + fileSuffix);
    std::sort (files.begin(), files.end(), [] (const File& a, const File& b) {
        return a.getLastModificationTime() > b.getLastModificationTime();
    });
    return files;
}

std::optional<ValueTree> PresetStore::loadRecoveryPoint (int index, const File& file) const
{
    if (! isPositiveAndBelowSize (index) || file.getParentDirectory() != recoveryDirectory (index)
        || ! file.hasFileExtension (fileSuffix))
        return std::nullopt;

    return readPreset (file);
}

String PresetStore::uniqueFileName (const String& name) const
{
    auto base = File::createLegalFileName (name.trim());

    if (base.isEmpty())
        base = "Preset";

    auto candidate = base + fileSuffix;
    const auto recoveryRoot = directory.getChildFile ("Recovery");

    for (int n = 2; directory.getChildFile (candidate).exists() || recoveryRoot.getChildFile (candidate).exists(); ++n)
        candidate = base + " (" + String (n) + ")" + fileSuffix;

    return candidate;
}

int PresetStore::save (ValueTree preset, const String& name, std::optional<int> overwriteIndex)
{
    preset.setProperty ("name", name, nullptr);

    int index;

    if (overwriteIndex.has_value() && isPositiveAndBelowSize (*overwriteIndex))
    {
        index = *overwriteIndex;
        entries.getReference (index).name = name;
    }
    else
    {
        entries.add ({ uniqueFileName (name), name });
        index = entries.size() - 1;
    }

    const auto xml = preset.createXml();

    if (xml == nullptr || ! xml->writeTo (fileFor (entries.getReference (index))))
        return -1;

    writeBank();
    return index;
}

bool PresetStore::remove (int index)
{
    if (! isPositiveAndBelowSize (index))
        return false;

    const auto f = fileFor (entries.getReference (index));
    const auto removed = ! f.exists() || f.moveToTrash();

    if (removed)
    {
        entries.remove (index);
        writeBank();
    }

    return removed;
}

bool PresetStore::move (int fromIndex, int toIndex)
{
    if (! isPositiveAndBelowSize (fromIndex) || ! isPositiveAndBelowSize (toIndex))
        return false;
    entries.move (fromIndex, toIndex);
    if (writeBank())
        return true;
    entries.move (toIndex, fromIndex);
    return false;
}

bool PresetStore::writeBank() const
{
    StringArray order;

    for (const auto& e : entries)
        order.add (e.fileName);

    return directory.getChildFile ("bank.txt").replaceWithText (order.joinIntoString ("\n"));
}

} // namespace eg
