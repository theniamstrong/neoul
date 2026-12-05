#include "PedalPicker.h"
#include "../core/NeoulSpatial.h"
#include "BlockComponents.h"

namespace eg
{

using namespace juce;

//==============================================================================
String PedalChoice::getRecentKey() const
{
    switch (kind)
    {
        case Kind::builtIn: return "model:" + model;
        case Kind::nam:     return "nam:" + nam.getFullPathName();
        case Kind::vst3:    return plugin.has_value() ? "vst3:" + plugin->createIdentifierString() : String();
        case Kind::openNamFile:
        case Kind::openVstFile:
        case Kind::scanPlugins: break;
    }

    return {};
}

PedalChoice PedalChoice::builtIn (const BlockInfo& m)
{
    PedalChoice c;
    c.kind = Kind::builtIn;
    c.model = m.key;
    c.title = m.name;
    c.group = String::fromUTF8 ("내장");
    c.tooltip = m.modelOf.isNotEmpty() ? String::fromUTF8 ("내장 모델 · ") + m.modelOf + String::fromUTF8 (" 대용")
                                       : String::fromUTF8 ("내장 이펙트");
    return c;
}

static PedalChoice spatialChoice (const BlockInfo& info)
{
    auto choice = PedalChoice::builtIn (info);
    choice.model = spatialPedal (info.id);
    choice.title = "neoul " + String::fromUTF8 (spatialName (info.id));
    choice.tooltip = choice.title + " · " + info.name;
    return choice;
}

PedalChoice PedalChoice::capture (const File& file)
{
    PedalChoice c;
    c.kind = Kind::nam;
    c.nam = file;
    c.title = file.getFileNameWithoutExtension();
    c.group = String::fromUTF8 ("NAM 캡처");
    c.tooltip = file.getFullPathName();
    return c;
}

PedalChoice PedalChoice::fromPlugin (const PluginDescription& d)
{
    PedalChoice c;
    c.kind = Kind::vst3;
    c.plugin = d;
    c.title = d.name;
    c.group = "VST3";
    c.tooltip = d.manufacturerName.isNotEmpty() ? d.manufacturerName + String::fromUTF8 (" · ") + d.fileOrIdentifier
                                                : d.fileOrIdentifier;
    return c;
}

PedalChoice PedalChoice::action (Kind kind, const String& title, const String& tooltip)
{
    PedalChoice c;
    c.kind = kind;
    c.title = title;
    c.tooltip = tooltip;
    c.group = kind == Kind::openNamFile ? String::fromUTF8 ("NAM 캡처") : String ("VST3");
    return c;
}

std::optional<PedalChoice> PedalChoice::fromRecentKey (const String& key, const KnownPluginList& plugins)
{
    const auto type = key.upToFirstOccurrenceOf (":", false, false);
    const auto value = key.fromFirstOccurrenceOf (":", false, false);

    if (type == "model")
    {
        for (int i = 0; i < numBlocks; ++i)
        {
            const auto& info = getBlockInfo (blockIdFromIndex (i));
            if (info.key == value) return builtIn (info);
            if (value.isNotEmpty() && value == spatialPedal (info.id)) return spatialChoice (info);
        }
    }
    else if (type == "nam" && File::isAbsolutePath (value))
    {
        if (const File file (value); file.existsAsFile())
            return capture (file);
    }
    else if (type == "vst3")
    {
        if (auto d = plugins.getTypeForIdentifierString (value); d && ! d->isInstrument && d->pluginFormatName == "VST3")
            return fromPlugin (*d);
    }

    return std::nullopt;
}

//==============================================================================
StringArray RecentPedals::getKeys() const
{
    auto keys = StringArray::fromLines (settings.getValue (settingsKey));
    keys.removeEmptyStrings();
    keys.removeDuplicates (false);

    while (keys.size() > maxEntries)
        keys.remove (keys.size() - 1);

    return keys;
}

void RecentPedals::add (const PedalChoice& choice)
{
    const auto key = choice.getRecentKey();

    if (key.isEmpty())
        return;

    auto keys = getKeys();
    keys.removeString (key);
    keys.insert (0, key);

    while (keys.size() > maxEntries)
        keys.remove (keys.size() - 1);

    settings.setValue (settingsKey, keys.joinIntoString ("\n"));
}

//==============================================================================
namespace
{
    Colour dotFor (const PedalChoice& c)
    {
        switch (c.kind)
        {
            case PedalChoice::Kind::builtIn:
                for (int i = 0; i < numBlocks; ++i)
                    if (const auto& info = getBlockInfo (blockIdFromIndex (i)); info.key == c.model)
                        return Theme::accentFor (info.id);
                break;
            case PedalChoice::Kind::nam:  return modelTint (c.nam.getFullPathName(), true);
            case PedalChoice::Kind::vst3: return Theme::external;
            case PedalChoice::Kind::openNamFile:
            case PedalChoice::Kind::openVstFile:
            case PedalChoice::Kind::scanPlugins: break;
        }

        return {};
    }

