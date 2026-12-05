#pragma once

#include "PluginSlotController.h"
#include "core/AudioEngine.h"
#include "core/Commands.h"
#include "core/PresetStore.h"
#include "core/SetlistStore.h"
#include "core/PerformanceLayout.h"
#include "core/Scene.h"

#include <map>

namespace eg
{

/** Everything the player controls, independent of the UI: the engine, every plug-in slot,
    the chain order, scenes, presets and the commands that drive them (keyboard now, MIDI later).

    - Scene switch: block ON/OFF ramps, pedal footswitches (e.g. a drive's boost, Amp A/B) and
      parameter overrides only. Hosted plug-ins are never reloaded or given a new state.
    - Preset switch: ~20 ms fade out, then order/blocks/scenes are applied and each plug-in slot
      is matched to the preset. A slot that already hosts the same plug-in only receives the new
      state (no reload); the fade-in waits until every slot reports ready.
    - Chain order: free, stored per preset (not per scene - reordering while playing would need
      a fade on every scene change).

    Message thread only.
*/
class Rig final : private juce::Timer
{
public:
    explicit Rig (const juce::File& presetDirectory);
    ~Rig() override;

    AudioEngine& getEngine() noexcept                         { return engine; }
    const AudioEngine& getEngine() const noexcept             { return engine; }
    PluginLibrary& getLibrary() noexcept                      { return library; }
    PresetStore& getPresets() noexcept                        { return presets; }

    PluginSlotController& getAmpController (int amp = 0)      { return *ampControllers[(size_t) amp]; }
    PluginSlotController& getBlockController (BlockId id, int slot = 0)
    {
        return *blockControllers[(size_t) id][(size_t) slot];
    }

    std::function<void (const juce::String&)> onStatus;
    std::function<void()> onStateChanged;   // anything the UI shows may have changed

    //== Commands ==================================================================
    void execute (const Command&);

    //== Live edits (UI goes through these so the current scene follows) ===========
    void toggleBlock (BlockId);
    void toggleAmp();
    void toggleAmpChannel (int amp);
    void parameterEdited (BlockId, int parameterIndex);
    void ampParameterEdited (int parameterIndex);
    void markModified();

    /** A controller (MIDI CC) moved a parameter: 0..1 is mapped onto its range like the knob
        (skew included); switches/choices snap. Follows the same scene rules as a knob edit. */
    bool setParameterNormalised (const juce::String& unit, const juce::String& paramId, float normalised);

    //== Embedded amp models (NAM) and cabinet IRs ================================
    /** Loads a .nam model into an amp lane, replacing that lane's VST3 if one is loaded. */
    bool loadAmpModel (int amp, const juce::File&);
    void clearAmpModel (int amp);
    bool loadCabinet (int amp, const juce::File&);
    void clearCabinet (int amp);
    /** Call before a VST3 is loaded into an amp lane: the lane drops its NAM model. */
    void ampPluginChosen (int amp);

    //== Practice tools ============================================================
    void tapTempo();
    void setTempo (float bpm);
    float getTempo() const noexcept                           { return engine.getTransport().getBpm(); }
    void toggleMetronome();
    void setTunerActive (bool shouldBeActive);
    bool isTunerActive() const noexcept                       { return tunerActive; }

    //== Stage view (big live screen; UI state kept here so keys/MIDI can toggle it) ==
    void setStageViewActive (bool shouldBeActive)             { stageView = shouldBeActive; changed(); }
    bool isStageViewActive() const noexcept                   { return stageView; }

