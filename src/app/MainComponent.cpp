#include "MainComponent.h"
#include "CaptureComponent.h"
#include "SetlistEditor.h"
#include "ShortcutsComponent.h"

namespace eg
{

using namespace juce;

namespace Keys
{
    static constexpr auto audioDeviceState = "audioDeviceState";
    static constexpr auto knownPlugins     = "knownPlugins";
    static constexpr auto session          = "session";
    static constexpr auto chainState       = "chainState";        // Phase 2 format, migrated once
    static constexpr auto keyBindings      = "keyBindings";
    static constexpr auto midiMap          = "midiMap";
    static constexpr auto knownMidiInputs  = "knownMidiInputs";
    static constexpr auto storedState      = "storedPluginState";
    static constexpr auto reloadAmp        = "reloadAmpOnPresetChange";
    static constexpr auto clickLevelDb     = "metronomeLevelDb";
    static constexpr auto loopLevelDb      = "looperLevelDb";
    static constexpr auto inputChannel     = "inputChannel";
    static constexpr auto inputGainDb      = "inputGainDb";
    static constexpr auto outputGainDb     = "outputGainDb";
    // Written by hand in the settings file, one plug-in per line; nothing in the program names a plug-in.
    static constexpr auto hostSync         = "hostSyncParameters";   // "<plug-in name>=<parameter ID to switch on>"
    static constexpr auto pluginLooks      = "pluginLooks";          // "<plug-in name>=<skin>:<label>[:light]"
}


//==============================================================================
void LevelMeter::pushPeak (float peak)
{
    // Instant attack, ~20 dB/s release at the 30 Hz UI rate.
    level = jmax (peak, level * 0.85f);
    repaint();
}

void LevelMeter::paint (Graphics& g)
{
    auto area = getLocalBounds().toFloat();
    g.setColour (Theme::raised);
    g.fillRoundedRectangle (area, 3.0f);

    const auto db = Decibels::gainToDecibels (level, -60.0f);
    const auto proportion = jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f);

    const auto colour = db > -1.0f ? Theme::danger
                      : db > -12.0f ? Theme::warn
                                    : Theme::ok;
    g.setColour (colour);
    g.fillRoundedRectangle (area.withWidth (area.getWidth() * proportion), 3.0f);

    g.setColour (Colours::white.withAlpha (0.75f));
    g.setFont (FontOptions (11.0f));
    g.drawText (level > 0.0f ? String (db, 1) + " dB" : String ("-inf"),
                getLocalBounds().reduced (6, 0), Justification::centredRight);
}

