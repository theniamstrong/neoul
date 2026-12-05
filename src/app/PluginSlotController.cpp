#include "PluginSlotController.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace eg
{

using namespace juce;

/** Hosts the plug-in's own editor (e.g. an amp plug-in's own window). Mirrors AudioPluginHost's PluginWindow. */
class PluginEditorWindow final : public DocumentWindow
{
public:
    PluginEditorWindow (AudioPluginInstance& p, const String& slotName, std::function<void()> onCloseIn)
        : DocumentWindow (p.getName() + " (VST3) - " + slotName, Colour (0xff15171a), minimiseButton | closeButton),
          onClose (std::move (onCloseIn))
    {
        setUsingNativeTitleBar (true);

        AudioProcessorEditor* editor = p.hasEditor() ? p.createEditorAndMakeActive() : nullptr;

        if (editor == nullptr)
            editor = new GenericAudioProcessorEditor (p);

        setContentOwned (editor, true);
        setResizable (editor->isResizable(), false);
        centreWithSize (getWidth(), getHeight());
        setVisible (true);
    }

    ~PluginEditorWindow() override
    {
        clearContentComponent();
    }

    void closeButtonPressed() override
    {
        // Deletes this window, so it must be the last thing we do here.
        if (onClose != nullptr)
            onClose();
    }

private:
    // The plug-in editor handles DPI scaling itself; JUCE's host does the same.
    float getDesktopScaleFactor() const override { return 1.0f; }

    std::function<void()> onClose;
};

//==============================================================================
PluginSlotController::PluginSlotController (String slotName, HostedPluginSlot& s, PluginLibrary& lib,
                                            std::function<double()> currentSampleRate,
                                            std::function<int()> currentBlockSize)
    : name (std::move (slotName)), slot (s), library (lib),
      sampleRate (std::move (currentSampleRate)), blockSize (std::move (currentBlockSize)),
      self (std::make_shared<PluginSlotController*> (this))
{
}

PluginSlotController::~PluginSlotController()
{
    self.reset();
    restorer.cancel();
    closeEditor();
}

String PluginSlotController::getPluginName() const
{
    if (auto* p = slot.getPlugin())
        return p->getName();

    return loading && requested.has_value() ? requested->name + " (loading)" : String();
}

void PluginSlotController::load (const PluginDescription& d, MemoryBlock stateToRestore)
{
    startLoad (d, std::move (stateToRestore), {}, {});
}

void PluginSlotController::loadForSelection (const PluginDescription& d, std::function<bool()> stillSelected,
                                            std::function<void()> onInstalled)
{
    startLoad (d, {}, std::move (stillSelected), std::move (onInstalled));
}

void PluginSlotController::startLoad (const PluginDescription& d, MemoryBlock stateToRestore,
                                      std::function<bool()> stillSelected, std::function<void()> onInstalled)
{
    loading = true;
    // A picker edit is committed only after a successful load. Saving mid-load keeps the current sound.
    requested = stillSelected ? std::nullopt : std::optional<PluginDescription> (d);
    requestedState = stateToRestore;
    const auto generation = ++loadGeneration;
    status ("loading " + d.name + " ...");

    library.createInstanceAsync (d, sampleRate(), blockSize(),
        [weak = std::weak_ptr<PluginSlotController*> (self), generation, d, state = std::move (stateToRestore),
         stillSelected = std::move (stillSelected), installed = std::move (onInstalled)]
        (std::unique_ptr<AudioPluginInstance> instance, const String& error)
        {
            auto strong = weak.lock();

            if (strong == nullptr)
                return;

            auto& c = **strong;

            if (generation != c.loadGeneration)
                return;   // a newer load or an unload superseded this one

            c.loading = false;
            c.requested.reset();
            c.requestedState.reset();

            if (stillSelected && ! stillSelected())
                return;

            if (instance == nullptr)
            {
                c.status ("failed to load " + d.name + ": " + error);
                c.changed();
                return;
            }

            c.restorer.cancel();
            c.closeEditor();
            c.slot.setPlugin (std::move (instance)).reset();
            c.description = d;

            if (state.getSize() == 0)
            {
                c.slot.setOutputHeld (false);
                c.pendingState.reset();
                c.status ("loaded " + d.name);
                if (installed != nullptr)
                    installed();
                c.changed();
                return;
            }

            // Some plug-ins discard state set before they finish initialising, so restore it deferred and
            // keep the slot silent meanwhile rather than playing the plug-in's default sound.
            c.pendingState = state;
            c.slot.setOutputHeld (true);
            c.status ("loaded " + d.name + ", restoring saved state ...");

            c.restorer.start (*c.slot.getPlugin(), state, true, [weak, pluginName = d.name] (bool ok, const String& message)
            {
                auto inner = weak.lock();

                if (inner == nullptr)
                    return;

                auto& cc = **inner;
                cc.slot.setOutputHeld (false);

                if (ok)
                {
                    cc.pendingState.reset();
                    cc.status (pluginName + " " + message);
                }
                else
                {
                    // Keep pendingState so quitting now does not overwrite the saved sound.
                    cc.status ("WARNING - " + pluginName + ": " + message + ". Re-select the sound in the plug-in editor.");
                }

                cc.changed();
            });

            c.changed();
        });
}

void PluginSlotController::loadFile (const File& vst3File)
{
    const auto found = library.addPluginFile (vst3File);

    if (found.isEmpty())
        status ("no VST3 plug-in found in " + vst3File.getFullPathName());
    else
        load (found.getFirst());
}

void PluginSlotController::unload()
{
    ++loadGeneration;
    loading = false;
    requested.reset();
    requestedState.reset();
    restorer.cancel();
    pendingState.reset();
    closeEditor();
    slot.setOutputHeld (false);
    slot.releasePlugin().reset();
    description.reset();
    status ("plug-in removed");
    changed();
}

void PluginSlotController::openEditor()
{
    if (editorWindow != nullptr)
    {
        editorWindow->toFront (true);
        return;
    }

    if (auto* p = slot.getPlugin())
    {
        editorWindow = std::make_unique<PluginEditorWindow> (*p, name, [this] { closeEditor(); });

        if (editorKeyListener != nullptr)
            editorWindow->addKeyListener (editorKeyListener);
    }
}

void PluginSlotController::closeEditor()
{
    editorWindow.reset();
}

bool PluginSlotController::hasSamePlugin (const PluginDescription& d) const
{
    if (loading)
        return requested.has_value() && requested->isDuplicateOf (d);

    return description.has_value() && isLoaded() && description->isDuplicateOf (d);
}

void PluginSlotController::matchValueTree (const ValueTree& tree, double verifyAfterMs, bool forceReload)
{
    PluginDescription d;
    const auto valid = tree.isValid() && tree.getNumChildren() > 0;

    if (valid)
        if (auto xml = tree.getChild (0).createXml(); xml == nullptr || ! d.loadFromXml (*xml))
            return;

    if (! valid)
    {
        if (isLoaded() || loading)
            unload();

        return;
    }

    const auto state = PluginLibrary::fromBase64 (tree.getProperty ("state").toString());

    if (! forceReload && hasSamePlugin (d) && isLoaded() && ! loading)
        applyState (state, verifyAfterMs, "preset");   // same plug-in: no reload
    else
        load (d, state);
}

void PluginSlotController::applyState (const MemoryBlock& state, double verifyAfterMs, const String& label)
{
    auto* p = slot.getPlugin();

    if (p == nullptr || state.getSize() == 0)
        return;

    // Rebuild the editor from the new state.
    const auto editorWasOpen = isEditorOpen();
    closeEditor();

    pendingState = state;   // until confirmed, saving keeps this rather than the old live state

    // Replaces a restore still running: if that one was waiting for the plug-in to initialise
    // this one has to wait too, and whatever it was holding silent this one must release.
    const auto waitForInitialisation = restorer.isWaitingForInitialisation();

    restorer.start (*p, state, waitForInitialisation, [weak = std::weak_ptr<PluginSlotController*> (self), editorWasOpen, label]
                                      (bool ok, const String& message)
    {
        auto strong = weak.lock();

        if (strong == nullptr)
            return;

        auto& c = **strong;
        c.slot.setOutputHeld (false);

        if (ok)
            c.pendingState.reset();

        if (editorWasOpen)
            c.openEditor();

        c.status ((ok ? label + ": " : "WARNING - " + label + ": ") + message);
        c.changed();
    }, verifyAfterMs);
}

MemoryBlock PluginSlotController::getStateForSaving() const
{
    if (pendingState.getSize() > 0)
        return pendingState;

    if (auto* p = slot.getPlugin())
        return PluginLibrary::getState (*p);

    return {};
}

ValueTree PluginSlotController::toValueTree() const
{
    // While a load runs, what is coming counts: its description with the state it will get.
    const auto restoring = loading && requested.has_value();
    const auto& current = restoring ? requested : description;

    if (! current.has_value() || (! isLoaded() && ! loading))
        return {};

    ValueTree tree ("Plugin");
    tree.setProperty ("slot", name, nullptr);

    if (auto xml = current->createXml())
        tree.appendChild (ValueTree::fromXml (*xml), nullptr);

    tree.setProperty ("state", PluginLibrary::toBase64 (restoring ? requestedState : getStateForSaving()), nullptr);
    return tree;
}

bool PluginSlotController::restoreFromValueTree (const ValueTree& tree)
{
    if (! tree.isValid() || tree.getNumChildren() == 0)
        return false;

    PluginDescription d;

    if (auto xml = tree.getChild (0).createXml(); xml == nullptr || ! d.loadFromXml (*xml))
        return false;

    load (d, PluginLibrary::fromBase64 (tree.getProperty ("state").toString()));
    return true;
}

} // namespace eg
