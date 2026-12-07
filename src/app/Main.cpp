#include "EngineLook.h"
#include "MainComponent.h"
#include "Version.h"

namespace eg
{

using namespace juce;

// The public release (build/neoul-public) always opens the one-screen window; it has no classic screen and, in its
// first version, no 마디.
#ifndef EG_PUBLIC_EDITION
 #define EG_PUBLIC_EDITION 0
#endif

/** The folder in %APPDATA% that holds the settings, presets, recordings and captures. The public release keeps its own
    (user, 2026-12-05: "배포본에는 팩토리 프리셋만"), so on a PC that also has the author's build it never shows the
    author's presets. */
static constexpr const char* dataFolder = EG_PUBLIC_EDITION ? "neoul" : "EGEngine";

class MainWindow final : public DocumentWindow
{
public:
    MainWindow (const String& name, ApplicationProperties& props, bool openAudioDevice = true, bool startWithHtml = false)
        : DocumentWindow (name, Theme::background, allButtons)
    {
        setUsingNativeTitleBar (true);
        setContentOwned (new MainComponent (props, openAudioDevice), true);
        setResizable (true, true);
        setResizeLimits (1280, 820, 10000, 10000);
        centreWithSize (getWidth(), getHeight());
#if EG_WITH_ENGINE_WEB
        // The HTML screen is in place before the window first appears, so the classic screen never flashes up.
        if (startWithHtml)
            static_cast<MainComponent*> (getContentComponent())->showEngineWeb();
#else
        ignoreUnused (startWithHtml);
#endif
        setVisible (true);
        getContentComponent()->grabKeyboardFocus();
    }

    void activeWindowStatusChanged() override
    {
        DocumentWindow::activeWindowStatusChanged();

        if (isActiveWindow() && ! getContentComponent()->hasKeyboardFocus (true))
            getContentComponent()->grabKeyboardFocus();
    }

    void closeButtonPressed() override
    {
        JUCEApplication::getInstance()->systemRequestedQuit();
    }

    bool keyPressed (const KeyPress& key) override
    {
        if (key == KeyPress::F11Key)
        {
            setFullScreen (! isFullScreen());
            return true;
        }

        // Keys that reach the window itself (nothing focused) still drive the shortcuts.
        if (auto* content = getContentComponent(); content != nullptr && content->keyPressed (key))
            return true;

        return DocumentWindow::keyPressed (key);
    }
};

/** Start/stop breadcrumbs in %TEMP%, independent of the normal log file, to diagnose runs
    that leave no log or settings behind. */
static void diagnostic (const String& text)
{
    File::getSpecialLocation (File::tempDirectory).getChildFile ("EGEngine-diag.txt")
        .appendText (Time::getCurrentTime().toString (true, true, true, true) + "  " + text + newLine);
}

#if EG_WITH_TRAINER
// Isolated UI smoke test. The engine runs without opening a hardware device or a user session.
class TrainerSmoke final : private Timer
{
public:
    TrainerSmoke()
    {
        const auto profile = File::getSpecialLocation (File::tempDirectory)
                                 .getChildFile ("EGTrainerSmoke-" + Uuid().toString());
        window = std::make_unique<TrainerWindow> (engine.getTrainerAudio(), [] {}, profile);
        engine.prepare (48000, 480);
        window->open();
        startTimer (10);
    }

private:
    void timerCallback() override
    {
        std::array<float, 480> di {}, left {}, right {};
        for (auto& sample : di)
        {
            const auto position = frame++ % 192000;
            const auto age = (double) (position % 96000) / 48000.0 - 0.7;
            if (age >= 0.0 && age < 0.4)
            {
                const auto hz = position < 96000 ? 110.0 : 130.8128;
                const auto phase = 6.283185307179586 * hz * age;
                sample = (float) (0.2 * jmin (1.0, age / 0.002) * std::exp (-6.0 * age)
                                   * (std::sin (phase) + 0.35 * std::sin (2 * phase)));
            }
        }
        const float* inputs[] { di.data() };
        float* outputs[] { left.data(), right.data() };
        engine.processBlock (inputs, 1, outputs, 2, (int) di.size());
    }