    void paintPlus (Graphics& g, Rectangle<float> area, Colour colour, float thickness)
    {
        g.setColour (colour);
        const auto c = area.getCentre();
        const auto r = jmin (area.getWidth(), area.getHeight()) * 0.5f;
        g.fillRoundedRectangle (Rectangle<float> (2.0f * r, thickness).withCentre (c), thickness * 0.5f);
        g.fillRoundedRectangle (Rectangle<float> (thickness, 2.0f * r).withCentre (c), thickness * 0.5f);
    }
}

/** The groups on the left: one row each, the selected one lit in the accent. */
class PedalPicker::GroupList final : public Component
{
public:
    explicit GroupList (PedalPicker& p) : picker (p) { setRepaintsOnMouseActivity (true); }

    static constexpr int rowHeight = 40;

    void paint (Graphics& g) override
    {
        const auto searching = picker.searchBox.getText().trim().isNotEmpty();

        for (int i = 0; i < numGroups; ++i)
        {
            const auto row = Rectangle<int> (0, i * (rowHeight + 4), getWidth(), rowHeight).toFloat();
            const auto selected = ! searching && i == picker.group;
            const auto hovered = isMouseOver() && row.contains (getMouseXYRelative().toFloat());

            if (selected || hovered)
            {
                g.setColour (selected ? Theme::accentSoft : Theme::raised);
                g.fillRoundedRectangle (row, Theme::controlRadius);
            }

            if (selected)
            {
                g.setColour (Theme::accent.withAlpha (0.55f));
                g.drawRoundedRectangle (row.reduced (0.5f), Theme::controlRadius, 1.0f);
            }

            auto text = row.reduced (14.0f, 0.0f);
            const auto& items = picker.catalogue[(size_t) i];
            const auto count = (int) std::count_if (items.begin(), items.end(), [] (const auto& c) { return ! c.isAction(); });
            g.setFont (FontOptions (12.0f));
            g.setColour (Theme::dimText);
            g.drawText (count > 0 ? String (count) : String(), text.removeFromRight (40.0f), Justification::centredRight);

            g.setColour (selected ? Theme::accent : Theme::text);
            g.setFont (FontOptions (14.0f, selected ? Font::bold : Font::plain));
            g.drawText (picker.groupName (i), text, Justification::centredLeft);
        }
    }