    //== Setlists ==================================================================
    static constexpr int presetsPerBank = 8;
    static constexpr int presetsPerSong = 16;
    SetlistStore& getSetlists() noexcept                      { return setlists; }
    bool setActiveSetlist (const juce::String& name);
    juce::String getActiveSetlist() const                     { return activeSetlist; }
    bool isSongMode() const noexcept                         { return allSongs || activeSetlist.isNotEmpty(); }
    bool isAllSongs() const noexcept                         { return allSongs; }
    void selectAllSongs();
    juce::StringArray getSongNames() const                    { return songs.getNames(); }
    juce::String getActiveSong() const                        { return setlistSongs[songPosition]; }
    juce::StringArray getGroupNames() const;
    int getGroupIndex() const noexcept                        { return isSongMode() ? songPosition : presetBank; }
    int getGroupCount() const noexcept;
    void selectGroup (int index);
    bool createSong (const juce::String& name);
    void addSongToSetlist (const juce::String& name);
    void removeSongFromSetlist (int position);
    void moveSongInSetlist (int from, int to);
    void movePresetInBankOrder (int from, int to);

    int getSlotCount() const;
    juce::String getSlotName (int position) const;            // "(missing) ..." for a deleted preset
    bool isSlotAvailable (int position) const;
    int getCurrentSlot() const noexcept                       { return currentSlot; }
    void selectSlot (int position);
    void recallSlotWhenReady (int position, std::function<void()> onReady);

    bool createSetlist (const juce::String& name);
    bool deleteActiveSetlist();
    void addCurrentPresetToSong();
    void addPresetToSong (int bankIndex);
    void removePresetFromSong (int position);
    void movePresetInSong (int from, int to);

    //== Chain order ===============================================================
    AudioEngine::ChainOrder getChainOrder() const             { return engine.getChainOrder(); }
    void setChainOrder (const AudioEngine::ChainOrder&);
    /** Moves the unit at chain position `from` so it ends up at position `to`. */
    void moveUnit (int from, int to);

    //== Parallel split (see AudioEngine::SplitLayout) ===============================
    AudioEngine::SplitLayout getSplit() const                 { return engine.getSplit(); }
    void setSplit (const AudioEngine::SplitLayout&);
    /** Starts the split at this chain position (a new split covers just this unit, lane B dry). */
    void startSplitAt (int position);
    /** Ends the split after this chain position (starts one here if there is none). */
    void endSplitAfter (int position);
    void setUnitInLaneB (int unit, bool laneB);
    void removeSplit();
    void splitParameterEdited (int parameterIndex);

    static juce::String unitKey (int unit);
    static int unitFromKey (const juce::String&);

    //== Scenes ====================================================================
    int getCurrentScene() const noexcept                      { return currentScene; }
    const Scene& getScene (int index) const                   { return scenes[(size_t) index]; }
    void selectScene (int index);
    void renameScene (int index, const juce::String& name);

    const PerformanceLayout& getPerformanceLayout() const noexcept { return performanceLayout; }
    void setPerformanceMode (PerformanceLayout::Mode);
    void setPerformanceSlotCount (int count);
    void assignPerformanceSlot (int position, Command);
    void performSlot (int position);
    bool selectPerformanceScene (int position);
    juce::String getPerformanceActionName (Command) const;
    bool isPerformanceActionOn (Command) const;

    //== Presets ===================================================================
    int getCurrentPresetIndex() const noexcept                { return currentPreset; }
    juce::String getPresetName() const                        { return presetName; }
    bool isModified() const noexcept                          { return modified; }
    bool isSwitchingPreset() const noexcept                   { return phase != Phase::idle; }

    /** Fallback for plug-ins that ignore a new state while running: re-create the amp
        plug-ins on every preset change (slower, about 1 s with a large amp plug-in). Scenes are unaffected. */
    void setReloadAmpOnPresetChange (bool shouldReload) noexcept { reloadAmpOnPresetChange = shouldReload; }
    bool getReloadAmpOnPresetChange() const noexcept              { return reloadAmpOnPresetChange; }

    /** Plug-ins that follow the app's tempo only with their own sync parameter switched on: plug-in name ->
        that parameter's ID. Whenever such a plug-in is loaded or restored, the parameter is switched on. */
    void setHostSyncParameters (const juce::StringPairArray& namesToParameterIds) { hostSync = namesToParameterIds; }

