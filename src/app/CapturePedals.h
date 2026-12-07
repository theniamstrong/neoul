#pragma once

#include <juce_core/juce_core.h>

#include <vector>

namespace eg
{

/** A pedal that is captured with knobs (the conditioned NAM trainer, tools/conditional_drive).

    Each entry lists every control on the pedal's panel. Those without a fixed position are turned during the
    session, one or two of them: the first becomes the model's first control, the second its second. The rest
    stay where the entry says for the whole session, and every take records the full setting. */
struct CapturePedal
{
    struct Control
    {
        juce::String name;
        juce::String fixed;   // empty: turned during the session
    };

    juce::String id, name, part, note;   // part: which side or mode of the pedal this session takes
    std::vector<Control> controls;

    juce::StringArray turned() const
    {
        juce::StringArray names;
        for (const auto& c : controls)
            if (c.fixed.isEmpty())
                names.add (c.name);
        return names;
    }

    juce::String title() const { return name + part; }

    /** Positions as "g<0-10>_t<0-10>" labels (what the trainer reads), the last two kept out of training to
        check the in-between. Two knobs: corners, edges and middle of the square. One knob: six steps. */
    juce::StringArray plan() const
    {
        if (turned().size() == 1)
            return { "g0_t5", "g2_t5", "g4_t5", "g6_t5", "g8_t5", "g10_t5", "g3_t5", "g7_t5" };
        return { "g0_t0", "g0_t5", "g0_t10", "g5_t10", "g5_t5", "g5_t0", "g10_t0", "g10_t5", "g10_t10",
                 "g2.5_t2.5", "g7.5_t7.5" };
    }

    juce::StringArray holdout() const
    {
        const auto p = plan();
        return { p[p.size() - 2], p[p.size() - 1] };
    }
};

/** The pedals the capture window offers. The player's own pedals, with their knob names and where each other control
    stays, come from capture-pedals.json in the app's data folder (an array of { id, name, part, note, controls:
    [ { name, fixed } ] }); without it, a generic drive and a generic boost. Read once. */
inline const std::vector<CapturePedal>& capturePedals (const juce::File& dataFolder)
{
    static const std::vector<CapturePedal> pedals = [&]
    {
        std::vector<CapturePedal> list;
        const auto json = juce::JSON::parse (dataFolder.getChildFile ("capture-pedals.json"));
        if (const auto* items = json.getArray())
            for (const auto& item : *items)
            {
                CapturePedal p { item["id"].toString(), item["name"].toString(), item["part"].toString(),
                                 item["note"].toString(), {} };
                if (const auto* controls = item["controls"].getArray())
                    for (const auto& c : *controls)
                        p.controls.push_back ({ c["name"].toString(), c["fixed"].toString() });
                if (p.id.isNotEmpty() && p.name.isNotEmpty() && juce::isPositiveAndBelow (p.turned().size() - 1, 2))
                    list.push_back (std::move (p));
            }
        if (list.empty())
            list = { { "drive", juce::String::fromUTF8 ("드라이브 페달"), "",
                       juce::String::fromUTF8 ("Gain과 Tone을 돌리고, Volume과 그 밖의 노브·스위치는 끝까지 그대로 둡니다."),
                       { { "Gain", {} }, { "Tone", {} }, { "Volume", juce::String::fromUTF8 ("12시") } } },
                     { "boost", juce::String::fromUTF8 ("부스트 페달"), "",
                       juce::String::fromUTF8 ("부스트의 크기 노브만 돌립니다."),
                       { { "Level", {} } } } };
        return list;
    }();
    return pedals;
}

inline const CapturePedal* findCapturePedal (const juce::File& dataFolder, const juce::String& id)
{
    for (const auto& p : capturePedals (dataFolder))
        if (id == p.id)
            return &p;
    return nullptr;
}

} // namespace eg