    void mouseDown (const MouseEvent& e) override
    {
        const auto index = e.y / (rowHeight + 4);

        if (isPositiveAndBelow (index, (int) numGroups))
        {
            picker.searchBox.setText ({}, dontSendNotification);
            picker.selectGroup (index);
            picker.focusSearch();
        }
    }

private:
    PedalPicker& picker;
};

//==============================================================================
PedalPicker::PedalPicker (Request r, PluginLibrary& lib, PropertySet& settings)
    : request (std::move (r)), library (lib), recent (settings)
{
    setWantsKeyboardFocus (true);
    setAlwaysOnTop (false);

    titleLabel.setText (String::fromUTF8 ("페달 교체"), dontSendNotification);
    titleLabel.setFont (FontOptions (20.0f, Font::bold));
    titleLabel.setColour (Label::textColourId, Theme::text);
    titleLabel.setBorderSize ({});
    addAndMakeVisible (titleLabel);

    subtitleLabel.setText (request.subtitle, dontSendNotification);
    subtitleLabel.setFont (FontOptions (13.0f));
    subtitleLabel.setColour (Label::textColourId, Theme::dimText);
    subtitleLabel.setBorderSize ({});
    addAndMakeVisible (subtitleLabel);

    for (auto* l : { &noticeLabel, &emptyLabel })
    {
        l->setFont (FontOptions (13.0f));
        l->setColour (Label::textColourId, Theme::dimText);
        l->setInterceptsMouseClicks (false, false);
        addAndMakeVisible (*l);
    }

    emptyLabel.setJustificationType (Justification::centred);

    searchBox.setTextToShowWhenEmpty (String::fromUTF8 ("이름으로 찾기 (모든 그룹)"), Theme::dimText);
    searchBox.setFont (FontOptions (15.0f));
    searchBox.setIndents (12, 0);
    searchBox.setJustification (Justification::centredLeft);
    searchBox.setColour (TextEditor::backgroundColourId, Theme::raised);
    searchBox.addKeyListener (this);
    searchBox.onTextChange = [this]
    {
        rebuildRows();
        groups->repaint();
    };
    searchBox.setTitle (String::fromUTF8 ("페달 찾기"));
    addAndMakeVisible (searchBox);

    groups = std::make_unique<GroupList> (*this);
    addAndMakeVisible (*groups);

    list.setModel (this);
    list.setRowHeight (38);
    list.setColour (ListBox::backgroundColourId, Colours::transparentBlack);
    list.setColour (ListBox::outlineColourId, Colours::transparentBlack);
    list.setOutlineThickness (0);
    list.getViewport()->setScrollBarThickness (10);
    list.setTitle (String::fromUTF8 ("페달 목록"));
    addAndMakeVisible (list);

    pickButton.setColour (TextButton::buttonColourId, Theme::accent);
    pickButton.setColour (TextButton::textColourOffId, Theme::accentInk);
    pickButton.onClick = [this] { pickSelected(); };
    cancelButton.onClick = [this] { if (onCancel != nullptr) onCancel(); };

    for (auto* b : { &pickButton, &cancelButton })
    {
        b->setWantsKeyboardFocus (false);
        addAndMakeVisible (*b);
    }

    slotBox.addItemList (request.slots, 1);
    slotBox.setSelectedItemIndex (0, dontSendNotification);
    slotBox.setTitle (String::fromUTF8 ("교체할 VST3 슬롯"));
    addChildComponent (slotBox);

    buildCatalogue();
    group = catalogue[recentGroup].empty() ? captureGroup : recentGroup;
    rebuildRows();

    if (noticeLabel.getText().isEmpty())
        noticeLabel.setText (String::fromUTF8 ("위/아래 키로 고르고 Enter · Esc 닫기"), dontSendNotification);
}

PedalPicker::~PedalPicker()
{
    searchBox.removeKeyListener (this);
    list.setModel (nullptr);
}

void PedalPicker::focusSearch()
{
    if (isShowing())
        searchBox.grabKeyboardFocus();
}

String PedalPicker::groupName (int g) const
{
    switch (g)
    {
        case recentGroup:  return String::fromUTF8 ("최근");
        case builtInGroup: return String::fromUTF8 ("내장");
        case captureGroup: return String::fromUTF8 ("NAM 캡처");
        case pluginGroup:  return "VST3";
        default:           return {};
    }
}

void PedalPicker::buildCatalogue()
{
    const auto& info = getBlockInfo (request.block);
    // Delay, reverb and modulation offer only neoul's own pedal as their built-in sound.
    if (*spatialPedal (info.id)) catalogue[builtInGroup].push_back (spatialChoice (info));
    else catalogue[builtInGroup].push_back (PedalChoice::builtIn (info));

    auto& captures = catalogue[captureGroup];
    for (const auto& file : request.captures)
        captures.push_back (PedalChoice::capture (file));

    for (const auto& key : recent.getKeys())
        if (auto c = PedalChoice::fromRecentKey (key, library.getKnownPlugins()))
        {
            if (c->kind == PedalChoice::Kind::builtIn && (*spatialPedal (info.id) ? c->model != spatialPedal (info.id) : c->model != info.key))
                continue;
            catalogue[recentGroup].push_back (*c);
            if (c->kind == PedalChoice::Kind::nam && std::none_of (captures.begin(), captures.end(),
                [&](const PedalChoice& item) { return item.nam == c->nam; }))
                captures.push_back (*c);
        }

    captures.push_back (PedalChoice::action (PedalChoice::Kind::openNamFile, String::fromUTF8 ("NAM 파일 열기…"), "*.nam"));
    auto& plugins = catalogue[pluginGroup];
    auto types = library.getKnownPlugins().getTypes();
    std::sort (types.begin(), types.end(), [] (const auto& a, const auto& b) { return a.name.compareIgnoreCase (b.name) < 0; });
    for (const auto& d : types)
        if (! d.isInstrument && d.pluginFormatName == "VST3")
            plugins.push_back (PedalChoice::fromPlugin (d));
    plugins.push_back (PedalChoice::action (PedalChoice::Kind::openVstFile, String::fromUTF8 ("VST3 파일 열기…"), "*.vst3"));
    plugins.push_back (PedalChoice::action (PedalChoice::Kind::scanPlugins, String::fromUTF8 ("설치된 VST3 검색…"), {}));
}

void PedalPicker::rebuildRows()
{
    const auto query = searchBox.getText().trim();
    const auto previous = getSelectedChoice() != nullptr ? getSelectedChoice()->getRecentKey() : String();
    rows.clear();

    if (query.isNotEmpty())
    {
        // Every group except the recent picks (they are in the others too), actions left out.
        for (const auto g : { builtInGroup, captureGroup, pluginGroup })
            for (const auto& c : catalogue[(size_t) g])
                if (! c.isAction() && (c.title.containsIgnoreCase (query) || c.tooltip.containsIgnoreCase (query)
                                       || c.group.containsIgnoreCase (query)))
                    rows.push_back ({ {}, c });

        emptyLabel.setText (rows.empty() ? String::fromUTF8 ("\"") + query + String::fromUTF8 ("\"와 맞는 페달이 없습니다")
                                         : String(), dontSendNotification);
    }
    else
    {
        String lastCategory;

        for (const auto& c : catalogue[(size_t) group])
        {
            if (group == builtInGroup && c.group != lastCategory)
            {
                rows.push_back ({ c.group, {} });
                lastCategory = c.group;
            }

            rows.push_back ({ {}, c });
        }

        emptyLabel.setText (rows.empty() ? String::fromUTF8 ("아직 고른 페달이 없습니다.\n내장 · NAM 캡처 · VST3에서 고르면 여기에 남습니다.")
                                         : String(), dontSendNotification);
    }

    list.updateContent();
    list.deselectAllRows();

    if (previous.isEmpty() || ! selectChoice (previous))
        moveSelection (1);

    list.repaint();
    updateButtons();
}

void PedalPicker::selectGroup (int g)
{
    if (! isPositiveAndBelow (g, (int) numGroups))
        return;

    group = g;
    list.deselectAllRows();
    rebuildRows();
    list.scrollToEnsureRowIsOnscreen (0);
    groups->repaint();
}

void PedalPicker::setQuery (const String& q)
{
    // TextEditor reports a change asynchronously: rebuild now so the caller sees the result.
    searchBox.setText (q, false);
    rebuildRows();
    groups->repaint();
}

int PedalPicker::getNumChoices() const
{
    return (int) std::count_if (rows.begin(), rows.end(), [] (const Row& r) { return r.header.isEmpty(); });
}

const PedalChoice* PedalPicker::getSelectedChoice() const
{
    const auto row = list.getSelectedRow();
    return isPositiveAndBelow (row, (int) rows.size()) && rows[(size_t) row].header.isEmpty() ? &rows[(size_t) row].choice : nullptr;
}

bool PedalPicker::selectChoice (const String& key)
{
    for (int i = 0; i < (int) rows.size(); ++i)
        if (rows[(size_t) i].header.isEmpty() && rows[(size_t) i].choice.getRecentKey() == key && key.isNotEmpty())
        {
            list.selectRow (i);
            return true;
        }

    return false;
}

void PedalPicker::moveSelection (int delta)
{
    const auto count = (int) rows.size();

    if (count == 0)
        return;

    auto row = list.getSelectedRow();
    row = row < 0 ? (delta > 0 ? -1 : count) : row;

    for (auto next = row + delta; isPositiveAndBelow (next, count); next += (delta > 0 ? 1 : -1))
        if (rows[(size_t) next].header.isEmpty())
        {
            list.selectRow (next);
            return;
        }
}

void PedalPicker::updateButtons()
{
    const auto* c = getSelectedChoice();
    String text = String::fromUTF8 ("교체");

    if (c != nullptr && (c->kind == PedalChoice::Kind::openNamFile || c->kind == PedalChoice::Kind::openVstFile))
        text = String::fromUTF8 ("파일 열기…");
    else if (c != nullptr && c->kind == PedalChoice::Kind::scanPlugins)
        text = String::fromUTF8 ("검색…");

    const bool vst = c != nullptr && (c->kind == PedalChoice::Kind::vst3 || c->kind == PedalChoice::Kind::openVstFile);
    slotBox.setVisible (vst);
    noticeLabel.setVisible (! vst);
    pickButton.setButtonText (text);
    pickButton.setEnabled (c != nullptr);
}

void PedalPicker::pickSelected()
{
    if (const auto* c = getSelectedChoice(); c != nullptr && onPick != nullptr)
    {
        const auto choice = *c;
        onPick (choice, slotBox.getSelectedItemIndex());
    }
}

//==============================================================================
int PedalPicker::getNumRows()
{
    return (int) rows.size();
}

void PedalPicker::paintListBoxItem (int index, Graphics& g, int width, int height, bool selected)
{
    if (! isPositiveAndBelow (index, (int) rows.size()))
        return;

    const auto& row = rows[(size_t) index];
    auto area = Rectangle<int> (width, height).toFloat();

    if (row.header.isNotEmpty())
    {
        g.setColour (Theme::dimText);
        g.setFont (FontOptions (12.0f, Font::bold));
        g.drawText (row.header, area.reduced (14.0f, 0.0f).withTrimmedTop (10.0f), Justification::centredLeft);
        return;
    }

    const auto box = area.reduced (4.0f, 2.0f);

    if (selected)
    {
        g.setColour (Theme::accentSoft);
        g.fillRoundedRectangle (box, Theme::controlRadius);
        g.setColour (Theme::accent.withAlpha (0.7f));
        g.drawRoundedRectangle (box.reduced (0.5f), Theme::controlRadius, 1.0f);
    }

    auto text = box.reduced (12.0f, 0.0f);
    const auto& c = row.choice;

    if (c.isAction())
    {
        paintPlus (g, text.removeFromLeft (10.0f).withSizeKeepingCentre (10.0f, 10.0f), Theme::accent, 1.6f);
        text.removeFromLeft (10.0f);
    }
    else if (const auto dot = dotFor (c); ! dot.isTransparent())
    {
        g.setColour (dot);
        g.fillEllipse (text.removeFromLeft (8.0f).withSizeKeepingCentre (8.0f, 8.0f));
        text.removeFromLeft (12.0f);
    }

    if (searchBox.getText().trim().isNotEmpty() || group == recentGroup)
    {
        g.setColour (Theme::dimText);
        g.setFont (FontOptions (12.0f));
        g.drawText (c.group, text.removeFromRight (96.0f), Justification::centredRight);
    }

    g.setColour (selected ? Theme::accent : (c.isAction() ? Theme::accent.withAlpha (0.9f) : Theme::text));
    g.setFont (FontOptions (14.5f, selected ? Font::bold : Font::plain));
    g.drawFittedText (c.title, text.toNearestInt(), Justification::centredLeft, 1, 0.85f);
}

void PedalPicker::listBoxItemDoubleClicked (int row, const MouseEvent&)
{
    if (isPositiveAndBelow (row, (int) rows.size()) && rows[(size_t) row].header.isEmpty())
    {
        list.selectRow (row);
        pickSelected();
    }
}

void PedalPicker::returnKeyPressed (int)
{
    pickSelected();
}

void PedalPicker::selectedRowsChanged (int row)
{
    // Headings are not choices: step over them.
    if (isPositiveAndBelow (row, (int) rows.size()) && rows[(size_t) row].header.isNotEmpty())
    {
        if (row + 1 < (int) rows.size())
            list.selectRow (row + 1);
        return;
    }

    updateButtons();
}

String PedalPicker::getTooltipForRow (int row)
{
    return isPositiveAndBelow (row, (int) rows.size()) ? rows[(size_t) row].choice.tooltip : String();
}

//==============================================================================
bool PedalPicker::keyPressed (const KeyPress& key, Component*)
{
    if (key == KeyPress::upKey || key == KeyPress::downKey)
    {
        moveSelection (key == KeyPress::upKey ? -1 : 1);
        list.scrollToEnsureRowIsOnscreen (list.getSelectedRow());
        return true;
    }

    if (key == KeyPress::pageUpKey || key == KeyPress::pageDownKey)
    {
        for (int i = 0; i < 6; ++i)
            moveSelection (key == KeyPress::pageUpKey ? -1 : 1);
        list.scrollToEnsureRowIsOnscreen (list.getSelectedRow());
        return true;
    }

    if ((key == KeyPress::leftKey || key == KeyPress::rightKey) && searchBox.getText().isEmpty())
    {
        selectGroup ((group + (key == KeyPress::leftKey ? numGroups - 1 : 1)) % numGroups);
        return true;
    }

    if (key == KeyPress::escapeKey || key == KeyPress::returnKey)
        return keyPressed (key);

    return false;   // typing goes to the search box
}

bool PedalPicker::keyPressed (const KeyPress& key)
{
    if (key == KeyPress::escapeKey)
    {
        if (onCancel != nullptr)
            onCancel();
        return true;
    }

    if (key == KeyPress::returnKey)
    {
        pickSelected();
        return true;
    }

    if (key == KeyPress::F11Key)
        return false;   // full screen still works

    // Type to search from anywhere in the picker.
    if (const auto c = key.getTextCharacter(); c >= ' ' && ! key.getModifiers().isCtrlDown() && ! searchBox.hasKeyboardFocus (false))
    {
        searchBox.grabKeyboardFocus();
        searchBox.insertTextAtCaret (String::charToString (c));
    }

    return true;   // the board's shortcuts stay quiet while the picker is open
}

void PedalPicker::mouseDown (const MouseEvent& e)
{
    // A click on the dimmed board closes the picker.
    if (! panel.contains (e.getPosition()) && onCancel != nullptr)
        onCancel();
}

void PedalPicker::paint (Graphics& g)
{
    g.fillAll (Colours::black.withAlpha (0.62f));

    DropShadow (Colours::black.withAlpha (0.55f), 28, { 0, 10 }).drawForRectangle (g, panel);
    g.setColour (Theme::panel);
    g.fillRoundedRectangle (panel.toFloat(), Theme::cardRadius);
    g.setColour (Theme::panelBorder);
    g.drawRoundedRectangle (panel.toFloat().reduced (0.5f), Theme::cardRadius, 1.0f);

    // The list sits in a darker well.
    g.setColour (Theme::background);
    g.fillRoundedRectangle (list.getBounds().toFloat().expanded (4.0f), Theme::controlRadius);
}

void PedalPicker::parentSizeChanged()
{
    if (auto* parent = getParentComponent(); parent != nullptr && dynamic_cast<DialogWindow*> (parent) == nullptr)
        setBounds (parent->getLocalBounds());
}

void PedalPicker::resized()
{
    const auto bounds = getLocalBounds();
    panel = bounds.withSizeKeepingCentre (jmin (860, bounds.getWidth() - 64), jmin (580, bounds.getHeight() - 80));

    auto area = panel.reduced (24, 20);
    auto header = area.removeFromTop (50);
    titleLabel.setBounds (header.removeFromTop (28));
    header.removeFromTop (4);
    subtitleLabel.setBounds (header.removeFromTop (18));
    area.removeFromTop (16);

    auto footer = area.removeFromBottom (36);
    pickButton.setBounds (footer.removeFromRight (120));
    footer.removeFromRight (8);
    cancelButton.setBounds (footer.removeFromRight (88));
    footer.removeFromRight (16);
    noticeLabel.setBounds (footer);
    slotBox.setBounds (footer.removeFromLeft (jmin (300, footer.getWidth())));
    area.removeFromBottom (18);

    groups->setBounds (area.removeFromLeft (184).withHeight (numGroups * (GroupList::rowHeight + 4)));
    area.removeFromLeft (20);
    searchBox.setBounds (area.removeFromTop (36));
    area.removeFromTop (14);
    list.setBounds (area.reduced (4));
    emptyLabel.setBounds (list.getBounds().reduced (16));
}

//==============================================================================
} // namespace eg
