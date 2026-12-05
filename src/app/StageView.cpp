#include "StageView.h"
#include "BlockComponents.h"

namespace eg
{
using namespace juce;

namespace
{
String label (const char* text) { return String::fromUTF8 (text); }
}

StageView::Pad::Pad() : editButton (label ("편집"))
{
    addChildComponent (editButton);
}

void StageView::Pad::resized()
{
    editButton.setBounds (getLocalBounds().reduced (16, 12).removeFromTop (32).removeFromRight (64));
}

void StageView::Pad::paintButton (Graphics& g, bool highlighted, bool down)
{
    const auto bounds = getLocalBounds().toFloat().reduced (1);
    const auto active = getToggleState();
    const auto enabled = isEnabled();
    const auto tint = enabled ? accent : Theme::panelBorder;
    const auto background = Theme::panel.interpolatedWith (tint, active ? 0.32f : isScene ? 0.14f : 0.08f);
    const auto edge = active || hasKeyboardFocus (false) ? tint
                    : isScene && enabled ? Theme::panelBorder.interpolatedWith (tint, 0.58f) : Theme::panelBorder;
    g.setColour (highlighted && enabled ? background.brighter (down ? 0.16f : 0.08f) : background);
    g.fillRoundedRectangle (bounds, Theme::cardRadius);
    g.setColour (edge);
    g.drawRoundedRectangle (bounds, Theme::cardRadius, active ? 3.0f : 1.0f);

    auto inner = getLocalBounds().reduced (16, 12);
    g.setColour (isEnabled() ? tint.brighter (0.3f) : Theme::dimText);
    g.setFont (FontOptions (15.0f, Font::bold));
    g.drawFittedText (String (number).paddedLeft ('0', 2) + kind, inner.removeFromTop (24),
                      Justification::centredLeft, 1);
    g.setColour (isEnabled() ? Theme::text : Theme::dimText);
    g.setFont (FontOptions ((float) jlimit (19, 32, inner.getHeight() / 3), Font::bold));
    g.drawFittedText (getButtonText(), inner, Justification::centredLeft, 2, 0.65f);
}

StageView::StageView (Rig& r, std::function<String (const Command&)> describe, std::function<void()> edit)
    : rig (r), describeBinding (std::move (describe)), editEffects (std::move (edit)),
      layoutButton (label ("배치 편집")), saveButton (label ("저장")),
      previousPreset (label ("‹ 이전 프리셋")), nextPreset (label ("다음 프리셋 ›")),
      addSlotButton (label ("+ 슬롯 추가")), removeSlotButton (label ("− 마지막 슬롯"))
{
    setOpaque (true);
    modeBox.setTitle (label ("패드 구성"));
    modeBox.setTooltip (label ("패드에 씬, 스톰프, 또는 둘 다 놓기"));
    modeBox.setWantsKeyboardFocus (false);
    modeBox.addItemList ({ label ("씬"), label ("스톰프"), label ("씬 + 스톰프") }, 1);
    modeBox.onChange = [this]
    {
        if (const auto mode = modeBox.getSelectedItemIndex(); mode >= 0)
            rig.setPerformanceMode ((PerformanceLayout::Mode) mode);
    };
    addAndMakeVisible (modeBox);

    saveButton.onClick = [this] { rig.saveCurrentPreset(); };
    previousPreset.onClick = [this] { rig.stepPreset (-1); };
    nextPreset.onClick = [this] { rig.stepPreset (1); };
    addSlotButton.onClick = [this] { rig.setPerformanceSlotCount (displayedCount + 1); };
    removeSlotButton.onClick = [this] { rig.setPerformanceSlotCount (displayedCount - 1); };
    layoutButton.onClick = [this]
    {
        editing = ! editing;
        refresh();
        resized();
    };

    for (auto* button : { &layoutButton, &saveButton, &previousPreset, &nextPreset, &addSlotButton, &removeSlotButton })
    {
        button->setWantsKeyboardFocus (false);
        addAndMakeVisible (*button);
    }

    for (int i = 0; i < PerformanceLayout::maxSlots; ++i)
    {
        auto& pad = pads[(size_t) i];
        auto& assignment = assignments[(size_t) i];
        pad.number = i + 1;
        pad.setComponentID ("performance-slot-" + String (i));
        pad.onClick = [this, i] { rig.performSlot (i); };
        pad.editButton.setComponentID ("edit-performance-scene-" + String (i));
        pad.editButton.onClick = [this, i]
        {
            if (editEffects != nullptr && rig.selectPerformanceScene (i))
                editEffects();
        };
        assignment.setTitle (label ("슬롯 ") + String (i + 1));
        assignment.setComponentID ("performance-assignment-" + String (i));
        assignment.onChange = [this, i]
        {
            const auto index = assignments[(size_t) i].getSelectedItemIndex();
            if (isPositiveAndBelow (index, (int) choices.size()))
                rig.assignPerformanceSlot (i, choices[(size_t) index]);
        };
        addChildComponent (pad);
        addChildComponent (assignment);
    }
    refresh();
}

void StageView::refresh()
{
    const auto presetIndex = rig.getCurrentPresetIndex();
    const auto switching = rig.isSwitchingPreset();
    if (presetIndex != displayedPreset)
    {
        displayedPreset = presetIndex;
        editing = false;
    }

    const auto& layout = rig.getPerformanceLayout();
    const auto& slots = layout.getSlots();
    modeBox.setSelectedItemIndex ((int) layout.getMode(), dontSendNotification);
    modeBox.setEnabled (! switching);
    // Same save button as the pedalboard: lit while there are unsaved changes.
    const auto modified = rig.isModified();
    saveButton.setButtonText (modified ? label ("저장 *") : label ("저장"));
    saveButton.setColour (TextButton::buttonColourId, modified ? Theme::accent : Theme::raised);
    saveButton.setColour (TextButton::textColourOffId, modified ? Theme::accentInk : Theme::text);
    saveButton.setEnabled (! switching && presetIndex >= 0);
    layoutButton.setEnabled (! switching);
    layoutButton.setButtonText (editing ? label ("배치 완료") : label ("배치 편집"));
    previousPreset.setEnabled (rig.getSlotCount() > 0);
    nextPreset.setEnabled (rig.getSlotCount() > 0);
    // While the layout is edited, the slot buttons take the place of the preset steps.
    previousPreset.setVisible (! editing);
    nextPreset.setVisible (! editing);
    addSlotButton.setVisible (editing);
    removeSlotButton.setVisible (editing);
    addSlotButton.setEnabled (! switching && (int) slots.size() < PerformanceLayout::maxSlots);
    removeSlotButton.setEnabled (! switching && slots.size() > 1);

    if (editing)
    {
        choices = PerformanceLayout::availableActions (layout.getMode());
        StringArray names;
        for (const auto command : choices)
            names.add (command.type == Command::Type::none ? label ("비워 두기") : rig.getPerformanceActionName (command));
        if (names != choiceNames)
        {
            choiceNames = names;
            for (auto& combo : assignments)
            {
                combo.clear (dontSendNotification);
                combo.addItemList (choiceNames, 1);
            }
        }
    }

    bool layoutChanged = displayedCount != (int) slots.size();
    displayedCount = (int) slots.size();
    for (int i = 0; i < PerformanceLayout::maxSlots; ++i)
    {
        auto& pad = pads[(size_t) i];
        auto& assignment = assignments[(size_t) i];
        const auto hasSlot = isPositiveAndBelow (i, displayedCount);
        const auto action = hasSlot ? slots[(size_t) i] : Command();
        const auto showPad = ! editing && action.type != Command::Type::none;
        const auto showAssignment = editing && hasSlot;
        layoutChanged |= pad.isVisible() != showPad || assignment.isVisible() != showAssignment;
        pad.setVisible (showPad);
        assignment.setVisible (showAssignment);

        if (showPad)
        {
            pad.isScene = action.type == Command::Type::selectScene;
            pad.setButtonText (rig.getPerformanceActionName (action));
            pad.editButton.setVisible (pad.isScene);
            if (pad.isScene)
            {
                const auto editTitle = pad.getButtonText() + " " + label ("페달보드 편집");
                pad.editButton.setTitle (editTitle);
                pad.editButton.setTooltip (editTitle);
            }
            pad.kind = pad.isScene ? label (" · 씬") : label (" · 스톰프");
            const auto shortcut = pad.isScene && isPositiveAndBelow (action.index, defaultSceneCount)
                                ? String (action.index + 1) : String();
            const auto binding = describeBinding (action);
            pad.setTooltip (shortcut.isNotEmpty() && binding.isNotEmpty() ? shortcut + "  /  " + binding
                                                                         : shortcut + binding);
            pad.setEnabled (! switching);
            pad.setToggleState (rig.isPerformanceActionOn (action), dontSendNotification);
            pad.accent = action.type == Command::Type::toggleBlock ? Theme::accentFor (blockIdFromIndex (action.index))
                         : pad.isScene ? Theme::sceneAccent (action.index) : Theme::ampAccent;
            pad.repaint();
        }
        if (showAssignment)
        {
            const auto item = std::find (choices.begin(), choices.end(), action);
            assignment.setSelectedItemIndex ((int) (item - choices.begin()), dontSendNotification);
            assignment.setEnabled (! switching);
        }
    }
    if (layoutChanged)
        resized();
    repaint();
}

void StageView::paint (Graphics& g)
{
    g.fillAll (Theme::background);
    auto area = heading;
    const auto groups = rig.getGroupNames();
    g.setColour (Theme::dimText);
    g.setFont (FontOptions (19.0f));
    auto status = groups[rig.getGroupIndex()] + "     " + String (roundToInt (rig.getTempo())) + " BPM";
    if (rig.getEngine().isMuted())
        status << label ("     뮤트");
    if (const auto looper = rig.getEngine().getLooper().getState(); looper != Looper::State::empty)
        status << "     " << Looper::describe (looper);
    g.drawFittedText (status, area.removeFromTop (28), Justification::centredLeft, 1);
    g.setColour (Theme::text);
    g.setFont (FontOptions (48.0f, Font::bold));
    g.drawFittedText (rig.getPresetName() + (rig.isModified() ? " *" : ""), area,
                      Justification::centredLeft, 1, 0.55f);
    if (editing)
    {
        g.setColour (Theme::dimText);
        g.setFont (FontOptions (15.0f));
        for (int i = 0; i < displayedCount; ++i)
            g.drawText (label ("슬롯 ") + String (i + 1),
                        assignments[(size_t) i].getBounds().translated (0, -30).withHeight (26),
                        Justification::centredLeft);
    }
}

void StageView::setHeader (ScreenHeader* newHeader)
{
    if (screenHeader == newHeader)
        return;

    if (screenHeader != nullptr)
        removeChildComponent (screenHeader);   // no-op if another screen has taken it already
    screenHeader = newHeader;
    if (screenHeader != nullptr)
        addAndMakeVisible (screenHeader);
    resized();
}

void StageView::setToolStrip (Component* strip)
{
    if (toolStrip == strip)
        return;

    if (toolStrip != nullptr)
        removeChildComponent (toolStrip);
    toolStrip = strip;
    if (toolStrip != nullptr)
        addAndMakeVisible (toolStrip);
    resized();
}

void StageView::resized()
{
    auto area = getLocalBounds().reduced (16, 12);

    // Top row (shared with the other screens): pad layout, then the preset steps (or the slot buttons while
    // editing the layout); save at the end, as on the pedalboard.
    auto bar = area.removeFromTop (ScreenHeader::height);
    if (screenHeader != nullptr)
    {
        screenHeader->setBounds (bar);
        bar = screenHeader->getMiddleArea();
    }
    const auto fromLeft = [&bar] (Component& c, int width)
    {
        c.setBounds (bar.removeFromLeft (width));
        bar.removeFromLeft (ScreenHeader::gap);
    };
    fromLeft (modeBox, 170);
    fromLeft (layoutButton, ScreenHeader::widthFor (layoutButton, { label ("배치 완료") }));
    bar.removeFromLeft (ScreenHeader::groupGap - ScreenHeader::gap);
    const auto steps = bar;
    fromLeft (previousPreset, ScreenHeader::widthFor (previousPreset));
    fromLeft (nextPreset, ScreenHeader::widthFor (nextPreset));
    bar = steps;
    fromLeft (addSlotButton, ScreenHeader::widthFor (addSlotButton));
    fromLeft (removeSlotButton, ScreenHeader::widthFor (removeSlotButton));
    saveButton.setBounds (steps.withLeft (steps.getRight() - ScreenHeader::widthFor (saveButton, { label ("저장 *") })));

    area.removeFromTop (8);
    if (toolStrip != nullptr)
        toolStrip->setBounds (area.removeFromTop (40));
    area.removeFromTop (10);
    heading = area.removeFromTop (100);

    constexpr int columns = 4;
    const auto count = editing ? displayedCount : (int) std::count_if (pads.begin(), pads.end(), [] (const auto& pad)
    {
        return pad.isVisible();
    });
    const auto rows = jmax (1, (count + columns - 1) / columns);
    int position = 0;
    for (int i = 0; i < displayedCount; ++i)
    {
        auto& pad = pads[(size_t) i];
        if (! editing && ! pad.isVisible())
            continue;
        const auto left = area.getX() + area.getWidth() * (position % columns) / columns;
        const auto right = area.getX() + area.getWidth() * (position % columns + 1) / columns;
        const auto top = area.getY() + area.getHeight() * (position / columns) / rows;
        const auto bottom = area.getY() + area.getHeight() * (position / columns + 1) / rows;
        const auto cell = Rectangle<int>::leftTopRightBottom (left, top, right, bottom).reduced (6);
        if (editing)
            assignments[(size_t) i].setBounds (cell.withSizeKeepingCentre (cell.getWidth(), jmin (46, cell.getHeight())));
        else
            pad.setBounds (cell);
        ++position;
    }
}

void StageView::visibilityChanged()
{
    if (! isVisible())
        editing = false;
}

} // namespace eg
