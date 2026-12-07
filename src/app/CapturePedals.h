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
        // The part of the knob's travel that is recorded, in percent. A knob that silences the pedal at its left end
        // (a take there fails as "no signal") starts higher; the positions below are spread over this range.
        double minPercent = 0.0, maxPercent = 100.0;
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

    /** The recorded ranges of a session ({ name, min, max } per turned knob) put onto this pedal. */
    void applyRanges (const juce::var& ranges)
    {
        if (const auto* items = ranges.getArray())
            for (const auto& item : *items)
                for (auto& c : controls)
                    if (c.fixed.isEmpty() && c.name == item["name"].toString())
                    {
                        c.minPercent = juce::jlimit (0.0, 90.0, (double) item["min"]);
                        c.maxPercent = juce::jlimit (c.minPercent + 10.0, 100.0, (double) item["max"]);
                    }
    }

    /** The turned knobs that stand at the start of their recorded range in the position `label` (g<0-10>_t<0-10>),
        each with the start 20 points higher (at most 80 %). A knob that is silent at its left end is such a knob when
        the take there has no signal. */
    std::vector<std::pair<juce::String, double>> raisedStarts (const juce::String& label) const
    {
        const auto gain = label.fromFirstOccurrenceOf ("g", false, false).upToFirstOccurrenceOf ("_", false, false).getDoubleValue() * 10.0;
        const auto tone = label.fromLastOccurrenceOf ("t", false, false).getDoubleValue() * 10.0;
        std::vector<std::pair<juce::String, double>> starts;
        int k = 0;
        for (const auto& c : controls)
        {
            if (c.fixed.isNotEmpty())
                continue;
            const auto percent = k++ == 0 ? gain : tone;
            if (std::abs (percent - c.minPercent) < 0.5 && c.minPercent < 80.0)
                starts.push_back ({ c.name, juce::jmin (80.0, c.minPercent + 20.0) });
        }
        return starts;
    }

    void setMinPercent (const juce::String& knob, double percent)
    {
        for (auto& c : controls)
            if (c.fixed.isEmpty() && c.name == knob)
            {
                c.minPercent = percent;
                c.maxPercent = juce::jmax (c.maxPercent, percent + 10.0);
            }
    }

    /** Positions as "g<0-10>_t<0-10>" labels (what the trainer reads), the last two kept out of training to
        check the in-between. Two knobs: corners, edges and middle of the square. One knob: six steps. The knob
        positions are spread over each knob's recorded range, and are always the real position of the knob. */
    juce::StringArray plan() const
    {
        std::vector<const Control*> knobs;
        for (const auto& c : controls)
            if (c.fixed.isEmpty())
                knobs.push_back (&c);

        // 0..1 along the recorded range of knob k, on the 0..10 scale of the real knob, without trailing zeros
        const auto value = [&] (size_t k, double fraction)
        {
            const auto v = (knobs[k]->minPercent + fraction * (knobs[k]->maxPercent - knobs[k]->minPercent)) / 10.0;
            auto text = juce::String (v, 2);
            while (text.endsWithChar ('0')) text = text.dropLastCharacters (1);
            return text.endsWithChar ('.') ? text.dropLastCharacters (1) : text;
        };
        const auto label = [&] (double gain, double tone) { return "g" + value (0, gain) + "_t" + (knobs.size() > 1 ? value (1, tone) : juce::String ("5")); };

        if (knobs.size() == 1)
            return { label (0, 0), label (0.2, 0), label (0.4, 0), label (0.6, 0), label (0.8, 0), label (1, 0), label (0.3, 0), label (0.7, 0) };
        return { label (0, 0), label (0, 0.5), label (0, 1), label (0.5, 1), label (0.5, 0.5), label (0.5, 0), label (1, 0),
                 label (1, 0.5), label (1, 1), label (0.25, 0.25), label (0.75, 0.75) };
    }

    juce::StringArray holdout() const
    {
        const auto p = plan();
        return { p[p.size() - 2], p[p.size() - 1] };
    }
};

/** The pedals the capture window offers. The player's own pedals, with their knob names and where each other control
    stays, come from capture-pedals.json in the app's data folder (an array of { id, name, part, note, controls:
    [ { name, fixed, min, max } ]; min and max, in percent of the knob's travel, narrow a turned knob's recorded range); without it, a generic drive and a generic boost. Read once. */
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
                    {
                        CapturePedal::Control control { c["name"].toString(), c["fixed"].toString() };
                        if (c.hasProperty ("min")) control.minPercent = juce::jlimit (0.0, 90.0, (double) c["min"]);
                        if (c.hasProperty ("max")) control.maxPercent = juce::jlimit (control.minPercent + 10.0, 100.0, (double) c["max"]);
                        p.controls.push_back (control);
                    }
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
