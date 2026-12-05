#include "PianoPluginHost.h"

namespace eg
{
using namespace juce;

namespace
{
    String korean (const char* text) { return String::fromUTF8 (text); }
}

PianoPluginHost::PianoPluginHost (File settingsFile)
    : settings (std::move (settingsFile)),
      controller ("Piano", slot, library,
                  [this] { return output.getCurrentAudioDevice()->getCurrentSampleRate(); },
                  [this] { return output.getCurrentAudioDevice()->getCurrentBufferSizeSamples(); })
{
    input.ensureStorageAllocated (65536);
    messages.ensureSize (65536);
    controller.onStatus = [this] (const String& text)
    {
        if (text.startsWith ("Piano: failed") || text.startsWith ("Piano: WARNING"))
            error = korean ("플러그인을 확인하세요. ") + text.fromFirstOccurrenceOf (": ", false, false);
    };
    controller.onChanged = [this]
    {
        if (const auto& plugin = controller.getDescription(); plugin.has_value())
        {
            active = plugin->createIdentifierString();
            session.setProperty ("selected", active, nullptr);
        }
        else active.clear();
        instrumentReady.store (controller.isLoaded());
        notify();
    };
}

PianoPluginHost::~PianoPluginHost()
{
    chooser.reset();
    output.removeAudioCallback (this);
    remember();
    if (initialised)
        if (auto xml = session.createXml(); settings.getParentDirectory().createDirectory().wasOk() && xml != nullptr)
            xml->writeTo (settings);
}

void PianoPluginHost::initialise()
{
    if (initialised)
    {
        notify();
        return;
    }
    initialised = true;
    if (auto xml = parseXML (settings); xml != nullptr && xml->hasTagName ("PianoInstruments"))
        session = ValueTree::fromXml (*xml);

    for (const auto& entry : session)
        if (auto xml = entry.getChild (0).createXml(); xml != nullptr)
        {
            PluginDescription description;
            if (description.loadFromXml (*xml) && description.isInstrument)
                library.getKnownPlugins().addType (description);
        }

    select (session.getProperty ("selected").toString());
}

void PianoPluginHost::scan()
{
    error.clear();
    library.scanDefaultVst3Locations (settings.getSiblingFile ("RecentlyCrashedPianoPlugins"));
    const auto types = library.getKnownPlugins().getTypes();
    if (std::none_of (types.begin(), types.end(), [] (const auto& type) { return type.isInstrument; }))
        error = korean ("VST3 악기가 없습니다. 제조사 설치 프로그램에서 VST3를 설치하거나 파일을 열어 주세요.");
    notify();
}

void PianoPluginHost::browse (Component& parent)
{
    if (chooser != nullptr)
        return;
    const auto folder = File::getSpecialLocation (File::windowsProgramFilesCommon).getChildFile ("VST3");
    // VST3 modules on Windows can be either individual files or bundle directories.
    chooser = std::make_unique<FileChooser> (korean ("VST3 악기 선택"), folder, "*.vst3", false, false, &parent);
    chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles
                                                        | FileBrowserComponent::canSelectDirectories,
        [this] (const FileChooser& dialog)
        {
            const auto file = dialog.getResult();
            chooser.reset();
            if (file == File())
                return;
            const auto types = file.hasFileExtension ("vst3") ? library.addPluginFile (file) : Array<PluginDescription>();
            const auto instrument = std::find_if (types.begin(), types.end(), [] (const auto& type) { return type.isInstrument; });
            if (instrument == types.end())
            {
                error = korean ("이 파일에서 VST3 악기를 찾지 못했습니다.");
                notify();
            }
            else load (*instrument);
        });
}

void PianoPluginHost::select (const String& id)
{
    error.clear();
    if (id.isEmpty())
    {
        remember();
        session.removeProperty ("selected", nullptr);
        instrumentReady.store (false);
        controller.unload();
        output.removeAudioCallback (this);
        output.closeAudioDevice();
        return;
    }

    for (const auto& plugin : library.getKnownPlugins().getTypes())
        if (plugin.isInstrument && plugin.createIdentifierString() == id)
        {
            load (plugin);
            return;
        }

    error = korean ("설치한 VST3 악기를 다시 스캔하세요.");
    notify();
}

