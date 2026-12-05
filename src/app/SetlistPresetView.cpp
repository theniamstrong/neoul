#include "SetlistPresetView.h"
#include "BlockComponents.h"

namespace eg
{
using namespace juce;

namespace
{
String label (const char* text) { return String::fromUTF8 (text); }

constexpr int margin = 16, gap = 12, columns = 4, rowHeight = 44, railWidth = 232;

/** The Rig status lines worth keeping on this screen, in plain words; empty for everything else. */
String describeProblem (const String& text)
{
    if (text.startsWithIgnoreCase ("Could not read preset"))
        return label ("프리셋 ") + text.fromLastOccurrenceOf (" ", false, false) + label (" 파일을 읽지 못했습니다.");
    if (const auto at = text.indexOfIgnoreCase ("failed to load "); at >= 0)
        return label ("불러오지 못함: ") + text.substring (at + 15);
    if (text.startsWith ("ERROR: "))
        return text.fromFirstOccurrenceOf ("ERROR: ", false, false);
    return {};
}

String withoutMissingTag (const String& name)
{
    return name.startsWith ("(missing) ") ? name.substring (10) : name;
}

void drawLed (Graphics& g, Point<float> centre, Colour colour, bool lit)
{
    if (lit)
    {
        g.setColour (colour.withAlpha (0.28f));
        g.fillEllipse (Rectangle<float> (16.0f, 16.0f).withCentre (centre));
    }
    g.setColour (lit ? colour : Theme::ledOff);
    g.fillEllipse (Rectangle<float> (8.0f, 8.0f).withCentre (centre));
}

int textWidth (const FontOptions& font, const String& text)
{
    return roundToInt (GlyphArrangement::getStringWidth (Font (font), text)) + 2;
}

void scrollToShow (Viewport& viewport, Rectangle<int> target)
{
    const auto view = viewport.getViewArea();
    if (target.getY() < view.getY())
        viewport.setViewPosition (0, target.getY());
    else if (target.getBottom() > view.getBottom())
        viewport.setViewPosition (0, target.getBottom() - view.getHeight());
}
}

//==============================================================================
SetlistPresetView::Choice::Choice (String name, int slot, bool isAssigned, std::function<void()> edit)
    : Button (name), slotIndex (slot), assigned (isAssigned)
{
    setWantsKeyboardFocus (false);
    setEnabled (assigned);

    if (slotIndex >= 0 && assigned && edit != nullptr)
    {
        editButton = std::make_unique<TextButton> (label ("편집"));
        editButton->setComponentID ("edit-preset-" + String (slotIndex));
        editButton->setTitle (name + " " + label ("페달보드 편집"));
        editButton->setTooltip (label ("페달보드 편집"));
        editButton->setWantsKeyboardFocus (false);
        editButton->onClick = std::move (edit);
        addAndMakeVisible (*editButton);
    }
}

void SetlistPresetView::Choice::update (bool selected, bool isPending, const String& newBinding)
{
    if (getToggleState() == selected && pending == isPending && binding == newBinding)
        return;

    setToggleState (selected, dontSendNotification);
    pending = isPending;
    binding = newBinding;
    setTooltip (binding.isNotEmpty() ? label ("단축키 ") + binding : String());
    repaint();
}

void SetlistPresetView::Choice::resized()
{
    if (editButton != nullptr)
        editButton->setBounds (getLocalBounds().reduced (16, 14).removeFromTop (30).removeFromRight (60));
}

void SetlistPresetView::Choice::paintButton (Graphics& g, bool highlighted, bool down)
{
    const auto bounds = getLocalBounds().toFloat().reduced (1.0f);
    const auto selected = getToggleState();

    if (slotIndex < 0)
    {
        // A row in the song (or bank) list: a lit bar marks the one on screen.
        if (selected || highlighted)
        {
            g.setColour (selected ? Theme::accentSoft : Theme::raised.withAlpha (down ? 1.0f : 0.7f));
            g.fillRoundedRectangle (bounds, Theme::controlRadius);
        }
        if (selected)
        {
            g.setColour (Theme::accent);
            g.fillRoundedRectangle (bounds.withWidth (3.0f).reduced (0.0f, 10.0f).translated (5.0f, 0.0f), 1.5f);
        }
        g.setColour (selected ? Theme::text : Theme::text.withAlpha (0.8f));
        g.setFont (FontOptions (15.0f, selected ? Font::bold : Font::plain));
        g.drawFittedText (getButtonText(), getLocalBounds().reduced (18, 0), Justification::centredLeft, 1, 0.8f);
        return;
    }

    auto inner = getLocalBounds().reduced (16, 14);

    if (! assigned)
    {
        // An empty position, or a song entry whose preset file is gone.
        g.setColour (Theme::background.interpolatedWith (Theme::panel, 0.4f));
        g.fillRoundedRectangle (bounds, Theme::cardRadius);
        g.setColour (Theme::panelBorder.withAlpha (0.7f));
        g.drawRoundedRectangle (bounds, Theme::cardRadius, 1.0f);

        if (getButtonText().isEmpty())
        {
            g.setColour (Theme::dimText.withAlpha (0.7f));
            g.setFont (FontOptions (14.0f));
            g.drawText (label ("빈 슬롯"), inner, Justification::centredLeft);
            return;
        }

        g.setColour (Theme::danger.withAlpha (0.85f));
        g.setFont (FontOptions (13.0f, Font::bold));
        g.drawText (label ("파일 없음"), inner.removeFromTop (30), Justification::centredLeft);
        g.setColour (Theme::dimText);
        g.setFont (FontOptions (18.0f, Font::bold));
        g.drawFittedText (withoutMissingTag (getButtonText()), inner, Justification::centredLeft, 2, 0.7f);
        return;
    }

    auto fill = selected ? Theme::accentSoft : Theme::panel;
    if (highlighted)
        fill = fill.brighter (down ? 0.12f : 0.05f);
    g.setColour (fill);
    g.fillRoundedRectangle (bounds, Theme::cardRadius);
    g.setColour (selected ? Theme::accent : pending ? Theme::warn : Theme::panelBorder);
    g.drawRoundedRectangle (bounds, Theme::cardRadius, selected ? 2.0f : 1.0f);

    // Position number (also the 1-8 key), lit like an LED on the sounding preset.
    auto top = inner.removeFromTop (30);
    const auto badge = top.removeFromLeft (34).toFloat();
    g.setColour (selected ? Theme::accent : Theme::raised);
    g.fillRoundedRectangle (badge, 6.0f);
    g.setColour (selected ? Theme::accentInk : Theme::dimText);
    g.setFont (FontOptions (15.0f, Font::bold));
    g.drawText (String (slotIndex + 1), badge, Justification::centred);

    if (selected || pending)
    {
        top.removeFromLeft (12);
        const auto colour = selected ? Theme::accent : Theme::warn;
        drawLed (g, { (float) top.getX() + 4.0f, (float) top.getCentreY() }, colour, true);
        g.setColour (colour);
        g.setFont (FontOptions (13.0f, Font::bold));
        g.drawText (selected ? label ("현재") : label ("전환 중"), top.withTrimmedLeft (14), Justification::centredLeft);
    }

    g.setColour (Theme::text);
    g.setFont (FontOptions ((float) jlimit (18, 32, inner.getHeight() / 4), Font::bold));
    g.drawFittedText (getButtonText(), inner, Justification::centredLeft, 2, 0.7f);
}

//==============================================================================
SetlistPresetView::SetlistPresetView (Rig& r, std::function<String (const Command&)> describe, std::function<void()> edit,
                                      std::function<void()> perform)
    : rig (r), describeBinding (std::move (describe)), openEditor (std::move (edit)), openPerformance (std::move (perform))
{
    setOpaque (true);

    modeBox.setTitle (label ("뱅크 · 셋리스트 선택"));
    modeBox.setTooltip (label ("뱅크 순서, 모든 곡, 셋리스트 중에서 볼 목록을 고릅니다"));
    modeBox.setWantsKeyboardFocus (false);
    modeBox.onChange = [this]
    {
        const auto id = modeBox.getSelectedId();
        if (id == 1)
            rig.setActiveSetlist ({});
        else if (id == 2)
            rig.selectAllSongs();
        else if (isPositiveAndBelow (id - 3, setlistNames.size()))
            rig.setActiveSetlist (setlistNames[id - 3]);
        refresh();
    };
    addAndMakeVisible (modeBox);

    previousButton.onClick = [this] { rig.execute ({ Command::Type::bankDown }); refresh(); };
    nextButton.onClick = [this] { rig.execute ({ Command::Type::bankUp }); refresh(); };
    newPresetButton.onClick = openEditor;

    for (auto* button : { &previousButton, &nextButton, &newPresetButton })
    {
        button->setWantsKeyboardFocus (false);
        addAndMakeVisible (*button);
    }
    newPresetButton.setVisible (false);

    songList.setViewedComponent (&songRows, false);
    songList.setScrollBarsShown (true, false);
    songList.setScrollBarThickness (8);
    addChildComponent (songList);

    presetGrid.setTitle (label ("프리셋 선택"));
    presetGrid.setViewedComponent (&presetTiles, false);
    presetGrid.setScrollBarsShown (true, false);
    presetGrid.setScrollBarThickness (8);
    addAndMakeVisible (presetGrid);

    refresh();
}

void SetlistPresetView::setHeader (ScreenHeader* newHeader)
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

void SetlistPresetView::setToolStrip (Component* strip)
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

bool SetlistPresetView::shouldShowRail() const
{
    return rig.isSongMode() || rig.getGroupCount() > 1;
}

void SetlistPresetView::refresh()
{
    // What to browse: bank order, every song, or one setlist (the folder is re-read now and then).
    const auto activeSetlist = rig.getActiveSetlist();
    const auto now = Time::getMillisecondCounter();
    if (modeBox.getNumItems() == 0 || now - setlistsReadMs > 3000
        || (activeSetlist.isNotEmpty() && ! setlistNames.contains (activeSetlist)))
    {
        setlistsReadMs = now;
        if (auto names = rig.getSetlists().getNames(); names != setlistNames || modeBox.getNumItems() == 0)
        {
            setlistNames = names;
            modeBox.clear (dontSendNotification);
            modeBox.addItem (label ("뱅크"), 1);
            modeBox.addItem (label ("모든 곡"), 2);
            if (! setlistNames.isEmpty())
                modeBox.addSectionHeading (label ("셋리스트"));
            for (int i = 0; i < setlistNames.size(); ++i)
                modeBox.addItem (setlistNames[i], i + 3);
        }
    }
    const auto listed = setlistNames.indexOf (activeSetlist);
    modeBox.setSelectedId (rig.isAllSongs() ? 2 : activeSetlist.isEmpty() ? 1 : listed >= 0 ? listed + 3 : 0,
                           dontSendNotification);

    const auto songMode = rig.isSongMode();
    const auto groups = rig.getGroupNames();
    const auto group = rig.getGroupIndex();
    previousButton.setButtonText (songMode ? label ("‹ 이전 곡") : label ("‹ 이전 뱅크"));
    nextButton.setButtonText (songMode ? label ("다음 곡 ›") : label ("다음 뱅크 ›"));
    previousButton.setEnabled (group > 0);
    nextButton.setEnabled (group >= 0 && group + 1 < rig.getGroupCount());

    auto layoutChanged = shouldShowRail() != railShown;

    if (groups != songNames || songMode != showingSongs)
    {
        songNames = groups;
        showingSongs = songMode;
        songs.clear();
        for (int i = 0; i < songNames.size(); ++i)
        {
            auto* row = songs.add (new Choice (songNames[i]));
            row->setComponentID ("song-bank-" + String (i));
            row->onClick = [this, i]
            {
                rig.selectGroup (i);
                refresh();
            };
            songRows.addAndMakeVisible (row);
        }
        songList.setTitle (songMode ? label ("곡") : label ("뱅크"));
        layoutChanged = true;
    }
    for (int i = 0; i < songs.size(); ++i)
        songs[i]->update (i == group, false);

    // Eight positions at least, so a short song keeps the same grid; a missing file is marked with a trailing newline.
    StringArray slots;
    const auto slotCount = rig.getSlotCount();
    for (int i = 0; i < jmax (slotCount, Rig::presetsPerBank); ++i)
        slots.add (i < slotCount ? rig.getSlotName (i) + (rig.isSlotAvailable (i) ? "" : "\n") : String());

    if (slots != presetNames)
    {
        presetNames = slots;
        presets.clear();
        for (int i = 0; i < presetNames.size(); ++i)
        {
            const auto assigned = i < slotCount && ! presetNames[i].endsWithChar ('\n');
            std::function<void()> edit;
            if (assigned && openEditor != nullptr)
                edit = [this, i] { rig.recallSlotWhenReady (i, openEditor); };

            auto* tile = presets.add (new Choice (presetNames[i].upToLastOccurrenceOf ("\n", false, false), i, assigned,
                                                  std::move (edit)));
            tile->setComponentID ("song-preset-" + String (i));
            tile->onClick = [this, i]
            {
                problem.clear();
                rig.recallSlotWhenReady (i, openPerformance);
            };
            presetTiles.addAndMakeVisible (tile);
        }
        revealedSlot = -1;
        layoutChanged = true;
    }

    if (const auto shown = groups[group]; shown != selectedSong)
    {
        selectedSong = shown;
        presetGrid.setViewPosition (0, 0);
        revealedSlot = -1;
    }

    const auto switching = rig.isSwitchingPreset();
    const auto current = rig.getCurrentSlot();
    for (int i = 0; i < presets.size(); ++i)
        presets[i]->update (i == current && ! switching, i == current && switching,
                            describeBinding != nullptr ? describeBinding ({ Command::Type::selectPreset, i }) : String());
    if (wasSwitching && ! switching)
        revealedSlot = -1;
    wasSwitching = switching;

    const auto noPresets = ! songMode && rig.getPresets().size() == 0;
    const auto noSong = songMode && ! isPositiveAndBelow (group, rig.getGroupCount());
    if (presetGrid.isVisible() == (noPresets || noSong))
    {
        presetGrid.setVisible (! noPresets && ! noSong);
        layoutChanged = true;
    }
    newPresetButton.setVisible (noPresets && openEditor != nullptr);

    if (layoutChanged)
    {
        resized();
        repaint();
    }
    else
    {
        revealSelectedSlot();
        repaint (summary);
    }
}

void SetlistPresetView::setStatus (const String& text)
{
    if (const auto described = describeProblem (text); described.isNotEmpty())
        problem = described;
    else if (text.startsWith ("Preset ") || text.startsWith ("Saved"))
        problem.clear();
    else
        return;

    repaint (summary);
}

void SetlistPresetView::revealSelectedSlot()
{
    const auto slot = rig.getCurrentSlot();
    if (slot == revealedSlot || presetGrid.getHeight() <= 0)
        return;

    revealedSlot = slot;
    if (isPositiveAndBelow (slot, presets.size()))
        scrollToShow (presetGrid, presets[slot]->getBounds());
    if (const auto group = rig.getGroupIndex(); isPositiveAndBelow (group, songs.size()))
        scrollToShow (songList, songs[group]->getBounds());
}

void SetlistPresetView::layoutChoices()
{
    // Two rows of four fill the grid; a long song scrolls down to its further rows.
    const auto rows = jmax (2, (presets.size() + columns - 1) / columns);
    const auto width = jmax (0, presetGrid.getWidth() - (rows > 2 ? presetGrid.getScrollBarThickness() + 6 : 0));
    const auto tileHeight = jmax (120, (presetGrid.getHeight() - gap) / 2);
    presetTiles.setSize (width, rows * tileHeight + (rows - 1) * gap);
    for (int i = 0; i < presets.size(); ++i)
    {
        const auto column = i % columns, row = i / columns;
        const auto left = column * (width + gap) / columns;
        const auto right = (column + 1) * (width + gap) / columns - gap;
        presets[i]->setBounds (left, row * (tileHeight + gap), right - left, tileHeight);
    }

    const auto listHeight = songs.size() * rowHeight;
    const auto listWidth = jmax (0, songList.getWidth() - (listHeight > songList.getHeight() ? songList.getScrollBarThickness() + 4 : 0));
    songRows.setSize (listWidth, listHeight);
    for (int i = 0; i < songs.size(); ++i)
        songs[i]->setBounds (0, i * rowHeight, listWidth, rowHeight - 4);
}

void SetlistPresetView::resized()
{
    auto area = getLocalBounds().reduced (margin, 12);

    // Top row (shared with the other screens): what to browse, and the step through it.
    auto bar = area.removeFromTop (ScreenHeader::height);
    if (screenHeader != nullptr)
    {
        screenHeader->setBounds (bar);
        bar = screenHeader->getMiddleArea();
    }
    modeBox.setBounds (bar.removeFromLeft (200));
    bar.removeFromLeft (ScreenHeader::gap);
    previousButton.setBounds (bar.removeFromLeft (ScreenHeader::widthFor (previousButton, { label ("‹ 이전 뱅크"), label ("‹ 이전 곡") })));
    bar.removeFromLeft (ScreenHeader::gap);
    nextButton.setBounds (bar.removeFromLeft (ScreenHeader::widthFor (nextButton, { label ("다음 뱅크 ›"), label ("다음 곡 ›") })));

    area.removeFromTop (8);
    if (toolStrip != nullptr)
    {
        toolStrip->setBounds (area.removeFromTop (40));
        area.removeFromTop (gap + 4);
    }

    // Heading: the bank or song in the grid on the left, the sounding preset on the right.
    summary = area.removeFromTop (36);
    statusArea = summary.withTrimmedLeft (summary.getWidth() / 2);
    area.removeFromTop (gap);

    railShown = shouldShowRail();
    songList.setVisible (railShown);
    rail = {};
    if (railShown)
    {
        rail = area.removeFromLeft (railWidth);
        area.removeFromLeft (gap + 4);
        songList.setBounds (rail.withTrimmedTop (40).reduced (6, 0).withTrimmedBottom (6));
    }

    presetGrid.setBounds (area);
    newPresetButton.setBounds (area.withSizeKeepingCentre (160, 40).translated (0, 36));
    layoutChoices();
    revealedSlot = -1;
    revealSelectedSlot();
}

void SetlistPresetView::paint (Graphics& g)
{
    g.fillAll (Theme::background);

    const auto songMode = rig.isSongMode();
    const auto groups = rig.getGroupNames();
    const auto group = rig.getGroupIndex();

    // Heading, left: the bank or song shown in the grid.
    auto left = summary.withRight (statusArea.getX() - gap);
    auto title = groups[group];
    if (title.isEmpty())
        title = songMode ? label ("곡 없음") : label ("뱅크");
    const FontOptions titleFont (22.0f, Font::bold);
    g.setColour (Theme::text);
    g.setFont (titleFont);
    g.drawFittedText (title, left.removeFromLeft (jmin (left.getWidth(), textWidth (titleFont, title))),
                      Justification::centredLeft, 1, 0.7f);
    if (const auto count = rig.getGroupCount(); count > 1 && group >= 0)
    {
        g.setColour (Theme::dimText);
        g.setFont (FontOptions (14.0f));
        g.drawText (String (group + 1) + " / " + String (count), left.withTrimmedLeft (12), Justification::centredLeft);
    }

    // Heading, right: the sounding preset, or what went wrong.
    auto right = statusArea;
    if (problem.isNotEmpty())
    {
        g.setColour (Theme::danger);
        g.setFont (FontOptions (14.0f));
        g.drawFittedText (problem, right, Justification::centredRight, 1, 0.8f);
    }
    else
    {
        const auto switching = rig.isSwitchingPreset();
        const auto sounding = rig.getCurrentPresetIndex() >= 0;
        const auto name = sounding ? rig.getPresetName() + (rig.isModified() ? " *" : "") : String();
        const auto caption = switching ? label ("전환 중") : sounding ? label ("현재 프리셋") : label ("프리셋 선택 대기");
        const FontOptions captionFont (14.0f), nameFont (16.0f, Font::bold);
        if (name.isNotEmpty())
        {
            g.setColour (Theme::text);
            g.setFont (nameFont);
            g.drawFittedText (name, right.removeFromRight (jmin (right.getWidth() - 140, textWidth (nameFont, name))),
                              Justification::centredRight, 1, 0.7f);
            right.removeFromRight (10);
        }
        g.setColour (switching ? Theme::warn : Theme::dimText);
        g.setFont (captionFont);
        g.drawText (caption, right.removeFromRight (textWidth (captionFont, caption)), Justification::centredRight);
        right.removeFromRight (12);
        drawLed (g, { (float) right.getRight() - 4.0f, (float) right.getCentreY() },
                 switching ? Theme::warn : Theme::accent, switching || sounding);
    }

    if (railShown && ! rail.isEmpty())
    {
        g.setColour (Theme::panel);
        g.fillRoundedRectangle (rail.toFloat(), Theme::cardRadius);
        g.setColour (Theme::panelBorder);
        g.drawRoundedRectangle (rail.toFloat().reduced (0.5f), Theme::cardRadius, 1.0f);

        auto inside = rail.reduced (18, 0);
        g.setColour (Theme::dimText);
        g.setFont (FontOptions (13.0f, Font::bold));
        g.drawText ((songMode ? label ("곡 ") : label ("뱅크 ")) + String (songs.size()) + label ("개"), inside.removeFromTop (40),
                    Justification::centredLeft);
        if (songs.isEmpty())
        {
            g.setFont (FontOptions (14.0f));
            g.drawFittedText (label ("곡이 없습니다."), inside.removeFromTop (40), Justification::centredLeft, 2);
        }
    }

    if (! presetGrid.isVisible())
    {
        // Nothing to show in the grid: say why and where to go.
        const auto noPresets = ! songMode;
        const auto heading = noPresets ? label ("저장된 프리셋이 없습니다.")
                           : ! songs.isEmpty() ? label ("왼쪽에서 곡을 선택하세요.")
                           : rig.getActiveSetlist().isNotEmpty() ? label ("이 셋리스트에 곡이 없습니다.")
                                                                 : label ("저장된 곡이 없습니다.");
        const auto hint = noPresets ? label ("페달보드에서 소리를 만들고 저장하면 여기에 나타납니다.")
                        : songs.isEmpty() ? label ("도구 › 뱅크 · 곡 · 셋리스트 편집에서 곡을 만들고 넣으세요.") : String();
        auto box = presetGrid.getBounds().withSizeKeepingCentre (jmin (560, presetGrid.getWidth()), 64).translated (0, -32);
        g.setColour (Theme::text);
        g.setFont (FontOptions (18.0f, Font::bold));
        g.drawText (heading, box.removeFromTop (30), Justification::centred);
        g.setColour (Theme::dimText);
        g.setFont (FontOptions (14.0f));
        g.drawFittedText (hint, box, Justification::centred, 2);
    }
}

} // namespace eg
