#pragma once

#include "BlockComponents.h"
#include "KeyBindings.h"
#include "MidiMap.h"
#include "PracticeComponents.h"
#if EG_WITH_TRAINER
 #include "TrainerWindow.h"
#endif
#include "ScreenHeader.h"
#include "SetlistPresetView.h"
#include "StageView.h"
#include "Rig.h"
#include "TakeLog.h"

#include <juce_audio_utils/juce_audio_utils.h>

namespace eg
{

/** Simple horizontal peak meter with hold/decay, drawn in dBFS. */
class LevelMeter final : public juce::Component
{
public:
    void pushPeak (float peak);
    float getLevel() const noexcept { return level; }
    void paint (juce::Graphics&) override;

private:
    float level = 0.0f;
};

/** The preset bank, performance screen and effect editor. All actions go through Rig. */
class MainComponent final : public juce::Component,
                            public juce::DragAndDropContainer,
                            public juce::DragAndDropTarget,
                            private juce::ChangeListener,
                            private juce::Timer
{
public:
    explicit MainComponent (juce::ApplicationProperties&, bool openAudioDevice = true);
    ~MainComponent() override;

    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    bool keyStateChanged (bool isKeyDown) override;

    // Drag a block/amp header to move it in the chain
    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragMove (const SourceDetails&) override;
    void itemDragExit (const SourceDetails&) override;
    void itemDropped (const SourceDetails&) override;

    /** Persists device, key bindings and the session (current sound incl. unsaved edits). */
    void saveSession();
    /** Shows the pedalboard of the current preset (no preset change). */
    void showPresetEditor();
#if EG_WITH_TRAINER
    void showTrainer();
#endif
    juce::Component* openCaptureWindow();   // development aid (--capture-shot): the capture window's content
#if EG_WITH_ENGINE_WEB
    void showEngineWeb();
#endif

private:
    /** Forwards keys from plug-in editor windows to the shortcut handler. */
    struct EditorKeyForwarder final : public juce::KeyListener
    {
        explicit EditorKeyForwarder (MainComponent& o) : owner (o) {}
        bool keyPressed (const juce::KeyPress& key, juce::Component*) override { return owner.keyPressed (key); }
        bool keyStateChanged (bool isKeyDown, juce::Component*) override       { return owner.keyStateChanged (isKeyDown); }
        MainComponent& owner;
    };

    /** MIDI arrives on a MIDI thread; messages are queued and handled on the message thread. */
    struct MidiReceiver final : public juce::MidiInputCallback, private juce::AsyncUpdater
    {
        explicit MidiReceiver (MainComponent& o) : owner (o) {}
        ~MidiReceiver() override { cancelPendingUpdate(); }

        void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage&) override;
        void handleAsyncUpdate() override;

        MainComponent& owner;
        juce::CriticalSection lock;
        std::vector<juce::MidiMessage> pending, working;
    };

    void handleMidi (const juce::MidiMessage&);
    void enableNewMidiInputs();
    void showChainMenu (int unit, juce::Component& target);
    void showKnobMenu (const juce::String& unit, const juce::String& paramId, const juce::String& name, juce::Component& target);

    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;

    void initialiseAudio();
    /** Opens the saved audio device again, e.g. after the interface was plugged in late. */
    void reconnectAudio();
    void restoreSession();
    void refreshInputChannels();
    void refreshFromRig();
    void layoutChain();
    ChainUnitComponent& componentForUnit (int unit);
    int insertionIndexAt (juce::Point<int>) const;

    void showPluginScanner();
    void showAudioSettings();
    void showShortcuts();
    bool isEngineWebVisible() const noexcept;
#if EG_WITH_ENGINE_WEB
    void handleEngineWebAction (const juce::var&);
    void publishEngineWeb();
    void publishEngineWebMeters();
#endif
    void showSetlistEditor();
    void showSetlistPresets();
    void panic();
    void showToolsMenu (juce::Component&, bool editing);
    juce::PopupMenu makePresetRecoveryMenu();
    void newSetlist();
    juce::String describeBinding (const Command&, bool bankShortcuts = false) const;
    std::optional<Command> commandForKey (const juce::KeyPress&, KeyBindings::View) const;
    void runSystemKey (const KeyBindings::SystemKey&);
    void savePresetAs();
    void deletePreset();
    void renameScene (int index);

    void storeAmpState();
    void recallAmpState();

    void setStatus (const juce::String&);
    void showCapture();
    juce::Component::SafePointer<juce::DialogWindow> captureWindow;
    void toggleInputRecording (bool board = false);
    void stopInputRecording();
    void markDirty() { dirty = true; }
    juce::String describeDevice() const;

    juce::PropertiesFile& settings() const { return *properties.getUserSettings(); }

    juce::ApplicationProperties& properties;

    Rig rig;
    KeyBindings keyBindings;
    HeldKeyFilter heldKey;
    MidiMap midiMap;
    MidiReceiver midiReceiver { *this };
    EditorKeyForwarder editorKeys { *this };
    juce::AudioDeviceManager deviceManager;

    std::unique_ptr<PracticeBar> practiceBar, homePracticeBar;   // home: tuner and metronome only
#if EG_WITH_TRAINER
    std::unique_ptr<TrainerWindow> trainerWindow;
#endif
#if EG_WITH_ENGINE_WEB
    std::unique_ptr<juce::WebBrowserComponent> engineWeb;
    juce::String lastEngineWebState;
    float engineWebPitch = 0.0f;
    bool engineWebReady = false;
#endif
    std::unique_ptr<TunerOverlay> tunerOverlay;
    std::unique_ptr<StageView> stageView;
    std::unique_ptr<SetlistPresetView> setlistPresetView;
    bool presetEditorOpen = false;
    PitchDetector pitchDetector { 48000.0 };
    std::vector<float> tunerWindow = std::vector<float> ((size_t) PitchDetector::windowSize);
    double pitchDetectorRate = 48000.0;

    std::unique_ptr<DualAmpComponent> ampComponent;
    std::array<std::unique_ptr<BlockComponent>, numBlocks> blockComponents;
    juce::Rectangle<int> chainArea;
    AudioEngine::ChainOrder laidOutOrder {};
    AudioEngine::SplitLayout paintedSplit;
    int dropIndicator = -1;   // insertion gap 0..numUnits while dragging

    TakeLog takeLog { rig };

    juce::Label presetTitle, inputLabel, inputGainLabel, outputGainLabel, levelLabel, deviceStatus, messageLabel,
                inMeterLabel, outMeterLabel;
    ScreenHeader screenHeader;   // one top row, moved to whichever screen is showing
    juce::TextButton recordButton { juce::String::fromUTF8 ("DI 녹음") },
                     saveButton { juce::String::fromUTF8 ("저장") };
    juce::ComboBox inputChannelBox;
    juce::Slider inputGainSlider, outputGainSlider, levelSlider;
    LevelMeter inputMeter, outputMeterL, outputMeterR;

    int statusTick = 0;
    bool dirty = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};

} // namespace eg
