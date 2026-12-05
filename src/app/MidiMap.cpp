#include "MidiMap.h"

namespace eg
{

using namespace juce;

//==============================================================================
MidiTrigger MidiTrigger::fromMessage (const MidiMessage& m)
{
    if (m.isController())
        return { Kind::cc, m.getChannel(), m.getControllerNumber() };

    if (m.isProgramChange())
        return { Kind::programChange, m.getChannel(), m.getProgramChangeNumber() };

    if (m.isNoteOn())   // note-on with velocity 0 counts as note-off in JUCE
        return { Kind::note, m.getChannel(), m.getNoteNumber() };

    return {};
}

bool MidiTrigger::accepts (const MidiTrigger& incoming) const noexcept
{
    return isValid() && kind == incoming.kind && number == incoming.number
        && (channel == 0 || channel == incoming.channel);
}

bool MidiTrigger::overlaps (const MidiTrigger& o) const noexcept
{
    return isValid() && kind == o.kind && number == o.number
        && (channel == 0 || o.channel == 0 || channel == o.channel);
}

String MidiTrigger::describe() const
{
    String text;

    switch (kind)
    {
        case Kind::cc:            text = "CC " + String (number); break;
        case Kind::programChange: text = "PC " + String (number); break;
        case Kind::note:          text = "Note " + MidiMessage::getMidiNoteName (number, true, true, 3); break;
        case Kind::none:          return "-";
    }

    if (channel > 0)
        text << " (ch " << channel << ")";

    return text;
}

String MidiTrigger::toText() const
{
    switch (kind)
    {
        case Kind::cc:            return "cc:" + String (channel) + ":" + String (number);
        case Kind::programChange: return "pc:" + String (channel) + ":" + String (number);
        case Kind::note:          return "note:" + String (channel) + ":" + String (number);
        case Kind::none:          break;
    }

    return {};
}

MidiTrigger MidiTrigger::fromText (const String& text)
{
    const auto parts = StringArray::fromTokens (text, ":", "");

    if (parts.size() != 3)
        return {};

    const auto kind = parts[0] == "cc" ? Kind::cc : parts[0] == "pc" ? Kind::programChange
                    : parts[0] == "note" ? Kind::note : Kind::none;
    const auto channel = parts[1].getIntValue(), number = parts[2].getIntValue();

    if (kind == Kind::none || ! isPositiveAndBelow (channel, 17) || ! isPositiveAndBelow (number, 128))
        return {};

    return { kind, channel, number };
}

//==============================================================================
MidiMap::Result MidiMap::handle (const MidiMessage& message)
{
    Result result;
    const auto incoming = MidiTrigger::fromMessage (message);

    if (! incoming.isValid())
        return result;

    // Press detection for footswitch CCs: value crossing up to >= 64.
    auto pressed = true;
    auto value = 127;

    if (incoming.kind == MidiTrigger::Kind::cc)
    {
        value = message.getControllerValue();
        const auto key = (incoming.channel << 8) | incoming.number;
        const auto previous = lastCcValue.count (key) > 0 ? lastCcValue[key] : 0;
        lastCcValue[key] = value;
        pressed = latchingSwitches || (value >= 64 && previous < 64);
    }

    lastMessage = incoming.describe() + (incoming.kind == MidiTrigger::Kind::cc ? " = " + String (value) : String());

    if (learning.has_value())
    {
        // Learn on any channel the message came on; the binding then listens on all channels,
        // which is what a single foot controller needs.
        const MidiTrigger trigger { incoming.kind, 0, incoming.number };
        const auto target = *learning;

        if (target.parameter.has_value())
        {
            if (incoming.kind != MidiTrigger::Kind::cc)
            {
                result.learnError = "Knobs can only learn a CC (expression pedal / controller knob), not " + incoming.describe() + ".";
                lastLearnResult = result.learnError;
                return result;
            }

            if (auto error = assignParameter (*target.parameter, trigger); error.isNotEmpty())
                result.learnError = error;
            else
                result.learned = trigger.describe();
        }
        else if (target.command.has_value())
        {
            if (incoming.kind == MidiTrigger::Kind::cc && ! pressed && ! latchingSwitches)
                return result;   // wait for the press, not the release

            if (auto error = assign (*target.command, trigger); error.isNotEmpty())
                result.learnError = error;
            else
                result.learned = trigger.describe();
        }

        learning.reset();
        lastLearnResult = result.learned.isNotEmpty() ? "Learned " + result.learned : result.learnError;
        return result;
    }

    for (const auto& [target, trigger] : parameters)
        if (trigger.accepts (incoming))
            result.parameters.push_back ({ target, (float) value / 127.0f });

    if (pressed)
        for (const auto& [command, trigger] : commands)
            if (trigger.accepts (incoming))
                result.commands.push_back (command);

    if (programChangeSelectsPreset && isPositiveAndBelow (incoming.channel - 1, (int) midiBanks.size()))
    {
        auto& bank = midiBanks[(size_t) incoming.channel - 1];
        if (incoming.kind == MidiTrigger::Kind::cc && (incoming.number == 0 || incoming.number == 32)
                                                   && usedBy (incoming, nullptr, nullptr).isEmpty())
        {
            const auto current = bank.value_or (0);
            bank = incoming.number == 0 ? (current & 127) | (value << 7) : (current & ~127) | value;
        }
        else if (incoming.kind == MidiTrigger::Kind::programChange && result.commands.empty())
            result.commands.push_back ({ Command::Type::midiProgram, incoming.number, bank.value_or (-1) });
    }

    return result;
}

//==============================================================================
String MidiMap::usedBy (const MidiTrigger& trigger, const Command* exceptCommand, const MidiParameterTarget* exceptParam) const
{
    for (const auto& [c, t] : commands)
        if ((exceptCommand == nullptr || c != *exceptCommand) && t.overlaps (trigger))
            return "\"" + c.describe() + "\"";

    for (const auto& [p, t] : parameters)
        if ((exceptParam == nullptr || ! (p == *exceptParam)) && t.overlaps (trigger))
            return "the knob " + p.unit + " / " + p.paramId;

    return {};
}

String MidiMap::assign (const Command& command, const MidiTrigger& trigger)
{
    if (! trigger.isValid() || command.type == Command::Type::none)
        return "Nothing to assign.";

    if (const auto other = usedBy (trigger, &command, nullptr); other.isNotEmpty())
        return trigger.describe() + " is already used by " + other + ". Clear it there first.";

    clear (command);
    commands.push_back ({ command, trigger });
    return {};
}

void MidiMap::clear (const Command& command)
{
    commands.erase (std::remove_if (commands.begin(), commands.end(), [&] (const auto& b) { return b.first == command; }),
                    commands.end());
}

MidiTrigger MidiMap::getTrigger (const Command& command) const
{
    for (const auto& [c, t] : commands)
        if (c == command)
            return t;

    return {};
}

String MidiMap::assignParameter (const MidiParameterTarget& target, const MidiTrigger& trigger)
{
    if (trigger.kind != MidiTrigger::Kind::cc)
        return "Knobs can only be controlled by a CC.";

    if (const auto other = usedBy (trigger, nullptr, &target); other.isNotEmpty())
        return trigger.describe() + " is already used by " + other + ". Clear it there first.";

    clearParameter (target);
    parameters.push_back ({ target, trigger });
    return {};
}

void MidiMap::clearParameter (const MidiParameterTarget& target)
{
    parameters.erase (std::remove_if (parameters.begin(), parameters.end(), [&] (const auto& b) { return b.first == target; }),
                      parameters.end());
}

MidiTrigger MidiMap::getParameterTrigger (const MidiParameterTarget& target) const
{
    for (const auto& [p, t] : parameters)
        if (p == target)
            return t;

    return {};
}

void MidiMap::learnCommand (const Command& command)            { learning = LearnTarget { command, std::nullopt }; }
void MidiMap::learnParameter (const MidiParameterTarget& target) { learning = LearnTarget { std::nullopt, target }; }
void MidiMap::cancelLearn()                                     { learning.reset(); }

String MidiMap::describeLearning() const
{
    if (! learning.has_value())
        return {};

    return learning->command.has_value() ? learning->command->describe()
                                         : learning->parameter->unit + " / " + learning->parameter->paramId;
}

//==============================================================================
ValueTree MidiMap::toValueTree() const
{
    ValueTree tree ("MidiMap");
    tree.setProperty ("pcSelectsPreset", programChangeSelectsPreset, nullptr);
    tree.setProperty ("latching", latchingSwitches, nullptr);

    for (const auto& [c, t] : commands)
    {
        ValueTree b ("Command");
        b.setProperty ("command", c.toId(), nullptr);
        b.setProperty ("midi", t.toText(), nullptr);
        tree.appendChild (b, nullptr);
    }

    for (const auto& [p, t] : parameters)
    {
        ValueTree b ("Parameter");
        b.setProperty ("unit", p.unit, nullptr);
        b.setProperty ("param", p.paramId, nullptr);
        b.setProperty ("midi", t.toText(), nullptr);
        tree.appendChild (b, nullptr);
    }

    return tree;
}

void MidiMap::fromValueTree (const ValueTree& tree)
{
    if (! tree.hasType ("MidiMap"))
        return;

    commands.clear();
    parameters.clear();
    midiBanks.fill (std::nullopt);
    programChangeSelectsPreset = tree.getProperty ("pcSelectsPreset", true);
    latchingSwitches = tree.getProperty ("latching", false);

    // assign() refuses invalid or conflicting entries rather than trusting the file blindly.
    for (const auto& b : tree)
    {
        const auto trigger = MidiTrigger::fromText (b.getProperty ("midi").toString());

        if (b.hasType ("Command"))
            assign (Command::fromId (b.getProperty ("command").toString()), trigger);
        else if (b.hasType ("Parameter"))
            assignParameter ({ b.getProperty ("unit").toString(), b.getProperty ("param").toString() }, trigger);
    }
}

} // namespace eg
