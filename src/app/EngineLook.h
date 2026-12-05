#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace eg
{

/** App-wide look: Theme colours on every stock JUCE widget (buttons, boxes, sliders, menus, dialogs). */
class EngineLook final : public juce::LookAndFeel_V4
{
public:
    EngineLook();

    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour& background,
                               bool highlighted, bool down) override;
    void drawComboBox (juce::Graphics&, int width, int height, bool down,
                       int buttonX, int buttonY, int buttonW, int buttonH, juce::ComboBox&) override;
};

} // namespace eg
