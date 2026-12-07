#include "Rig.h"
#include "PluginParameters.h"
#include "core/NeoulSpatial.h"

namespace eg
{

using namespace juce;

namespace
{
/** Switches on a hosted plug-in's own tempo-sync parameter when the settings name one for it
    (see Rig::setHostSyncParameters). */
void enableHostSync (PluginSlotController& controller, const StringPairArray& hostSync)
{
    const auto& description = controller.getDescription();
    if (controller.isBusy() || ! description.has_value())
        return;

    const auto parameterId = hostSync.getValue (description->name, {});
    if (parameterId.isEmpty())
        return;

    if (auto* sync = PluginParameters::find (controller.getPlugin(), parameterId))
        if (sync->getValue() < 0.5f)
            PluginParameters::set (*sync, 1.0f);
}
}

Rig::Rig (const File& presetDirectory)
    : presets (presetDirectory),
      setlists (presetDirectory.getChildFile ("Setlists")),
      songs (presetDirectory.getChildFile ("Songs"), ".song")
{
    engine.getBlock (BlockId::str).setEnabled (scenes[0].blockOn[(size_t) BlockId::str]);
    for (const auto& name : setlists.getNames())
        loadSetlistSongs (name);

    const auto sampleRate = [this] { return engine.getSampleRate(); };
    const auto blockSize  = [this] { return engine.getBlockSize(); };

    auto setup = [this] (PluginSlotController& c)
    {
        c.onStatus = [this] (const String& s) { status (s); };
        c.onChanged = [this, &c]
        {
            // A saved plug-in state can switch sync off. Apply this after restoration finishes.
            enableHostSync (c, hostSync);
            changed();
        };
    };

    for (int a = 0; a < AmpSection::numAmps; ++a)
    {
        auto& c = ampControllers[(size_t) a];
        c = std::make_unique<PluginSlotController> (a == 0 ? "Amp A" : "Amp B", engine.getAmp().getSlot (a),
                                                    library, sampleRate, blockSize);
        setup (*c);
    }

    for (int i = 0; i < numBlocks; ++i)
    {
        auto& block = engine.getBlock (blockIdFromIndex (i));

        for (int s = 0; s < ChainBlock::maxPlugins; ++s)
        {
            auto& c = blockControllers[(size_t) i][(size_t) s];
            c = std::make_unique<PluginSlotController> (block.getInfo().name + " VST3 " + String (s + 1),
                                                        block.getPluginSlot (s), library, sampleRate, blockSize);
            setup (*c);
        }
    }
}

Rig::~Rig()
{
    stopTimer();

    forEachController ([] (PluginSlotController& c)
    {
        c.onChanged = nullptr;
        c.onStatus = nullptr;
    });
}

void Rig::forEachController (const std::function<void (PluginSlotController&)>& fn) const
{
    for (auto& c : ampControllers)
        fn (*c);

    for (auto& slots : blockControllers)
        for (auto& c : slots)
            fn (*c);
}

//==============================================================================
void Rig::execute (const Command& command)
{
    switch (command.type)
    {
        case Command::Type::selectPreset:     if (stageView) performSlot (command.index); else selectSlot (command.index); break;
        case Command::Type::nextPreset:       stepPreset (1); break;
        case Command::Type::previousPreset:   stepPreset (-1); break;
        case Command::Type::bankUp:           stepGroup (1); break;
        case Command::Type::bankDown:         stepGroup (-1); break;
        case Command::Type::midiProgram:      selectMidiProgram (command.midiBank, command.index); break;
        case Command::Type::toggleBlock:      if (isPositiveAndBelow (command.index, numBlocks)) toggleBlock ((BlockId) command.index); break;
        case Command::Type::toggleAmp:        toggleAmp(); break;
        case Command::Type::toggleAmpChannel: toggleAmpChannel (command.index); break;
        case Command::Type::selectScene:      if (isPositiveAndBelow (command.index, numScenes)) selectScene (command.index); break;
        case Command::Type::toggleMute:       engine.setMuted (! engine.isMuted()); changed(); break;
        case Command::Type::tapTempo:         tapTempo(); break;
        case Command::Type::toggleMetronome:  toggleMetronome(); break;
        case Command::Type::toggleTuner:      setTunerActive (! tunerActive); break;
        case Command::Type::looperRecordPlay: engine.getLooper().pressRecordPlay(); changed(); break;
        case Command::Type::looperStop:       engine.getLooper().pressStop(); changed(); break;
        case Command::Type::looperClear:      engine.getLooper().pressClear(); changed(); break;
        case Command::Type::toggleStageView:  setStageViewActive (! stageView); break;
        case Command::Type::none:             break;
    }
}

void Rig::tapTempo()
{
    if (const auto bpm = tapTempoDetector.tap (Time::getMillisecondCounterHiRes()); bpm > 0.0f)
    {
        setTempo (bpm);
        status ("Tempo " + String (getTempo(), 1) + " BPM");
    }
}

void Rig::setTempo (float bpm)
{
    engine.getTransport().setBpm (bpm);
    forEachController ([this] (PluginSlotController& c) { enableHostSync (c, hostSync); });
    markModified();
    changed();
}

void Rig::toggleMetronome()
{
    auto& metronome = engine.getMetronome();
    metronome.setEnabled (! metronome.isEnabled());
    changed();
}

void Rig::setTunerActive (bool shouldBeActive)
{
    tunerActive = shouldBeActive;
    engine.setTunerMute (shouldBeActive);
    status (shouldBeActive ? "Tuner (output muted)" : "Tuner off");
    changed();
}

void Rig::markModified()
{
    if (! modified)
    {
        modified = true;
        changed();
    }
}

void Rig::toggleBlock (BlockId id)
{
    auto& block = engine.getBlock (id);

    // A two-circuit pedal switched on with both circuits off would be silent: start the first.
    if (! block.isEnabled())
    {
        auto& p = block.getParameters();
        int first = -1;
        auto anyOn = false;

        for (int i = 0; i < p.size(); ++i)
            if (p.spec (i).isSwitch)
            {
                first = first < 0 ? i : first;
                anyOn |= p.get (i) >= 0.5f;
            }

        if (first >= 0 && ! anyOn)
            p.set (first, 1.0f);
    }

    block.toggle();
    scenes[(size_t) currentScene].blockOn[(size_t) id] = block.isEnabled();   // the scene follows live stomps
    markModified();
    changed();
}

bool Rig::loadAmpModel (int ampIndex, const File& file)
{
    if (! isPositiveAndBelow (ampIndex, AmpSection::numAmps))
        return false;

    auto& nam = engine.getAmp().getNam (ampIndex);

    if (const auto error = nam.load (file); error.isNotEmpty())
    {
        status ("ERROR: " + error);
        return false;
    }

    ampControllers[(size_t) ampIndex]->unload();   // one amp source per lane
    status (String (ampIndex == 0 ? "Amp A" : "Amp B") + ": " + nam.getName() + " (" + nam.describe() + ")"
            + (nam.hasSampleRateMismatch() ? " - WARNING: trained at another sample rate" : ""));
    markModified();
    changed();
    return true;
}

void Rig::clearAmpModel (int ampIndex)
{
    if (! isPositiveAndBelow (ampIndex, AmpSection::numAmps) || ! engine.getAmp().getNam (ampIndex).isLoaded())
        return;

    engine.getAmp().getNam (ampIndex).clear();
    markModified();
    changed();
}

bool Rig::loadCabinet (int ampIndex, const File& file)
{
    if (! isPositiveAndBelow (ampIndex, AmpSection::numAmps))
        return false;

    auto& cab = engine.getAmp().getCabinet (ampIndex);

    if (const auto error = cab.load (file); error.isNotEmpty())
    {
        status ("ERROR: " + error);
        return false;
    }

    status (String (ampIndex == 0 ? "Amp A" : "Amp B") + " cabinet: " + cab.getName());
    markModified();
    changed();
    return true;
}

void Rig::clearCabinet (int ampIndex)
{
    if (! isPositiveAndBelow (ampIndex, AmpSection::numAmps) || ! engine.getAmp().getCabinet (ampIndex).isLoaded())
        return;

    engine.getAmp().getCabinet (ampIndex).clear();
    markModified();
    changed();
}

void Rig::ampPluginChosen (int ampIndex)
{
    clearAmpModel (ampIndex);
}

void Rig::toggleAmp()
{
    auto& amp = engine.getAmp();
    amp.setEnabled (! amp.isEnabled());
    scenes[(size_t) currentScene].ampOn = amp.isEnabled();
    markModified();
    changed();
}

void Rig::toggleAmpChannel (int ampIndex)
{
    if (! isPositiveAndBelow (ampIndex, AmpSection::numAmps))
        return;

    auto& params = engine.getAmp().getParameters();
    const auto index = ampIndex == 0 ? AmpSection::aOn : AmpSection::bOn;
    params.set (index, params.get (index) >= 0.5f ? 0.0f : 1.0f);
    ampParameterEdited (index);
    changed();
}

BlockParameters* Rig::parametersFor (const String& unit)
{
    if (unit == AmpSection::key)
        return &engine.getAmp().getParameters();

    if (unit == AudioEngine::splitKey)
        return &engine.getSplitParameters();

    for (int i = 0; i < numBlocks; ++i)
        if (getBlockInfo (blockIdFromIndex (i)).key == unit)
            return &engine.getBlock (blockIdFromIndex (i)).getParameters();

    return nullptr;
}

void Rig::unitParameterEdited (const String& unit, BlockParameters& params, int parameterIndex)
{
    auto& scene = scenes[(size_t) currentScene];
    const auto& spec = params.spec (parameterIndex);

    // Pedal footswitches always belong to the scene; other overridden parameters keep their
    // edit in the scene; everything else edits the preset.
    if (spec.isSwitch || scene.findOverride (unit, spec.id) != nullptr)
    {
        // Remember the preset's value the first time this scene takes over the parameter.
        if (scene.findOverride (unit, spec.id) == nullptr && overrideBase.count ({ unit, spec.id }) == 0)
            overrideBase[{ unit, spec.id }] = spec.isSwitch ? (params.get (parameterIndex) >= 0.5f ? 0.0f : 1.0f)
                                                            : params.get (parameterIndex);

        scene.setOverride (unit, spec.id, params.get (parameterIndex));
    }

    markModified();
}

bool Rig::setParameterNormalised (const String& unit, const String& paramId, float normalised)
{
    // A VST3 knob on a block card ("vst<slot>:<id>")
    if (int slot = 0; paramId.startsWith ("vst"))
    {
        String id;
        const auto blockIndex = unitFromKey (unit);

        if (! PluginParameters::parseKnobKey (paramId, slot, id) || ! isPositiveAndBelow (blockIndex, numBlocks)
            || ! isPositiveAndBelow (slot, ChainBlock::maxPlugins))
            return false;

        auto* p = PluginParameters::find (blockControllers[(size_t) blockIndex][(size_t) slot]->getPlugin(), id);

        if (p == nullptr)
            return false;

        PluginParameters::set (*p, normalised);
        markModified();
        changed();
        return true;
    }

    auto* params = parametersFor (unit);
    const auto index = params != nullptr ? params->indexOf (paramId) : -1;

    if (index < 0)
        return false;

    const auto& spec = params->spec (index);
    normalised = jlimit (0.0f, 1.0f, normalised);
    float value;

    if (spec.isChoice())
    {
        value = (float) roundToInt (normalised * spec.maxValue);
    }
    else
    {
        NormalisableRange<float> range (spec.minValue, spec.maxValue);

        if (spec.skewCentre > spec.minValue && spec.skewCentre < spec.maxValue)
            range.setSkewForCentre (spec.skewCentre);

        value = range.convertFrom0to1 (normalised);
    }

    if (params->get (index) == value)
        return true;

    params->set (index, value);
    unitParameterEdited (unit, *params, index);
    changed();
    return true;
}

void Rig::setSplit (const AudioEngine::SplitLayout& split)
{
    if (! AudioEngine::isValidSplit (split))
        return;

    engine.setSplit (split);
    markModified();
    changed();
}

void Rig::startSplitAt (int position)
{
    auto split = engine.getSplit();

    if (split.enabled && position < split.end)
    {
        split.start = position;
    }
    else
    {
        split = {};
        split.enabled = true;
        split.start = position;
        split.end = position + 1;
    }

    setSplit (split);
}

void Rig::endSplitAfter (int position)
{
    auto split = engine.getSplit();

    if (split.enabled && position >= split.start)
    {
        split.end = position + 1;
        setSplit (split);
    }
    else
    {
        startSplitAt (position);
    }
}

void Rig::setUnitInLaneB (int unit, bool laneB)
{
    auto split = engine.getSplit();

    if (laneB)
        split.laneB |= 1u << unit;
    else
        split.laneB &= ~(1u << unit);

    setSplit (split);
}

void Rig::removeSplit()
{
    setSplit ({});
}

void Rig::splitParameterEdited (int parameterIndex)
{
    unitParameterEdited (AudioEngine::splitKey, engine.getSplitParameters(), parameterIndex);
}

void Rig::parameterEdited (BlockId id, int parameterIndex)
{
    unitParameterEdited (getBlockInfo (id).key, engine.getBlock (id).getParameters(), parameterIndex);
}

void Rig::ampParameterEdited (int parameterIndex)
{
    unitParameterEdited (AmpSection::key, engine.getAmp().getParameters(), parameterIndex);
}

//==============================================================================
String Rig::unitKey (int unit)
{
    return unit == AudioEngine::ampUnit ? String (AmpSection::key) : getBlockInfo ((BlockId) unit).key;
}

int Rig::unitFromKey (const String& key)
{
    if (key == AmpSection::key)
        return AudioEngine::ampUnit;

    for (int i = 0; i < numBlocks; ++i)
        if (getBlockInfo (blockIdFromIndex (i)).key == key)
            return i;

    return -1;
}

void Rig::setChainOrder (const AudioEngine::ChainOrder& order)
{
    if (! AudioEngine::isValidOrder (order) || order == engine.getChainOrder())
        return;

    engine.setChainOrder (order);
    markModified();
    changed();
}

void Rig::moveUnit (int from, int to)
{
    auto order = engine.getChainOrder();

    if (! isPositiveAndBelow (from, AudioEngine::numUnits) || ! isPositiveAndBelow (to, AudioEngine::numUnits) || from == to)
        return;

    const auto unit = order[(size_t) from];

    if (from < to)
        std::move (order.begin() + from + 1, order.begin() + to + 1, order.begin() + from);
    else
        std::move_backward (order.begin() + to, order.begin() + from, order.begin() + from + 1);

    order[(size_t) to] = unit;
    setChainOrder (order);
}

//==============================================================================
void Rig::applyScene (int index)
{
    // Undo the previous scene's overrides, then apply the new scene.
    for (const auto& [key, value] : overrideBase)
        if (auto* params = parametersFor (key.first))
            if (const auto p = params->indexOf (key.second); p >= 0)
                params->set (p, value);

    overrideBase.clear();
    currentScene = jlimit (0, numScenes - 1, index);
    const auto& scene = scenes[(size_t) currentScene];
    if (scene.levelDb || levelBeforeScene)
    {
        const auto baseLevel = levelBeforeScene.value_or (engine.getPresetLevelDb());
        engine.setPresetLevelDb (scene.levelDb.value_or (baseLevel));
        levelBeforeScene = scene.levelDb ? std::optional<float> (baseLevel) : std::nullopt;
    }

    for (int i = 0; i < numBlocks; ++i)
        engine.getBlock (blockIdFromIndex (i)).setEnabled (scene.blockOn[(size_t) i]);

    engine.getAmp().setEnabled (scene.ampOn);

    for (const auto& o : scene.overrides)
    {
        if (auto* params = parametersFor (o.unit))
        {
            if (const auto p = params->indexOf (o.paramId); p >= 0)
            {
                overrideBase[{ o.unit, o.paramId }] = params->get (p);
                params->set (p, o.value);
            }
        }
    }
}

void Rig::selectScene (int index)
{
    if (! isPositiveAndBelow (index, numScenes))
        return;

    applyScene (index);
    status ("Scene " + sceneLetter (index) + " - " + scenes[(size_t) index].name);
    changed();
}

void Rig::renameScene (int index, const String& name)
{
    if (isPositiveAndBelow (index, numScenes) && name.trim().isNotEmpty())
    {
        scenes[(size_t) index].name = name.trim();
        markModified();
        changed();
    }
}

void Rig::setPerformanceMode (PerformanceLayout::Mode mode)
{
    if (! isSwitchingPreset() && isPositiveAndBelow ((int) mode, PerformanceLayout::numModes)
        && mode != performanceLayout.getMode())
    {
        performanceLayout.setMode (mode);
        markModified();
        changed();
    }
}

void Rig::setPerformanceSlotCount (int count)
{
    if (! isSwitchingPreset() && isPositiveAndBelow (count - 1, PerformanceLayout::maxSlots)
        && count != (int) performanceLayout.getSlots().size())
    {
        performanceLayout.resize (count);
        markModified();
        changed();
    }
}

void Rig::assignPerformanceSlot (int position, Command command)
{
    const auto& slots = performanceLayout.getSlots();
    if (! isSwitchingPreset() && isPositiveAndBelow (position, (int) slots.size())
        && PerformanceLayout::accepts (performanceLayout.getMode(), command) && slots[(size_t) position] != command)
    {
        performanceLayout.assign (position, command);
        markModified();
        changed();
    }
}

void Rig::performSlot (int position)
{
    const auto& slots = performanceLayout.getSlots();
    if (! isSwitchingPreset() && isPositiveAndBelow (position, (int) slots.size()))
        execute (slots[(size_t) position]);
}

bool Rig::selectPerformanceScene (int position)
{
    const auto& slots = performanceLayout.getSlots();
    if (isSwitchingPreset() || ! isPositiveAndBelow (position, (int) slots.size()))
        return false;

    const auto action = slots[(size_t) position];
    if (action.type != Command::Type::selectScene)
        return false;

    if (currentScene != action.index)
        selectScene (action.index);
    return true;
}

String Rig::getPerformanceActionName (Command command) const
{
    switch (command.type)
    {
        case Command::Type::selectScene:
        {
            const auto letter = sceneLetter (command.index);
            const auto& name = getScene (command.index).name;
            return name == "Scene " + letter ? name : letter + "  " + name;
        }
        case Command::Type::toggleBlock:      return getBlockInfo (blockIdFromIndex (command.index)).name;
        case Command::Type::toggleAmp:        return "Dual Amp";
        case Command::Type::toggleAmpChannel: return command.index == 0 ? "Amp A" : "Amp B";
        default:                             return {};
    }
}

bool Rig::isPerformanceActionOn (Command command) const
{
    switch (command.type)
    {
        case Command::Type::selectScene:      return command.index == getCurrentScene();
        case Command::Type::toggleBlock:      return engine.getBlock (blockIdFromIndex (command.index)).isEnabled();
        case Command::Type::toggleAmp:        return engine.getAmp().isEnabled();
        case Command::Type::toggleAmpChannel: return engine.getAmp().isEnabled() && engine.getAmp().isAmpOn (command.index);
        default:                             return false;
    }
}

//==============================================================================
void Rig::setPresetLevelDb (float db)
{
    engine.setPresetLevelDb (db);
    if (levelBeforeScene)
        scenes[(size_t) currentScene].levelDb = engine.getPresetLevelDb();
    markModified();
}

ValueTree Rig::capturePreset() const
{
    ValueTree preset ("Preset");
    preset.setProperty ("name", presetName, nullptr);
    preset.setProperty ("version", 4, nullptr);
    preset.setProperty ("level", levelBeforeScene.value_or (engine.getPresetLevelDb()), nullptr);
    preset.setProperty ("scene", currentScene, nullptr);
    preset.setProperty ("tempo", getTempo(), nullptr);
    preset.addChild (performanceLayout.toValueTree(), -1, nullptr);

    StringArray order;
    for (const auto unit : engine.getChainOrder())
        order.add (unitKey (unit));
    preset.setProperty ("order", order.joinIntoString (","), nullptr);

    // Parameters are stored with their preset (base) values, not the current scene's overrides.
    auto storeBaseValues = [this] (ValueTree params, const String& unit)
    {
        for (const auto& [key, value] : overrideBase)
            if (key.first == unit)
                params.setProperty (Identifier (key.second), value, nullptr);
    };

    // Parallel split: positions, lane B units (by key) and the lane levels
    {
        const auto split = engine.getSplit();
        ValueTree splitTree ("Split");
        splitTree.setProperty ("on", split.enabled, nullptr);

        if (split.enabled)
        {
            StringArray laneB;

            for (int unit = 0; unit < AudioEngine::numUnits; ++unit)
                if (split.isLaneB (unit))
                    laneB.add (unitKey (unit));

            splitTree.setProperty ("start", split.start, nullptr);
            splitTree.setProperty ("end", split.end, nullptr);
            splitTree.setProperty ("laneB", laneB.joinIntoString (","), nullptr);
        }

        auto params = engine.getSplitParameters().toValueTree();
        storeBaseValues (params, AudioEngine::splitKey);
        splitTree.appendChild (params, nullptr);
        preset.appendChild (splitTree, nullptr);
    }

    auto ampTree = engine.getAmp().toValueTree();
    storeBaseValues (ampTree.getChildWithName ("Params"), AmpSection::key);

    for (int a = 0; a < AmpSection::numAmps; ++a)
        if (auto plugin = ampControllers[(size_t) a]->toValueTree(); plugin.isValid())
        {
            plugin.setProperty ("index", a, nullptr);
            ampTree.appendChild (plugin, nullptr);
        }

    preset.appendChild (ampTree, nullptr);

    for (int i = 0; i < numBlocks; ++i)
    {
        auto blockTree = engine.getBlock (blockIdFromIndex (i)).toValueTree();
        storeBaseValues (blockTree.getChildWithName ("Params"), getBlockInfo (blockIdFromIndex (i)).key);

        for (int s = 0; s < ChainBlock::maxPlugins; ++s)
            if (auto plugin = blockControllers[(size_t) i][(size_t) s]->toValueTree(); plugin.isValid())
            {
                plugin.setProperty ("index", s, nullptr);
                blockTree.appendChild (plugin, nullptr);
            }

        preset.appendChild (blockTree, nullptr);
    }

    ValueTree sceneList ("Scenes");

    for (const auto& s : scenes)
        sceneList.appendChild (s.toValueTree(), nullptr);

    preset.appendChild (sceneList, nullptr);
    return preset;
}

void Rig::applyPreset (const ValueTree& preset, std::function<void()> onDone)
{
    pendingPreset = preset.createCopy();
    for (auto id : { BlockId::modulation, BlockId::delay, BlockId::reverb })
    {
        auto block = pendingPreset.getChildWithProperty ("id", getBlockInfo (id).key);
        auto params = block.getChildWithName ("Params");
        const auto restored = restoredSpatialParameters (id, params, pendingPreset.getChildWithName ("Scenes"));
        if (restored != params) params.copyPropertiesFrom (restored, nullptr);
    }
    pendingDone = std::move (onDone);
    pendingSlotReady = {};

    if (phase == Phase::idle)
    {
        engine.setTransitionMuted (true);
        phase = Phase::fadingOut;
        phaseStartMs = Time::getMillisecondCounterHiRes();
        startTimer (5);
    }
    // else: the running switch picks up the newest pending preset when it applies.
}

namespace
{
    /** The <Plugin> child with the given index ("index" missing = 0, as in older presets). */
    ValueTree pluginChild (const ValueTree& parent, int index)
    {
        for (const auto& child : parent)
            if (child.hasType ("Plugin") && (int) child.getProperty ("index", 0) == index)
                return child;

        return {};
    }
}

void Rig::applyNow (const ValueTree& preset)
{
    overrideBase.clear();
    levelBeforeScene.reset();
    engine.setPresetLevelDb ((float) preset.getProperty ("level", 0.0f));

    if (preset.hasProperty ("tempo"))
        engine.getTransport().setBpm ((float) preset.getProperty ("tempo"));

    // Chain order (older presets: default order)
    auto order = AudioEngine::defaultChainOrder();

    if (const auto keys = StringArray::fromTokens (preset.getProperty ("order").toString(), ",", ""); ! keys.isEmpty())
    {
        // Presets saved before blocks were added lack them: keep the saved order and put each
        // missing block just before the amp (where new drive pedals belong by default).
        std::vector<int> units;

        for (const auto& key : keys)
            if (const auto unit = unitFromKey (key); unit >= 0 && std::find (units.begin(), units.end(), unit) == units.end())
                units.push_back (unit);

        // OCT sits right after STR on the board it was added for.
        for (const auto unit : AudioEngine::defaultChainOrder())
            if (std::find (units.begin(), units.end(), unit) == units.end())
            {
                const auto str = std::find (units.begin(), units.end(), (int) BlockId::str);
                units.insert (unit == (int) BlockId::oct && str != units.end() ? str + 1
                                                                               : std::find (units.begin(), units.end(), AudioEngine::ampUnit),
                              unit);
            }

        AudioEngine::ChainOrder parsed {};

        if (units.size() == parsed.size())
        {
            std::copy (units.begin(), units.end(), parsed.begin());

            if (AudioEngine::isValidOrder (parsed))
                order = parsed;
        }
    }

    // The old stock chain placed the amp before the time-based effects. Preserve
    // custom orders and active splits, whose endpoints are stored as positions.
    if ((int) preset.getProperty ("version", 0) < 4
        && ! (bool) preset.getChildWithName ("Split").getProperty ("on", false))
    {
        auto oldStockOrder = AudioEngine::defaultChainOrder();
        std::rotate (oldStockOrder.end() - 4, oldStockOrder.end() - 1, oldStockOrder.end());
        if (order == oldStockOrder)
            order = AudioEngine::defaultChainOrder();
    }

    engine.setChainOrder (order);

    // Parallel split (older presets: none)
    {
        AudioEngine::SplitLayout split;
        auto& splitParams = engine.getSplitParameters();
        splitParams.resetToDefaults();

        if (const auto splitTree = preset.getChildWithName ("Split"); splitTree.isValid())
        {
            split.enabled = splitTree.getProperty ("on", false);
            split.start = splitTree.getProperty ("start", 0);
            split.end = splitTree.getProperty ("end", 0);

            for (const auto& key : StringArray::fromTokens (splitTree.getProperty ("laneB").toString(), ",", ""))
                if (const auto unit = unitFromKey (key); unit >= 0)
                    split.laneB |= 1u << unit;

            if (const auto params = splitTree.getChildWithName ("Params"); params.isValid())
                splitParams.fromValueTree (params);
        }

        engine.setSplit (AudioEngine::isValidSplit (split) ? split : AudioEngine::SplitLayout {});
    }

    // Blocks and their VST3s
    for (int i = 0; i < numBlocks; ++i)
    {
        auto& block = engine.getBlock (blockIdFromIndex (i));
        const auto blockTree = preset.getChildWithProperty ("id", block.getInfo().key);

        if (blockTree.isValid())
        {
            StringArray problems;
            block.fromValueTree (blockTree, &problems);

            for (const auto& p : problems)
                status ("WARNING: " + p);
        }

        for (int s = 0; s < ChainBlock::maxPlugins; ++s)
            blockControllers[(size_t) i][(size_t) s]->matchValueTree (pluginChild (blockTree, s), presetVerifyMs);
    }

    // Dual amp (older presets: a single <Plugin slot="Amp"> = Amp A, and keep B as it is)
    auto& amp = engine.getAmp();

    if (const auto ampTree = preset.getChildWithName ("Amp"); ampTree.isValid())
    {
        StringArray problems;
        amp.fromValueTree (ampTree, &problems);

        for (const auto& p : problems)
            status ("WARNING: " + p);

        for (int a = 0; a < AmpSection::numAmps; ++a)
            ampControllers[(size_t) a]->matchValueTree (pluginChild (ampTree, a), presetVerifyMs, reloadAmpOnPresetChange);
    }
    else if (const auto legacy = preset.getChildWithProperty ("slot", "Amp"); legacy.isValid())
    {
        for (int a = 0; a < AmpSection::numAmps; ++a)
            amp.getNam (a).clear();

        ampControllers[0]->matchValueTree (legacy, presetVerifyMs, reloadAmpOnPresetChange);
        amp.setEnabled (! (bool) preset.getProperty ("ampBypassed", false));
    }

    // Scenes
    const auto defaultScenes = createDefaultScenes();
    scenes = defaultScenes;
    const auto sceneList = preset.getChildWithName ("Scenes");
    const auto savedSceneCount = jmin (numScenes, sceneList.getNumChildren());

    for (int i = 0; i < savedSceneCount; ++i)
        scenes[(size_t) i] = Scene::fromValueTree (sceneList.getChild (i), scenes[(size_t) i].name);

    if (savedSceneCount > 0)
        for (int i = jmax (builtInSceneCount, savedSceneCount); i < numScenes; ++i)
        {
            scenes[(size_t) i] = scenes[0];
            scenes[(size_t) i].name = "Scene " + sceneLetter (i);
        }

    std::bitset<numScenes> configuredScenes;
    const auto firstScenes = savedSceneCount == 0 ? defaultSceneCount : jmin (builtInSceneCount, savedSceneCount);
    for (int i = 0; i < firstScenes; ++i)
        configuredScenes.set ((size_t) i);

    // Older saves also contain copies of scene A under names such as "Scene F".
    auto placeholder = scenes[0].toValueTree();
    for (int i = builtInSceneCount; i < savedSceneCount; ++i)
    {
        const auto& defaultScene = defaultScenes[(size_t) i];
        const auto saved = scenes[(size_t) i].toValueTree();
        placeholder.setProperty ("name", defaultScene.name, nullptr);
        configuredScenes[(size_t) i] = ! saved.isEquivalentTo (placeholder)
                                       && ! saved.isEquivalentTo (defaultScene.toValueTree());
    }

    const auto factoryDefault = preset.getProperty ("name").toString().equalsIgnoreCase ("Factory Default");
    if (factoryDefault)
        for (int i = 0; i < defaultSceneCount; ++i)
            configuredScenes.set ((size_t) i);
    performanceLayout = PerformanceLayout::fromValueTree (preset.getChildWithName ("Performance"), configuredScenes, factoryDefault);

    if (sceneList.isValid())
        applyScene ((int) preset.getProperty ("scene", 0));

    for (int i = 0; i < numBlocks; ++i)
        engine.getBlock (blockIdFromIndex (i)).presetRestored();

    presetName = preset.getProperty ("name", "Untitled").toString();
}

bool Rig::allSlotsReady() const
{
    auto ready = true;
    forEachController ([&] (PluginSlotController& c) { ready &= ! c.isBusy(); });
    return ready;
}

void Rig::timerCallback()
{
    const auto elapsed = Time::getMillisecondCounterHiRes() - phaseStartMs;

    if (phase == Phase::fadingOut)
    {
        // Proceed once the output has faded (or straight away if no device is running).
        if (engine.getTransitionLevel() <= 1.0e-4f || elapsed > fadeTimeoutMs)
        {
            const auto preset = pendingPreset;
            pendingPreset = {};
            applyNow (preset);
            phase = Phase::waitingForPlugins;
            phaseStartMs = Time::getMillisecondCounterHiRes();
            changed();
        }

        return;
    }

    if (phase == Phase::waitingForPlugins)
    {
        if (pendingPreset.isValid())
        {
            // Another preset was requested meanwhile: apply it before fading back in.
            const auto preset = pendingPreset;
            pendingPreset = {};
            applyNow (preset);
            phaseStartMs = Time::getMillisecondCounterHiRes();
            return;
        }

        if (allSlotsReady() || elapsed > pluginReadyTimeoutMs)
        {
            if (! allSlotsReady())
                status ("WARNING: a plug-in did not report ready in time; fading in anyway.");

            stopTimer();
            phase = Phase::idle;
            engine.setTransitionMuted (false);

            auto done = std::move (pendingDone);
            auto slotReady = std::move (pendingSlotReady);
            if (done)
                done();
            if (slotReady && ! isSwitchingPreset())
                slotReady();

            changed();
        }
    }
}

//==============================================================================
bool Rig::preservePresetEdits()
{
    if (! modified || currentPreset < 0)
        return true;

    if (isSwitchingPreset())
    {
        status ("ERROR: Wait for the preset to finish loading before leaving its unsaved edits.");
        return false;
    }

    if (presets.saveRecoveryPoint (currentPreset, capturePreset()))
        return true;

    status ("ERROR: Could not write a recovery copy for \"" + presetName + "\". The current preset is still active.");
    return false;
}

void Rig::selectPreset (int bankIndex, int preferredSongSlot, std::function<void()> onReady)
{
    const auto preset = presets.load (bankIndex);

    if (! preset.has_value())
    {
        status (isPositiveAndBelow (bankIndex, presets.size()) ? "Could not read preset " + String (bankIndex + 1)
                                           : "No preset in bank position " + String (bankIndex + 1));
        return;
    }

    const auto backedUp = modified && currentPreset >= 0 ? presetName : String();
    if (! preservePresetEdits())
        return;

    currentPreset = bankIndex;
    if (! isSongMode())
        presetBank = bankIndex / presetsPerBank;
    else if (preferredSongSlot >= 0)
        currentSlot = preferredSongSlot;
    modified = false;
    updateCurrentSlot();
    applyPreset (*preset, [this, backedUp]
    {
        status ("Preset " + String (currentPreset + 1) + ": " + presetName);
        if (backedUp.isNotEmpty())
            status ("Recovery: kept unsaved edits for \"" + backedUp + "\".");
    });
    pendingSlotReady = std::move (onReady);
    changed();
}

void Rig::stepPreset (int delta)
{
    if (! isSongMode())
    {
        if (const auto count = presets.size(); currentSlot >= 0 && count > 0)
            selectPreset ((currentPreset + delta + count) % count);
        else if (getSlotCount() > 0)
            selectSlot (delta > 0 ? 0 : getSlotCount() - 1);
        return;
    }

    const auto count = getSlotCount();

    if (count == 0)
        return;

    const auto start = currentSlot < 0 ? (delta > 0 ? -1 : 0) : currentSlot;
    for (int step = 1; step <= count; ++step)
    {
        const auto position = ((start + delta * step) % count + count) % count;
        if (isSlotAvailable (position))
        {
            selectSlot (position);
            return;
        }
    }
}

//==============================================================================
int Rig::getPresetBankCount() const noexcept
{
    return jmax (1, (presets.size() + presetsPerBank - 1) / presetsPerBank);
}

int Rig::getGroupCount() const noexcept
{
    return isSongMode() ? setlistSongs.size() : getPresetBankCount();
}

StringArray Rig::getGroupNames() const
{
    if (isSongMode())
        return setlistSongs;

    StringArray names;
    for (int i = 0; i < getPresetBankCount(); ++i)
        names.add (String::fromUTF8 ("뱅크 ") + String (i + 1));
    return names;
}

void Rig::selectGroup (int index)
{
    if (! isPositiveAndBelow (index, getGroupCount()) || index == getGroupIndex())
        return;

    if (isSongMode())
    {
        songPosition = index;
        refreshSong();
    }
    else
    {
        presetBank = index;
        updateCurrentSlot();
    }
    changed();
}

void Rig::stepGroup (int delta)
{
    if (const auto count = getGroupCount(); count > 0)
        selectGroup (jlimit (0, count - 1, getGroupIndex() + delta));
}

void Rig::selectMidiProgram (int bank, int program)
{
    if (! isSongMode())
    {
        selectPreset (jmax (0, bank) * 128 + program);
        return;
    }

    if (bank < 0 || bank == songPosition)
    {
        selectSlot (program);
        return;
    }

    if (! isPositiveAndBelow (bank, setlistSongs.size()))
        return;

    const auto entries = songs.load (setlistSongs[bank]);
    const auto preset = presets.indexOfFileName (entries[program]);
    if (preset < 0)
        return;

    selectGroup (bank);
    selectPreset (preset, program);
}

int Rig::getSlotCount() const
{
    return isSongMode() ? songPresets.size() : jlimit (0, presetsPerBank, presets.size() - presetBank * presetsPerBank);
}

String Rig::getSlotName (int position) const
{
    if (! isPositiveAndBelow (position, getSlotCount()))
        return {};
    if (! isSongMode())
        return presets.getName (presetBank * presetsPerBank + position);

    const auto index = presets.indexOfFileName (songPresets[position]);
    return index >= 0 ? presets.getName (index)
                      : "(missing) " + songPresets[position].upToLastOccurrenceOf (PresetStore::fileSuffix, false, true);
}

bool Rig::isSlotAvailable (int position) const
{
    return getSlotPresetIndex (position) >= 0;
}

int Rig::getSlotPresetIndex (int position) const
{
    if (! isPositiveAndBelow (position, getSlotCount()))
        return -1;

    return isSongMode() ? presets.indexOfFileName (songPresets[position]) : presetBank * presetsPerBank + position;
}

void Rig::selectSlot (int position)
{
    const auto index = getSlotPresetIndex (position);
    if (index < 0)
    {
        status ("No available preset in slot " + String (position + 1));
        return;
    }

    selectPreset (index, position); // preserve the requested occurrence of a repeated preset
}

void Rig::recallSlotWhenReady (int position, std::function<void()> onReady)
{
    const auto index = getSlotPresetIndex (position);
    if (index < 0)
        return;

    if (index != currentPreset)
    {
        selectPreset (index, position, std::move (onReady));
        return;
    }

    // A song can reference the same preset in more than one position. Keep its live edits.
    currentSlot = position;
    if (isSwitchingPreset())
        pendingSlotReady = std::move (onReady);
    else if (onReady != nullptr)
        onReady();
    changed();
}

void Rig::updateCurrentSlot()
{
    if (! isSongMode())
    {
        presetBank = jlimit (0, getPresetBankCount() - 1, presetBank);
        const auto offset = currentPreset - presetBank * presetsPerBank;
        currentSlot = isPositiveAndBelow (offset, getSlotCount()) ? offset : -1;
        return;
    }

    const auto fileName = presets.getFileName (currentPreset);

    if (currentPreset < 0)
        currentSlot = -1;
    else if (! isPositiveAndBelow (currentSlot, songPresets.size()) || ! songPresets[currentSlot].equalsIgnoreCase (fileName))
        currentSlot = songPresets.indexOf (fileName, true);
}

void Rig::refreshSong()
{
    songPresets = songs.load (getActiveSong());
    currentSlot = -1;
    updateCurrentSlot();
}

StringArray Rig::loadSetlistSongs (const String& name)
{
    if (const auto listed = setlists.loadSongs (name))
        return *listed;

    const auto legacy = setlists.load (name);
    StringArray listed;
    if (! legacy.isEmpty())
    {
        auto candidate = name;
        for (int i = 2; songs.exists (candidate) && songs.load (candidate) != legacy; ++i)
            candidate = SetlistStore::legalName ("Imported " + String (i) + " - " + name);

        if (! songs.exists (candidate) && ! songs.save (candidate, legacy))
        {
            status ("Could not import the presets from setlist " + name);
            return {};
        }
        listed.add (candidate);
    }
    if (! setlists.saveSongs (name, listed))
        status ("Could not update setlist " + name);
    return listed;
}

bool Rig::setActiveSetlist (const String& name)
{
    if (name.isNotEmpty() && ! setlists.exists (name))
    {
        status ("Setlist \"" + name + "\" not found");
        return false;
    }

    activeSetlist = name;
    allSongs = false;
    setlistSongs = name.isNotEmpty() ? loadSetlistSongs (name) : StringArray();
    songPosition = setlistSongs.isEmpty() ? -1 : 0;
    refreshSong();
    changed();
    return true;
}

void Rig::selectAllSongs()
{
    const auto previous = getActiveSong();
    activeSetlist.clear();
    allSongs = true;
    setlistSongs = songs.getNames();
    songPosition = setlistSongs.isEmpty() ? -1 : jmax (0, setlistSongs.indexOf (previous, true));
    refreshSong();
    changed();
}

bool Rig::createSetlist (const String& name)
{
    const auto legal = SetlistStore::legalName (name);

    if (legal.isEmpty() || setlists.exists (legal))
    {
        status (legal.isEmpty() ? String ("Setlist needs a name") : "Setlist \"" + legal + "\" already exists");
        return false;
    }

    if (! setlists.saveSongs (legal, {}))
    {
        status ("ERROR: could not write setlist in " + setlists.getDirectory().getFullPathName());
        return false;
    }

    return setActiveSetlist (legal);
}

bool Rig::deleteActiveSetlist()
{
    if (activeSetlist.isEmpty() || ! setlists.remove (activeSetlist))
        return false;

    status ("Moved setlist \"" + activeSetlist + "\" to the Recycle Bin");
    return setActiveSetlist ({});
}

bool Rig::saveSetlistSongs (const StringArray& names, int selected)
{
    if (! setlists.saveSongs (activeSetlist, names))
    {
        status ("ERROR: could not write setlist \"" + activeSetlist + "\"");
        return false;
    }

    const auto previous = getActiveSong();
    setlistSongs = names;
    songPosition = names.isEmpty() ? -1 : jlimit (0, names.size() - 1, selected);
    if (getActiveSong() != previous)
        refreshSong();
    changed();
    return true;
}

bool Rig::createSong (const String& name)
{
    const auto legal = SetlistStore::legalName (name);
    if (legal.isEmpty() || songs.exists (legal) || ! songs.save (legal, {}))
    {
        status ("Could not create song \"" + legal + "\". Choose a new name.");
        return false;
    }

    if (activeSetlist.isEmpty())
    {
        selectAllSongs();
        selectGroup (setlistSongs.indexOf (legal));
    }
    else
    {
        auto updated = setlistSongs;
        updated.add (legal);
        if (! saveSetlistSongs (updated, updated.size() - 1))
        {
            changed(); // the new song is still available from the library
            return false;
        }
    }
    return true;
}

void Rig::addSongToSetlist (const String& name)
{
    const auto legal = SetlistStore::legalName (name);
    if (activeSetlist.isEmpty() || ! songs.exists (legal))
        return;

    auto updated = setlistSongs;
    updated.add (legal);
    saveSetlistSongs (updated, songPosition < 0 ? 0 : songPosition);
}

void Rig::removeSongFromSetlist (int position)
{
    if (activeSetlist.isEmpty() || ! isPositiveAndBelow (position, setlistSongs.size()))
        return;

    auto updated = setlistSongs;
    updated.remove (position);
    saveSetlistSongs (updated, songPosition - (position < songPosition ? 1 : 0));
}

namespace
{
int positionAfterMove (int position, int from, int to)
{
    if (position == from) return to;
    if (from < position && position <= to) return position - 1;
    if (to <= position && position < from) return position + 1;
    return position;
}
}

void Rig::moveSongInSetlist (int from, int to)
{
    if (activeSetlist.isEmpty() || ! isPositiveAndBelow (from, setlistSongs.size())
                               || ! isPositiveAndBelow (to, setlistSongs.size()))
        return;

    auto updated = setlistSongs;
    updated.move (from, to);
    saveSetlistSongs (updated, positionAfterMove (songPosition, from, to));
}

bool Rig::saveSongPresets (const StringArray& entries, int selected)
{
    if (! songs.save (getActiveSong(), entries))
    {
        status ("ERROR: could not save presets for " + getActiveSong());
        return false;
    }

    songPresets = entries;
    currentSlot = selected;
    updateCurrentSlot();
    changed();
    return true;
}

void Rig::addCurrentPresetToSong()
{
    if (currentPreset >= 0)
        addPresetToSong (currentPreset);
    else
        status ("Save the preset first, then add it to the song");
}

void Rig::addPresetToSong (int bankIndex)
{
    if (getActiveSong().isEmpty() || ! isPositiveAndBelow (bankIndex, presets.size()))
        return;
    if (songPresets.size() >= presetsPerSong)
    {
        status ("A song can hold up to " + String (presetsPerSong) + " presets");
        return;
    }

    auto updated = songPresets;
    updated.add (presets.getFileName (bankIndex));
    saveSongPresets (updated, currentSlot);
}

void Rig::removePresetFromSong (int position)
{
    if (! isPositiveAndBelow (position, songPresets.size()))
        return;

    auto updated = songPresets;
    updated.remove (position);
    saveSongPresets (updated, currentSlot == position ? -1 : currentSlot - (position < currentSlot ? 1 : 0));
}

void Rig::movePresetInSong (int from, int to)
{
    if (! isPositiveAndBelow (from, songPresets.size()) || ! isPositiveAndBelow (to, songPresets.size()))
        return;

    auto updated = songPresets;
    updated.move (from, to);
    saveSongPresets (updated, positionAfterMove (currentSlot, from, to));
}

void Rig::movePresetInBankOrder (int from, int to)
{
    if (from == to || ! isPositiveAndBelow (from, presets.size()) || ! isPositiveAndBelow (to, presets.size()))
        return;

    if (! presets.move (from, to))
    {
        status ("Could not save the preset bank order");
        return;
    }
    currentPreset = positionAfterMove (currentPreset, from, to);
    updateCurrentSlot();
    changed();
}

bool Rig::saveCurrentPreset()
{
    // currentPreset is already the new one while the sound is still the old one.
    if (isSwitchingPreset())
    {
        status ("Not saved: the preset switch has not finished yet. Save again in a moment.");
        return false;
    }

    if (currentPreset < 0)
        return savePresetAs (presetName) >= 0;

    const auto index = presets.save (capturePreset(), presetName, currentPreset);

    if (index < 0)
    {
        status ("ERROR: could not write preset file in " + presets.getDirectory().getFullPathName());
        return false;
    }

    modified = false;
    status ("Saved preset \"" + presetName + "\"");
    changed();
    return true;
}

bool Rig::restorePresetRecovery (const String& expectedFileName, const File& file)
{
    if (expectedFileName.isEmpty() || expectedFileName != presets.getFileName (currentPreset) || isSwitchingPreset())
    {
        status ("ERROR: Select the preset again before opening its recovery copy.");
        return false;
    }

    auto recovered = presets.loadRecoveryPoint (currentPreset, file);
    if (! recovered)
    {
        status ("ERROR: Could not read the recovery copy for \"" + presetName + "\".");
        return false;
    }
    if (! preservePresetEdits())
        return false;

    recovered->setProperty ("name", presetName, nullptr);
    modified = true;
    applyPreset (*recovered, [this] { status ("Recovery: restored unsaved edits for \"" + presetName + "\"."); });
    changed();
    return true;
}

int Rig::savePresetAs (const String& name)
{
    if (isSwitchingPreset())
    {
        status ("Not saved: the preset switch has not finished yet. Save again in a moment.");
        return -1;
    }

    const auto trimmed = name.trim().isEmpty() ? String ("Untitled") : name.trim();
    const auto previousName = presetName;
    presetName = trimmed;
    const auto index = presets.save (capturePreset(), trimmed);

    if (index < 0)
    {
        presetName = previousName;
        status ("ERROR: could not write preset file in " + presets.getDirectory().getFullPathName());
        return -1;
    }

    currentPreset = index;
    if (! isSongMode())
        presetBank = index / presetsPerBank;
    modified = false;
    updateCurrentSlot();
    status ("Saved new preset \"" + trimmed + "\" in bank position " + String (index + 1));
    changed();
    return index;
}

bool Rig::deleteCurrentPreset (const String& expectedFileName)
{
    if (currentPreset < 0)
        return false;

    if (expectedFileName.isNotEmpty() && presets.getFileName (currentPreset) != expectedFileName)
    {
        status ("Nothing deleted: the preset changed while the dialog was open.");
        return false;
    }

    const auto name = presets.getName (currentPreset);

    if (! presets.remove (currentPreset))
    {
        status ("ERROR: could not remove preset \"" + name + "\"");
        return false;
    }

    // The sound keeps playing; it is just no longer saved anywhere.
    currentPreset = -1;
    modified = true;
    updateCurrentSlot();
    status ("Moved preset \"" + name + "\" to the Recycle Bin");
    changed();
    return true;
}

//==============================================================================
ValueTree Rig::captureSession() const
{
    auto session = capturePreset();
    session.setProperty ("presetFile", presets.getFileName (currentPreset), nullptr);
    session.setProperty ("modified", modified, nullptr);
    session.setProperty ("setlist", activeSetlist, nullptr);
    session.setProperty ("setlistPosition", currentSlot, nullptr);
    session.setProperty ("allSongs", allSongs, nullptr);
    session.setProperty ("song", getActiveSong(), nullptr);
    session.setProperty ("songPosition", songPosition, nullptr);
    session.setProperty ("presetBank", presetBank, nullptr);
    return session;
}

void Rig::restoreSession (const ValueTree& session)
{
    const auto fileName = session.getProperty ("presetFile").toString();
    currentPreset = fileName.isNotEmpty() ? presets.indexOfFileName (fileName) : -1;
    modified = session.getProperty ("modified", false) || (fileName.isNotEmpty() && currentPreset < 0);

    const auto setlist = session.getProperty ("setlist").toString();
    activeSetlist = setlists.exists (setlist) ? setlist : String();
    allSongs = activeSetlist.isEmpty() && (bool) session.getProperty ("allSongs", false);
    setlistSongs = allSongs ? songs.getNames()
                   : activeSetlist.isNotEmpty() ? loadSetlistSongs (activeSetlist) : StringArray();
    presetBank = session.getProperty ("presetBank", jmax (0, currentPreset) / presetsPerBank);
    songPosition = -1;
    if (! setlistSongs.isEmpty())
    {
        const auto song = session.getProperty ("song").toString();
        const int index = session.getProperty ("songPosition", 0);
        songPosition = isPositiveAndBelow (index, setlistSongs.size()) && setlistSongs[index] == song
                     ? index : jmax (0, setlistSongs.indexOf (song, true));
    }
    songPresets = songs.load (getActiveSong());
    currentSlot = session.getProperty ("setlistPosition", -1);
    updateCurrentSlot();
    applyPreset (session);
    changed();
}

ValueTree Rig::presetFromLegacyChain (const ValueTree& chain)
{
    ValueTree preset ("Preset");
    preset.setProperty ("name", "Default", nullptr);
    preset.setProperty ("version", 1, nullptr);
    preset.setProperty ("ampBypassed", chain.getProperty ("ampBypassed", false), nullptr);

    for (const auto& child : chain)
        preset.appendChild (child.createCopy(), nullptr);

    // No "Scenes" child: block ON/OFF stays exactly as saved; scenes start from defaults
    // but are not applied until the player picks one.
    return preset;
}

} // namespace eg
