#include "SetlistEditor.h"
#include "BlockComponents.h"

namespace eg
{

using namespace juce;

SetlistEditor::SetlistEditor (Rig& r)
    : rig (r)
{
    title.setFont (FontOptions (16.0f, Font::bold));
    addAndMakeVisible (title);

    list.setRowHeight (28);
    list.setColour (ListBox::backgroundColourId, Theme::background);
    addAndMakeVisible (list);
    groupBox.onChange = [this] { rig.selectGroup (groupBox.getSelectedItemIndex()); timerCallback(); };
    addAndMakeVisible (groupBox);
    newSongButton.onClick = [safe = SafePointer<SetlistEditor> (this)]
    {
        auto* prompt = new AlertWindow ("New song", "Song name", MessageBoxIconType::NoIcon);
        prompt->addTextEditor ("name", {});
        prompt->addButton ("Create", 1, KeyPress (KeyPress::returnKey));
        prompt->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
        prompt->enterModalState (true, ModalCallbackFunction::create ([safe, prompt] (int result)
        {
            if (safe != nullptr && result == 1)
                safe->rig.createSong (prompt->getTextEditorContents ("name"));
        }), true);
    };
    addSongButton.onClick = [this, safe = SafePointer<SetlistEditor> (this)]
    {
        const auto names = rig.getSongNames();
        PopupMenu menu;
        for (int i = 0; i < names.size(); ++i)
            menu.addItem (i + 1, names[i]);
        menu.showMenuAsync (PopupMenu::Options().withTargetComponent (addSongButton),
                            [safe, names, listName = rig.getActiveSetlist()] (int choice)
                            {
                                if (safe != nullptr && choice > 0 && safe->rig.getActiveSetlist() == listName)
                                    safe->rig.addSongToSetlist (names[choice - 1]);
                            });
    };
    songUpButton.onClick = [this] { const auto i = rig.getGroupIndex(); rig.moveSongInSetlist (i, i - 1); };
    songDownButton.onClick = [this] { const auto i = rig.getGroupIndex(); rig.moveSongInSetlist (i, i + 1); };
    removeSongButton.onClick = [this] { rig.removeSongFromSetlist (rig.getGroupIndex()); };
    for (auto* b : { &newSongButton, &addSongButton, &songUpButton, &songDownButton, &removeSongButton })
        addAndMakeVisible (b);

    addCurrentButton.onClick = [this] { rig.addCurrentPresetToSong(); };
    addButton.onClick = [this, safeThis = SafePointer<SetlistEditor> (this)]
    {
        PopupMenu menu;
        auto& presets = rig.getPresets();

        for (int i = 0; i < presets.size(); ++i)
            menu.addItem (i + 1, String (i + 1) + ". " + presets.getName (i));

        menu.showMenuAsync (PopupMenu::Options().withTargetComponent (addButton),
                            [safeThis, song = rig.getActiveSong()] (int result)
                            {
                                if (safeThis != nullptr && result > 0 && safeThis->rig.getActiveSong() == song)
                                    safeThis->rig.addPresetToSong (result - 1);
                            });
    };
    removeButton.onClick = [this] { rig.removePresetFromSong (list.getSelectedRow()); };
    upButton.onClick = [this] { moveSelected (-1); };
    downButton.onClick = [this] { moveSelected (1); };

    for (auto* b : { &addCurrentButton, &addButton, &removeButton, &upButton, &downButton })
    {
        b->setWantsKeyboardFocus (false);
        addAndMakeVisible (b);
    }

    setSize (690, 520);
    timerCallback();
    startTimerHz (5);
}

void SetlistEditor::moveSelected (int delta)
{
    const auto row = list.getSelectedRow();
    const auto target = row + delta;

    if (row < 0 || ! isPositiveAndBelow (target, getNumRows()))
        return;

    if (rig.isSongMode())
        rig.movePresetInSong (row, target);
    else
        rig.movePresetInBankOrder (row, target);
    list.selectRow (target);
}

void SetlistEditor::timerCallback()
{
    const auto names = rig.getGroupNames();
    if (names != groups)
    {
        groups = names;
        groupBox.clear (dontSendNotification);
        groupBox.addItemList (groups, 1);
    }
    groupBox.setSelectedItemIndex (rig.getGroupIndex(), dontSendNotification);
    const auto inSetlist = rig.getActiveSetlist().isNotEmpty();
    const auto hasSong = rig.getActiveSong().isNotEmpty();
    title.setText (inSetlist ? "Setlist: " + rig.getActiveSetlist()
                   : rig.isSongMode() ? "All songs" : "Preset bank order", dontSendNotification);
    addSongButton.setEnabled (inSetlist && ! rig.getSongNames().isEmpty());
    removeSongButton.setEnabled (inSetlist && hasSong);
    songUpButton.setEnabled (inSetlist && rig.getGroupIndex() > 0);
    songDownButton.setEnabled (inSetlist && rig.getGroupIndex() + 1 < groups.size());
    addButton.setEnabled (hasSong && rig.getSlotCount() < Rig::presetsPerSong);
    addCurrentButton.setEnabled (addButton.isEnabled() && rig.getCurrentPresetIndex() >= 0);
    removeButton.setEnabled (hasSong);
    list.updateContent();
    list.repaint();
}

int SetlistEditor::getNumRows()
{
    return rig.isSongMode() ? rig.getSlotCount() : rig.getPresets().size();
}

void SetlistEditor::paintListBoxItem (int row, Graphics& g, int width, int height, bool selected)
{
    const auto current = row == (rig.isSongMode() ? rig.getCurrentSlot() : rig.getCurrentPresetIndex());

    if (selected)
        g.fillAll (Theme::panelBorder);

    const auto name = rig.isSongMode() ? rig.getSlotName (row) : rig.getPresets().getName (row);
    g.setColour (name.startsWith ("(missing)") ? Theme::danger : current ? Theme::accent : Theme::text);
    g.setFont (FontOptions (15.0f, current ? Font::bold : Font::plain));
    g.drawText (String (row + 1) + ".  " + name + (current ? "   <- playing" : ""), 10, 0, width - 20, height, Justification::centredLeft);
}

void SetlistEditor::listBoxItemDoubleClicked (int row, const MouseEvent&)
{
    if (rig.isSongMode())
        rig.selectSlot (row);
    else
        rig.selectPreset (row);
}

void SetlistEditor::paint (Graphics& g)
{
    g.fillAll (Theme::panel);
}

void SetlistEditor::resized()
{
    auto area = getLocalBounds().reduced (12);
    title.setBounds (area.removeFromTop (28));
    area.removeFromTop (6);
    auto group = area.removeFromTop (30);
    groupBox.setBounds (group.removeFromLeft (jmax (95, group.getWidth() - 468)).reduced (2, 0));
    for (auto [button, width] : { std::pair { &newSongButton, 104 }, { &addSongButton, 94 },
                                 { &songUpButton, 70 }, { &songDownButton, 88 }, { &removeSongButton, 112 } })
        button->setBounds (group.removeFromLeft (width).reduced (2, 0));
    area.removeFromTop (8);

    auto buttons = area.removeFromRight (150);
    area.removeFromRight (10);
    list.setBounds (area);

    for (auto* b : { &addCurrentButton, &addButton, &removeButton, &upButton, &downButton })
    {
        b->setBounds (buttons.removeFromTop (30));
        buttons.removeFromTop (8);
    }
}

} // namespace eg
