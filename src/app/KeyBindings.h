#pragma once

#include "core/Commands.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <optional>

namespace eg
{

/** Windows repeats a key that is held down. Commands are toggles and preset steps, so they must
    fire once per press: this tells a repeat from a new press of the same key. */
class HeldKeyFilter
{
public:
    /** True if this is the key already held. Otherwise remembers it as the held key. */
    bool isRepeat (const juce::KeyPress& key)
    {
        if (held.isValid() && key == held)
            return true;

        held = key;
        return false;
    }

    /** Forgets the held key once it is up. */
    void update (const std::function<bool (int keyCode)>& isDown = juce::KeyPress::isKeyCurrentlyDown)
    {
        if (held.isValid() && ! isDown (held.getKeyCode()))
            held = {};
    }

private:
    juce::KeyPress held;
};

/** Keyboard -> Command mapping in two layers (decided by the user, 2026-12-05).

    System keys are fixed and listed in systemKeys(): Esc (panic), F11 (full screen), Ctrl+S (save), the arrows and
    [ ] for presets and banks, 1 to 8 for scenes A to H, and the practice keys. They can never be bound.

    Every other key is the player's: one per pedal, amp or preset at most, and a key belongs to one of them. assign()
    refuses a key in use; move() and movePreset() take it from whatever had it. Presets are bound by name, so a key
    follows its preset when the list is reordered. */
class KeyBindings
{
public:
    enum class View { editor, bank, performance };

    /** A fixed key: a Command, or one of the window's own actions. */
    struct SystemKey
    {
        enum class Action { command, panic, fullScreen, save };

        juce::KeyPress key;
        Action action = Action::command;
        Command command;
        juce::String label;   // what it does, as the settings window says it
    };

    KeyBindings() { resetToDefaults(); }

    static std::vector<std::pair<Command, juce::KeyPress>> defaults();
    static const std::vector<SystemKey>& systemKeys();
    static const SystemKey* findSystem (const juce::KeyPress&);
    static bool isSystemCommand (const Command&);
    /** Empty if the key may be given to a pedal or preset, otherwise why not. */
    static juce::String whyNot (const juce::KeyPress&);
    static bool isReserved (const juce::KeyPress& key)   { return whyNot (key).isNotEmpty(); }

    void resetToDefaults() { bindings = defaults(); presetBindings.clear(); }

    std::optional<Command> find (const juce::KeyPress&) const;
    std::optional<Command> findForView (const juce::KeyPress&, View) const;
    juce::KeyPress getKey (const Command&) const;

    /** Returns an empty string on success, otherwise why the key was refused. */
    juce::String assign (const Command&, const juce::KeyPress&);
    void clear (const Command&);

    /** Like assign(), but a key in use moves here from its pedal or preset. */
    juce::String move (const Command&, const juce::KeyPress&);
    juce::String movePreset (const juce::String& presetName, const juce::KeyPress&);
    juce::String findPreset (const juce::KeyPress&) const;
    juce::KeyPress getPresetKey (const juce::String& presetName) const;
    void clearPreset (const juce::String& presetName);

    juce::ValueTree toValueTree() const;
    void fromValueTree (const juce::ValueTree&);

    static juce::String describeKey (const juce::KeyPress&);

private:
    static bool sameKey (const juce::KeyPress&, const juce::KeyPress&);

    void release (const juce::KeyPress&);

    std::vector<std::pair<Command, juce::KeyPress>> bindings;
    std::vector<std::pair<juce::String, juce::KeyPress>> presetBindings;
};

} // namespace eg
