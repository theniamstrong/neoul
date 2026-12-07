#include "KeyBindings.h"

namespace eg
{

using namespace juce;

std::vector<std::pair<Command, KeyPress>> KeyBindings::defaults()
{
    using T = Command::Type;

    // One letter per pedal and amp; presets start unbound (the player picks them in the settings window).
    return { { { T::toggleBlock, (int) BlockId::compressor }, KeyPress ('q') },
             { { T::toggleBlock, (int) BlockId::kst },  KeyPress ('w') },   // "overdrive" in the brief
             { { T::toggleBlock, (int) BlockId::delay },      KeyPress ('e') },
             { { T::toggleBlock, (int) BlockId::reverb },     KeyPress ('r') },
             { { T::toggleBlock, (int) BlockId::modulation }, KeyPress ('t') },
             { { T::toggleBlock, (int) BlockId::str },      KeyPress ('a') },
             { { T::toggleBlock, (int) BlockId::dbd },   KeyPress ('s') },
             { { T::toggleBlock, (int) BlockId::cpd },       KeyPress ('d') },
             { { T::toggleBlock, (int) BlockId::klt },       KeyPress ('f') },
             { { T::toggleBlock, (int) BlockId::gate },       KeyPress ('g') },
             { { T::toggleBlock, (int) BlockId::jry },     KeyPress ('y') },
             { { T::toggleBlock, (int) BlockId::kot }, KeyPress ('i') },
             { { T::toggleBlock, (int) BlockId::oct }, KeyPress ('o') },
             { { T::toggleAmpChannel, 0 }, KeyPress ('b') },
             { { T::toggleAmpChannel, 1 }, KeyPress ('n') } };
}

const std::vector<KeyBindings::SystemKey>& KeyBindings::systemKeys()
{
    using T = Command::Type;
    using A = SystemKey::Action;

    static const auto keys = []
    {
        const auto text = [] (const char* utf8) { return String::fromUTF8 (utf8); };
        std::vector<SystemKey> k {
            { KeyPress (KeyPress::escapeKey), A::panic, {}, text ("패닉 · 모든 소리 끊기") },
            { KeyPress (KeyPress::F11Key), A::fullScreen, {}, text ("전체 화면") },
            { KeyPress ('s', ModifierKeys::ctrlModifier, 0), A::save, {}, text ("프리셋 저장") },
            { KeyPress (KeyPress::leftKey), A::command, { T::previousPreset, 0 }, text ("이전 프리셋") },
            { KeyPress (KeyPress::rightKey), A::command, { T::nextPreset, 0 }, text ("다음 프리셋") },
            { KeyPress ('['), A::command, { T::bankDown, 0 }, text ("이전 뱅크 · 곡") },
            { KeyPress (']'), A::command, { T::bankUp, 0 }, text ("다음 뱅크 · 곡") } };

        for (int i = 0; i < defaultSceneCount; ++i)
            k.push_back ({ KeyPress ('1' + i), A::command, { T::selectScene, i }, text ("장면 ") + sceneLetter (i) });

        k.push_back ({ KeyPress ('m'), A::command, { T::toggleMute, 0 }, text ("뮤트") });
        k.push_back ({ KeyPress ('u'), A::command, { T::toggleTuner, 0 }, text ("튜너") });
        k.push_back ({ KeyPress ('h'), A::command, { T::tapTempo, 0 }, text ("탭 템포") });
        k.push_back ({ KeyPress ('j'), A::command, { T::toggleMetronome, 0 }, text ("클릭(메트로놈) 켜기 · 끄기") });
        k.push_back ({ KeyPress ('l'), A::command, { T::looperRecordPlay, 0 }, text ("루퍼 녹음 · 재생") });
        k.push_back ({ KeyPress ('k'), A::command, { T::looperStop, 0 }, text ("루퍼 정지") });
        return k;
    }();

    return keys;
}

const KeyBindings::SystemKey* KeyBindings::findSystem (const KeyPress& key)
{
    auto code = key.getKeyCode();
    if (code >= KeyPress::numberPad1 && code <= KeyPress::numberPad8)   // the number pad picks scenes too
        code = '1' + code - KeyPress::numberPad1;
    const KeyPress plain (code, key.getModifiers(), 0);

    for (const auto& k : systemKeys())
        if (sameKey (k.key, plain))
            return &k;

    return nullptr;
}

bool KeyBindings::isSystemCommand (const Command& command)
{
    return std::any_of (systemKeys().begin(), systemKeys().end(),
                        [&] (const SystemKey& k) { return k.action == SystemKey::Action::command && k.command == command; });
}

String KeyBindings::whyNot (const KeyPress& key)
{
    const auto code = key.getKeyCode();

    if (! key.isValid())
        return String::fromUTF8 ("이 키는 쓸 수 없습니다.");

    if (const auto* system = findSystem (key))
        return describeKey (key) + String::fromUTF8 (" 키는 고정 단축키(") + system->label + String::fromUTF8 (")라 쓸 수 없습니다.");

    if (code == KeyPress::tabKey || code == KeyPress::returnKey || code == KeyPress::spaceKey
        || code == KeyPress::backspaceKey || code == KeyPress::deleteKey)
        return describeKey (key) + String::fromUTF8 (" 키는 화면 조작에 쓰여 배정할 수 없습니다.");

    if (key.getModifiers().isCtrlDown() || key.getModifiers().isAltDown() || key.getModifiers().isCommandDown())
        return String::fromUTF8 ("Ctrl · Alt 조합은 쓸 수 없습니다. 키 하나나 Shift+키를 쓰세요.");

    return {};
}

bool KeyBindings::sameKey (const KeyPress& a, const KeyPress& b)
{
    if (! a.isValid() || ! b.isValid())
        return false;

    // Letters compare case-insensitively ('q' == 'Q'); modifiers must match. Only A-Z are folded: on Windows the
    // function and arrow keys carry a flag above 16 bits, and a wide-character fold would cut it off (F2 == 'q').
    const auto fold = [] (int code) { return code >= 'A' && code <= 'Z' ? code - 'A' + 'a' : code; };
    const auto codeA = fold (a.getKeyCode());
    const auto codeB = fold (b.getKeyCode());
    const auto mods = ModifierKeys::shiftModifier | ModifierKeys::ctrlModifier | ModifierKeys::altModifier;

    return codeA == codeB
        && (a.getModifiers().getRawFlags() & mods) == (b.getModifiers().getRawFlags() & mods);
}

std::optional<Command> KeyBindings::find (const KeyPress& key) const
{
    for (const auto& [command, k] : bindings)
        if (sameKey (k, key))
            return command;

    return std::nullopt;
}

String KeyBindings::findPreset (const KeyPress& key) const
{
    for (const auto& [name, k] : presetBindings)
        if (sameKey (k, key))
            return name;

    return {};
}

std::optional<Command> KeyBindings::findForView (const KeyPress& key, View view) const
{
    using T = Command::Type;
    if (view == View::editor)
        return find (key);

    auto code = key.getKeyCode();
    if (code >= KeyPress::numberPad0 && code <= KeyPress::numberPad9)
        code = '0' + code - KeyPress::numberPad0;
    if (code >= '0' && code <= '9')
    {
        const auto index = code - '1';
        if (key.getModifiers().isAnyModifierKeyDown() || ! isPositiveAndBelow (index, defaultSceneCount))
            return std::nullopt;
        return Command { view == View::bank ? T::selectPreset : T::selectScene, index };
    }

    auto command = find (key);
    if (view == View::performance && command && command->type == T::selectPreset)
        command->type = T::selectScene;
    return command;
}

KeyPress KeyBindings::getKey (const Command& command) const
{
    for (const auto& k : systemKeys())
        if (k.action == SystemKey::Action::command && k.command == command)
            return k.key;

    for (const auto& [c, k] : bindings)
        if (c == command)
            return k;

    return {};
}

KeyPress KeyBindings::getPresetKey (const String& presetName) const
{
    for (const auto& [name, k] : presetBindings)
        if (name == presetName)
            return k;

    return {};
}

String KeyBindings::assign (const Command& command, const KeyPress& key)
{
    if (isSystemCommand (command))
        return command.describe() + String::fromUTF8 (": 고정 단축키라 바꿀 수 없습니다.");

    if (const auto why = whyNot (key); why.isNotEmpty())
        return why;

    for (const auto& [c, k] : bindings)
        if (c != command && sameKey (k, key))
            return describeKey (key) + String::fromUTF8 (" 키는 이미 \"") + c.describe()
                 + String::fromUTF8 ("\"에 쓰고 있습니다. 거기서 먼저 지우세요.");

    if (const auto preset = findPreset (key); preset.isNotEmpty())
        return describeKey (key) + String::fromUTF8 (" 키는 이미 프리셋 \"") + preset
             + String::fromUTF8 ("\"에 쓰고 있습니다. 거기서 먼저 지우세요.");

    clear (command);
    bindings.push_back ({ command, key });
    return {};
}

void KeyBindings::release (const KeyPress& key)
{
    bindings.erase (std::remove_if (bindings.begin(), bindings.end(), [&] (const auto& b) { return sameKey (b.second, key); }),
                    bindings.end());
    presetBindings.erase (std::remove_if (presetBindings.begin(), presetBindings.end(),
                                          [&] (const auto& b) { return sameKey (b.second, key); }),
                          presetBindings.end());
}

String KeyBindings::move (const Command& command, const KeyPress& key)
{
    if (isSystemCommand (command))
        return command.describe() + String::fromUTF8 (": 고정 단축키라 바꿀 수 없습니다.");

    if (const auto why = whyNot (key); why.isNotEmpty())
        return why;

    release (key);
    clear (command);
    bindings.push_back ({ command, key });
    return {};
}

String KeyBindings::movePreset (const String& presetName, const KeyPress& key)
{
    if (presetName.isEmpty())
        return String::fromUTF8 ("프리셋 이름이 없습니다.");

    if (const auto why = whyNot (key); why.isNotEmpty())
        return why;

    release (key);
    clearPreset (presetName);
    presetBindings.push_back ({ presetName, key });
    return {};
}

void KeyBindings::clear (const Command& command)
{
    bindings.erase (std::remove_if (bindings.begin(), bindings.end(),
                                    [&] (const auto& b) { return b.first == command; }),
                    bindings.end());
}

void KeyBindings::clearPreset (const String& presetName)
{
    presetBindings.erase (std::remove_if (presetBindings.begin(), presetBindings.end(),
                                          [&] (const auto& b) { return b.first == presetName; }),
                          presetBindings.end());
}

String KeyBindings::describeKey (const KeyPress& key)
{
    return key.isValid() ? key.getTextDescriptionWithIcons().toUpperCase() : String ("-");
}

ValueTree KeyBindings::toValueTree() const
{
    ValueTree tree ("KeyBindings");

    for (const auto& command : Command::allBindable())
    {
        if (isSystemCommand (command))
            continue;

        // Every known command is written, unbound ones with an empty key, so that a key the
        // player cleared stays cleared and only genuinely new commands receive defaults.
        ValueTree b ("Binding");
        b.setProperty ("command", command.toId(), nullptr);
        b.setProperty ("key", getKey (command).isValid() ? getKey (command).getTextDescription() : String(), nullptr);
        tree.appendChild (b, nullptr);
    }

    for (const auto& [name, key] : presetBindings)
    {
        ValueTree b ("PresetBinding");
        b.setProperty ("preset", name, nullptr);
        b.setProperty ("key", key.getTextDescription(), nullptr);
        tree.appendChild (b, nullptr);
    }

    return tree;
}

void KeyBindings::fromValueTree (const ValueTree& tree)
{
    if (! tree.hasType ("KeyBindings"))
        return;

    bindings.clear();
    presetBindings.clear();
    StringArray savedCommands;

    for (const auto& b : tree)
    {
        const auto key = KeyPress::createFromDescription (b.getProperty ("key").toString());
        // Skip anything invalid, fixed or conflicting rather than trusting the file blindly. Keys saved before the
        // system keys were fixed (1-4 presets, Z/X/C/V scenes, M, U, H, J, L, K) end here.
        const auto usable = key.isValid() && ! isReserved (key) && ! find (key).has_value() && findPreset (key).isEmpty();

        if (b.hasType ("PresetBinding"))
        {
            if (const auto name = b.getProperty ("preset").toString(); name.isNotEmpty() && usable)
                presetBindings.push_back ({ name, key });
            continue;
        }

        const auto command = Command::fromId (b.getProperty ("command").toString());

        if (command.type == Command::Type::none || isSystemCommand (command))
            continue;

        if (usable)
        {
            clear (command);
            bindings.push_back ({ command, key });
        }

        savedCommands.add (command.toId());
    }

    // Commands added in newer versions get their default key (if that key is still free).
    for (const auto& [command, key] : defaults())
        if (! savedCommands.contains (command.toId()) && ! getKey (command).isValid() && ! find (key).has_value()
            && findPreset (key).isEmpty())
            bindings.push_back ({ command, key });
}

} // namespace eg