//==============================================================================
MainComponent::MainComponent (ApplicationProperties& props, bool openAudioDevice)
    : properties (props), rig (settings().getFile().getSiblingFile ("Presets"))
{
    setWantsKeyboardFocus (true);

    rig.onStatus = [this] (const String& s) { setStatus (s); };
    rig.onStateChanged = [this] { refreshFromRig(); markDirty(); };

    const auto onScan = [this] { showPluginScanner(); };
    auto& engine = rig.getEngine();

    rig.getAmpController (0).setEditorKeyListener (&editorKeys);
    rig.getAmpController (1).setEditorKeyListener (&editorKeys);
    ampComponent = std::make_unique<DualAmpComponent> (engine.getAmp(),
                                                       std::array<PluginSlotController*, AmpSection::numAmps> { &rig.getAmpController (0), &rig.getAmpController (1) },
                                                       rig.getLibrary(), onScan);
    ampComponent->onStoreState = [this] { storeAmpState(); };
    ampComponent->onRecallState = [this] { recallAmpState(); };
    ampComponent->onToggle = [this] { rig.toggleAmp(); };
    ampComponent->onKnobMenu = [this] (const String& u, const String& p, const String& n, Component& c) { showKnobMenu (u, p, n, c); };
    ampComponent->onChainMenu = [this] (int unit, Component& c) { showChainMenu (unit, c); };
    ampComponent->onLoadModel = [this] (int a, const File& f) { rig.loadAmpModel (a, f); };
    ampComponent->onClearModel = [this] (int a) { rig.clearAmpModel (a); };
    ampComponent->onLoadCabinet = [this] (int a, const File& f) { rig.loadCabinet (a, f); };
    ampComponent->onClearCabinet = [this] (int a) { rig.clearCabinet (a); };
    ampComponent->onPluginChosen = [this] (int a) { rig.ampPluginChosen (a); };
    ampComponent->onParameterEdited = [this] (int index) { rig.ampParameterEdited (index); };
    ampComponent->getReloadOnPresetChange = [this] { return rig.getReloadAmpOnPresetChange(); };
    ampComponent->setReloadOnPresetChange = [this] (bool reload)
    {
        rig.setReloadAmpOnPresetChange (reload);
        settings().setValue (Keys::reloadAmp, reload);
        setStatus (reload ? "Amp will be re-created on every preset change."
                          : "Amp keeps running across preset changes (state only).");
    };
    ampComponent->onEdited = [this] { markDirty(); };
    addAndMakeVisible (*ampComponent);

    for (int i = 0; i < numBlocks; ++i)
    {
        const auto id = blockIdFromIndex (i);
        std::array<PluginSlotController*, ChainBlock::maxPlugins> slots {};

        for (int s = 0; s < ChainBlock::maxPlugins; ++s)
        {
            slots[(size_t) s] = &rig.getBlockController (id, s);
            slots[(size_t) s]->setEditorKeyListener (&editorKeys);
        }

        auto& component = blockComponents[(size_t) i];
        component = std::make_unique<BlockComponent> (engine.getBlock (id), slots, rig.getLibrary(), onScan, settings());
        component->onToggle = [this, id] { rig.toggleBlock (id); };
        component->onParameterEdited = [this, id] (int index) { rig.parameterEdited (id, index); };
        component->onKnobMenu = [this] (const String& u, const String& p, const String& n, Component& c) { showKnobMenu (u, p, n, c); };
        component->onChainMenu = [this] (int unit, Component& c) { showChainMenu (unit, c); };
        component->onEdited = [this] { rig.markModified(); markDirty(); };
        component->onStatus = [this] (const String& s) { setStatus (s); };
        addAndMakeVisible (*component);
    }

    engine.getMetronome().setLevelDb ((float) settings().getDoubleValue (Keys::clickLevelDb, -12.0));
    engine.getLooper().setLevelDb ((float) settings().getDoubleValue (Keys::loopLevelDb, 0.0));

    const auto savePracticeLevels = [this]
    {
        settings().setValue (Keys::clickLevelDb, rig.getEngine().getMetronome().getLevelDb());
        settings().setValue (Keys::loopLevelDb, rig.getEngine().getLooper().getLevelDb());
    };
    practiceBar = std::make_unique<PracticeBar> (rig);
    practiceBar->onSettingsChanged = savePracticeLevels;
    addAndMakeVisible (*practiceBar);
    homePracticeBar = std::make_unique<PracticeBar> (rig, false);
    homePracticeBar->onSettingsChanged = savePracticeLevels;
    // The same top row on every screen: the screen switch, then trainer, tools, mute and panic.
    screenHeader.onShowScreen = [this] (ScreenHeader::Screen screen)
    {
        if (screen == ScreenHeader::Screen::banks)
            showSetlistPresets();
        else if (screen == ScreenHeader::Screen::pedalboard)
            showPresetEditor();
        else
            rig.setStageViewActive (true);
    };
    screenHeader.onTools = [this] (Component& target)
    {
        showToolsMenu (target, screenHeader.getScreen() == ScreenHeader::Screen::pedalboard);
    };
    screenHeader.onMute = [this] { rig.execute ({ Command::Type::toggleMute, 0 }); };
    screenHeader.onPanic = [this] { panic(); };
#if EG_WITH_TRAINER
    screenHeader.onTrainer = [this] { showTrainer(); };
#endif
    addAndMakeVisible (screenHeader);

    stageView = std::make_unique<StageView> (rig, [this] (const Command& c) { return describeBinding (c); },
                                            [this] { showPresetEditor(); });
    addChildComponent (*stageView);
    setlistPresetView = std::make_unique<SetlistPresetView> (rig, [this] (const Command& c) { return describeBinding (c, true); },
        [this] { showPresetEditor(); }, [this] { rig.setStageViewActive (true); });
    addChildComponent (*setlistPresetView);

    tunerOverlay = std::make_unique<TunerOverlay> (rig);
    addChildComponent (*tunerOverlay);

    presetTitle.setFont (FontOptions (22.0f, Font::bold));
    presetTitle.setColour (Label::textColourId, Theme::text);
    addAndMakeVisible (presetTitle);

    for (auto* l : { &inputLabel, &inputGainLabel, &outputGainLabel, &levelLabel, &inMeterLabel, &outMeterLabel })
    {
        l->setFont (FontOptions (13.0f));
        l->setColour (Label::textColourId, Theme::dimText);
        l->setJustificationType (Justification::centredRight);
        addAndMakeVisible (l);
    }

    inputLabel.setText (String::fromUTF8 ("입력"), dontSendNotification);
    inputGainLabel.setText (String::fromUTF8 ("게인"), dontSendNotification);
    outputGainLabel.setText (String::fromUTF8 ("마스터"), dontSendNotification);
    levelLabel.setText (String::fromUTF8 ("프리셋 레벨"), dontSendNotification);
    inMeterLabel.setText (String::fromUTF8 ("입력"), dontSendNotification);
    outMeterLabel.setText (String::fromUTF8 ("출력 L/R"), dontSendNotification);

    for (auto* l : { &deviceStatus, &messageLabel })
    {
        l->setFont (FontOptions (13.0f));
        l->setJustificationType (Justification::topLeft);
        l->setColour (Label::textColourId, Theme::dimText);
        addAndMakeVisible (l);
    }

    messageLabel.setColour (Label::textColourId, Theme::warn);

    saveButton.setWantsKeyboardFocus (false);
    addAndMakeVisible (saveButton);

    recordButton.setTooltip (String::fromUTF8 ("기타 원음(입력 게인 앞)을 WAV 파일로 녹음합니다"));
    recordButton.setWantsKeyboardFocus (false);
    recordButton.setColour (TextButton::buttonOnColourId, Theme::dangerFill);
    recordButton.setColour (TextButton::textColourOnId, Theme::text);
    recordButton.onClick = [this] { toggleInputRecording(); };
    addChildComponent (recordButton);
    saveButton.onClick = [this]
    {
        if (rig.getCurrentPresetIndex() >= 0) rig.saveCurrentPreset();
        else savePresetAs();
    };

    inputChannelBox.setWantsKeyboardFocus (false);
    addAndMakeVisible (inputChannelBox);
    inputChannelBox.onChange = [this]
    {
        rig.getEngine().setInputChannel (inputChannelBox.getSelectedItemIndex());
        settings().setValue (Keys::inputChannel, inputChannelBox.getSelectedItemIndex());
        settings().saveIfNeeded();   // keep the choice even if the app is not closed normally
    };

    auto setupSlider = [this] (Slider& s, double min, double max, double value)
    {
        s.setSliderStyle (Slider::LinearHorizontal);
        s.setTextBoxStyle (Slider::TextBoxRight, false, 64, 20);
        s.setRange (min, max, 0.1);
        s.setTextValueSuffix (" dB");
        s.setValue (value, dontSendNotification);
        s.setWantsKeyboardFocus (false);
        addAndMakeVisible (s);
    };

    setupSlider (inputGainSlider, -24.0, 24.0, 0.0);
    setupSlider (outputGainSlider, AudioEngine::minOutputDb, 6.0, AudioEngine::defaultOutputDb);
    setupSlider (levelSlider, -24.0, 12.0, 0.0);
    inputGainSlider.onValueChange  = [this] { rig.getEngine().setInputGainDb ((float) inputGainSlider.getValue()); markDirty(); };
    outputGainSlider.onValueChange = [this] { rig.getEngine().setOutputGainDb ((float) outputGainSlider.getValue()); markDirty(); };
    levelSlider.onValueChange      = [this] { rig.setPresetLevelDb ((float) levelSlider.getValue()); };
    levelSlider.setDoubleClickReturnValue (true, 0.0);

    for (auto* m : { &inputMeter, &outputMeterL, &outputMeterR })
        addAndMakeVisible (m);

    if (auto xml = settings().getXmlValue (Keys::knownPlugins))
        rig.getLibrary().getKnownPlugins().recreateFromXml (*xml);

    rig.setReloadAmpOnPresetChange (settings().getBoolValue (Keys::reloadAmp, false));

    if (auto xml = settings().getXmlValue (Keys::keyBindings))
        keyBindings.fromValueTree (ValueTree::fromXml (*xml));

    if (auto xml = settings().getXmlValue (Keys::midiMap))
        midiMap.fromValueTree (ValueTree::fromXml (*xml));

    rig.getLibrary().getKnownPlugins().addChangeListener (this);

    StringPairArray hostSync;
    for (const auto& line : StringArray::fromLines (settings().getValue (Keys::hostSync)))
        if (line.contains ("="))
            hostSync.set (line.upToFirstOccurrenceOf ("=", false, false).trim(), line.fromFirstOccurrenceOf ("=", false, false).trim());
    rig.setHostSyncParameters (hostSync);
    rig.getEngine().setBoardInputs (settings().getIntValue ("boardInputs", 0));   // the pair board recording uses

    if (openAudioDevice)
        initialiseAudio();
    restoreSession();

    setSize (1440, 900);
    startTimerHz (30);
}

MainComponent::~MainComponent()
{
    captureWindow.deleteAndZero();   // it uses the audio device and the engine, which go away below
#if EG_WITH_TRAINER
    trainerWindow.reset();
#endif
#if EG_WITH_ENGINE_WEB
    engineWeb.reset();
#endif
    stopTimer();
    deviceManager.removeMidiInputDeviceCallback ({}, &midiReceiver);
    saveSession();

    rig.getLibrary().getKnownPlugins().removeChangeListener (this);
    deviceManager.removeChangeListener (this);
    rig.onStateChanged = nullptr;
    rig.onStatus = nullptr;

    // UI first (it references the rig's controllers), then stop audio; the Rig unloads plug-ins.
    ampComponent.reset();
    for (auto& c : blockComponents) c.reset();

    deviceManager.removeAudioCallback (&rig.getEngine());
    deviceManager.closeAudioDevice();

    for (int a = 0; a < AmpSection::numAmps; ++a)
        rig.getAmpController (a).unload();

    for (int i = 0; i < numBlocks; ++i)
        for (int s = 0; s < ChainBlock::maxPlugins; ++s)
            rig.getBlockController (blockIdFromIndex (i), s).unload();
}

//==============================================================================
void MainComponent::initialiseAudio()
{
    AudioDeviceManager::AudioDeviceSetup preferred;
    preferred.sampleRate = 48000.0;
    preferred.bufferSize = 128;

    const auto savedState = settings().getXmlValue (Keys::audioDeviceState);
    auto error = deviceManager.initialise (2, 2, savedState.get(), true, {}, &preferred);

    if (savedState == nullptr)
    {
        // First run: prefer ASIO (an audio interface's own driver, not a generic one) at 48 kHz / 128 samples.
        for (auto* type : deviceManager.getAvailableDeviceTypes())
        {
            if (type->getTypeName() == "ASIO")
            {
                type->scanForDevices();
                const auto names = type->getDeviceNames();

                if (names.isEmpty())
                    break;

                auto setup = deviceManager.getAudioDeviceSetup();
                deviceManager.setCurrentAudioDeviceType ("ASIO", true);
                setup = deviceManager.getAudioDeviceSetup();

                for (const auto& n : names)
                    if (! n.containsIgnoreCase ("ASIO4ALL") && ! n.containsIgnoreCase ("FlexASIO") && ! n.containsIgnoreCase ("Generic"))
                    {
                        setup.inputDeviceName = setup.outputDeviceName = n;
                        break;
                    }

                setup.sampleRate = 48000.0;
                setup.bufferSize = 128;
                setup.useDefaultInputChannels = true;
                setup.useDefaultOutputChannels = true;
                error = deviceManager.setAudioDeviceSetup (setup, true);
                break;
            }
        }
    }

    if (error.isNotEmpty())
        setStatus ("Audio device error: " + error);

    deviceManager.addAudioCallback (&rig.getEngine());
    deviceManager.addChangeListener (this);
    deviceManager.addMidiInputDeviceCallback ({}, &midiReceiver);   // all enabled MIDI inputs
    enableNewMidiInputs();
    refreshInputChannels();
}

