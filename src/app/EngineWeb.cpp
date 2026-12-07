#include "MainComponent.h"
#include "PluginParameters.h"
#include "core/DelayPresets.h"
#include "core/ReverbPresets.h"
#include "core/NeoulSpatial.h"
#include "Version.h"
#include <BinaryData.h>

// The public release (build/neoul-public) has no classic screen, none of the author's own plug-in art and, in its
// first version (user, 2026-12-05), no 마디 practice room.
#ifndef EG_PUBLIC_EDITION
 #define EG_PUBLIC_EDITION 0
#endif

namespace eg
{
using namespace juce;

namespace
{
class EngineBrowser final : public WebBrowserComponent
{
public:
    EngineBrowser (const Options& options, Colour groundColour)
        : WebBrowserComponent (options), ground (groundColour) {}

    // Until WebView2 has drawn the page, the window shows the page's own ground (light or dark, as the player last
    // saw it) with the wordmark, instead of JUCE's white fallback.
    void paint (Graphics& g) override
    {
        g.fillAll (ground);
        g.setColour (ground.contrasting (0.35f));
        g.setFont (FontOptions (28.0f, Font::bold));
        g.drawText ("neoul", getLocalBounds(), Justification::centred);
    }

    bool pageAboutToLoad (const String& url) override
    {
        return url == "about:blank" || url == getResourceProviderRoot();
    }