    AudioEngine engine;
    std::unique_ptr<TrainerWindow> window;
    uint64_t frame = 0;
};
#endif

class EGEngineApplication final : public JUCEApplication
{
public:
    const String getApplicationName() override       { return JUCE_APPLICATION_NAME_STRING; }
    const String getApplicationVersion() override    { return NEOUL_VERSION; }
    bool moreThanOneInstanceAllowed() override
    {
        if (getCommandLineParameterArray().contains ("--shot-copy"))
            return true;
#if EG_WITH_ENGINE_WEB
        if (getCommandLineParameterArray().contains ("--html-smoke"))
            return true;
#endif
#if EG_WITH_TRAINER
        return getCommandLineParameterArray().contains ("--trainer-smoke");
#else
        return false;
#endif
    }

    void initialise (const String& commandLine) override
    {
        const auto args = StringArray::fromTokens (commandLine, true);
#if EG_WITH_TRAINER
        if (getCommandLineParameterArray().contains ("--trainer-smoke"))
        {
            if (TrainerWindow::isAvailable())
            {
                trainerSmoke = std::make_unique<TrainerSmoke>();
                Timer::callAfterDelay (25000, [this] { quit(); });
            }
            else
                quit();
            return;
        }
#endif
        PropertiesFile::Options options;
        options.applicationName = "EGEngine";
        options.filenameSuffix = "settings";
        options.folderName = dataFolder;
        bool openAudioDevice = true;
#if EG_WITH_ENGINE_WEB
        if (args.contains ("--html-smoke"))
        {
            options.folderName += "/Tests/HTML-" + Uuid().toString();
            openAudioDevice = false;

            // Development aids: "--seed-presets <folder>" starts that empty profile with the folder's presets, the way a
            // new PC first sees an install package's presets; "--seed-settings <file>" with that settings file.
            const auto profile = File::getSpecialLocation (File::userApplicationDataDirectory).getChildFile (options.folderName);
            if (const auto seed = args.indexOf ("--seed-presets"); seed >= 0 && seed + 1 < args.size())
                File (args[seed + 1].unquoted()).copyDirectoryTo (profile.getChildFile ("Presets"));
            if (const auto seed = args.indexOf ("--seed-settings"); seed >= 0 && seed + 1 < args.size())
            {
                profile.createDirectory();
                File (args[seed + 1].unquoted()).copyFileTo (profile.getChildFile ("EGEngine.settings"));
            }
        }
#endif
        // Development aid: "--shot-copy" runs beside the user's instance on a copy of their settings and
        // presets, without an audio device, so --screenshot never touches the real session.
        if (args.contains ("--shot-copy"))
        {
            const auto home = File::getSpecialLocation (File::userApplicationDataDirectory).getChildFile (dataFolder);
            const auto copyName = "Tests/Shot-" + Uuid().toString();
            const auto copy = home.getChildFile (copyName);
            copy.createDirectory();
            home.getChildFile ("EGEngine.settings").copyFileTo (copy.getChildFile ("EGEngine.settings"));
            home.getChildFile ("Presets").copyDirectoryTo (copy.getChildFile ("Presets"));
            home.getChildFile ("capture-pedals.json").copyFileTo (copy.getChildFile ("capture-pedals.json"));
            options.folderName += "/" + copyName;
            openAudioDevice = false;
        }
        options.osxLibrarySubFolder = "Application Support";
        options.storageFormat = PropertiesFile::storeAsXML;
        properties.setStorageParameters (options);

        logger.reset (FileLogger::createDefaultAppLogger (dataFolder, "EGEngine.log", getApplicationName() + " " + getApplicationVersion()));
        Logger::setCurrentLogger (logger.get());

        const auto settingsFile = properties.getUserSettings()->getFile();
        diagnostic ("start  exe=" + File::getSpecialLocation (File::currentExecutableFile).getFullPathName()
                    + "  args=[" + commandLine + "]  settings=" + settingsFile.getFullPathName()
                    + "  log=" + logger->getLogFile().getFullPathName()
                    + "  logExists=" + String (logger->getLogFile().existsAsFile() ? "yes" : "no"));

        LookAndFeel::setDefaultLookAndFeel (&look);
#if EG_WITH_ENGINE_WEB
        // The HTML window is the default screen; "예전 화면" in its settings (or --classic) keeps the classic one.
        const auto startWithHtml = EG_PUBLIC_EDITION || args.contains ("--html") || args.contains ("--html-smoke")
            || (! args.contains ("--classic") && ! args.contains ("--editor")
                && properties.getUserSettings()->getValue ("screen") != "classic");
#else
        const auto startWithHtml = false;
#endif
        mainWindow = std::make_unique<MainWindow> (getApplicationName(), properties, openAudioDevice, startWithHtml);

        // Development aid: "--screenshot <file.png>" renders the main window after a few seconds
        // (plug-ins loaded, state restored), then quits normally so save-on-exit runs too.
        // Development aid: "--editor" opens the pedalboard of the current preset (for --screenshot).
        if (args.contains ("--editor"))
            static_cast<MainComponent*> (mainWindow->getContentComponent())->showPresetEditor();
#if EG_WITH_TRAINER
        if (args.contains ("--trainer") && ! EG_PUBLIC_EDITION)
            static_cast<MainComponent*> (mainWindow->getContentComponent())->showTrainer();
#endif

        // Development aid: "--keys <chars>" feeds key presses through the window's peer (JUCE's
        // real focus routing) 3 s after start, half a second apart, to test the shortcuts.
        if (const auto index = args.indexOf ("--keys"); index >= 0 && index + 1 < args.size())
        {
            const auto keys = args[index + 1].unquoted().removeCharacters (" ");

            for (int i = 0; i < keys.length(); ++i)
                Timer::callAfterDelay (3000 + 500 * i, [this, c = keys[i]]
                {
                    if (auto* peer = mainWindow != nullptr ? mainWindow->getPeer() : nullptr)
                    {
                        Logger::writeToLog ("[--keys] " + String::charToString (c));
                        peer->handleKeyPress (KeyPress ((int) CharacterFunctions::toUpperCase (c), ModifierKeys(), c));
                    }
                });
        }

        // Development aid: "--capture-shot <file.png> [--capture-session <folder>]" renders the re-amp capture
        // window instead (with --shot-copy, so the session folder never lands in the user's settings).
        const auto captureShot = args.indexOf ("--capture-shot");
        if (const auto session = args.indexOf ("--capture-session"); captureShot >= 0 && session >= 0 && session + 1 < args.size())
            properties.getUserSettings()->setValue ("captureDriveSession", args[session + 1].unquoted());

        if (const auto index = captureShot >= 0 ? captureShot : args.indexOf ("--screenshot"); index >= 0 && index + 1 < args.size())
        {
            const File target (args[index + 1].unquoted());

            Timer::callAfterDelay (args.contains ("--keys") ? 8000 : 6000, [this, target, captureShot]
            {
                if (auto* content = mainWindow != nullptr ? mainWindow->getContentComponent() : nullptr)
                {
                    if (captureShot >= 0)
                        content = static_cast<MainComponent*> (content)->openCaptureWindow();
                    const auto image = content != nullptr ? content->createComponentSnapshot (content->getLocalBounds(), true, 1.0f) : Image();
                    target.deleteFile();
                    FileOutputStream out (target);
                    PNGImageFormat().writeImageToStream (image, out);
                }

                systemRequestedQuit();
            });
        }
    }

#if EG_WITH_ENGINE_WEB
    void anotherInstanceStarted (const String& commandLine) override
    {
        if (mainWindow != nullptr && StringArray::fromTokens (commandLine, true).contains ("--html"))
        {
            mainWindow->toFront (true);
            static_cast<MainComponent*> (mainWindow->getContentComponent())->showEngineWeb();
        }
    }
#endif

    void shutdown() override
    {
#if EG_WITH_TRAINER
        if (getCommandLineParameterArray().contains ("--trainer-smoke"))
        {
            trainerSmoke.reset();
            return;
        }
#endif
        diagnostic ("shutdown begin");
        mainWindow.reset();   // saves the session
        LookAndFeel::setDefaultLookAndFeel (nullptr);
        const auto settingsFile = properties.getUserSettings()->getFile();
        properties.closeFiles();
        diagnostic ("shutdown end  settings modified " + settingsFile.getLastModificationTime().toString (true, true, true, true));
        Logger::setCurrentLogger (nullptr);
        logger.reset();
    }

    void systemRequestedQuit() override
    {
        quit();
    }

private:
#if EG_WITH_TRAINER
    std::unique_ptr<TrainerSmoke> trainerSmoke;
#endif
    EngineLook look;   // declared first: outlives every window
    ApplicationProperties properties;
    std::unique_ptr<FileLogger> logger;
    std::unique_ptr<MainWindow> mainWindow;
};

} // namespace eg

START_JUCE_APPLICATION (eg::EGEngineApplication)
