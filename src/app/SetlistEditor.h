#pragma once

#include "Rig.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace eg
{

/** Edits the bank order, song presets and the active setlist's song order. */
class SetlistEditor final : public juce::Component,
                            private juce::ListBoxModel,
                            private juce::Timer
{
public:
    explicit SetlistEditor (Rig&);

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    int getNumRows() override;
    void paintListBoxItem (int row, juce::Graphics&, int width, int height, bool selected) override;
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override;
    void timerCallback() override;
    void moveSelected (int delta);

    Rig& rig;
    juce::Label title;
    juce::ListBox list { "Setlist", this };
    juce::TextButton addCurrentButton { "Add current preset" }, addButton { "Add preset..." },
                     removeButton { "Remove" }, upButton { "Up" }, downButton { "Down" };
    juce::ComboBox groupBox;
    juce::TextButton newSongButton { "New song..." }, addSongButton { "Add song..." },
                     songUpButton { "Song up" }, songDownButton { "Song down" }, removeSongButton { "Remove from setlist" };
    juce::StringArray groups;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SetlistEditor)
};

} // namespace eg