//==============================================================================
void MainComponent::MidiReceiver::handleIncomingMidiMessage (MidiInput*, const MidiMessage& message)
{
    if (message.isActiveSense() || message.isMidiClock() || message.isSysEx())
        return;

    {
        const ScopedLock sl (lock);
        pending.push_back (message);
    }

    triggerAsyncUpdate();
}

void MainComponent::MidiReceiver::handleAsyncUpdate()
{
    {
        const ScopedLock sl (lock);
        std::swap (pending, working);
    }

    for (const auto& m : working)
        owner.handleMidi (m);

    working.clear();
}

void MainComponent::handleMidi (const MidiMessage& message)
{
    const auto result = midiMap.handle (message);

    if (result.learned.isNotEmpty() || result.learnError.isNotEmpty())
    {
        setStatus (result.learned.isNotEmpty() ? "MIDI learn: " + result.learned : "MIDI learn: " + result.learnError);

        if (auto xml = midiMap.toValueTree().createXml())
            settings().setValue (Keys::midiMap, xml.get());

        settings().saveIfNeeded();
        return;
    }

    for (const auto& change : result.parameters)
        rig.setParameterNormalised (change.target.unit, change.target.paramId, change.normalised);

    for (const auto& command : result.commands)
        rig.execute (command);

    if (! result.parameters.empty())
        markDirty();

    if (! result.parameters.empty() || ! result.commands.empty())
        refreshFromRig();
}

void MainComponent::enableNewMidiInputs()
{
    // Devices seen for the first time are switched on; a device the player turned off in
    // Audio Settings stays off.
    auto known = StringArray::fromLines (settings().getValue (Keys::knownMidiInputs));
    auto changedList = false;

    for (const auto& device : MidiInput::getAvailableDevices())
    {
        if (known.contains (device.identifier))
            continue;

        deviceManager.setMidiInputDeviceEnabled (device.identifier, true);
        known.add (device.identifier);
        changedList = true;
        setStatus ("MIDI input enabled: " + device.name);
    }

    if (changedList)
        settings().setValue (Keys::knownMidiInputs, known.joinIntoString ("\n"));
}

void MainComponent::showChainMenu (int unit, Component& target)
{
    enum { start = 1, end, laneA, laneB, levels, remove };

    const auto order = rig.getChainOrder();
    const auto position = (int) std::distance (order.begin(), std::find (order.begin(), order.end(), unit));
    const auto split = rig.getSplit();
    const auto inside = split.contains (position);

    PopupMenu menu;
    menu.addSectionHeader ("Parallel split (two lanes, merged at the end)");

    if (! split.enabled)
    {
        menu.addItem (start, "Start a parallel split here");
    }
    else
    {
        menu.addItem (start, "Split starts here", position < split.end, position == split.start);
        menu.addItem (end, "Merge after this one", position >= split.start, position == split.end - 1);
        menu.addSeparator();
        menu.addItem (laneA, "In lane A", inside, inside && ! split.isLaneB (unit));
        menu.addItem (laneB, "In lane B", inside, inside && split.isLaneB (unit));
        menu.addSeparator();
        menu.addItem (levels, "Lane levels / balance...");
        menu.addItem (remove, "Remove the split (back to one chain)");
    }

    menu.showMenuAsync (PopupMenu::Options().withTargetComponent (&target),
                        [this, unit, position, safeTarget = Component::SafePointer<Component> (&target)] (int result)
                        {
                            switch (result)
                            {
                                case start:  rig.startSplitAt (position); break;
                                case end:    rig.endSplitAfter (position); break;
                                case laneA:  rig.setUnitInLaneB (unit, false); break;
                                case laneB:  rig.setUnitInLaneB (unit, true); break;
                                case remove: rig.removeSplit(); break;
                                case levels:
                                    if (safeTarget != nullptr)
                                        showParameterCallout (rig.getEngine().getSplitParameters(), safeTarget->getScreenBounds(),
                                                              [this] (int index) { rig.splitParameterEdited (index); markDirty(); });
                                    break;
                                default: return;
                            }

                            markDirty();
                            repaint();
                        });
}

void MainComponent::showKnobMenu (const String& unit, const String& paramId, const String& name, Component& target)
{
    const MidiParameterTarget param { unit, paramId };
    const auto current = midiMap.getParameterTrigger (param);

    PopupMenu menu;
    menu.addSectionHeader (name);
    menu.addItem (1, "MIDI learn (move a pedal / knob on the controller)");
    menu.addItem (2, current.isValid() ? "Forget MIDI " + current.describe() : String ("No MIDI controller assigned"), current.isValid());

    if (midiMap.isLearning())
        menu.addItem (3, "Cancel MIDI learn (" + midiMap.describeLearning() + ")");

    menu.showMenuAsync (PopupMenu::Options().withTargetComponent (&target),
                        [this, param, name] (int result)
                        {
                            if (result == 1)
                            {
                                midiMap.learnParameter (param);
                                setStatus ("MIDI learn: move the controller for " + name + "...");
                            }
                            else if (result == 2)
                            {
                                midiMap.clearParameter (param);
                                setStatus (name + ": MIDI controller removed");

                                if (auto xml = midiMap.toValueTree().createXml())
                                    settings().setValue (Keys::midiMap, xml.get());
                            }
                            else if (result == 3)
                            {
                                midiMap.cancelLearn();
                                setStatus ("MIDI learn cancelled");
                            }
                        });
}

void MainComponent::restoreSession()
{
    auto& s = settings();

    inputGainSlider.setValue (s.getDoubleValue (Keys::inputGainDb, 0.0), sendNotificationSync);

    // Start at the level used last time, but never above the default (0 dB).
    outputGainSlider.setValue (jmin (s.getDoubleValue (Keys::outputGainDb, AudioEngine::defaultOutputDb),
                                     (double) AudioEngine::defaultOutputDb),
                               sendNotificationSync);

    if (auto xml = s.getXmlValue (Keys::session))
    {
        rig.restoreSession (ValueTree::fromXml (*xml));
        if (rig.isSongMode())
            rig.setActiveSetlist ({});

        if (rig.getCurrentPresetIndex() >= 0)
            rig.selectGroup (rig.getCurrentPresetIndex() / Rig::presetsPerBank);
    }
    else if (auto chain = s.getXmlValue (Keys::chainState))
    {
        // Phase 2 settings: turn the saved chain into the first preset.
        rig.applyPreset (Rig::presetFromLegacyChain (ValueTree::fromXml (*chain)), [this]
        {
            if (rig.getPresets().size() == 0)
                rig.savePresetAs ("Default");

            settings().removeValue (Keys::chainState);
        });
    }
    else if (rig.getPresets().size() > 0)
    {
        rig.selectPreset (0);
    }

    refreshFromRig();
}

