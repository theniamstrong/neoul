#pragma once

#include "Rig.h"
#include "ScreenHeader.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace eg
{

/** The current preset's performance controls and footswitch assignments. */
class StageView final : public juce::Component
{
public:
    StageView (Rig&, std::function<juce::String (const Command&)> describeBinding, std::function<void()> editEffects);

    void refresh();
    /** Shows the shared top row (owned by the caller); this screen's controls go in its middle. */
    void setHeader (ScreenHeader*);
    /** Shows `strip` (owned by the caller) as a row under the top row, e.g. the practice tools. */
    void setToolStrip (juce::Component* strip);
    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;

private:
    class Pad final : public juce::TextButton
    {
    public:
        Pad();
        void paintButton (juce::Graphics&, bool highlighted, bool down) override;
        void resized() override;
        juce::TextButton editButton;
        int number = 0;
        juce::String kind;
        juce::Colour accent;
        bool isScene = false;
    };

    Rig& rig;
    std::function<juce::String (const Command&)> describeBinding;
    std::function<void()> editEffects;
    juce::ComboBox modeBox;
    juce::TextButton layoutButton, saveButton;
    juce::TextButton previousPreset, nextPreset, addSlotButton, removeSlotButton;
    std::array<Pad, PerformanceLayout::maxSlots> pads;
    std::array<juce::ComboBox, PerformanceLayout::maxSlots> assignments;
    std::vector<Command> choices;
    juce::StringArray choiceNames;
    bool editing = false;
    int displayedCount = 0, displayedPreset = -2;
    juce::Rectangle<int> heading;
    ScreenHeader* screenHeader = nullptr;
    juce::Component* toolStrip = nullptr;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StageView)
};

} // namespace eg
