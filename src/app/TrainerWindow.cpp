#include "TrainerWindow.h"
#include <juce_audio_devices/juce_audio_devices.h>
#if EG_PIANO_APP
 #include "PianoPluginHost.h"
#endif

namespace eg
{
using namespace juce;

namespace
{
    File webDirectory()
    {
        return File::getSpecialLocation (File::currentExecutableFile).getSiblingFile ("Trainer");
    }

    WebBrowserComponent::Options backend (File data = {})
    {
        if (data == File())
            data = File::getSpecialLocation (File::userApplicationDataDirectory)
                       .getChildFile ("EGEngine").getChildFile ("TrainerWebView");
        return WebBrowserComponent::Options().withBackend (WebBrowserComponent::Options::Backend::webview2)
            .withWinWebView2Options (WebBrowserComponent::Options::WinWebView2().withUserDataFolder (data)
                                        .withBackgroundColour (Colour (0xff0f1113)).withStatusBarDisabled());
    }

    class LocalBrowser final : public WebBrowserComponent
    {
    public:
        using WebBrowserComponent::WebBrowserComponent;
        bool pageAboutToLoad (const String& url) override
        {
            return url == "about:blank" || url.startsWith (getResourceProviderRoot());
        }
        void newWindowAttemptingToLoad (const String&) override {}
    };

    std::optional<WebBrowserComponent::Resource> serve (const String& url)
    {
        const auto relative = URL::removeEscapeChars (url.upToFirstOccurrenceOf ("?", false, false))
                                  .trimCharactersAtStart ("/");
        const auto root = webDirectory();
        const auto file = root.getChildFile (relative.isEmpty() ? "index.html" : relative);
        if (! file.isAChildOf (root) || ! file.existsAsFile())
            return {};

        const auto ext = file.getFileExtension().toLowerCase();
        String type;
        if      (ext == ".html")  type = "text/html; charset=utf-8";
        else if (ext == ".js")    type = "text/javascript";
        else if (ext == ".css")   type = "text/css";
        else if (ext == ".svg")   type = "image/svg+xml";
        else if (ext == ".woff2") type = "font/woff2";
        else if (ext == ".webp")  type = "image/webp";
        else if (ext == ".txt")   type = "text/plain";
        else return {};

        MemoryBlock block;
        if (! file.loadFileAsData (block))
            return {};
        const auto* bytes = static_cast<const std::byte*> (block.getData());
        return WebBrowserComponent::Resource { { bytes, bytes + block.getSize() }, type };
    }
}

bool TrainerWindow::isAvailable()
{
    return webDirectory().getChildFile ("index.html").existsAsFile()
        && WebBrowserComponent::areOptionsSupported (backend());
}

class TrainerWindow::PianoMidi final : private MidiInputCallback
{
public:
    ~PianoMidi() override { input.reset(); }
    std::function<void (const MidiMessage&)> play;
    std::function<void()> release;

    void select (String id)
    {
        if (selected == id)
            return;
        input.reset();
        if (release) release();
        {
            const ScopedLock lock (mutex);
            pending.clear();
        }
        selected = std::move (id);
        refresh();
    }

    void refresh()
    {
        devices = MidiInput::getAvailableDevices();
        const auto connected = std::any_of (devices.begin(), devices.end(), [this] (const auto& device)
        {
            return device.identifier == selected;
        });
        if (input != nullptr && ! connected)
        {
            input.reset();
            if (release) release();
            const ScopedLock lock (mutex);
            pending.clear();
        }
        if (input == nullptr && connected)
        {
            input = MidiInput::openDevice (selected, this);
            if (input != nullptr)
                input->start();
        }
    }

    var state() const
    {
        Array<var> items;
        for (const auto& device : devices)
        {
            auto item = std::make_unique<DynamicObject>();
            item->setProperty ("id", device.identifier);
            item->setProperty ("name", device.name);
            items.add (var (item.release()));
        }
        auto data = std::make_unique<DynamicObject>();
        data->setProperty ("devices", items);
        data->setProperty ("selected", selected);
        data->setProperty ("connected", input != nullptr);
        return var (data.release());
    }