void MainComponent::saveSession()
{
    auto& s = settings();

    if (auto xml = deviceManager.createStateXml())
        s.setValue (Keys::audioDeviceState, xml.get());

    if (auto xml = rig.getLibrary().getKnownPlugins().createXml())
        s.setValue (Keys::knownPlugins, xml.get());

    if (auto xml = keyBindings.toValueTree().createXml())
        s.setValue (Keys::keyBindings, xml.get());

    if (auto xml = midiMap.toValueTree().createXml())
        s.setValue (Keys::midiMap, xml.get());

    s.setValue (Keys::inputGainDb, inputGainSlider.getValue());
    s.setValue (Keys::outputGainDb, outputGainSlider.getValue());

    // While a preset switch is still in flight the live sound is half-applied: keep the last session.
    if (! rig.isSwitchingPreset())
        if (auto xml = rig.captureSession().createXml())
            s.setValue (Keys::session, xml.get());

    if (! s.saveIfNeeded())
        Logger::writeToLog ("ERROR: could not write the settings file " + s.getFile().getFullPathName());

    dirty = false;
}

//==============================================================================
void MainComponent::refreshInputChannels()
{
    inputChannelBox.clear (dontSendNotification);

    if (auto* device = deviceManager.getCurrentAudioDevice())
    {
        const auto names = device->getInputChannelNames();
        const auto active = device->getActiveInputChannels();
        int item = 1;

        // The callback receives only active channels, in order: index == position in this list.
        for (int ch = 0; ch < names.size(); ++ch)
            if (active[ch])
                inputChannelBox.addItem (names[ch], item++);
    }

    // Default: the second input - on many small two-input interfaces the front-panel guitar DI is
    // Input 2 (Input 1 is a mic/line input). The player's own choice is remembered.
    const auto wanted = settings().getIntValue (Keys::inputChannel, 1);
    const auto index = jlimit (0, jmax (0, inputChannelBox.getNumItems() - 1), wanted);

    if (inputChannelBox.getNumItems() > 0)
        inputChannelBox.setSelectedItemIndex (index, dontSendNotification);

    rig.getEngine().setInputChannel (index);
}

void MainComponent::refreshFromRig()
{
    for (auto& c : blockComponents)
        if (c != nullptr)
            c->refresh();

    if (ampComponent != nullptr)
        ampComponent->refresh();

    if (rig.getChainOrder() != laidOutOrder)
        layoutChain();

    if (rig.getSplit() != paintedSplit)
    {
        paintedSplit = rig.getSplit();
        repaint();
    }

    for (auto* bar : { practiceBar.get(), homePracticeBar.get() })
        if (bar != nullptr)
            bar->refresh();

    const auto webVisible = isEngineWebVisible();
    const auto showStage = rig.isStageViewActive() && ! webVisible;
    if (showStage)
        presetEditorOpen = false;
    bool layoutChanged = false;
    if (stageView != nullptr)
    {
        if (stageView->isVisible() != showStage)
        {
            stageView->setVisible (showStage);
            if (showStage)
                stageView->toFront (false);
            layoutChanged = true;
        }

        if (stageView->isVisible())
            stageView->refresh();
    }

    const auto showBanks = ! webVisible && ! showStage && ! presetEditorOpen;
    if (setlistPresetView != nullptr)
    {
        if (setlistPresetView->isVisible() != showBanks)
        {
            setlistPresetView->setVisible (showBanks);
            if (showBanks)
                setlistPresetView->toFront (false);
            layoutChanged = true;
        }
        if (showBanks)
            setlistPresetView->refresh();
    }

    // One top row and one practice strip, handed to whichever screen is showing.
    screenHeader.update (showStage ? ScreenHeader::Screen::stage : showBanks ? ScreenHeader::Screen::banks
                                                                             : ScreenHeader::Screen::pedalboard,
                         rig.getEngine().isMuted());
    if (stageView != nullptr && setlistPresetView != nullptr)
    {
        stageView->setHeader (showStage ? &screenHeader : nullptr);
        stageView->setToolStrip (showStage ? homePracticeBar.get() : nullptr);
        setlistPresetView->setHeader (showBanks ? &screenHeader : nullptr);
        setlistPresetView->setToolStrip (showBanks ? homePracticeBar.get() : nullptr);
    }
    if (! showStage && ! showBanks && screenHeader.getParentComponent() != this)
    {
        addAndMakeVisible (screenHeader);
        layoutChanged = true;
    }

    if (layoutChanged)
    {
        if (! getLocalBounds().isEmpty())
            resized();
        if (tunerOverlay != nullptr && tunerOverlay->isVisible())
            tunerOverlay->toFront (false);
    }
#if EG_WITH_ENGINE_WEB
    // A classic part added above stays under the HTML screen, which shows its own ground while it starts.
    if (layoutChanged && webVisible)
        engineWeb->toFront (false);
#endif

    const auto showTuner = rig.isTunerActive() && ! webVisible;
    if (tunerOverlay != nullptr && tunerOverlay->isVisible() != showTuner)
    {
        tunerOverlay->setVisible (showTuner);
        if (showTuner)
            tunerOverlay->toFront (false);
    }

    const auto modified = rig.isModified();
    saveButton.setButtonText (String::fromUTF8 (modified ? "저장 *" : "저장"));
    saveButton.setColour (TextButton::buttonColourId, modified ? Theme::accent : Theme::raised);
    saveButton.setColour (TextButton::textColourOffId, modified ? Theme::accentInk : Theme::text);
    saveButton.setEnabled (! rig.isSwitchingPreset());

    if (! levelSlider.isMouseButtonDown())
        levelSlider.setValue (rig.getPresetLevelDb(), dontSendNotification);

    const auto name = rig.getPresetName();
    const auto scene = rig.getPerformanceActionName ({ Command::Type::selectScene, rig.getCurrentScene() });
    presetTitle.setText (name.isNotEmpty() ? name + String::fromUTF8 ("  ·  ") + scene
                                         : String::fromUTF8 ("새 프리셋"), dontSendNotification);
}

bool MainComponent::isEngineWebVisible() const noexcept
{
#if EG_WITH_ENGINE_WEB
    return engineWeb != nullptr && engineWeb->isVisible();
#else
    return false;
#endif
}

//==============================================================================
void MainComponent::showPluginScanner()
{
    auto deadMansPedal = settings().getFile().getSiblingFile ("RecentlyCrashedPluginsList");
    auto* list = new PluginListComponent (rig.getLibrary().getFormatManager(), rig.getLibrary().getKnownPlugins(),
                                          deadMansPedal, &settings(), true);
    list->setSize (720, 480);

    DialogWindow::LaunchOptions o;
    o.content.setOwned (list);
    o.dialogTitle = "VST3 plug-ins (Options > Scan for new or updated VST3 plug-ins)";
    o.dialogBackgroundColour = Theme::panel;
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = true;
    o.launchAsync();
}

void MainComponent::showAudioSettings()
{
    // Device, input/output channels, sample rate and buffer size (ASIO lists what the driver offers).
    auto* selector = new AudioDeviceSelectorComponent (deviceManager, 1, 2, 2, 2, true, false, false, false);
    selector->setSize (520, 560);

    DialogWindow::LaunchOptions o;
    o.content.setOwned (selector);
    o.dialogTitle = String::fromUTF8 ("오디오 설정");
    o.dialogBackgroundColour = Theme::panel;
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = false;
    o.launchAsync();
}

#if EG_WITH_TRAINER
void MainComponent::showTrainer()
{
    if (trainerWindow == nullptr)
    {
        if (! TrainerWindow::isAvailable())
        {
            setStatus (String::fromUTF8 ("마디(연습실)를 열려면 프로그램 옆 Trainer 폴더와 Microsoft Edge WebView2 런타임이 필요합니다."));
            return;
        }
        trainerWindow = std::make_unique<TrainerWindow> (rig.getEngine().getTrainerAudio(), [this] { showAudioSettings(); });
    }
    trainerWindow->open();
}
#endif

void MainComponent::showCapture()
{
    if (captureWindow != nullptr)
    {
        captureWindow->toFront (true);
        return;
    }
    if (rig.getEngine().getInputRecorder().isRecording())
    {
        setStatus ("Stop Rec DI before a capture.");
        return;
    }

    DialogWindow::LaunchOptions o;
    o.content.setOwned (new CaptureComponent (deviceManager, rig.getEngine(), settings()));
    o.dialogTitle = String::fromUTF8 ("리앰프 캡처 (NAM 학습 데이터)");
    o.dialogBackgroundColour = Theme::panel;
    o.escapeKeyTriggersCloseButton = false;   // closing ends a running take
    o.useNativeTitleBar = true;
    o.resizable = true;
    captureWindow = o.launchAsync();
}