void PianoPluginHost::load (const PluginDescription& plugin)
{
    error.clear();
    if (controller.hasSamePlugin (plugin))
    {
        notify();
        return;
    }

    if (output.getCurrentAudioDevice() == nullptr)
    {
        const auto reason = output.initialiseWithDefaultDevices (0, 2);
        if (reason.isNotEmpty() || output.getCurrentAudioDevice() == nullptr)
        {
            error = korean ("Windows 기본 출력 장치를 확인하세요. ") + reason;
            notify();
            return;
        }
        output.addAudioCallback (this);
    }

    remember();
    const auto id = plugin.createIdentifierString();
    const auto saved = session.getChildWithProperty ("id", id);
    controller.load (plugin, PluginLibrary::fromBase64 (saved.getProperty ("state").toString()));
    notify();
}

void PianoPluginHost::remember()
{
    if (active.isEmpty() || ! controller.isLoaded() || controller.isBusy())
        return;
    auto plugin = controller.toValueTree();
    if (! plugin.isValid())
        return;
    plugin.setProperty ("id", active, nullptr);
    session.removeChild (session.getChildWithProperty ("id", active), nullptr);
    session.appendChild (plugin, nullptr);
}

var PianoPluginHost::state() const
{
    Array<var> items;
    for (const auto& plugin : library.getKnownPlugins().getTypes())
        if (plugin.isInstrument)
        {
            auto item = std::make_unique<DynamicObject>();
            item->setProperty ("id", plugin.createIdentifierString());
            item->setProperty ("name", plugin.name);
            items.add (var (item.release()));
        }

    auto data = std::make_unique<DynamicObject>();
    data->setProperty ("plugins", items);
    data->setProperty ("active", active);
    data->setProperty ("busy", controller.isBusy());
    data->setProperty ("error", error);
    return var (data.release());
}

void PianoPluginHost::notify()
{
    if (onState) onState (state());
}

void PianoPluginHost::setVolume (float gain)
{
    if (std::isfinite (gain))
        volume.store (jlimit (0.0f, Decibels::decibelsToGain (piano::maxBoostDb), gain));
}

void PianoPluginHost::send (MidiMessage message)
{
    if (! outputReady.load() || ! instrumentReady.load())
        return;
    message.setTimeStamp (Time::getMillisecondCounterHiRes() * 0.001);
    input.addMessageToQueue (message);
}

void PianoPluginHost::releaseNotes()
{
    for (int channel = 1; channel <= 16; ++channel)
    {
        send (MidiMessage::controllerEvent (channel, 64, 0));
        send (MidiMessage::allNotesOff (channel));
    }
}

void PianoPluginHost::audioDeviceAboutToStart (AudioIODevice* device)
{
    const auto rate = device->getCurrentSampleRate();
    const auto block = device->getCurrentBufferSizeSamples();
    stereo.setSize (2, block);
    input.reset (rate);
    slot.prepare (rate, block);
    limiter.prepare (rate);
    lastGain = volume.load();
    outputReady.store (true);
}

void PianoPluginHost::audioDeviceStopped()
{
    outputReady.store (false);
    slot.release();
}

void PianoPluginHost::audioDeviceIOCallbackWithContext (const float* const*, int, float* const* channels,
                                                        int outputCount, int samples, const AudioIODeviceCallbackContext&)
{
    if (samples <= 0 || samples > stereo.getNumSamples())
    {
        for (int i = 0; i < outputCount; ++i)
            if (auto* channel = channels[i]) FloatVectorOperations::clear (channel, samples);
        return;
    }

    stereo.clear (0, samples);
    messages.clear();
    input.removeNextBlockOfMessages (messages, samples);
    slot.process (stereo, samples, messages);
    const auto gain = volume.load();
    stereo.applyGainRamp (0, samples, lastGain, gain);
    lastGain = gain;
    limiter.process (stereo.getWritePointer (0), stereo.getWritePointer (1), samples);
    for (int i = 0; i < outputCount; ++i)
        if (auto* channel = channels[i])
            FloatVectorOperations::copy (channel, stereo.getReadPointer (jmin (i, 1)), samples);
}
}
