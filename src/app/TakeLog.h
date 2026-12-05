#pragma once

#include <juce_core/juce_core.h>

#include <vector>

namespace eg
{

class Rig;

/** What the rig was doing during a recorded take: a text file beside the WAV, one line per
    change, "seconds <tab> item <tab> value", with seconds counted on the take itself.

    It compares the rig with its last state instead of listening for commands, so a change is
    caught whichever way it was made: mouse, key, MIDI, scene or preset. Switches are written
    at once; a knob only when it has settled, so one turn is one line, stamped with the moment
    it last moved. The first lines hold the state at 0 s.

    Message thread only. What a hosted plug-in does inside itself is not visible here: an amp plug-in
    tone picked in its own window is not logged (see Rig: its parameters say nothing about it).
*/
class TakeLog
{
public:
    explicit TakeLog (Rig& rigToWatch) : rig (rigToWatch) {}

    void start (const juce::String& headerText);
    void update (double seconds);

    /** Writes next to the take, never over an existing file. Returns false if it could not. */
    bool finish (const juce::File& wavFile, double seconds);

    static constexpr double knobSettleSeconds = 0.25;

private:
    struct Entry
    {
        juce::String item, value;
        bool isKnob = false;
    };

    struct Tracked
    {
        juce::String logged, seen;
        double seenAt = 0.0;
    };

    struct Line
    {
        double seconds;
        juce::String item, value;
    };

    std::vector<Entry> readRig() const;

    Rig& rig;
    juce::String header;
    std::vector<Tracked> tracked;
    std::vector<Entry> current;
    std::vector<Line> lines;
};

} // namespace eg
