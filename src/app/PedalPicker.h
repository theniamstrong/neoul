#pragma once

#include "core/BuiltInEffects.h"
#include "core/PluginLibrary.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <optional>

namespace eg
{

/** One thing the pedal picker offers: a built-in model, a NAM capture, a VST3 plug-in, or an
    action (open a .nam file, scan for VST3 plug-ins). */
struct PedalChoice
{
    enum class Kind { builtIn, nam, vst3, openNamFile, openVstFile, scanPlugins };

    Kind kind = Kind::builtIn;
    juce::String model;                              // builtIn: PedalModel key
    juce::File nam;                                  // nam: the capture
    std::optional<juce::PluginDescription> plugin;   // vst3
    juce::String title, group, tooltip;

    bool isAction() const noexcept { return kind == Kind::openNamFile || kind == Kind::openVstFile || kind == Kind::scanPlugins; }

    /** "model:klt", "nam:<path>", "vst3:<identifier>" (how the recent picks are kept); "" for actions. */
    juce::String getRecentKey() const;

    static PedalChoice builtIn (const BlockInfo&);
    static PedalChoice capture (const juce::File&);
    static PedalChoice fromPlugin (const juce::PluginDescription&);
    static PedalChoice action (Kind, const juce::String& title, const juce::String& tooltip);
    /** Back from a recent key; nullopt when that model, capture file or plug-in is gone. */
    static std::optional<PedalChoice> fromRecentKey (const juce::String&, const juce::KnownPluginList&);
};

/** The last pedals picked (most recent first, at most maxEntries), kept in the settings. */
class RecentPedals
{
public:
    static constexpr int maxEntries = 8;
    static constexpr const char* settingsKey = "recentPedalPicks";

    explicit RecentPedals (juce::PropertySet& s) : settings (s) {}

    juce::StringArray getKeys() const;
    void add (const PedalChoice&);

private:
    juce::PropertySet& settings;
};

//==============================================================================
/** Replaces the source at a pedalboard position: an overlay over the main screen (not a window).
    Left: the groups (최근, 내장, NAM 캡처, VST3). Right: a search box and the list of the group;
    a search looks through every group. Keys: type to search, Up/Down, Enter, Esc; a double-click
    picks. The owner closes it (deferred: onPick / onCancel run inside the picker's callbacks). */
class PedalPicker final : public juce::Component,
                          private juce::ListBoxModel,
                          private juce::KeyListener
{
public:
    struct Request
    {
        BlockId block;
        juce::String subtitle;
        juce::StringArray slots;
        std::vector<juce::File> captures;
    };

    enum Group { recentGroup, builtInGroup, captureGroup, pluginGroup, numGroups };

    PedalPicker (Request, PluginLibrary&, juce::PropertySet& settings);
    ~PedalPicker() override;

    const Request& getRequest() const noexcept   { return request; }

    std::function<void (const PedalChoice&, int slot)> onPick;
    std::function<void()> onCancel;

    /** Puts the keyboard focus in the search box (call once it is on screen). */
    void focusSearch();

    void selectGroup (int);
    int getSelectedGroup() const noexcept        { return group; }
    void setQuery (const juce::String&);
    int getNumChoices() const;
    const PedalChoice* getSelectedChoice() const;
    bool selectChoice (const juce::String& recentKey);
    /** As Enter / the primary button: picks the selected row. */
    void pickSelected();

    void paint (juce::Graphics&) override;
    void resized() override;
    void parentSizeChanged() override;
    bool keyPressed (const juce::KeyPress&) override;
    void mouseDown (const juce::MouseEvent&) override;

private:
    struct Row
    {
        juce::String header;       // a category heading (not selectable) when set
        PedalChoice choice;
    };

    class GroupList;

    void rebuildRows();
    void moveSelection (int delta);
    void updateButtons();
    juce::String groupName (int) const;
    void buildCatalogue();

    int getNumRows() override;
    void paintListBoxItem (int row, juce::Graphics&, int width, int height, bool selected) override;
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override;
    void returnKeyPressed (int row) override;
    void selectedRowsChanged (int row) override;
    juce::String getTooltipForRow (int row) override;

    bool keyPressed (const juce::KeyPress&, juce::Component*) override;   // search box keys

    Request request;
    PluginLibrary& library;
    RecentPedals recent;
    std::array<std::vector<PedalChoice>, numGroups> catalogue;
    juce::ComboBox slotBox;
    int group = builtInGroup;
    std::vector<Row> rows;
    juce::Rectangle<int> panel;

    juce::Label titleLabel, subtitleLabel, noticeLabel, emptyLabel;
    juce::TextEditor searchBox;
    juce::ListBox list;
    std::unique_ptr<GroupList> groups;
    juce::TextButton pickButton, cancelButton { juce::String::fromUTF8 ("취소") };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PedalPicker)
};

//==============================================================================
} // namespace eg
