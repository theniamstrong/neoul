#pragma once

#include "core/HostedPluginSlot.h"
#include "core/PluginLibrary.h"
#include "core/PluginStateRestorer.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace eg
{

class PluginEditorWindow;

/** Message-thread owner of one HostedPluginSlot (an amp slot or a stomp block's VST3):
    asynchronous loading, deferred state restore (see PluginStateRestorer), the plug-in's
    editor window and persistence. The audio side never waits on anything here.
*/
class PluginSlotController
{
public:
    PluginSlotController (juce::String slotName, HostedPluginSlot&, PluginLibrary&,
                          std::function<double()> currentSampleRate, std::function<int()> currentBlockSize);
    ~PluginSlotController();

    /** Called with human-readable progress/errors. */
    std::function<void (const juce::String&)> onStatus;
    /** Called after a plug-in was loaded, unloaded or its state restored. */
    std::function<void()> onChanged;

    void load (const juce::PluginDescription&, juce::MemoryBlock stateToRestore = {});
    void loadForSelection (const juce::PluginDescription&, std::function<bool()> stillSelected, std::function<void()> onInstalled);
    void loadFile (const juce::File& vst3File);
    void unload();

    /** Keys pressed while a plug-in editor window has focus are offered to this listener
        first, so shortcuts keep working with a plug-in editor open. */
    void setEditorKeyListener (juce::KeyListener* listener) noexcept { editorKeyListener = listener; }

    void openEditor();
    void closeEditor();
    bool isEditorOpen() const noexcept { return editorWindow != nullptr; }

    /** Applies a state to the already running plug-in (verified, like the startup restore). */
    void applyState (const juce::MemoryBlock&,
                     double verifyAfterMs = PluginStateRestorer::defaultVerifyDelayMs,
                     const juce::String& label = "recall");

    /** True if exactly this plug-in is already loaded (or loading) here, so a preset can
        just apply a new state to it instead of reloading it. */
    bool hasSamePlugin (const juce::PluginDescription&) const;

    /** Loads/state-applies/unloads to match a <Plugin> tree (invalid tree = no plug-in).
        With forceReload, the same plug-in is re-created instead of given the new state. */
    void matchValueTree (const juce::ValueTree&, double verifyAfterMs, bool forceReload = false);

    bool isLoaded() const noexcept           { return slot.getPlugin() != nullptr; }
    juce::AudioPluginInstance* getPlugin() const noexcept { return slot.getPlugin(); }
    const std::optional<juce::PluginDescription>& getDescription() const noexcept { return description; }
    bool isBusy() const noexcept             { return loading || restorer.isActive(); }
    juce::String getPluginName() const;
    const juce::String& getSlotName() const  { return name; }

    /** The live state, or the saved one while a restore is pending/failed (never loses it). */
    juce::MemoryBlock getStateForSaving() const;

    /** <Plugin slot="amp"><PLUGIN .../> state="base64"</Plugin>, invalid tree if empty. */
    juce::ValueTree toValueTree() const;
    /** Loads the plug-in described by a tree from toValueTree(). Returns false if none. */
    bool restoreFromValueTree (const juce::ValueTree&);

private:
    void startLoad (const juce::PluginDescription&, juce::MemoryBlock, std::function<bool()> stillSelected, std::function<void()> onInstalled);
    void status (const juce::String& text) { if (onStatus != nullptr) onStatus (name + ": " + text); }
    void changed()                         { if (onChanged != nullptr) onChanged(); }

    const juce::String name;
    HostedPluginSlot& slot;
    PluginLibrary& library;
    std::function<double()> sampleRate;
    std::function<int()> blockSize;

    std::optional<juce::PluginDescription> description;   // what is installed in the slot
    std::optional<juce::PluginDescription> requested;     // what is being loaded: may still fail
    juce::MemoryBlock requestedState;
    PluginStateRestorer restorer;
    juce::MemoryBlock pendingState;
    std::unique_ptr<PluginEditorWindow> editorWindow;
    bool loading = false;
    int loadGeneration = 0;
    juce::KeyListener* editorKeyListener = nullptr;

    // Async callbacks hold a weak reference so they do nothing once this object is gone.
    std::shared_ptr<PluginSlotController*> self;

    JUCE_DECLARE_NON_COPYABLE (PluginSlotController)
};

} // namespace eg
