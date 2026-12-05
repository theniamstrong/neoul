#pragma once

#include "core/Commands.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_data_structures/juce_data_structures.h>

#include <map>
#include <optional>
#include <array>

namespace eg
{

/** One MIDI message type a binding listens to: a CC number, a program change or a note,
    on one channel (1..16) or any channel (0). */
struct MidiTrigger
{
    enum class Kind { none, cc, programChange, note };

    Kind kind = Kind::none;
    int channel = 0;   // 0 = any
    int number = 0;

    bool isValid() const noexcept { return kind != Kind::none; }

    /** CC, program change or note-on (velocity > 0); anything else gives an invalid trigger. */
    static MidiTrigger fromMessage (const juce::MidiMessage&);

    /** Same kind and number; a binding on channel 0 accepts every channel. */
    bool accepts (const MidiTrigger& incoming) const noexcept;

    /** Same kind and number on overlapping channels (two bindings would fire together). */
    bool overlaps (const MidiTrigger& other) const noexcept;

    bool operator== (const MidiTrigger& o) const noexcept { return kind == o.kind && channel == o.channel && number == o.number; }

    juce::String describe() const;          // "CC 64", "PC 3 (ch 2)", "Note C3"
    juce::String toText() const;            // "cc:1:64" (settings file)
    static MidiTrigger fromText (const juce::String&);
};

/** A parameter a continuous controller drives, e.g. an expression pedal on the delay mix. */
struct MidiParameterTarget
{
    juce::String unit, paramId;   // as in scenes: "delay"/"mix", "amp"/"aLevel"
    bool operator== (const MidiParameterTarget& o) const noexcept { return unit == o.unit && paramId == o.paramId; }
};

/** MIDI -> Command / parameter mapping, plus MIDI learn. Pure logic (no devices, no Rig) so
    it can be tested; the app feeds it incoming messages and acts on the result.

    - Footswitch CCs: by default a command fires when the value goes to >= 64 (momentary
      switches send 127 on press, 0 on release). With "latching" every CC message fires
      (switches that alternate 127 / 0 on each press).
    - A bound Program Change runs its command. Otherwise it carries the program number and
      the last unbound MIDI Bank Select value on that channel to the rig.
    - A trigger can only belong to one binding (assign refuses duplicates). Parameters only
      take CCs.
    Message thread only.
*/
class MidiMap
{
public:
    struct ParameterChange
    {
        MidiParameterTarget target;
        float normalised = 0.0f;   // 0..1, the Rig maps it onto the parameter's range
    };

    struct Result
    {
        std::vector<Command> commands;
        std::vector<ParameterChange> parameters;
        juce::String learned;   // non-empty when this message completed a MIDI learn
        juce::String learnError;
    };

    Result handle (const juce::MidiMessage&);

    //== Command bindings
    juce::String assign (const Command&, const MidiTrigger&);
    void clear (const Command&);
    MidiTrigger getTrigger (const Command&) const;

    //== Parameter mappings (CC only)
    juce::String assignParameter (const MidiParameterTarget&, const MidiTrigger&);
    void clearParameter (const MidiParameterTarget&);
    MidiTrigger getParameterTrigger (const MidiParameterTarget&) const;

    //== Learn: the next suitable message is bound
    void learnCommand (const Command&);
    void learnParameter (const MidiParameterTarget&);
    void cancelLearn();
    bool isLearning() const noexcept                  { return learning.has_value(); }
    juce::String describeLearning() const;

    //== Options
    bool programChangeSelectsPreset = true;
    bool latchingSwitches = false;

    juce::ValueTree toValueTree() const;
    void fromValueTree (const juce::ValueTree&);

    /** "CC 64", "PC 3" ... of the last message received (for the settings page). */
    juce::String getLastMessage() const               { return lastMessage; }

    /** Outcome of the last learn ("CC 64" or why it was refused), for the settings page. */
    juce::String getLastLearnResult() const           { return lastLearnResult; }

private:
    juce::String usedBy (const MidiTrigger&, const Command* exceptCommand, const MidiParameterTarget* exceptParam) const;

    struct LearnTarget
    {
        std::optional<Command> command;
        std::optional<MidiParameterTarget> parameter;
    };

    std::vector<std::pair<Command, MidiTrigger>> commands;
    std::vector<std::pair<MidiParameterTarget, MidiTrigger>> parameters;
    std::optional<LearnTarget> learning;
    std::map<int, int> lastCcValue;   // (channel << 8 | number) -> value, for press detection
    std::array<std::optional<int>, 16> midiBanks;
    juce::String lastMessage, lastLearnResult;
};

} // namespace eg
