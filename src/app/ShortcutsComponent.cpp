#include "ShortcutsComponent.h"
#include "BlockComponents.h"

namespace eg
{

using namespace juce;

ShortcutsComponent::ShortcutsComponent (KeyBindings& b, MidiMap& m, std::function<void()> onChanged)
    : bindings (b), midi (m), changed (std::move (onChanged))
{
    setWantsKeyboardFocus (true);

    for (const auto& command : Command::allBindable())
    {
        Row row;
        row.command = command;
        row.name = std::make_unique<Label> (String(), command.describe());

        for (auto* l : { &row.key, &row.midi })
        {
            *l = std::make_unique<Label>();
            (*l)->setJustificationType (Justification::centred);
            (*l)->setColour (Label::backgroundColourId, Theme::panelBorder);
        }

        row.set = std::make_unique<TextButton> ("Set");
        row.clear = std::make_unique<TextButton> ("x");
        row.learn = std::make_unique<TextButton> ("Learn");
        row.forget = std::make_unique<TextButton> ("x");
        row.clear->setTooltip ("Remove the key");
        row.forget->setTooltip ("Remove the MIDI binding");

        const auto index = (int) rows.size();
        row.set->onClick = [this, index] { startCapture (index); };
        row.learn->onClick = [this, index] { startLearn (index); };

        row.clear->onClick = [this, index]
        {
            bindings.clear (rows[(size_t) index].command);
            capturingRow = -1;
            refreshRows();
            showMessage (rows[(size_t) index].command.describe() + ": no key", false);
            changed();
        };

        row.forget->onClick = [this, index]
        {
            midi.clear (rows[(size_t) index].command);
            refreshRows();
            showMessage (rows[(size_t) index].command.describe() + ": no MIDI", false);
            changed();
        };

        for (auto* c : std::initializer_list<Component*> { row.name.get(), row.key.get(), row.set.get(), row.clear.get(),
                                                          row.midi.get(), row.learn.get(), row.forget.get() })
        {
            c->setWantsKeyboardFocus (false);
            list.addAndMakeVisible (c);
        }

        rows.push_back (std::move (row));
    }

    viewport.setViewedComponent (&list, false);
    viewport.setScrollBarsShown (true, false);
    addAndMakeVisible (viewport);

    message.setJustificationType (Justification::centredLeft);
    addAndMakeVisible (message);

    lastMidi.setJustificationType (Justification::centredLeft);
    lastMidi.setColour (Label::textColourId, Theme::dimText);
    addAndMakeVisible (lastMidi);

    pcToggle.setToggleState (midi.programChangeSelectsPreset, dontSendNotification);
    pcToggle.onClick = [this] { midi.programChangeSelectsPreset = pcToggle.getToggleState(); changed(); };
    latchToggle.setToggleState (midi.latchingSwitches, dontSendNotification);
    latchToggle.onClick = [this] { midi.latchingSwitches = latchToggle.getToggleState(); changed(); };

    for (auto* c : std::initializer_list<Component*> { &pcToggle, &latchToggle, &resetButton })
    {
        c->setWantsKeyboardFocus (false);
        addAndMakeVisible (c);
    }

    resetButton.onClick = [this]
    {
        bindings.resetToDefaults();
        capturingRow = -1;
        refreshRows();
        showMessage ("Default keys restored (MIDI bindings unchanged).", false);
        changed();
    };

    showMessage ("Keys work while neoul (or a plug-in window it opened) is the active window. "
                 "Esc = panic and F11 = full screen are fixed. MIDI inputs are chosen in Audio Settings. "
                 "Knobs: right-click a knob for MIDI learn (expression pedal).", false);
    refreshRows();
    setSize (780, 640);
    startTimerHz (10);
}

ShortcutsComponent::~ShortcutsComponent()
{
    if (learningRow >= 0)
        midi.cancelLearn();
}

void ShortcutsComponent::timerCallback()
{
    lastMidi.setText ("Last MIDI received: " + (midi.getLastMessage().isNotEmpty() ? midi.getLastMessage() : String ("(nothing yet)")),
                      dontSendNotification);

    if (learningRow >= 0 && ! midi.isLearning())
    {
        // The main window handled the message and finished the learn.
        const auto result = midi.getLastLearnResult();
        const auto ok = result.startsWith ("Learned");
        learningRow = -1;
        refreshRows();
        showMessage (result, ! ok);

        if (ok)
            changed();
    }
}

void ShortcutsComponent::refreshRows()
{
    for (size_t i = 0; i < rows.size(); ++i)
    {
        auto& row = rows[i];
        const auto capturing = (int) i == capturingRow;
        const auto learning = (int) i == learningRow;
        row.key->setText (capturing ? String ("press a key...") : KeyBindings::describeKey (bindings.getKey (row.command)),
                          dontSendNotification);
        row.key->setColour (Label::backgroundColourId, capturing ? Theme::accentSoft : Theme::panelBorder);
        row.midi->setText (learning ? String ("press the switch...") : midi.getTrigger (row.command).describe(),
                           dontSendNotification);
        row.midi->setColour (Label::backgroundColourId, learning ? Theme::accentSoft : Theme::panelBorder);
    }
}

void ShortcutsComponent::startCapture (int rowIndex)
{
    capturingRow = rowIndex;
    refreshRows();
    showMessage ("Press the new key for \"" + rows[(size_t) rowIndex].command.describe() + "\" (Esc cancels).", false);
    grabKeyboardFocus();
}

void ShortcutsComponent::startLearn (int rowIndex)
{
    learningRow = rowIndex;
    midi.learnCommand (rows[(size_t) rowIndex].command);
    refreshRows();
    showMessage ("Press the footswitch (or send the CC / Program Change / note) for \""
                   + rows[(size_t) rowIndex].command.describe() + "\". Esc cancels.", false);
    grabKeyboardFocus();
}

bool ShortcutsComponent::keyPressed (const KeyPress& key)
{
    if (learningRow >= 0 && key == KeyPress::escapeKey)
    {
        midi.cancelLearn();
        learningRow = -1;
        refreshRows();
        showMessage ("MIDI learn cancelled.", false);
        return true;
    }

    if (capturingRow < 0)
        return false;

    const auto& command = rows[(size_t) capturingRow].command;

    if (key == KeyPress::escapeKey)
    {
        capturingRow = -1;
        refreshRows();
        showMessage ("Cancelled.", false);
        return true;
    }

    const auto error = bindings.assign (command, key);
    capturingRow = -1;
    refreshRows();

    if (error.isNotEmpty())
    {
        showMessage (error, true);
    }
    else
    {
        showMessage (command.describe() + " = " + KeyBindings::describeKey (key), false);
        changed();
    }

    return true;
}

void ShortcutsComponent::showMessage (const String& text, bool isError)
{
    message.setText (text, dontSendNotification);
    message.setColour (Label::textColourId, isError ? Theme::danger : Theme::dimText);
}

void ShortcutsComponent::paint (Graphics& g)
{
    g.fillAll (Theme::panel);

    g.setColour (Theme::dimText);
    g.setFont (FontOptions (13.0f, Font::bold));
    auto header = getLocalBounds().reduced (12).removeFromTop (20);
    const auto width = viewport.getWidth() - viewport.getScrollBarThickness() - 4;
    auto r = header.withWidth (width);
    r.removeFromRight (34 + 6 + 60 + 6);
    g.drawText ("MIDI", r.removeFromRight (150), Justification::centred);
    r.removeFromRight (16 + 34 + 6 + 50 + 6);
    g.drawText ("Key", r.removeFromRight (110), Justification::centred);
    g.drawText ("Command", r, Justification::centredLeft);
}

void ShortcutsComponent::resized()
{
    auto area = getLocalBounds().reduced (12);
    area.removeFromTop (22);   // column headers (painted)

    auto bottom = area.removeFromBottom (28);
    resetButton.setBounds (bottom.removeFromRight (180));
    area.removeFromBottom (4);
    latchToggle.setBounds (area.removeFromBottom (24));
    pcToggle.setBounds (area.removeFromBottom (24));
    lastMidi.setBounds (area.removeFromBottom (20));
    message.setBounds (area.removeFromBottom (44));
    area.removeFromBottom (6);
    viewport.setBounds (area);

    const auto rowH = 30;
    const auto width = area.getWidth() - viewport.getScrollBarThickness() - 4;
    list.setSize (width, rowH * (int) rows.size());

    for (size_t i = 0; i < rows.size(); ++i)
    {
        auto r = Rectangle<int> (0, (int) i * rowH, width, rowH).reduced (0, 3);
        auto& row = rows[i];
        row.forget->setBounds (r.removeFromRight (34));
        r.removeFromRight (6);
        row.learn->setBounds (r.removeFromRight (60));
        r.removeFromRight (6);
        row.midi->setBounds (r.removeFromRight (150));
        r.removeFromRight (16);
        row.clear->setBounds (r.removeFromRight (34));
        r.removeFromRight (6);
        row.set->setBounds (r.removeFromRight (50));
        r.removeFromRight (6);
        row.key->setBounds (r.removeFromRight (110));
        r.removeFromRight (10);
        row.name->setBounds (r);
    }
}

} // namespace eg
