#pragma once

#include "KeyBindings.h"
#include "MidiMap.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace eg
{

/** Settings page for keyboard shortcuts and MIDI foot-controller bindings.
    Keys: press "Set", then the key. MIDI: press "Learn", then the footswitch. Duplicates and
    reserved keys are refused with a message instead of silently stealing the binding. */
class ShortcutsComponent final : public juce::Component,
                                 private juce::Timer
{
public:
    ShortcutsComponent (KeyBindings&, MidiMap&, std::function<void()> onChanged);
    ~ShortcutsComponent() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    struct Row
    {
        Command command;
        std::unique_ptr<juce::Label> name, key, midi;
        std::unique_ptr<juce::TextButton> set, clear, learn, forget;
    };

    void timerCallback() override;
    void refreshRows();
    void startCapture (int rowIndex);
    void startLearn (int rowIndex);
    void showMessage (const juce::String&, bool isError);

    KeyBindings& bindings;
    MidiMap& midi;
    std::function<void()> changed;
    std::vector<Row> rows;
    int capturingRow = -1, learningRow = -1;

    juce::Viewport viewport;
    juce::Component list;
    juce::Label message, lastMidi;
    juce::TextButton resetButton { "Reset keys to defaults" };
    juce::ToggleButton pcToggle { "Program Change selects preset (PC 0 = preset 1)" },
                       latchToggle { "Latching footswitches (every CC message triggers)" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ShortcutsComponent)
};

} // namespace eg
