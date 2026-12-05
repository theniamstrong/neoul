#include "EngineLook.h"
#include "BlockComponents.h"

namespace eg
{
using namespace juce;

EngineLook::EngineLook()
    : LookAndFeel_V4 (ColourScheme { Theme::background, Theme::raised, Theme::panel, Theme::panelBorder, Theme::text,
                                     Theme::accent, Theme::accentInk, Theme::accent, Theme::text })
{
    setDefaultSansSerifTypefaceName ("Segoe UI");

    setColour (ResizableWindow::backgroundColourId, Theme::background);
    setColour (DocumentWindow::textColourId, Theme::text);

    setColour (TextButton::buttonColourId, Theme::raised);
    setColour (TextButton::buttonOnColourId, Theme::accent);
    setColour (TextButton::textColourOffId, Theme::text);
    setColour (TextButton::textColourOnId, Theme::accentInk);
    setColour (ToggleButton::tickColourId, Theme::accent);
    setColour (ToggleButton::tickDisabledColourId, Theme::dimText);

    setColour (ComboBox::backgroundColourId, Theme::raised);
    setColour (ComboBox::outlineColourId, Theme::panelBorder);
    setColour (ComboBox::arrowColourId, Theme::dimText);
    setColour (ComboBox::focusedOutlineColourId, Theme::accent);
    setColour (PopupMenu::backgroundColourId, Theme::panel);
    setColour (PopupMenu::highlightedBackgroundColourId, Theme::accent);
    setColour (PopupMenu::highlightedTextColourId, Theme::accentInk);

    setColour (Slider::trackColourId, Theme::accent);
    setColour (Slider::thumbColourId, Theme::accent);
    setColour (Slider::backgroundColourId, Theme::panelBorder);
    setColour (Slider::rotarySliderFillColourId, Theme::accent);
    setColour (Slider::rotarySliderOutlineColourId, Theme::panelBorder);
    setColour (Slider::textBoxTextColourId, Theme::text);
    setColour (Slider::textBoxBackgroundColourId, Theme::raised);
    setColour (Slider::textBoxOutlineColourId, Theme::panelBorder);

    setColour (TextEditor::backgroundColourId, Theme::raised);
    setColour (TextEditor::outlineColourId, Theme::panelBorder);
    setColour (TextEditor::focusedOutlineColourId, Theme::accent);
    setColour (TextEditor::highlightColourId, Theme::accent.withAlpha (0.35f));
    setColour (CaretComponent::caretColourId, Theme::accent);
    setColour (Label::textColourId, Theme::text);
    setColour (Label::textWhenEditingColourId, Theme::text);

    setColour (ListBox::backgroundColourId, Theme::panel);
    setColour (ScrollBar::thumbColourId, Theme::panelBorder.brighter (0.25f));
    setColour (AlertWindow::backgroundColourId, Theme::panel);
    setColour (AlertWindow::textColourId, Theme::text);
    setColour (AlertWindow::outlineColourId, Theme::panelBorder);
    setColour (TooltipWindow::backgroundColourId, Theme::raised);
    setColour (TooltipWindow::textColourId, Theme::text);
    setColour (TooltipWindow::outlineColourId, Theme::panelBorder);
    setColour (BubbleComponent::backgroundColourId, Theme::raised);
    setColour (BubbleComponent::outlineColourId, Theme::panelBorder);
}

void EngineLook::drawButtonBackground (Graphics& g, Button& button, const Colour& background, bool highlighted, bool down)
{
    const auto box = button.getLocalBounds().toFloat().reduced (0.5f);
    auto fill = background.withMultipliedAlpha (button.isEnabled() ? 1.0f : 0.5f);
    if (down)
        fill = fill.contrasting (0.12f);
    else if (highlighted)
        fill = fill.contrasting (0.06f);

    g.setColour (fill);
    g.fillRoundedRectangle (box, Theme::controlRadius);

    // A lit button needs no outline; an unlit one sits on the panel with a hairline.
    if (! button.getToggleState())
    {
        g.setColour (button.hasKeyboardFocus (false) ? Theme::accent : Theme::panelBorder);
        g.drawRoundedRectangle (box, Theme::controlRadius, 1.0f);
    }
}

void EngineLook::drawComboBox (Graphics& g, int width, int height, bool, int, int, int, int, ComboBox& box)
{
    const auto area = Rectangle<float> (0.0f, 0.0f, (float) width, (float) height).reduced (0.5f);
    g.setColour (box.findColour (ComboBox::backgroundColourId).withMultipliedAlpha (box.isEnabled() ? 1.0f : 0.5f));
    g.fillRoundedRectangle (area, Theme::controlRadius);
    g.setColour (box.findColour (box.hasKeyboardFocus (true) ? ComboBox::focusedOutlineColourId : ComboBox::outlineColourId));
    g.drawRoundedRectangle (area, Theme::controlRadius, 1.0f);

    const auto arrow = Rectangle<float> ((float) width - 26.0f, 0.0f, 16.0f, (float) height).withSizeKeepingCentre (9.0f, 5.0f);
    Path chevron;
    chevron.startNewSubPath (arrow.getX(), arrow.getY());
    chevron.lineTo (arrow.getCentreX(), arrow.getBottom());
    chevron.lineTo (arrow.getRight(), arrow.getY());
    g.setColour (box.findColour (ComboBox::arrowColourId).withAlpha (box.isEnabled() ? 1.0f : 0.4f));
    g.strokePath (chevron, PathStrokeType (1.6f, PathStrokeType::curved, PathStrokeType::rounded));
}

} // namespace eg
