#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace eg
{

/** The top row shared by the bank, pedalboard and performance screens. Left: which screen is showing (one switch for
    all three). Right: the buttons that act on everything, in the same order on every screen. The middle is left
    free for the screen's own controls; the empty parts of the row let clicks through to them.

    One instance is moved between the screens by the main window, so its state never has to be kept in sync. */
class ScreenHeader final : public juce::Component
{
public:
    enum class Screen { banks, pedalboard, stage };
    static constexpr int height = 36;
    static constexpr int gap = 6;         // between buttons of one group
    static constexpr int groupGap = 16;   // between groups

    ScreenHeader();

    std::function<void (Screen)> onShowScreen;
    std::function<void (juce::Component& menuTarget)> onTools;
    std::function<void()> onTrainer, onMute, onPanic;

    void update (Screen current, bool muted);
    Screen getScreen() const noexcept { return screen; }

    /** The free part of the row between the screen switch and the global buttons, in the parent's coordinates. */
    juce::Rectangle<int> getMiddleArea() const;

    /** Width of a top-row button: its text plus the same padding everywhere, wide enough for every label it can show. */
    static int widthFor (juce::Button&, const juce::StringArray& otherLabels = {});

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    class Tab final : public juce::Button
    {
    public:
        explicit Tab (const juce::String& name);
        void paintButton (juce::Graphics&, bool highlighted, bool down) override;
    };

    Screen screen = Screen::banks;
    Tab banksTab, pedalboardTab, stageTab;
    juce::TextButton trainerButton { juce::String::fromUTF8 ("마디") }, toolsButton, muteButton, panicButton;
    juce::Rectangle<int> tabs, middle;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ScreenHeader)
};

} // namespace eg