Component* MainComponent::openCaptureWindow()
{
    showCapture();
    return captureWindow != nullptr ? captureWindow->getContentComponent() : nullptr;
}

void MainComponent::showShortcuts()
{
    DialogWindow::LaunchOptions o;
    o.content.setOwned (new ShortcutsComponent (keyBindings, midiMap, [this] { saveSession(); }));
    o.dialogTitle = String::fromUTF8 ("키 · MIDI");
    o.dialogBackgroundColour = Theme::panel;
    o.escapeKeyTriggersCloseButton = false;   // Esc is used to cancel a key capture
    o.useNativeTitleBar = true;
    o.resizable = true;
    o.launchAsync();
}

void MainComponent::newSetlist()
{
    auto* window = new AlertWindow (String::fromUTF8 ("새 셋리스트"), String::fromUTF8 ("셋리스트 이름 (예: 이번 주 연습):"), MessageBoxIconType::NoIcon);
    window->addTextEditor ("name", String::fromUTF8 ("셋리스트"));
    window->addButton (String::fromUTF8 ("만들기"), 1, KeyPress (KeyPress::returnKey));
    window->addButton (String::fromUTF8 ("취소"), 0);

    window->enterModalState (true, ModalCallbackFunction::create ([this, window] (int result)
    {
        if (result == 1 && rig.createSetlist (window->getTextEditorContents ("name")))
            showSetlistEditor();

    }), true);
}

void MainComponent::showSetlistEditor()
{
    DialogWindow::LaunchOptions o;
    o.content.setOwned (new SetlistEditor (rig));
    o.dialogTitle = String::fromUTF8 ("뱅크 · 곡 · 셋리스트 편집");
    o.dialogBackgroundColour = Theme::panel;
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = true;
    o.launchAsync();
}

void MainComponent::showSetlistPresets()
{
    presetEditorOpen = false;
    rig.setStageViewActive (false);
    grabKeyboardFocus();
}

void MainComponent::panic()
{
    rig.getEngine().panic();
    refreshFromRig();
    setStatus ("PANIC: output cut. Press Mute (M) to unmute.");
}

void MainComponent::showPresetEditor()
{
    presetEditorOpen = true;
    rig.setStageViewActive (false);
    grabKeyboardFocus();
}

PopupMenu MainComponent::makePresetRecoveryMenu()
{
    PopupMenu menu;
    const auto index = rig.getCurrentPresetIndex();
    const auto& presets = rig.getPresets();
    const auto expected = presets.getFileName (index);
    for (const auto& file : presets.getRecoveryPoints (index))
        menu.addItem (file.getLastModificationTime().formatted ("%Y-%m-%d %H:%M:%S"),
                      ! rig.isSwitchingPreset(), false,
                      [safe = SafePointer<MainComponent> (this), expected, file]
                      {
                          if (safe != nullptr)
                              safe->rig.restorePresetRecovery (expected, file);
                      });
    return menu;
}

void MainComponent::showToolsMenu (Component& target, bool editing)
{
    enum { editOrder = 1, newList, deleteList, saveAs, removePreset, rename, record, capture, audio, midi, scan, html };
    PopupMenu menu;
    if (editing)
    {
        menu.addItem (saveAs, String::fromUTF8 ("다른 이름으로 저장"));
        menu.addItem (removePreset, String::fromUTF8 ("프리셋 삭제"), rig.getCurrentPresetIndex() >= 0);
        menu.addItem (rename, String::fromUTF8 ("현재 씬 이름 변경"));
        if (auto recovery = makePresetRecoveryMenu(); recovery.getNumItems() > 0)
            menu.addSubMenu (String::fromUTF8 ("미저장 수정 복구"), recovery);
    }
    else
    {
        menu.addItem (editOrder, String::fromUTF8 ("뱅크 · 곡 · 셋리스트 편집"));
        menu.addItem (newList, String::fromUTF8 ("새 셋리스트"));
        if (rig.getActiveSetlist().isNotEmpty())
            menu.addItem (deleteList, String::fromUTF8 ("현재 셋리스트 삭제"));
    }
    menu.addSeparator();
    menu.addItem (record, rig.getEngine().getInputRecorder().isRecording() ? String::fromUTF8 ("DI 녹음 중지") : String::fromUTF8 ("DI 녹음"));
    menu.addItem (capture, String::fromUTF8 ("리앰프 캡처…"));
    menu.addSeparator();
    menu.addItem (audio, String::fromUTF8 ("오디오 설정…"));
    menu.addItem (midi, String::fromUTF8 ("키 · MIDI…"));
    menu.addItem (scan, String::fromUTF8 ("VST3 검색…"));
#if EG_WITH_ENGINE_WEB
    menu.addItem (html, String::fromUTF8 ("HTML 화면"));
#endif
    menu.showMenuAsync (PopupMenu::Options().withTargetComponent (target),
                        [safe = SafePointer<MainComponent> (this)] (int choice)
    {
        if (safe == nullptr)
            return;

        switch (choice)
        {
            case editOrder: safe->showSetlistEditor(); break;
            case newList:   safe->newSetlist(); break;
            case deleteList: safe->rig.deleteActiveSetlist(); break;
            case saveAs:    safe->savePresetAs(); break;
            case removePreset: safe->deletePreset(); break;
            case rename:    safe->renameScene (safe->rig.getCurrentScene()); break;
            case record:    safe->toggleInputRecording(); break;
            case capture:   safe->showCapture(); break;
            case audio:     safe->showAudioSettings(); break;
            case midi:      safe->showShortcuts(); break;
            case scan:      safe->showPluginScanner(); break;
#if EG_WITH_ENGINE_WEB
            case html:      safe->showEngineWeb(); break;
#endif
            default:       break;
        }
    });
}

String MainComponent::describeBinding (const Command& command, bool bankShortcuts) const
{
    StringArray parts;

    if (bankShortcuts)
    {
        if (isPositiveAndBelow (command.index, Rig::presetsPerBank))
            parts.add (String (command.index + 1));
    }
    else if (const auto key = keyBindings.getKey (command); key.isValid())
        parts.add (KeyBindings::describeKey (key));

    if (const auto trigger = midiMap.getTrigger (command); trigger.isValid())
        parts.add (trigger.describe());

    return parts.joinIntoString ("  ·  ");
}

void MainComponent::savePresetAs()
{
    auto* window = new AlertWindow (String::fromUTF8 ("다른 이름으로 저장"), String::fromUTF8 ("새 프리셋 이름:"), MessageBoxIconType::NoIcon);
    window->addTextEditor ("name", rig.getPresetName());
    window->addButton (String::fromUTF8 ("저장"), 1, KeyPress (KeyPress::returnKey));
    window->addButton (String::fromUTF8 ("취소"), 0);

    window->enterModalState (true, ModalCallbackFunction::create ([this, window] (int result)
    {
        if (result == 1)
        {
            rig.savePresetAs (window->getTextEditorContents ("name"));
        }
    }), true);
}

void MainComponent::deletePreset()
{
    if (rig.getCurrentPresetIndex() < 0)
        return;

    const auto index = rig.getCurrentPresetIndex();
    const auto name = rig.getPresets().getName (index);
    const auto fileName = rig.getPresets().getFileName (index);
    AlertWindow::showAsync (MessageBoxOptions()
                              .withIconType (MessageBoxIconType::WarningIcon)
                              .withTitle (String::fromUTF8 ("프리셋 삭제"))
                              .withMessage (String::fromUTF8 ("프리셋 \"") + name + String::fromUTF8 ("\"을(를) 휴지통으로 옮길까요?"))
                              .withButton (String::fromUTF8 ("삭제"))
                              .withButton (String::fromUTF8 ("취소")),
                            [this, fileName] (int result)
                            {
                                if (result == 1)
                                {
                                    rig.deleteCurrentPreset (fileName);
                                }
                            });
}