    void newWindowAttemptingToLoad (const String&) override {}

private:
    Colour ground;
};

var object (std::initializer_list<std::pair<Identifier, var>> entries)
{
    auto obj = std::make_unique<DynamicObject>();
    for (const auto& [key, value] : entries)
        obj->setProperty (key, value);
    return var (obj.release());
}

var parameter (const ParameterSpec& spec, float value)
{
    return object ({ { "id", spec.id }, { "name", spec.name }, { "min", spec.minValue },
                     { "max", spec.maxValue }, { "initial", spec.defaultValue },
                     { "unit", spec.unit }, { "choices", var (spec.choices) },
                     { "centre", spec.skewCentre }, { "value", value } });
}

Array<var> parameters (const BlockParameters& params)
{
    Array<var> result;
    for (int i = 0; i < params.size(); ++i)
        result.add (parameter (params.spec (i), params.get (i)));
    return result;
}

String pluginName (const HostedPluginSlot& slot)
{
    if (const auto* plugin = slot.getPlugin())
        return plugin->getName();
    return {};
}

String cssTint (Colour tint)
{
    return tint.isTransparent() ? String() : "#" + tint.toDisplayString (false);
}

}

void MainComponent::showEngineWeb()
{
    if (engineWeb == nullptr)
    {
        // The HTML screen's ground in the theme it last reported (Windows' own mode before it has reported one).
        const auto dark = settings().containsKey ("uiDark") ? settings().getBoolValue ("uiDark")
                                                            : Desktop::getInstance().isDarkModeActive();
        const auto ground = dark ? Colour (0xff1b1d21) : Colour (0xfff1eee7);
        auto profile = settings().getFile().getSiblingFile ("EngineWebView");
        auto options = WebBrowserComponent::Options()
            .withBackend (WebBrowserComponent::Options::Backend::webview2)
            .withWinWebView2Options (WebBrowserComponent::Options::WinWebView2()
                .withUserDataFolder (profile).withBackgroundColour (ground).withStatusBarDisabled())
            .withKeepPageLoadedWhenBrowserIsHidden()
            .withNativeIntegrationEnabled()
            .withResourceProvider ([] (const String& path) -> std::optional<WebBrowserComponent::Resource>
            {
                if (path == "/skins/pedal-faces.png")
                {
                    const auto* data = reinterpret_cast<const std::byte*> (BinaryData::pedalfaces_png);
                    return WebBrowserComponent::Resource { { data, data + BinaryData::pedalfaces_pngSize }, "image/png" };
                }
                if (path == "/branding/neoul-icon.png")
                {
                    const auto* data = reinterpret_cast<const std::byte*> (BinaryData::neoulicon_png);
                    return WebBrowserComponent::Resource { { data, data + BinaryData::neoulicon_pngSize }, "image/png" };
                }
                if (path == "/branding/neoul-wordmark.png")
                {
                    const auto* data = reinterpret_cast<const std::byte*> (BinaryData::neoulwordmark_png);
                    return WebBrowserComponent::Resource { { data, data + BinaryData::neoulwordmark_pngSize }, "image/png" };
                }
                if (path != "/" && path != "/engine.html")
                {
                    // Pedal skins: BinaryData keeps only the letters and digits of a file name, so
                    // "/skins/gate-b.webp" is gateb_webp.
                    if (path.startsWith ("/skins/") && path.endsWith (".webp"))
                    {
                        const auto stem = path.fromLastOccurrenceOf ("/", false, false).upToLastOccurrenceOf (".", false, false)
                                              .retainCharacters ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789");
                        int size = 0;
                        const auto* data = reinterpret_cast<const std::byte*> (
                            BinaryData::getNamedResource ((stem + "_webp").toRawUTF8(), size));
                        if (data != nullptr) return WebBrowserComponent::Resource { { data, data + size }, "image/webp" };
                    }
                    return {};
                }
                const auto* data = reinterpret_cast<const std::byte*> (BinaryData::engine_html);
                return WebBrowserComponent::Resource { { data, data + BinaryData::engine_htmlSize },
                                                        "text/html; charset=utf-8" };
            })
            .withEventListener ("egEngineReady", [this] (const var&)
            {
                engineWebReady = true;
                lastEngineWebState.clear();
                publishEngineWeb();
                Logger::writeToLog ("[EngineWeb] HTML interface connected");
            })
            .withEventListener ("egEngineAction", [this] (const var& event)
            {
                if (isEngineWebVisible() && engineWebReady)
                    handleEngineWebAction (event);
            });

        engineWeb = std::make_unique<EngineBrowser> (options, ground);
        addChildComponent (*engineWeb);
        engineWeb->goToURL (WebBrowserComponent::getResourceProviderRoot());
    }

    presetEditorOpen = false;
    settings().setValue ("screen", "html");
    engineWeb->setBounds (getLocalBounds());
    engineWeb->setVisible (true);
    engineWeb->toFront (true);
    rig.setStageViewActive (false);
    lastEngineWebState.clear();
    publishEngineWeb();
    if (engineWebReady)
        engineWeb->emitEventIfBrowserIsVisible ("egEngineShowBanks", {});
}

void MainComponent::publishEngineWeb()
{
    if (! isEngineWebVisible() || ! engineWebReady)
        return;

    auto& engine = rig.getEngine();
    auto& amp = engine.getAmp();
    auto& metronome = engine.getMetronome();
    auto& looper = engine.getLooper();
    const auto split = rig.getSplit();

    Array<var> units, scenes, sceneColours, presets, slots, channels, knownPlugins;
    const auto order = rig.getChainOrder();
    for (int position = 0; position < AudioEngine::numUnits; ++position)
    {
        const auto unit = order[(size_t) position];
        const auto lane = ! split.contains (position) ? "" : split.isLaneB (unit) ? "B" : "A";
        if (unit == AudioEngine::ampUnit)
        {
            Array<var> amps;
            for (int i = 0; i < AmpSection::numAmps; ++i)
            {
                const auto& nam = amp.getNam (i);
                const auto plugin = pluginName (amp.getSlot (i));
                const auto tint = nam.isLoaded() ? modelTint (nam.getFile().getFullPathName(), true)
                                  : plugin.isNotEmpty() ? modelTint (plugin, false) : Colour();
                amps.add (object ({ { "on", amp.isAmpOn (i) }, { "cabOn", amp.isCabOn (i) },
                                    { "cab", amp.getCabinet (i).getName() }, { "nam", nam.getName() },
                                    { "plugin", plugin }, { "tint", cssTint (tint) } }));
            }
            units.add (object ({ { "id", unit }, { "kind", "amp" }, { "name", "Dual Amp" }, { "lane", lane },
                                { "on", amp.isEnabled() }, { "parameters", parameters (amp.getParameters()) },
                                { "amps", amps } }));
            continue;
        }

        const auto id = blockIdFromIndex (unit);
        auto& block = engine.getBlock (id);
        const auto& card = *blockComponents[(size_t) unit];
        Array<var> controls, plugins, models;
        StringArray primary, switches;
        for (int i = 0; i < ChainBlock::maxPlugins; ++i)
            plugins.add (pluginName (block.getPluginSlot (i)));

        if (block.getSource() == ChainBlock::Source::external)
        {
            const auto& knobs = block.getPluginKnobs();
            for (const auto& knob : knobs)
                if (const auto* param = card.parameterFor (knob))
                    controls.add (parameter ({ PluginParameters::knobKey (knob.slot, knob.paramId), knob.label,
                                               0, 1, param->getDefaultValue(), "" }, param->getValue()));
        }
        else if (block.getSource() == ChainBlock::Source::nam)
        {
            if (block.getNam().hasDriveControls())
            {
                const auto& names = block.getNam().getControlNames();
                controls.add (parameter ({ "namGain", names[0].isNotEmpty() ? names[0] : String ("Gain"), 0, 10, 5, "" },
                                         block.getNam().getDriveGain()));
                if (names.size() != 1)
                    controls.add (parameter ({ "namTone", names[1].isNotEmpty() ? names[1] : String ("Tone"), 0, 10, 5, "" },
                                             block.getNam().getDriveTone()));
            }
            controls.add (parameter ({ "namTrim", "NAM Level", ChainBlock::minNamTrimDb, ChainBlock::maxNamTrimDb,
                                        0, "dB" }, block.getNam().getTrimDb()));
        }
        else
        {
            const auto& p = block.getParameters();
            const auto selector = p.indexOf ("engineModel");
            for (int i = 0; i < p.size(); ++i)
                if (selector < 0 || i > selector)   // only neoul's own pedal's controls, never the retired switch
                    controls.add (parameter (p.spec (i), p.get (i)));
            for (const auto& knob : card.knobs)
                if (knob.onCard)
                    primary.add (block.getParameters().spec (knob.paramIndex).id);
            if (usesSpatialPedal (p))
            {
                primary.clear();
                for (int i = selector + 1; i <= selector + 4; ++i) primary.add (p.spec (i).id);
            }
            for (const auto& section : card.sections)
                switches.add (block.getParameters().spec (section.paramIndex).id);
            if (card.orderParam >= 0)
                switches.add (block.getParameters().spec (card.orderParam).id);
        }

        // The prepared sounds belonged to the retired delay and reverb, so the slots offer none now.

        const auto appearance = card.getAppearance();
        const String spatial = block.getSource() == ChainBlock::Source::builtIn && usesSpatialPedal (block.getParameters())
                             ? spatialPedal (id) : "";
        units.add (object ({ { "id", unit }, { "kind", block.getInfo().key }, { "name", block.getInfo().name },
                            { "spatial", spatial },
                            { "model", block.getInfo().modelOf }, { "lane", lane }, { "on", block.isEnabled() },
                            { "source", (int) block.getSource() }, { "nam", block.getNam().getName() },
                            { "trails", block.hasTrails() }, { "authentic", block.isMarkedAuthentic() },
                            { "parameters", controls }, { "primary", var (primary) },
                            { "switches", var (switches) }, { "plugins", plugins },
                            { "models", models }, { "appearance", appearance.label }, { "tint", cssTint (appearance.tint) } }));
    }

    const auto& performance = rig.getPerformanceLayout();
    for (int i = 0; i < numScenes; ++i)
    {
        scenes.add (rig.getScene (i).name);
        sceneColours.add (cssTint (Theme::sceneAccent (i)));
    }
    // The scene row of the one-screen view is the player's pad layout, so it is sent on every screen.
    Array<var> performanceSlots, performanceChoices;
    for (const auto action : performance.getSlots())
        performanceSlots.add (object ({ { "id", action.toId() }, { "name", rig.getPerformanceActionName (action) },
                                       { "on", rig.isPerformanceActionOn (action) } }));
    for (const auto action : PerformanceLayout::availableActions (performance.getMode()))
        performanceChoices.add (object ({ { "id", action.toId() }, { "name", rig.getPerformanceActionName (action) } }));
    for (int i = 0; i < rig.getPresets().size(); ++i)
        presets.add (rig.getPresets().getName (i));
    for (int i = 0; i < rig.getSlotCount(); ++i)
        slots.add (object ({ { "name", rig.getSlotName (i) }, { "available", rig.isSlotAvailable (i) } }));
    for (int i = 0; i < inputChannelBox.getNumItems(); ++i)
        channels.add (inputChannelBox.getItemText (i));
    for (const auto& plugin : rig.getLibrary().getKnownPlugins().getTypes())
        knownPlugins.add (object ({ { "name", plugin.name }, { "id", plugin.createIdentifierString() } }));
    // Plug-ins the player has given a look of their own in the settings file ("pluginLooks", one per line:
    // "<plug-in name>=<skin>:<label>[:light]", the skin being a packed /skins/<skin>-b|p.webp). Others share one skin.
    Array<var> pluginLooks;
    for (const auto& line : StringArray::fromLines (settings().getValue ("pluginLooks")))
    {
        const auto plugin = line.upToFirstOccurrenceOf ("=", false, false).trim();
        const auto look = StringArray::fromTokens (line.fromFirstOccurrenceOf ("=", false, false), ":", "");
        if (plugin.isNotEmpty() && look.size() >= 2)
            pluginLooks.add (object ({ { "plugin", plugin }, { "skin", look[0].trim() }, { "label", look[1].trim() },
                                       { "light", look[2].trim() == "light" } }));
    }
    // Keys for the settings window: the fixed ones with what they do, then the player's own by command id and preset.
    Array<var> keySystem;
    for (const auto& k : KeyBindings::systemKeys())
        keySystem.add (object ({ { "key", k.key.getTextDescription() }, { "label", k.label } }));
    auto keyCommands = std::make_unique<DynamicObject>(), keyPresets = std::make_unique<DynamicObject>();
    for (const auto& command : Command::allBindable())
        if (const auto k = keyBindings.getKey (command); k.isValid() && ! KeyBindings::isSystemCommand (command))
            keyCommands->setProperty (command.toId(), k.getTextDescription());
    for (int i = 0; i < rig.getPresets().size(); ++i)
        if (const auto k = keyBindings.getPresetKey (rig.getPresets().getName (i)); k.isValid())
            keyPresets->setProperty (rig.getPresets().getName (i), k.getTextDescription());

    const auto state = object ({
        { "units", units }, { "scenes", scenes }, { "sceneColours", sceneColours },
        { "scene", rig.getCurrentScene() },
        { "presets", presets }, { "preset", rig.getPresetName() }, { "presetIndex", rig.getCurrentPresetIndex() },
        { "modified", rig.isModified() }, { "switching", rig.isSwitchingPreset() },
        { "presetRecovery", rig.getPresets().hasRecoveryPoints (rig.getCurrentPresetIndex()) },
        { "slots", slots }, { "slot", rig.getCurrentSlot() }, { "setlist", rig.getActiveSetlist() },
        { "setlists", var (rig.getSetlists().getNames()) }, { "stage", rig.isStageViewActive() },
        { "performanceMode", (int) performance.getMode() }, { "performanceSlots", performanceSlots },
        { "performanceChoices", performanceChoices }, { "performanceLimit", PerformanceLayout::maxSlots },
        { "songMode", rig.isSongMode() }, { "allSongs", rig.isAllSongs() },
        { "groups", var (rig.getGroupNames()) }, { "group", rig.getGroupIndex() },
        { "songLibrary", var (rig.getSongNames()) }, { "songLimit", Rig::presetsPerSong },
        { "split", split.enabled }, { "splitParameters", parameters (engine.getSplitParameters()) },
        { "bpm", rig.getTempo() }, { "metronome", metronome.isEnabled() }, { "beats", metronome.getBeatsPerBar() },
        { "clickLevel", metronome.getLevelDb() }, { "loopLevel", looper.getLevelDb() },
        { "tuner", rig.isTunerActive() }, { "muted", engine.isMuted() },
        { "inputGain", engine.getInputGainDb() }, { "master", engine.getOutputGainDb() },
        { "level", rig.getPresetLevelDb() }, { "channels", channels },
        { "channel", inputChannelBox.getSelectedItemIndex() },
        { "recording", engine.getInputRecorder().isRecording() && ! engine.isBoardMonitoring() },
        { "boardRecording", engine.isBoardMonitoring() }, { "boardInputs", engine.getBoardInputs() },
        { "reloadAmp", rig.getReloadAmpOnPresetChange() }, { "device", deviceStatus.getText() },
        { "status", messageLabel.getText() }, { "knownPlugins", knownPlugins }, { "pluginLooks", pluginLooks },
        { "edition", EG_PUBLIC_EDITION ? "public" : "personal" }, { "version", NEOUL_VERSION }, { "sourceUrl", NEOUL_SOURCE_URL },
        { "keySystem", keySystem }, { "keyCommands", var (keyCommands.release()) }, { "keyPresets", var (keyPresets.release()) },
#if EG_WITH_TRAINER
        { "trainer", ! EG_PUBLIC_EDITION },
#endif
    });

    auto json = JSON::toString (state, true);
    if (json != lastEngineWebState)
    {
        lastEngineWebState = std::move (json);
        engineWeb->emitEventIfBrowserIsVisible ("egEngineState", state);
    }
}

void MainComponent::publishEngineWebMeters()
{
    if (! isEngineWebVisible() || ! engineWebReady)
        return;

    auto& engine = rig.getEngine();
    auto& loop = engine.getLooper();
    const auto frequency = rig.isTunerActive() ? engineWebPitch : 0.0f;
    const auto pitch = frequency > 0 ? PitchDetector::noteFor (frequency) : PitchDetector::Note {};
    engineWeb->emitEventIfBrowserIsVisible ("egEngineMeters", object ({
        { "input", inputMeter.getLevel() }, { "left", outputMeterL.getLevel() }, { "right", outputMeterR.getLevel() },
        { "loopState", Looper::describe (loop.getState()) }, { "loopPosition", loop.getPositionSeconds() },
        { "loopLength", loop.getLengthSeconds() }, { "beat", engine.getMetronome().getCurrentBeat() },
        { "frequency", frequency }, { "note", pitch.name }, { "cents", pitch.cents },
        { "recordTime", engine.getInputRecorder().getSeconds() }
    }));
}

void MainComponent::handleEngineWebAction (const var& event)
{
    if (! event.isObject())
        return;

    const auto type = event["type"].toString();
    const auto key = event["key"].toString();
    const auto name = event["name"].toString().trim().substring (0, 128);
    const auto numeric = event["value"];
    const auto number = numeric.isInt() || numeric.isDouble() ? (float) numeric : 0.0f;
    if (! std::isfinite (number))
        return;

    const auto indexOf = [&] (const Identifier& property, int size)
    {
        const auto v = event[property];
        const int i = (int) v;
        return (v.isInt() || v.isDouble()) && (double) i == (double) v && isPositiveAndBelow (i, size) ? i : -1;
    };

    auto& engine = rig.getEngine();
    const auto position = indexOf ("position", AudioEngine::numUnits);
    const auto unit = indexOf ("unit", AudioEngine::numUnits);
    auto* card = isPositiveAndBelow (unit, numBlocks) ? blockComponents[(size_t) unit].get() : nullptr;
    auto* block = card != nullptr ? &engine.getBlock (blockIdFromIndex (unit)) : nullptr;

    if (type == "openSource")
    {
        URL (NEOUL_SOURCE_URL).launchInDefaultBrowser();
        return;
    }
    if (type == "classic" && ! EG_PUBLIC_EDITION)
    {
        settings().setValue ("screen", "classic");   // the next start opens the classic screen too
        engineWeb->setVisible (false);
        showSetlistPresets();
        return;
    }
    if (type == "command")
    {
        const auto command = Command::fromId (key);
        if (command.type != Command::Type::selectScene || isPositiveAndBelow (command.index, numScenes))
            rig.execute (command);
    }

    const auto pressedKey = [&]
    {
        auto code = indexOf ("index", 0x110000);
        const auto webKey = event["webKey"].toString();
        if (webKey == "ArrowLeft") code = KeyPress::leftKey;
        if (webKey == "ArrowRight") code = KeyPress::rightKey;
        if (webKey == "ArrowUp") code = KeyPress::upKey;
        if (webKey == "ArrowDown") code = KeyPress::downKey;
        if (webKey == "Home") code = KeyPress::homeKey;
        if (webKey == "End") code = KeyPress::endKey;
        if (webKey == "PageUp") code = KeyPress::pageUpKey;
        if (webKey == "PageDown") code = KeyPress::pageDownKey;
        if (webKey == "Enter") code = KeyPress::returnKey;
        if (webKey == "Delete") code = KeyPress::deleteKey;
        if (webKey == "Backspace") code = KeyPress::backspaceKey;
        if (webKey == "Insert") code = KeyPress::insertKey;
        if (webKey.startsWithChar ('F'))
        {
            const auto function = webKey.substring (1).getIntValue();
            if (isPositiveAndBelow (function - 1, 12))
                code = KeyPress::F1Key + function - 1;
        }
        if (webKey == "Escape") code = KeyPress::escapeKey;
        if (webKey == "Tab") code = KeyPress::tabKey;
        if (webKey == " ") code = ' ';
        if (event["numpad"] == var (true) && code >= '0' && code <= '9')
            code = KeyPress::numberPad0 + code - '0';
        return code > 0 ? KeyPress (code, ModifierKeys ((int) event["mods"] & 7), 0) : KeyPress();
    };

    if (type == "key")
    {
        // Fixed system keys first, then the player's keys for pedals and amps, then their preset keys.
        if (const auto press = pressedKey(); ! press.isValid()) {}
        else if (const auto* system = KeyBindings::findSystem (press)) runSystemKey (*system);
        else if (const auto command = keyBindings.find (press))
        {
            // The HTML window is one screen: a key bound to the old performance screen does nothing here.
            if (command->type != Command::Type::toggleStageView)
                rig.execute (*command);
        }
        else if (const auto presetName = keyBindings.findPreset (press); presetName.isNotEmpty())
        {
            for (int i = 0; i < rig.getPresets().size(); ++i)
                if (rig.getPresets().getName (i) == presetName)
                {
                    rig.selectPreset (i);
                    break;
                }
        }
    }
    else if (type == "bindKey" || type == "clearKey")
    {
        const auto command = Command::fromId (key);
        if (type == "clearKey")
        {
            if (command.type != Command::Type::none) keyBindings.clear (command);
            else keyBindings.clearPreset (name);
        }
        else if (command.type != Command::Type::none) keyBindings.move (command, pressedKey());
        else keyBindings.movePreset (name, pressedKey());
        saveSession();
    }
    else if (type == "resetKeys")
    {
        keyBindings.resetToDefaults();
        saveSession();
    }
    else if (type == "reconnectAudio") reconnectAudio();
    else if (type == "theme") settings().setValue ("uiDark", (bool) event["dark"]);
    else if (type == "dropCapture" || type == "dropIr" || type == "dropPlugin")
    {
        // A file dropped on a block from the desktop. The page cannot see file paths, so a capture or an IR arrives
        // as its contents and is kept in neoul's own folder; a plug-in is found by name among the scanned ones.
        const auto lane = indexOf ("lane", AmpSection::numAmps);
        const auto onAmp = unit == AudioEngine::ampUnit && lane >= 0;
        const auto dropped = event["name"].toString();
        const auto stem = File::createLegalFileName (dropped.upToLastOccurrenceOf (".", false, false).substring (0, 80));
        if (type == "dropPlugin")
        {
            auto found = false;
            for (const auto& plugin : rig.getLibrary().getKnownPlugins().getTypes())
                if (! plugin.isInstrument && (plugin.name.equalsIgnoreCase (stem)
                                              || File (plugin.fileOrIdentifier).getFileNameWithoutExtension().equalsIgnoreCase (stem)))
                {
                    if (onAmp)
                    {
                        rig.ampPluginChosen (lane);
                        rig.getAmpController (lane).load (plugin);
                    }
                    else if (card != nullptr)
                        card->loadPedalPlugin (plugin, 0);
                    found = true;
                    break;
                }
            if (! found)
                setStatus ("ERROR: " + stem + String::fromUTF8 (" 플러그인을 찾지 못했습니다. 설정 > 앰프 · 플러그인에서 스캔하세요."));
        }
        else if (stem.isNotEmpty() && (onAmp || (card != nullptr && type == "dropCapture")))
        {
            const auto folder = settings().getFile().getSiblingFile (type == "dropIr" ? "Cabinets" : "Captures");
            folder.createDirectory();
            const auto extension = type == "dropIr" ? dropped.fromLastOccurrenceOf (".", true, false).toLowerCase() : String (".nam");
            MemoryBlock content;
            if (type == "dropIr")
            {
                MemoryOutputStream decoded (content, false);   // the page sends standard base64
                Base64::convertFromBase64 (decoded, event["data"].toString());
            }
            else content.append (event["text"].toString().toRawUTF8(), event["text"].toString().getNumBytesAsUTF8());
            auto file = folder.getChildFile (stem + extension);
            if (MemoryBlock existing; file.existsAsFile() && ! (file.loadFileAsData (existing) && existing == content))
                file = file.getNonexistentSibling (false);
            if (content.getSize() > 0 && (file.existsAsFile() || file.replaceWithData (content.getData(), content.getSize())))
            {
                if (type == "dropIr") rig.loadCabinet (lane, file);
                else if (onAmp) rig.loadAmpModel (lane, file);
                else card->loadPedalCapture (file);
            }
            else
                setStatus ("ERROR: " + dropped + String::fromUTF8 (" 파일을 저장하지 못했습니다."));
        }
    }
    else if (type == "stage") rig.setStageViewActive ((bool) event["on"]);
    else if (type == "performanceMode")
    {
        if (const auto i = indexOf ("index", PerformanceLayout::numModes); i >= 0)
            rig.setPerformanceMode ((PerformanceLayout::Mode) i);
    }
    else if (type == "performanceResize")
    {
        if (const auto i = indexOf ("index", PerformanceLayout::maxSlots + 1); i > 0)
            rig.setPerformanceSlotCount (i);
    }
    else if (type == "performanceAssign" || type == "performanceSlot")
    {
        if (const auto i = indexOf ("index", (int) rig.getPerformanceLayout().getSlots().size()); i >= 0)
        {
            if (type == "performanceSlot") rig.performSlot (i);
            else if (const auto command = Command::fromId (key); key.isEmpty() || command.type != Command::Type::none)
                rig.assignPerformanceSlot (i, command);
        }
    }
    else if (type == "tuner")
    {
        engineWebPitch = 0;
        rig.setTunerActive ((bool) event["on"]);
    }
    else if (type == "slot")
    {
        if (const auto i = indexOf ("index", rig.getSlotCount()); i >= 0)
            rig.selectSlot (i);
    }
    else if (type == "enterPreset")
    {
        if (const auto i = indexOf ("index", rig.getSlotCount()); i >= 0)
            rig.recallSlotWhenReady (i, [this] { if (isEngineWebVisible()) rig.setStageViewActive (true); });
    }
    else if (type == "editPreset" || type == "editCurrentPreset" || type == "editPerformanceScene")
    {
        auto openEditor = [this]
        {
            if (! isEngineWebVisible())
                return;

            rig.setStageViewActive (false);
            publishEngineWeb();
            engineWeb->emitEventIfBrowserIsVisible ("egEngineEditPreset", {});
        };
        if (type == "editCurrentPreset")
        {
            if (rig.getCurrentPresetIndex() >= 0 && ! rig.isSwitchingPreset())
                openEditor();
        }
        else if (type == "editPerformanceScene")
        {
            if (const auto i = indexOf ("index", (int) rig.getPerformanceLayout().getSlots().size());
                i >= 0 && rig.selectPerformanceScene (i))
                openEditor();
        }
        else if (const auto i = indexOf ("index", rig.getSlotCount()); i >= 0)
            rig.recallSlotWhenReady (i, std::move (openEditor));
        else if (rig.getPresets().size() == 0 && ! rig.isSwitchingPreset())
            openEditor();
    }
    else if (type == "preset")
    {
        if (const auto i = indexOf ("index", rig.getPresets().size()); i >= 0)
            rig.selectPreset (i);
    }
    else if (type == "setlist")
    {
        if (key == "all") rig.selectAllSongs();
        else rig.setActiveSetlist (event["name"].toString());
    }
    else if (type == "group")
    {
        if (const auto i = indexOf ("index", rig.getGroupCount()); i >= 0)
            rig.selectGroup (i);
    }
    else if (type == "newSong" && name.isNotEmpty()) rig.createSong (name);
    else if (type == "addSong") rig.addSongToSetlist (event["name"].toString());
    else if (type == "removeSong")
    {
        if (const auto i = indexOf ("index", rig.getGroupCount()); i >= 0)
            rig.removeSongFromSetlist (i);
    }
    else if (type == "moveSong" || type == "movePreset")
    {
        const auto count = type == "moveSong" ? rig.getGroupCount() : rig.getPresets().size();
        const auto from = indexOf ("index", count);
        const auto to = indexOf ("to", count);
        if (from >= 0 && to >= 0)
        {
            if (type == "moveSong") rig.moveSongInSetlist (from, to);
            else rig.movePresetInBankOrder (from, to);
        }
    }
    else if (type == "addSlot")
    {
        if (const auto i = indexOf ("index", rig.getPresets().size()); i >= 0)
            rig.addPresetToSong (i);
    }
    else if (type == "removeSlot")
    {
        if (const auto i = indexOf ("index", rig.getSlotCount()); i >= 0)
            rig.removePresetFromSong (i);
    }
    else if (type == "moveSlot")
    {
        const auto from = indexOf ("index", rig.getSlotCount());
        const auto to = indexOf ("to", rig.getSlotCount());
        if (from >= 0 && to >= 0)
            rig.movePresetInSong (from, to);
    }
    else if (type == "newSetlist" && name.isNotEmpty())
    {
        if (! rig.createSetlist (name))
            setStatus ("Could not create setlist: " + name);
    }
    else if (type == "renameScene" && name.isNotEmpty())
    {
        if (const auto i = indexOf ("index", numScenes); i >= 0)
            rig.renameScene (i, name);
    }
    else if (type == "save") saveButton.onClick();
    else if (type == "recoverPreset" && engineWeb != nullptr)
        makePresetRecoveryMenu().showMenuAsync (PopupMenu::Options().withTargetComponent (engineWeb.get()));
    else if (type == "saveAs" && name.isNotEmpty()) rig.savePresetAs (name);
    else if (type == "deletePreset") deletePreset();
    else if (type == "deleteSetlist" && rig.getActiveSetlist() == event["name"].toString()) rig.deleteActiveSetlist();
    else if (type == "audio") showAudioSettings();
    else if (type == "scan") showPluginScanner();
    else if (type == "keys") showShortcuts();
    else if (type == "capture") showCapture();
    else if (type == "record") toggleInputRecording();
    else if (type == "recordBoard") toggleInputRecording (true);
    else if (type == "boardInputs")
    {
        engine.setBoardInputs (event["value"].toString().getIntValue());   // the select sends its value as text
        settings().setValue ("boardInputs", engine.getBoardInputs());
    }
    else if (type == "openRecordings")
    {
        const auto folder = settings().getFile().getSiblingFile ("Recordings");
        folder.createDirectory();
        folder.startAsProcess();
    }
#if EG_WITH_TRAINER
    else if (type == "trainer" && ! EG_PUBLIC_EDITION) showTrainer();
#endif
    else if (type == "panic") panic();
    else if (type == "storeAmp") storeAmpState();
    else if (type == "recallAmp") recallAmpState();
    else if (type == "reloadAmp")
    {
        rig.setReloadAmpOnPresetChange ((bool) event["on"]);
        markDirty();
    }
    else if (type == "pedalPicker" && card != nullptr)
        card->showPedalPicker (engineWeb.get());
    else if (type == "advanced")
    {
        if (card != nullptr) card->showMenu (engineWeb.get());
        if (unit == AudioEngine::ampUnit) ampComponent->showMenu (engineWeb.get());
    }
    else if (type == "choosePlugin")
    {
        const auto slot = indexOf ("index", unit == AudioEngine::ampUnit ? AmpSection::numAmps : ChainBlock::maxPlugins);
        if (slot >= 0 && (card != nullptr || unit == AudioEngine::ampUnit))
        {
            const auto plugins = rig.getLibrary().getKnownPlugins().getTypes();
            for (const auto& plugin : plugins)
                if (plugin.createIdentifierString() == key)
                {
                    if (card != nullptr)
                    {
                        card->loadPedalPlugin (plugin, slot);
                    }
                    else
                    {
                        rig.ampPluginChosen (slot);
                        rig.getAmpController (slot).load (plugin);
                    }
                    break;
                }
        }
    }
    else if (type == "sourceFile")
    {
        const auto i = indexOf ("index", unit == AudioEngine::ampUnit ? AmpSection::numAmps : ChainBlock::maxPlugins);
        if (unit == AudioEngine::ampUnit && i >= 0)
        {
            if (key == "loadNam") ampComponent->chooseAmpNam (i);
            if (key == "loadCab") ampComponent->chooseCabinetIr (i);
            if (key == "loadVst") ampComponent->chooseAmpVst3 (i);
            if (key == "removeNam") rig.clearAmpModel (i);
            if (key == "removeCab") rig.clearCabinet (i);
            if (key == "removeVst") rig.getAmpController (i).unload();
        }
        else if (card != nullptr)
        {
            if (key == "loadNam") card->chooseNamFile();
            if (key == "removeNam") card->clearNam();
            if (key == "loadVst" && i >= 0) card->chooseVst3File (i);
            if (key == "removeVst" && i >= 0)
            {
                rig.getBlockController (blockIdFromIndex (unit), i).unload();
                if (! card->anyPluginLoaded())
                    card->setSource (ChainBlock::Source::builtIn);
            }
        }
    }
    else if (type == "editor")
    {
        if (unit == AudioEngine::ampUnit)
        {
            if (const auto i = indexOf ("index", AmpSection::numAmps); i >= 0)
                rig.getAmpController (i).openEditor();
        }
        else if (block != nullptr)
            if (const auto i = indexOf ("index", ChainBlock::maxPlugins); i >= 0)
                rig.getBlockController (blockIdFromIndex (unit), i).openEditor();
    }
    else if (type == "reorder" && position >= 0)
    {
        if (const auto to = indexOf ("to", AudioEngine::numUnits); to >= 0)
            rig.moveUnit (position, to);
    }
    else if (type == "splitStart" && position >= 0) rig.startSplitAt (position);
    else if (type == "splitEnd" && position >= 0) rig.endSplitAfter (position);
    else if (type == "splitRemove") rig.removeSplit();
    else if (type == "splitLane" && unit >= 0) rig.setUnitInLaneB (unit, (bool) event["on"]);
    else if (type == "source" && card != nullptr)
    {
        if (key == "builtin") card->setSource (ChainBlock::Source::builtIn);
        if (key == "nam" && block->getNam().isLoaded()) card->setSource (ChainBlock::Source::nam);
        if (key == "vst" && card->anyPluginLoaded()) card->setSource (ChainBlock::Source::external);
    }
    else if (type == "trails" && block != nullptr)
    {
        block->setTrails (! block->hasTrails());
        rig.markModified();
    }
    else if (type == "stompSection" && card != nullptr && block->getSource() == ChainBlock::Source::builtIn)
    {
        const auto index = block->getParameters().indexOf (key);
        if (index >= 0 && index == card->orderParam)
            card->orderButton.onClick();
        else
            for (const auto& section : card->sections)
                if (section.paramIndex == index)
                {
                    section.button->onClick();
                    break;
                }
    }
    else if (type == "authentic" && block != nullptr)
    {
        block->setMarkedAuthentic (! block->isMarkedAuthentic());
        rig.markModified();
    }
    else if (type == "reset" && block != nullptr)
    {
        block->getParameters().resetToDefaults ([&] (int index) { rig.parameterEdited (blockIdFromIndex (unit), index); });
        rig.markModified();
    }
    else if (type == "model" && block != nullptr && block->getSource() == ChainBlock::Source::builtIn)
    {
        const auto id = blockIdFromIndex (unit);
        auto apply = [&] (const auto& models, bool trails)
        {
            if (const auto i = indexOf ("index", (int) std::size (models)); i >= 0)
            {
                if (trails) block->setTrails (true);
                models[i].applyTo (block->getParameters(), [&] (int p) { rig.parameterEdited (id, p); });
                rig.markModified();
                setStatus (String::fromUTF8 (models[i].name));
            }
        };
        if (id == BlockId::reverb) apply (reverbPresets, false);
        if (id == BlockId::delay) apply (delayPresets, true);
    }
    else if (type == "io")
    {
        if (key == "channel")
        {
            if (const auto i = indexOf ("index", inputChannelBox.getNumItems()); i >= 0)
                inputChannelBox.setSelectedItemIndex (i, sendNotificationSync);
        }
        else if (key == "inputGain") inputGainSlider.setValue (number, sendNotificationSync);
        else if (key == "master") outputGainSlider.setValue (number, sendNotificationSync);
        else if (key == "level") rig.setPresetLevelDb (number);
        else if (key == "bpm") rig.setTempo (number);
        else if (key == "beats") engine.getMetronome().setBeatsPerBar ((int) jlimit (1.0f, 12.0f, number));
        else if (key == "clickLevel") engine.getMetronome().setLevelDb (jlimit (-40.0f, 0.0f, number));
        else if (key == "loopLevel") engine.getLooper().setLevelDb (jlimit (-30.0f, 6.0f, number));
        markDirty();
    }
    else if (type == "param" || type == "midi")
    {
        BlockParameters* params = nullptr;
        String unitKey;
        if (unit == AudioEngine::ampUnit) { params = &engine.getAmp().getParameters(); unitKey = "amp"; }
        if (unit == -1 && event["unit"].isInt() && (int) event["unit"] == -1)
        {
            params = &engine.getSplitParameters();
            unitKey = "split";
        }
        if (block != nullptr)
        {
            unitKey = block->getInfo().key;
            if (block->getSource() == ChainBlock::Source::builtIn)
                params = &block->getParameters();
            else if (type == "param" && block->getSource() == ChainBlock::Source::nam)
            {
                auto& nam = block->getNam();
                if (key == "namTrim") nam.setTrimDb (jlimit (ChainBlock::minNamTrimDb, ChainBlock::maxNamTrimDb, number));
                else if (key == "namGain" && nam.hasDriveControls()) nam.setDriveGain (number);
                else if (key == "namTone" && nam.hasDriveControls()) nam.setDriveTone (number);
                else return;
                rig.markModified();
            }
            else if (block->getSource() == ChainBlock::Source::external)
            {
                const auto& knobs = block->getPluginKnobs();
                for (const auto& knob : knobs)
                    if (key == PluginParameters::knobKey (knob.slot, knob.paramId))
                    {
                        if (type == "midi") showKnobMenu (unitKey, key, knob.label, *engineWeb);
                        else rig.setParameterNormalised (unitKey, key, number);
                        break;
                    }
            }
        }
        if (params != nullptr)
            if (const auto i = params->indexOf (key); i >= 0)
            {
                const auto& spec = params->spec (i);
                if (type == "midi")
                    showKnobMenu (unitKey, key, spec.name, *engineWeb);
                else
                {
                    params->set (i, spec.isChoice() ? std::round (number) : number);
                    if (block != nullptr) rig.parameterEdited (blockIdFromIndex (unit), i);
                    else if (unit == AudioEngine::ampUnit) rig.ampParameterEdited (i);
                    else rig.splitParameterEdited (i);
                }
            }
    }
    publishEngineWeb();
}
} // namespace eg
