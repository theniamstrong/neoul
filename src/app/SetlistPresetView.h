#pragma once

#include "Rig.h"
#include "ScreenHeader.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace eg
{
class SetlistPresetView final : public juce::Component
{
public:
    SetlistPresetView (Rig&, std::function<juce::String (const Command&)> describeBinding,
                       std::function<void()> edit, std::function<void()> perform = {});
    void refresh();
    void setStatus (const juce::String&);
    /** Shows the shared top row (owned by the caller); this screen's controls go in its middle. */
    void setHeader (ScreenHeader*);
    /** Shows `strip` (owned by the caller) as a row under the top row, e.g. the practice tools. */
    void setToolStrip (juce::Component* strip);
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    class Choice final : public juce::Button
    {
    public:
        Choice (juce::String name, int slotIndex = -1, bool assigned = true, std::function<void()> edit = {});
        void update (bool selected, bool pending, const juce::String& binding = {});
        void paintButton (juce::Graphics&, bool highlighted, bool down) override;
        void resized() override;

    private:
        const int slotIndex;
        const bool assigned;
        std::unique_ptr<juce::TextButton> editButton;
        juce::String binding;
        bool pending = false;
    };

    void layoutChoices();
    void revealSelectedSlot();
    bool shouldShowRail() const;

    Rig& rig;
    std::function<juce::String (const Command&)> describeBinding;
    std::function<void()> openEditor;
    std::function<void()> openPerformance;
    juce::ComboBox modeBox;
    juce::TextButton newPresetButton { juce::String::fromUTF8 ("새 프리셋 편집") };
    juce::TextButton previousButton { juce::String::fromUTF8 ("‹ 이전") };
    juce::TextButton nextButton { juce::String::fromUTF8 ("다음 ›") };
    juce::Component songRows, presetTiles;
    juce::Viewport songList, presetGrid;
    juce::OwnedArray<Choice> songs, presets;
    juce::StringArray songNames, presetNames;
    juce::StringArray setlistNames;
    juce::String selectedSong, problem;
    int revealedSlot = -1;
    bool wasSwitching = false;
    bool showingSongs = false;
    bool railShown = true;
    ScreenHeader* screenHeader = nullptr;
    juce::Component* toolStrip = nullptr;
    juce::Rectangle<int> rail, summary, statusArea;
    juce::uint32 setlistsReadMs = 0;   // the setlist folder is re-listed at most every few seconds
};
}