void MainComponent::renameScene (int index)
{
    auto* window = new AlertWindow (String::fromUTF8 ("씬 이름 변경 · ") + sceneLetter (index), {}, MessageBoxIconType::NoIcon);
    window->addTextEditor ("name", rig.getScene (index).name);
    window->addButton (String::fromUTF8 ("확인"), 1, KeyPress (KeyPress::returnKey));
    window->addButton (String::fromUTF8 ("취소"), 0);

    window->enterModalState (true, ModalCallbackFunction::create ([this, window, index] (int result)
    {
        if (result == 1)
            rig.renameScene (index, window->getTextEditorContents ("name"));
    }), true);
}

void MainComponent::storeAmpState()
{
    const auto state = rig.getAmpController (0).getStateForSaving();

    if (state.getSize() == 0)
        return;

    settings().setValue (Keys::storedState, PluginLibrary::toBase64 (state));
    settings().saveIfNeeded();
    setStatus ("Amp: stored plug-in state, " + String ((int) state.getSize()) + " bytes. Change the model, then Recall.");
}

void MainComponent::recallAmpState()
{
    const auto state = PluginLibrary::fromBase64 (settings().getValue (Keys::storedState));

    if (state.getSize() == 0)
        setStatus ("Amp: nothing stored yet.");
    else
        rig.getAmpController (0).applyState (state);
}

//==============================================================================
void MainComponent::reconnectAudio()
{
    AudioDeviceManager::AudioDeviceSetup preferred;
    preferred.sampleRate = 48000.0;
    preferred.bufferSize = 128;

    const auto savedState = settings().getXmlValue (Keys::audioDeviceState);
    const auto error = deviceManager.initialise (2, 2, savedState.get(), true, {}, &preferred);
    setStatus (error.isNotEmpty() ? "Audio device error: " + error
                                  : deviceManager.getCurrentAudioDevice() != nullptr ? "Audio device connected"
                                                                                     : "Audio device error: none opened");
    refreshInputChannels();
}

void MainComponent::changeListenerCallback (ChangeBroadcaster* source)
{
    if (source == &deviceManager)
    {
        refreshInputChannels();

        if (auto xml = deviceManager.createStateXml())
            settings().setValue (Keys::audioDeviceState, xml.get());

        settings().saveIfNeeded();
    }
    else if (source == &rig.getLibrary().getKnownPlugins())
    {
        if (auto xml = rig.getLibrary().getKnownPlugins().createXml())
            settings().setValue (Keys::knownPlugins, xml.get());
    }
}

String MainComponent::describeDevice() const
{
    auto* device = deviceManager.getCurrentAudioDevice();

    if (device == nullptr)
        return "Audio device: NONE (open Audio Settings)";

    const auto sr = device->getCurrentSampleRate();
    const auto bs = device->getCurrentBufferSizeSamples();
    const auto toMs = [sr] (int samples) { return sr > 0 ? 1000.0 * samples / sr : 0.0; };
    const auto pluginLatency = rig.getEngine().getAmp().getLatencySamples();
    const auto total = device->getInputLatencyInSamples() + device->getOutputLatencyInSamples() + pluginLatency;

    return device->getTypeName() + ": " + device->getName()
         + "  |  " + String (sr, 0) + " Hz, " + String (bs) + " smp"
         + "  |  latency " + String (toMs (total), 2) + " ms (driver-reported, incl. amp plug-in)"
         + "  |  CPU " + String (deviceManager.getCpuUsage() * 100.0, 1) + " %"
         + "  |  xruns " + String (deviceManager.getXRunCount())
         + "  |  clipped blocks " + String (rig.getEngine().getClipCount());
}

void MainComponent::timerCallback()
{
    heldKey.update();   // also catches a key released while another window had the focus

    auto& engine = rig.getEngine();
    inputMeter.pushPeak (engine.popInputPeak());
    outputMeterL.pushPeak (engine.popOutputPeak (0));
    outputMeterR.pushPeak (engine.popOutputPeak (1));

    // Tuner: analyse the raw input at ~15 Hz; looper time and the beat light at 30 Hz.
    if (rig.isTunerActive() && statusTick % 2 == 0)
    {
        if (engine.getSampleRate() != pitchDetectorRate)
        {
            pitchDetectorRate = engine.getSampleRate();
            pitchDetector = PitchDetector (pitchDetectorRate);
        }

        engine.copyRecentInput (tunerWindow.data(), (int) tunerWindow.size());
        const auto frequency = pitchDetector.detect (tunerWindow.data(), (int) tunerWindow.size());
        tunerOverlay->setReading (frequency);
#if EG_WITH_ENGINE_WEB
        engineWebPitch = frequency;
#endif
    }

    practiceBar->refresh();
    homePracticeBar->refresh();

    if (auto& recorder = engine.getInputRecorder(); recorder.isRecording())
    {
        takeLog.update (recorder.getSeconds());

        if (recorder.needsStopping())
            stopInputRecording();
        else
            recordButton.setButtonText (String::fromUTF8 ("녹음 중지 ") + String ((int) recorder.getSeconds()) + String::fromUTF8 ("초"));
    }

#if EG_WITH_ENGINE_WEB
    publishEngineWebMeters();
#endif
    if (++statusTick % 6 != 0)
        return;

    refreshFromRig();

    auto text = describeDevice();

    if (const auto deviceError = engine.getLastDeviceError(); deviceError.isNotEmpty())
        text << "\nDevice error: " << deviceError;

    deviceStatus.setText (text, dontSendNotification);
#if EG_WITH_ENGINE_WEB
    publishEngineWeb();
#endif

    // MIDI controllers plugged in while running (checked every ~2 s)
    if (statusTick % 60 == 0)
        enableNewMidiInputs();

    // Autosave the session every ~10 s after a change, so a crash does not lose it.
    if (dirty && statusTick % 300 == 0)
        saveSession();
}

void MainComponent::toggleInputRecording (bool board)
{
    auto& engine = rig.getEngine();

    if (engine.getInputRecorder().isRecording())
    {
        stopInputRecording();
        return;
    }

    if (engine.getReampCapture().isRunning())
    {
        setStatus ("Not recorded: a re-amp capture is running.");
        return;
    }

    if (deviceManager.getCurrentAudioDevice() == nullptr)
    {
        setStatus ("Not recorded: no audio device is running.");
        return;
    }

    if (board)
        if (auto* device = deviceManager.getCurrentAudioDevice();
            device->getActiveInputChannels().countNumberOfSetBits() < engine.getBoardInputs() + 2)
        {
            setStatus (String::fromUTF8 ("보드 녹음 안 됨: 고른 입력 두 개가 오디오 장치에서 켜져 있지 않습니다."));
            return;
        }

    const auto name = Time::getCurrentTime().formatted (board ? "BOARD_%Y-%m-%d_%H-%M-%S" : "DI_%Y-%m-%d_%H-%M-%S");
    // Recordings sit beside the settings, in the program's own data folder.
    const auto file = settings().getFile().getSiblingFile ("Recordings").getNonexistentChildFile (name, ".wav", false);

    if (const auto error = engine.getInputRecorder().start (file, engine.getSampleRate(), board ? 2 : 1); error.isNotEmpty())
    {
        setStatus (error);
        return;
    }

    takeLog.start (describeDevice());
    recordButton.setVisible (true);
    resized();
    recordButton.setToggleState (true, dontSendNotification);
    recordButton.setButtonText (String::fromUTF8 ("녹음 중지 0초"));
    engine.setBoardMonitor (board);
    setStatus ((board ? String::fromUTF8 ("보드 녹음 중(입력 1·2, 보드 소리를 그대로 들려줌): ") : String ("Recording the raw input: ")) + file.getFileName());
}

