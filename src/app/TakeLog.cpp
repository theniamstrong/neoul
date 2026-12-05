#include "TakeLog.h"

#include "Rig.h"

#include <algorithm>

using namespace juce;

namespace eg
{

namespace
{
    String textOf (const BlockParameters& parameters, int index)
    {
        const auto& spec = parameters.spec (index);
        const auto value = parameters.get (index);

        if (spec.isChoice())
            return spec.choices[roundToInt (value)];

        return (String (value, 2) + " " + spec.unit).trimEnd();
    }
}

std::vector<TakeLog::Entry> TakeLog::readRig() const
{
    auto& engine = rig.getEngine();
    const auto& amp = engine.getAmp();
    std::vector<Entry> entries;

    auto add = [&] (const String& item, const String& value, bool isKnob = false)
    {
        entries.push_back ({ item, value, isKnob });
    };

    auto addParameters = [&] (const String& owner, const BlockParameters& parameters)
    {
        for (int i = 0; i < parameters.size(); ++i)
            add (owner + " / " + parameters.spec (i).name, textOf (parameters, i), ! parameters.spec (i).isChoice());
    };

    add ("Preset", rig.getPresetName());
    add ("Scene", String::charToString ((juce_wchar) ('A' + rig.getCurrentScene())));
    add ("Input channel", String (engine.getInputChannel() + 1));
    add ("Input gain", String (engine.getInputGainDb(), 1) + " dB", true);

    String order;

    for (const auto unit : engine.getChainOrder())
        order << (order.isEmpty() ? "" : " > ") << Rig::unitKey (unit);

    add ("Chain", order);
    add ("Amp", amp.isEnabled() ? "ON" : "OFF");

    for (int a = 0; a < AmpSection::numAmps; ++a)
        add ("Amp " + String::charToString ((juce_wchar) ('A' + a)) + " plug-in", rig.getAmpController (a).getPluginName());

    addParameters ("Amp", amp.getParameters());

    for (int i = 0; i < numBlocks; ++i)
    {
        const auto id = blockIdFromIndex (i);
        const auto& block = engine.getBlock (id);
        const auto& name = getBlockInfo (id).name;
        add (name, block.isEnabled() ? "ON" : "OFF");

        // Which sound the block makes: its own model, VST3s, or a capture of the real pedal.
        // (The list keeps the same items in the same order whatever the source: update() pairs them by position.)
        const auto& nam = block.getNam();
        const auto source = block.getSource();
        add (name + " / source", source == ChainBlock::Source::builtIn  ? String ("built-in")
                               : source == ChainBlock::Source::external ? String ("VST3")
                               : "NAM " + (nam.isLoaded() ? nam.getFile().getFileName() : String ("(none)")));
        add (name + " / NAM level", String (nam.getTrimDb(), 1) + " dB", true);

        addParameters (name, block.getParameters());
    }

    return entries;
}

void TakeLog::start (const String& headerText)
{
    header = headerText;
    lines.clear();
    tracked.clear();
    current = readRig();

    for (const auto& entry : current)
    {
        tracked.push_back ({ entry.value, entry.value, 0.0 });
        lines.push_back ({ 0.0, entry.item, entry.value });
    }
}

void TakeLog::update (double seconds)
{
    current = readRig();

    for (size_t i = 0; i < current.size(); ++i)
    {
        const auto& entry = current[i];
        auto& t = tracked[i];

        if (entry.value != t.seen)
        {
            t.seen = entry.value;
            t.seenAt = seconds;
        }

        if (t.seen == t.logged)
            continue;

        if (! entry.isKnob || seconds - t.seenAt >= knobSettleSeconds)
        {
            lines.push_back ({ t.seenAt, entry.item, t.seen });
            t.logged = t.seen;
        }
    }
}

bool TakeLog::finish (const File& wavFile, double seconds)
{
    // Knobs still moving (or a change in the very last moments) belong in the log too
    update (seconds);

    for (size_t i = 0; i < tracked.size(); ++i)
        if (tracked[i].seen != tracked[i].logged)
            lines.push_back ({ tracked[i].seenAt, current[i].item, tracked[i].seen });

    // A knob is stamped when it last moved but written later, after switches that came after it
    std::stable_sort (lines.begin(), lines.end(), [] (const Line& a, const Line& b) { return a.seconds < b.seconds; });

    String text;
    text << "# neoul take log for " << wavFile.getFileName() << "\n"
         << "# " << header.replaceCharacter ('\n', ' ') << "\n"
         << "# seconds<tab>item<tab>value; the lines at 0.000 are the state when recording started\n";

    for (const auto& line : lines)
        text << String (line.seconds, 3) << "\t" << line.item << "\t" << line.value << "\n";

    return wavFile.withFileExtension ("txt").getNonexistentSibling (false).replaceWithText (text, false, false, "\n");
}

} // namespace eg