    var drain()
    {
        Array<QueuedMessage> events;
        {
            const ScopedLock lock (mutex);
            events.swapWith (pending);
        }
        Array<var> packets;
        const auto now = Time::getMillisecondCounterHiRes();
        for (const auto& event : events)
        {
            const auto& message = event.message;
            auto data = std::make_unique<DynamicObject>();
            data->setProperty ("channel", message.getChannel());
            data->setProperty ("ageMs", now - event.queuedAt);
            if (message.isSustainPedalOn() || message.isSustainPedalOff())
            {
                data->setProperty ("type", "sustain");
                data->setProperty ("down", message.isSustainPedalOn());
            }
            else if (message.isAllNotesOff() || message.isAllSoundOff())
            {
                data->setProperty ("type", "panic");
            }
            else
            {
                data->setProperty ("type", message.isNoteOn() ? "on" : "off");
                data->setProperty ("note", message.getNoteNumber());
                data->setProperty ("velocity", (int) message.getVelocity());
            }
            packets.add (var (data.release()));
        }
        return var (packets);
    }

private:
    struct QueuedMessage
    {
        MidiMessage message;
        double queuedAt;
    };

    void handleIncomingMidiMessage (MidiInput*, const MidiMessage& message) override
    {
        if (play && message.getChannel() != 0)
            play (message);
        if (message.isNoteOnOrOff() || message.isSustainPedalOn() || message.isSustainPedalOff()
            || message.isAllNotesOff() || message.isAllSoundOff())
        {
            const ScopedLock lock (mutex);
            const auto now = Time::getMillisecondCounterHiRes();
            if (pending.size() >= 1024)
            {
                pending.clear();
                pending.add ({ MidiMessage::allNotesOff (message.getChannel()), now });
            }
            pending.add ({ message, now });
        }
    }
    String selected;
    Array<MidiDeviceInfo> devices;
    std::unique_ptr<MidiInput> input;
    CriticalSection mutex;
    Array<QueuedMessage> pending;
};

TrainerWindow::TrainerWindow (TrainerAudio& stream, std::function<void()> showSettings, File webData, bool pianoMode)
    : DocumentWindow (pianoMode ? "EG Piano" : String::fromUTF8 ("마디 · neoul 연습실"), Colour (0xff1b1d21), allButtons),
      audio (stream), showAudioSettings (std::move (showSettings)), profile (std::move (webData)),
      piano (pianoMode ? std::make_unique<PianoMidi>() : nullptr)
{
#if EG_PIANO_APP
    if (piano != nullptr)
    {
        pianoHost = std::make_unique<PianoPluginHost> (profile.getSiblingFile ("Instruments.xml"));
        pianoHost->onState = [this] (const var& state) { emit ("egPianoPlugins", state); };
        piano->play = [this] (const MidiMessage& message) { pianoHost->send (message); };
        piano->release = [this] { pianoHost->releaseNotes(); };
    }
#endif
    setUsingNativeTitleBar (true);
    setResizable (true, true);
    setResizeLimits (560, 560, 10000, 10000);
    browser = new LocalBrowser (makeOptions());
    browser->setSize (1180, 820);
    setContentOwned (browser, true);
    centreWithSize (getWidth(), getHeight());
    browser->goToURL (WebBrowserComponent::getResourceProviderRoot() + (pianoMode ? "?instrument=piano" : ""));
    startTimerHz (50);
}

TrainerWindow::~TrainerWindow()
{
    stopTimer();
    audio.enable (false);
    audio.stopTones();
    clearContentComponent();
}

void TrainerWindow::open()
{
    setVisible (true);
    audio.enable (streaming);
    toFront (true);
}

void TrainerWindow::closeButtonPressed()
{
    if (piano != nullptr)
    {
        JUCEApplication::getInstance()->systemRequestedQuit();
        return;
    }
    emit ("egAvailable", false);
    audio.enable (false);
    audio.stopTones();
    setVisible (false);
}

void TrainerWindow::emit (const Identifier& event, const var& data)
{
    browser->emitEventIfBrowserIsVisible (event, data);
}

WebBrowserComponent::Options TrainerWindow::makeOptions()
{
    if (piano != nullptr)
    {
        auto options = backend (profile).withNativeIntegrationEnabled().withResourceProvider (serve)
            .withInitialisationData ("egPiano", true)
            .withEventListener ("egPianoMidiSelect", [this] (const var& id)
            {
                piano->select (id.toString());
                emit ("egPianoMidiDevices", piano->state());
            })
            .withEventListener ("egPianoMidiRefresh", [this] (const var&)
            {
                piano->refresh();
                emit ("egPianoMidiDevices", piano->state());
            });
#if EG_PIANO_APP
        options = options.withEventListener ("egPianoPluginState", [this] (const var&) { pianoHost->initialise(); })
            .withEventListener ("egPianoPluginScan", [this] (const var&) { pianoHost->scan(); })
            .withEventListener ("egPianoPluginBrowse", [this] (const var&) { pianoHost->browse (*this); })
            .withEventListener ("egPianoPluginSelect", [this] (const var& id) { pianoHost->select (id.toString()); })
            .withEventListener ("egPianoPluginEditor", [this] (const var&) { pianoHost->openEditor(); })
            .withEventListener ("egPianoPluginVolume", [this] (const var& gain) { pianoHost->setVolume ((float) (double) gain); })
            .withEventListener ("egPianoPluginPlay", [this] (const var& event)
            {
                const auto type = event.getProperty ("type", {}).toString();
                if (type == "sustain")
                {
                    pianoHost->send (MidiMessage::controllerEvent (1, 64, (bool) event.getProperty ("down", false) ? 127 : 0));
                    return;
                }
                const auto note = (int) event.getProperty ("note", -1);
                if (! isPositiveAndBelow (note, 128))
                    return;
                if (type == "off") pianoHost->send (MidiMessage::noteOff (1, note));
                if (type == "on")
                    pianoHost->send (MidiMessage::noteOn (1, note, (uint8) jlimit (1, 127, (int) event.getProperty ("velocity", 92))));
            });
#endif
        return options;
    }

    return backend (profile).withNativeIntegrationEnabled().withKeepPageLoadedWhenBrowserIsHidden()
        .withInitialisationData ("egTrainer", true)
        .withResourceProvider (serve)
        .withEventListener ("egClockRequest", [this] (const var& id)
        {
            auto result = std::make_unique<DynamicObject>();
            result->setProperty ("id", id);
            result->setProperty ("timeMs", Time::getMillisecondCounterHiRes());
            emit ("egClockReply", var (result.release()));
        })
        .withEventListener ("egStream", [this] (const var& active)
        {
            streaming = (bool) active;
            audio.enable (streaming && isShowing());
            emit ("egAvailable", reportedInput = isShowing() && audio.hasInput());
        })
        .withEventListener ("egStopTones", [this] (const var&) { audio.stopTones(); })
        .withEventListener ("egSettings", [this] (const var&) { showAudioSettings(); })
        .withEventListener ("egTone", [this] (const var& data)
        {
            if (! isShowing())
                return;
            TrainerAudio::Tone tone;
            tone.timeMs = (double) data.getProperty ("timeMs", {});
            tone.frequency = (double) data.getProperty ("hz", {});
            tone.duration = (double) data.getProperty ("length", {});
            tone.gain = (float) (double) data.getProperty ("amplitude", {});
            tone.pluck = (bool) data.getProperty ("pluck", {});
            const auto delay = tone.timeMs - Time::getMillisecondCounterHiRes();
            if (delay > -100.0 && delay < 2000.0 && tone.frequency >= 20 && tone.frequency <= 4000
                && tone.duration >= 0.005 && tone.duration <= 0.5 && tone.gain >= 0 && tone.gain <= 0.35f)
                audio.schedule (tone);
        });
}

void TrainerWindow::timerCallback()
{
    if (piano != nullptr)
    {
        const auto events = piano->drain();
        if (events.getArray()->size() != 0)
            emit ("egPianoMidi", events);
        return;
    }
    const bool available = isShowing() && audio.hasInput();
    if (available != reportedInput)
        emit ("egAvailable", reportedInput = available);

    const auto oldest = Time::getMillisecondCounterHiRes() - 160.0;
    MemoryBlock block;
    TrainerAudio::Packet packet;
    uint64_t first = 0;
    int generation = 0;
    double timeMs = 0, rate = 0;
    const auto flush = [&]
    {
        if (block.isEmpty())
            return;
        auto data = std::make_unique<DynamicObject>();
        data->setProperty ("generation", generation);
        data->setProperty ("firstFrame", (double) first);
        data->setProperty ("timeMs", timeMs);
        data->setProperty ("rate", rate);
        data->setProperty ("samples", Base64::toBase64 (block.getData(), block.getSize()));
        emit ("egPcm", var (data.release()));
        block.reset();
    };
    for (int n = 0; n < 128 && audio.read (packet); ++n)
    {
        if (! streaming || ! available || packet.timeMs < oldest)
            continue;
        if (packet.generation != generation || packet.firstFrame != first + block.getSize() / sizeof (float))
            flush();
        if (block.isEmpty())
        {
            first = packet.firstFrame;
            rate = packet.sampleRate;
            timeMs = packet.timeMs;
            generation = packet.generation;
        }
        block.append (packet.samples.data(), (size_t) packet.count * sizeof (float));
    }
    flush();
}
} // namespace eg