void MainComponent::stopInputRecording()
{
    const auto board = rig.getEngine().isBoardMonitoring();
    rig.getEngine().setBoardMonitor (false);
    const auto take = rig.getEngine().getInputRecorder().stop();

    recordButton.setToggleState (false, dontSendNotification);
    recordButton.setButtonText (String::fromUTF8 ("DI 녹음"));
    recordButton.setVisible (false);
    resized();

    if (take.samples == 0)
    {
        setStatus ("Nothing recorded: no samples arrived from the selected input.");
        return;
    }

    auto text = String (board ? "BOARD " : "DI ") + String (take.getSeconds(), 1) + " s, peak "
              + String (Decibels::gainToDecibels (take.peak, -120.0f), 1) + " dBFS";

    if (take.peak < Decibels::decibelsToGain (-60.0f))
        text << ", NO SIGNAL on this input";

    if (take.clippedSamples > 0)
        text << ", CLIPPED (" << take.clippedSamples << " samples at full scale)";

    if (take.droppedSamples > 0)
        text << ", INCOMPLETE (" << take.droppedSamples << " samples lost)";

    if (take.deviceInterrupted)
        text << ", STOPPED: the audio device restarted";
    else if (! take.readsBackComplete)
        text << ", INCOMPLETE: the file did not read back whole";

    if (! takeLog.finish (take.file, take.getSeconds()))
        text << ", EVENT LOG NOT WRITTEN";

    setStatus (text + ": " + take.file.getFileName());
}

void MainComponent::setStatus (const String& text)
{
    messageLabel.setText (text, dontSendNotification);
    if (setlistPresetView != nullptr && setlistPresetView->isVisible())
        setlistPresetView->setStatus (text);
    Logger::writeToLog (text);
}

std::optional<Command> MainComponent::commandForKey (const KeyPress& key, KeyBindings::View view) const
{
    const auto command = keyBindings.findForView (key, view);
    if (view == KeyBindings::View::bank && command && command->type == Command::Type::selectPreset
        && command->index == rig.getCurrentSlot())
        return std::nullopt;
    if (view == KeyBindings::View::performance && command && command->type == Command::Type::selectScene)
    {
        const auto& slots = rig.getPerformanceLayout().getSlots();
        if (std::find (slots.begin(), slots.end(), *command) == slots.end())
            return std::nullopt;
    }
    return command;
}

bool MainComponent::keyPressed (const KeyPress& key)
{
    if (key == KeyPress::escapeKey)
    {
        panic();
        return true;
    }

    const auto view = rig.isStageViewActive() ? KeyBindings::View::performance
                    : presetEditorOpen ? KeyBindings::View::editor : KeyBindings::View::bank;
    if (const auto command = commandForKey (key, view))
    {
        if (! heldKey.isRepeat (key))
        {
            rig.execute (*command);
            refreshFromRig();
        }

        return true;
    }

    if (const auto* system = KeyBindings::findSystem (key))
    {
        if (! heldKey.isRepeat (key))
        {
            runSystemKey (*system);
            refreshFromRig();
        }

        return true;
    }

    return false;
}

void MainComponent::runSystemKey (const KeyBindings::SystemKey& key)
{
    using A = KeyBindings::SystemKey::Action;
    switch (key.action)
    {
        case A::panic: panic(); break;
        case A::fullScreen:
            if (auto* window = dynamic_cast<DocumentWindow*> (getTopLevelComponent()))
                window->setFullScreen (! window->isFullScreen());
            break;
        case A::save: if (rig.isModified() && ! rig.isSwitchingPreset()) saveButton.onClick(); break;
        case A::command: rig.execute (key.command); break;
    }
}

bool MainComponent::keyStateChanged (bool)
{
    heldKey.update();
    return false;
}

//==============================================================================
void MainComponent::paint (Graphics& g)
{
    g.fillAll (Theme::background);

    // Pedalboard editor: the input/output row sits in a panel like the practice strip above it.
    if (practiceBar != nullptr && inputLabel.isVisible())
    {
        const auto panel = practiceBar->getBounds().withY (inputLabel.getY() - 6).withHeight (40).toFloat();
        g.setColour (Theme::panel);
        g.fillRoundedRectangle (panel, Theme::cardRadius);
        g.setColour (Theme::panelBorder);
        g.drawRoundedRectangle (panel.reduced (0.5f), Theme::cardRadius, 1.0f);

        const auto divider = [&g, &panel] (int x) { g.fillRect ((float) x, panel.getY() + 9.0f, 1.0f, panel.getHeight() - 18.0f); };
        divider ((inputGainSlider.getRight() + outputGainLabel.getX()) / 2);
        divider ((levelSlider.getRight() + inMeterLabel.getX()) / 2);
    }
}

void MainComponent::paintOverChildren (Graphics& g)
{
    if (std::any_of (blockComponents.begin(), blockComponents.end(), [] (const auto& card) { return card && card->picker; }))
        return;
    if (isEngineWebVisible())
        return;
    if ((tunerOverlay != nullptr && tunerOverlay->isVisible()) || (stageView != nullptr && stageView->isVisible())
        || (setlistPresetView != nullptr && setlistPresetView->isVisible()))
        return;

    // Signal-flow arrows between consecutive chain units (incl. the wrap to the second row).
    // Inside a parallel split, units of different lanes are not connected.
    const auto order = rig.getChainOrder();
    const auto split = rig.getSplit();
    const Colour laneColour[] = { Colour (0xff3fb3a6), Colour (0xffd25fb0) };

    if (split.enabled)
    {
        auto bLaneUsed = false, aLaneUsed = false;

        for (int p = split.start; p < split.end; ++p)
            (split.isLaneB (order[(size_t) p]) ? bLaneUsed : aLaneUsed) = true;

        for (int p = split.start; p < split.end; ++p)
        {
            const auto unit = order[(size_t) p];
            const auto lane = split.isLaneB (unit) ? 1 : 0;
            const auto r = componentForUnit (unit).getBounds();
            const auto bar = Rectangle<float> ((float) r.getX() + 4.0f, (float) r.getBottom() + 2.0f, (float) r.getWidth() - 8.0f, 12.0f);
            g.setColour (laneColour[lane]);
            g.fillRoundedRectangle (bar, 3.0f);

            String label = lane == 0 ? "LANE A" : "LANE B";

            if (p == split.start)
                label = "SPLIT > " + label + (! bLaneUsed ? "  (B dry)" : ! aLaneUsed ? "  (A dry)" : "");
            if (p == split.end - 1)
                label << " > MERGE";

            g.setColour (Colours::black);
            g.setFont (FontOptions (10.0f, Font::bold));
            g.drawText (label, bar.toNearestInt(), Justification::centred);
        }
    }

    g.setColour (Theme::dimText.withAlpha (0.6f));

    for (size_t i = 0; i + 1 < order.size(); ++i)
    {
        if (split.contains ((int) i) && split.contains ((int) i + 1)
            && split.isLaneB (order[i]) != split.isLaneB (order[i + 1]))
            continue;

        const auto a = componentForUnit (order[i]).getBounds();
        const auto b = componentForUnit (order[i + 1]).getBounds();
        Path arrow;

        if (b.getY() == a.getY())
        {
            const auto y = (float) a.getCentreY();
            arrow.addArrow ({ (float) a.getRight() + 2.0f, y, (float) b.getX() - 2.0f, y }, 1.5f, 7.0f, 5.0f);
            g.fillPath (arrow);
        }
        else
        {
            // Row wrap: right edge of the first row back to the start of the second.
            const auto y = (float) (a.getBottom() + b.getY()) * 0.5f;
            Path line;
            line.startNewSubPath ((float) a.getRight() - 20.0f, (float) a.getBottom() + 2.0f);
            line.lineTo ((float) a.getRight() - 20.0f, y);
            line.lineTo ((float) b.getX() + 20.0f, y);
            g.strokePath (line, PathStrokeType (1.5f));
            arrow.addArrow ({ (float) b.getX() + 20.0f, y, (float) b.getX() + 20.0f, (float) b.getY() - 2.0f }, 1.5f, 7.0f, 5.0f);
            g.fillPath (arrow);
        }
    }

    // Insertion marker while dragging a unit
    if (dropIndicator >= 0)
    {
        const auto& next = dropIndicator < (int) order.size() ? componentForUnit (order[(size_t) dropIndicator])
                                                              : componentForUnit (order.back());
        const auto r = next.getBounds();
        const auto x = dropIndicator < (int) order.size() ? r.getX() - 9 : r.getRight() + 9;
        g.setColour (Theme::accent);
        g.fillRoundedRectangle (Rectangle<float> ((float) x - 2.0f, (float) r.getY(), 4.0f, (float) r.getHeight()), 2.0f);
    }
}