    void setPresetLevelDb (float db);
    float getPresetLevelDb() const noexcept                   { return engine.getPresetLevelDb(); }

    void selectPreset (int bankIndex, int preferredSongSlot = -1, std::function<void()> onReady = {});
    void stepPreset (int delta);
    bool saveCurrentPreset();
    bool restorePresetRecovery (const juce::String& expectedFileName, const juce::File&);
    int savePresetAs (const juce::String& name);

    /** With expectedFileName, deletes only if that file is still the current preset: a dialog
        can stay open while a MIDI footswitch changes the preset behind it. */
    bool deleteCurrentPreset (const juce::String& expectedFileName = {});

    /** The whole current sound as a <Preset> tree (what Save writes). */
    juce::ValueTree capturePreset() const;

    /** Applies a <Preset> tree with the fade/match procedure described above. */
    void applyPreset (const juce::ValueTree&, std::function<void()> onDone = {});

    //== Session (survives restarts, including unsaved edits) ======================
    juce::ValueTree captureSession() const;
    void restoreSession (const juce::ValueTree&);

    /** Builds a preset from Phase 2's saved "chainState" (one-time migration). */
    static juce::ValueTree presetFromLegacyChain (const juce::ValueTree& chain);

    static constexpr double presetVerifyMs = 150.0;
    static constexpr double fadeTimeoutMs = 100.0;
    static constexpr double pluginReadyTimeoutMs = 6000.0;

private:
    void timerCallback() override;
    void applyNow (const juce::ValueTree&);
    void applyScene (int index);
    bool allSlotsReady() const;
    BlockParameters* parametersFor (const juce::String& unit);
    void unitParameterEdited (const juce::String& unit, BlockParameters&, int parameterIndex);
    void forEachController (const std::function<void (PluginSlotController&)>&) const;
    void changed()                          { if (onStateChanged != nullptr) onStateChanged(); }
    void status (const juce::String& text)  { if (onStatus != nullptr) onStatus (text); }

    AudioEngine engine;
    PluginLibrary library;
    PresetStore presets;
    SetlistStore setlists, songs;
    juce::String activeSetlist;
    juce::StringArray setlistSongs, songPresets;
    bool allSongs = false;
    int presetBank = 0, songPosition = -1;
    void stepGroup (int delta);
    int getSlotPresetIndex (int position) const;
    bool preservePresetEdits();
    void selectMidiProgram (int bank, int program);
    void refreshSong();
    int getPresetBankCount() const noexcept;
    juce::StringArray loadSetlistSongs (const juce::String& name);
    bool saveSetlistSongs (const juce::StringArray&, int selected);
    bool saveSongPresets (const juce::StringArray&, int selected);
    int currentSlot = -1;
    bool stageView = false;

    void updateCurrentSlot();

    std::array<std::unique_ptr<PluginSlotController>, AmpSection::numAmps> ampControllers;
    std::array<std::array<std::unique_ptr<PluginSlotController>, ChainBlock::maxPlugins>, numBlocks> blockControllers;

    std::array<Scene, numScenes> scenes = createDefaultScenes();
    PerformanceLayout performanceLayout;
    int currentScene = 0;
    std::map<std::pair<juce::String, juce::String>, float> overrideBase;   // values to restore when leaving a scene
    std::optional<float> levelBeforeScene;

    int currentPreset = -1;
    juce::String presetName { "Untitled" };
    bool modified = false;
    bool reloadAmpOnPresetChange = false;
    juce::StringPairArray hostSync;
    bool tunerActive = false;
    TapTempo tapTempoDetector;

    enum class Phase { idle, fadingOut, waitingForPlugins };
    Phase phase = Phase::idle;
    juce::ValueTree pendingPreset;
    std::function<void()> pendingDone, pendingSlotReady;
    double phaseStartMs = 0.0;

    JUCE_DECLARE_NON_COPYABLE (Rig)
};

} // namespace eg