ChainUnitComponent& MainComponent::componentForUnit (int unit)
{
    if (unit == AudioEngine::ampUnit)
        return *ampComponent;

    return *blockComponents[(size_t) unit];
}

void MainComponent::layoutChain()
{
    laidOutOrder = rig.getChainOrder();

    if (chainArea.isEmpty())
        return;

    // Two rows in chain order; the dual amp is wider than a pedal.
    const auto gap = 16;
    const auto rowGap = 26;
    const auto firstRowCount = (AudioEngine::numUnits + 1) / 2;
    const auto rowHeight = (chainArea.getHeight() - rowGap) / 2;

    for (int row = 0; row < 2; ++row)
    {
        const auto start = row == 0 ? 0 : firstRowCount;
        const auto end = row == 0 ? firstRowCount : AudioEngine::numUnits;
        float units = 0.0f;

        for (int i = start; i < end; ++i)
            units += laidOutOrder[(size_t) i] == AudioEngine::ampUnit ? 1.7f : 1.0f;

        // Let each row use the board width, including when the amp changes rows.
        const auto unitWidth = ((float) chainArea.getWidth() - (float) (gap * (end - start - 1))) / units;
        auto x = (float) chainArea.getX();
        const auto y = chainArea.getY() + row * (rowHeight + rowGap);

        for (int i = start; i < end; ++i)
        {
            const auto unit = laidOutOrder[(size_t) i];
            const auto w = unitWidth * (unit == AudioEngine::ampUnit ? 1.7f : 1.0f);
            componentForUnit (unit).setBounds (Rectangle<float> (x, (float) y, w, (float) rowHeight).toNearestInt());
            x += w + (float) gap;
        }

    }

    repaint();
}

int MainComponent::insertionIndexAt (Point<int> p) const
{
    const auto order = rig.getChainOrder();
    auto best = (int) order.size();
    auto bestDistance = std::numeric_limits<int>::max();

    for (size_t i = 0; i < order.size(); ++i)
    {
        const auto r = const_cast<MainComponent*> (this)->componentForUnit (order[i]).getBounds();

        if (p.y < r.getY() - 20 || p.y > r.getBottom() + 20)
            continue;

        for (const auto [edge, gapIndex] : { std::pair<int, int> { r.getX(), (int) i }, { r.getRight(), (int) i + 1 } })
        {
            const auto d = std::abs (p.x - edge);

            if (d < bestDistance)
            {
                bestDistance = d;
                best = gapIndex;
            }
        }
    }

    return best;
}

bool MainComponent::isInterestedInDragSource (const SourceDetails& details)
{
    return details.description.isInt() && isPositiveAndBelow ((int) details.description, AudioEngine::numUnits);
}

void MainComponent::itemDragMove (const SourceDetails& details)
{
    const auto gapIndex = insertionIndexAt (details.localPosition);

    if (gapIndex != dropIndicator)
    {
        dropIndicator = gapIndex;
        repaint();
    }
}

void MainComponent::itemDragExit (const SourceDetails&)
{
    dropIndicator = -1;
    repaint();
}

void MainComponent::itemDropped (const SourceDetails& details)
{
    const auto unit = (int) details.description;
    const auto order = rig.getChainOrder();
    const auto from = (int) (std::find (order.begin(), order.end(), unit) - order.begin());
    const auto gapIndex = insertionIndexAt (details.localPosition);
    dropIndicator = -1;

    // Gap index -> final position of the moved unit
    const auto to = gapIndex > from ? gapIndex - 1 : gapIndex;
    rig.moveUnit (from, jlimit (0, AudioEngine::numUnits - 1, to));

    const auto newOrder = rig.getChainOrder();
    const auto position = (int) (std::find (newOrder.begin(), newOrder.end(), unit) - newOrder.begin());
    setStatus (Rig::unitKey (unit) + " moved to chain position " + String (position + 1));
    layoutChain();
    markDirty();
}

void MainComponent::resized()
{
    auto area = getLocalBounds().reduced (16, 12);
    const auto gap = 8;

    //== Row 1: the shared top row; this screen's preset title, DI recording and save in its middle
    {
        auto bar = area.removeFromTop (ScreenHeader::height);
        if (screenHeader.getParentComponent() == this)
        {
            screenHeader.setBounds (bar);
            bar = screenHeader.getMiddleArea();
        }
        saveButton.setBounds (bar.removeFromRight (ScreenHeader::widthFor (saveButton, { String::fromUTF8 ("저장 *") })));
        if (recordButton.isVisible())
        {
            bar.removeFromRight (ScreenHeader::gap);
            recordButton.setBounds (bar.removeFromRight (ScreenHeader::widthFor (recordButton, { String::fromUTF8 ("녹음 중지 000초") })));
        }
        bar.removeFromRight (ScreenHeader::groupGap);
        presetTitle.setBounds (bar);
    }

    area.removeFromTop (gap);
    practiceBar->setBounds (area.removeFromTop (40));
    area.removeFromTop (gap);

    //== I/O and meters: a panel like the practice strip, grouped input | output | meters (painted in paint())
    {
        auto row = area.removeFromTop (40).reduced (10, 6);
        const auto section = 29;   // between groups; the divider sits in the middle
        const auto take = [&row] (int width, int after)
        {
            auto r = row.removeFromLeft (width);
            row.removeFromLeft (after);
            return r;
        };

        inputLabel.setBounds (take (34, gap));
        inputChannelBox.setBounds (take (200, gap * 2).reduced (0, 2));
        inputGainLabel.setBounds (take (34, gap));
        inputGainSlider.setBounds (take (210, section));

        outputGainLabel.setBounds (take (44, gap));
        outputGainSlider.setBounds (take (210, gap * 2));
        levelLabel.setBounds (take (76, gap));
        levelSlider.setBounds (take (210, section));

        auto meters = row.withSizeKeepingCentre (row.getWidth(), 26);
        auto in = meters.removeFromTop (12);
        inMeterLabel.setBounds (in.removeFromLeft (52));
        inputMeter.setBounds (in);
        meters.removeFromTop (2);
        outMeterLabel.setBounds (meters.removeFromLeft (52));
        const auto w = meters.getWidth() / 2;
        outputMeterL.setBounds (meters.removeFromLeft (w).reduced (0, 0).withTrimmedRight (2));
        outputMeterR.setBounds (meters.withTrimmedLeft (2));
    }

    //== Bottom: status only
    auto status = area.removeFromBottom (36);
    messageLabel.setBounds (status.removeFromBottom (18));
    deviceStatus.setBounds (status);
    area.removeFromBottom (gap);

#if EG_WITH_ENGINE_WEB
    if (engineWeb != nullptr)
        engineWeb->setBounds (getLocalBounds());
#endif
    area.removeFromTop (gap * 2);

    chainArea = area;
    layoutChain();
    tunerOverlay->setBounds (chainArea);

    stageView->setBounds (getLocalBounds());
    setlistPresetView->setBounds (getLocalBounds());
    if (stageView->isVisible() || setlistPresetView->isVisible())
        tunerOverlay->setBounds (getLocalBounds().reduced (60, 120));
}

} // namespace eg
