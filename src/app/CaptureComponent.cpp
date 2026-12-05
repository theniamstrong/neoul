#include "CaptureComponent.h"
#include "BlockComponents.h"   // Theme

using namespace juce;

namespace eg
{

namespace Keys
{
    static constexpr auto inputFile  = "captureInputFile";
    static constexpr auto output     = "captureOutputChannel";
    static constexpr auto ret        = "captureReturnChannel";
    static constexpr auto level      = "captureLevelDb";
    static constexpr auto pedal      = "capturePedal";
    static constexpr auto series     = "captureSeries";
}

namespace
{
    constexpr double guitarSeconds = 10.0;

    String dbfs (float gain)
    {
        return gain > 0.0f ? String (Decibels::gainToDecibels (gain), 1) + " dBFS" : String ("-inf");
    }

    String db (float value)
    {
        return (value > 0.0f ? "+" : "") + String (value, 1) + " dB";
    }

    void styleLabel (Label& l, const String& text)
    {
        l.setText (text, dontSendNotification);
        l.setColour (Label::textColourId, Theme::dimText);
        l.setFont (FontOptions (13.0f));
    }

    // Starting points from the capture guide; the knob notes record what was really used
    String hintFor (const String& setting)
    {
        const auto s = setting.toLowerCase();

        if (s.contains ("boost")) return "Gain low, Level high, Tone as usual";
        if (s.contains ("crunch")) return "Gain middle, Level at unity (same loudness on and off)";
        if (s.contains ("lead")) return "Gain high, Level at unity";
        return {};
    }

    StringArray splitSeries (const String& text)
    {
        StringArray items;
        items.addTokens (text, ",;", "\"");
        items.trim();
        items.removeEmptyStrings();
        return items;
    }
}

File CaptureComponent::captureDirectory()
{
    return File::getSpecialLocation (File::userDocumentsDirectory).getChildFile ("EGEngine Captures");
}

CaptureComponent::CaptureComponent (AudioDeviceManager& dm, AudioEngine& e, PropertiesFile& s)
    : deviceManager (dm), engine (e), capture (e.getReampCapture()), settings (s), calibration (s)
{
    help.setText ("1. Choose NAM's input file (input.wav, 48 kHz).\n"
                  "2. Levels, once per place and wiring: plug the GUITAR into the return input, press Measure guitar "
                  "and play your hardest for 10 s. Then plug the cable that will feed the pedal (with its pad, if "
                  "any) into the return input instead and press Measure send. The test level is set for you. Do not "
                  "touch the input gain or the volume knob after that.\n"
                  "3. Wire test out -> pedal -> return in, turn headphones and speakers DOWN, set the pedal as shown "
                  "and press Capture (or Enter). About 3 min each; an OK take moves on to the next setting.",
                  dontSendNotification);
    help.setColour (Label::textColourId, Theme::text);
    help.setFont (FontOptions (13.0f));
    help.setJustificationType (Justification::topLeft);
    addAndMakeVisible (help);

    styleLabel (inputLabel, "NAM input file");
    styleLabel (nameLabel, "Pedal");
    styleLabel (seriesLabel, "Settings");
    styleLabel (settingLabel, "Now capturing");
    styleLabel (settingHint, {});
    styleLabel (notesLabel, "Knob notes");
    styleLabel (outLabel, "Test signal out");
    styleLabel (returnLabel, "Pedal return in");
    styleLabel (calLabel, "Levels");
    styleLabel (levelLabel, "Test level");
    styleLabel (inputFileLabel, "(none)");
    inputFileLabel.setColour (Label::textColourId, Theme::text);
    calStatus.setColour (Label::textColourId, Theme::text);
    calStatus.setFont (FontOptions (13.0f));
    calStatus.setJustificationType (Justification::topLeft);
    calStatus.setMinimumHorizontalScale (1.0f);
    returnMeter.setColour (Label::textColourId, Theme::text);
    returnMeter.setFont (FontOptions (13.0f));

    for (auto* c : std::initializer_list<Component*> { &inputLabel, &inputFileLabel, &nameLabel, &seriesLabel,
                                                       &settingLabel, &settingHint, &notesLabel, &outLabel,
                                                       &returnLabel, &calLabel, &calStatus, &levelLabel,
                                                       &returnMeter, &chooseButton, &guitarButton, &sendButton,
                                                       &startButton, &cancelButton, &folderButton, &nameEditor,
                                                       &seriesEditor, &notesEditor, &resultText, &settingBox,
                                                       &outputBox, &returnBox, &levelSlider, &progressBar })
        addAndMakeVisible (c);

    nameEditor.setTextToShowWhenEmpty ("e.g. KOT L", Theme::dimText);
    nameEditor.setText (settings.getValue (Keys::pedal), false);
    nameEditor.onTextChange = [this] { settings.setValue (Keys::pedal, nameEditor.getText()); updateButtons(); };

    seriesEditor.setTextToShowWhenEmpty ("comma separated; empty = one take named after the pedal", Theme::dimText);
    seriesEditor.setText (settings.getValue (Keys::series, "boost, crunch, lead"), false);
    seriesEditor.onTextChange = [this] { settings.setValue (Keys::series, seriesEditor.getText()); refreshSeries(); };

    settingBox.onChange = [this]
    {
        settingHint.setText (hintFor (currentSetting()), dontSendNotification);
        updateButtons();
    };

    notesEditor.setTextToShowWhenEmpty ("e.g. Vol 1h, Drive 10h, Tone 12h, mode OD (take a photo too)", Theme::dimText);
    notesEditor.onReturnKey = [this] { if (startButton.isEnabled()) startCapture(); };

    resultText.setMultiLine (true);
    resultText.setReadOnly (true);
    resultText.setCaretVisible (false);
    resultText.setScrollbarsShown (true);
    for (auto* editor : { &nameEditor, &seriesEditor, &notesEditor, &resultText })
        editor->onEscapeKey = [this] { engine.panic(); };

    levelSlider.setSliderStyle (Slider::LinearHorizontal);
    levelSlider.setTextBoxStyle (Slider::TextBoxRight, false, 70, 22);
    levelSlider.setRange (CaptureCalibration::minLevelDb, 0.0, 0.5);
    levelSlider.setTextValueSuffix (" dB");
    levelSlider.setValue (settings.getDoubleValue (Keys::level, 0.0), dontSendNotification);
    levelSlider.setTooltip ("Set by Measure guitar + Measure send. 0 dB plays the file as it is.");
    levelSlider.onValueChange = [this]
    {
        settings.setValue (Keys::level, levelSlider.getValue());
        calibration.setManual (true);
        applyCalibration();
    };

    outputBox.onChange = [this] { settings.setValue (Keys::output, outputBox.getText()); refreshCalibrationRoute(); };
    returnBox.onChange = [this] { settings.setValue (Keys::ret, returnBox.getText()); refreshCalibrationRoute(); };

    guitarButton.setTooltip ("Guitar in the return input: play your hardest for 10 s (nothing is heard meanwhile)");
    sendButton.setTooltip ("The cable that will feed the pedal, plugged into the return input: plays a 1 kHz tone "
                           "for 2 s and measures what arrives");
    chooseButton.onClick = [this] { chooseInput(); };
    guitarButton.onClick = [this] { startProbe (Probe::guitar); };
    sendButton.onClick = [this] { startProbe (Probe::send); };
    startButton.onClick = [this] { startCapture(); };
    cancelButton.onClick = [this] { cancelCapture ("Cancelled."); };
    folderButton.onClick = [this]
    {
        const auto folder = takeFolder.isDirectory() ? takeFolder : captureDirectory();
        folder.createDirectory();
        folder.revealToUser();
    };

    if (capture.hasInput())
    {
        inputFileLabel.setText (capture.getInputFile().getFullPathName(), dontSendNotification);
        inputPeakDb = ReampCapture::peakDb (capture.getInput());
    }
    else if (const File saved (settings.getValue (Keys::inputFile)); saved.existsAsFile())
    {
        loadInput (saved);
    }

    refreshSeries();
    refreshChannels();
    deviceManager.addChangeListener (this);
    updateButtons();
    setSize (740, 700);
    setWantsKeyboardFocus (true);
    startTimerHz (15);
}

CaptureComponent::~CaptureComponent()
{
    deviceManager.removeChangeListener (this);

    capture.cancel();   // A take and its pending result belong to this window.
    capture.reset();
}

void CaptureComponent::chooseInput()
{
    const File start (settings.getValue (Keys::inputFile, File::getSpecialLocation (File::userDocumentsDirectory)
                                                              .getFullPathName()));
    fileChooser = std::make_unique<FileChooser> ("NAM standard input file (input.wav)", start, "*.wav");
    fileChooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
                              [this] (const FileChooser& chooser)
                              {
                                  if (const auto file = chooser.getResult(); file.existsAsFile())
                                      loadInput (file);
                              });
}

void CaptureComponent::loadInput (const File& file)
{
    if (const auto error = capture.loadInput (file); error.isNotEmpty())
    {
        resultText.setText (error);
        return;
    }

    settings.setValue (Keys::inputFile, file.getFullPathName());
    inputFileLabel.setText (file.getFullPathName(), dontSendNotification);
    inputPeakDb = ReampCapture::peakDb (capture.getInput());

    const auto seconds = (double) capture.getInputLength() / capture.getInputRate();
    const auto v3 = ReampCapture::analyse (capture.getInput(), capture.getInput(), capture.getInputRate()).looksLikeNamV3;
    resultText.setText (file.getFileName() + ": " + String (seconds, 1) + " s at " + String (capture.getInputRate(), 0)
                        + " Hz, peak " + String (*inputPeakDb, 1) + " dBFS. "
                        + (v3 ? "This is NAM's v3 input: each take will be checked like the trainer does."
                              : "This does not look like NAM's v3 input (48 kHz): takes are recorded, "
                                "but the latency and repeat checks are skipped."));
    applyCalibration();
    updateButtons();
}

void CaptureComponent::refreshChannels()
{
    auto fill = [] (ComboBox& box, const StringArray& names, const BigInteger& active, const String& wanted, int fallback)
    {
        box.clear (dontSendNotification);

        for (int i = 0; i < names.size(); ++i)
            if (active[i])
                box.addItem (names[i], i + 1);

        for (int i = 0; i < box.getNumItems(); ++i)
            if (box.getItemText (i) == wanted)
                return box.setSelectedItemIndex (i, dontSendNotification);

        box.setSelectedItemIndex (jmin (fallback, box.getNumItems() - 1), dontSendNotification);
    };

    if (auto* device = deviceManager.getCurrentAudioDevice())
    {
        fill (outputBox, device->getOutputChannelNames(), device->getActiveOutputChannels(),
              settings.getValue (Keys::output), 0);
        // The pedal usually comes back on the second input (iD4: the front DI input)
        fill (returnBox, device->getInputChannelNames(), device->getActiveInputChannels(),
              settings.getValue (Keys::ret), 1);
    }
    else
    {
        outputBox.clear (dontSendNotification);
        returnBox.clear (dontSendNotification);
    }
    refreshCalibrationRoute();
}

void CaptureComponent::refreshCalibrationRoute()
{
    String route;
    if (auto* device = deviceManager.getCurrentAudioDevice())
    {
        const auto setup = deviceManager.getAudioDeviceSetup();
        const Array<var> parts { device->getTypeName(), device->getName(), setup.inputDeviceName, setup.outputDeviceName,
                                 returnBox.getSelectedId(), returnBox.getText(), outputBox.getSelectedId(), outputBox.getText() };
        route = JSON::toString (var (parts), true);
    }
    calibration.selectRoute (route);
    applyCalibration();
}

void CaptureComponent::refreshSeries()
{
    const auto previous = currentSetting();
    const auto items = splitSeries (seriesEditor.getText());
    settingBox.clear (dontSendNotification);

    for (int i = 0; i < items.size(); ++i)
        settingBox.addItem (items[i], i + 1);

    const auto keep = items.indexOf (previous);
    settingBox.setSelectedItemIndex (keep >= 0 ? keep : 0, dontSendNotification);
    settingHint.setText (hintFor (currentSetting()), dontSendNotification);
    updateButtons();
}

String CaptureComponent::currentSetting() const
{
    return settingBox.getSelectedItemIndex() >= 0 ? settingBox.getText() : String();
}

void CaptureComponent::changeListenerCallback (ChangeBroadcaster*)
{
    if (! capture.isRunning() && ! capture.isFinished())
        refreshChannels();

    updateButtons();
}

String CaptureComponent::describeDevice() const
{
    if (auto* device = deviceManager.getCurrentAudioDevice())
        return device->getTypeName() + ": " + device->getName() + ", " + String (device->getCurrentSampleRate(), 0)
             + " Hz, " + String (device->getCurrentBufferSizeSamples()) + " samples";

    return "no device";
}

bool CaptureComponent::channelsChosen (bool needOutput)
{
    refreshChannels();
    if (engine.isPanicHeld())
    {
        resultText.setText ("Panic is active. Unmute the rig before starting a measurement or take.");
        return false;
    }

    if (deviceManager.getCurrentAudioDevice() == nullptr)
    {
        resultText.setText ("No audio device is running (Audio Settings).");
        return false;
    }

    if ((needOutput && outputBox.getSelectedItemIndex() < 0) || returnBox.getSelectedItemIndex() < 0)
    {
        resultText.setText ("Choose the test output and the return input. Enable more channels in "
                            "Audio Settings if one is missing.");
        return false;
    }

    return true;
}

void CaptureComponent::startProbe (Probe kind)
{
    if (! channelsChosen (kind == Probe::send))
        return;

    auto* device = deviceManager.getCurrentAudioDevice();
    const auto rate = device->getCurrentSampleRate();

    ReampCapture::Settings s;
    s.outputChannel = outputBox.getSelectedItemIndex();
    s.returnChannel = returnBox.getSelectedItemIndex();

    auto signal = kind == Probe::guitar
                    ? std::vector<float> ((size_t) (guitarSeconds * rate), 0.0f)
                    : ReampCapture::makeSine (rate, ReampCapture::probeSineSeconds, ReampCapture::probeSineDb);

    if (const auto error = capture.startProbe (std::move (signal), s, rate); error.isNotEmpty())
        return resultText.setText (error);

    probeRate = rate;
    probe = kind;
    progress = 0.0;
    resultText.setText (kind == Probe::guitar
                          ? "Listening on " + returnBox.getText() + " for 10 s: play your hardest now "
                            "(full chords, hard picking, on your loudest pickup). Nothing is heard meanwhile."
                          : "Playing a 1 kHz tone out of " + outputBox.getText() + " for 2 s and measuring it on "
                            + returnBox.getText() + ". The send cable must be plugged into that input.");
    updateButtons();
}

void CaptureComponent::finishProbe()
{
    const auto& recording = capture.getRecording();
    const auto kind = probe;
    probe = Probe::none;
    String text;

    if (capture.wasReturnMissing())
    {
        text = "The return input was not delivered by the device: nothing measured.";
    }
    else if (kind == Probe::guitar)
    {
        const auto peak = ReampCapture::peakDb (recording);

        if (peak < -40.0f)
            text = "Hardly any guitar heard (peak " + String (peak, 1) + " dBFS): is the guitar plugged into "
                   + returnBox.getText() + " and its volume up? Nothing changed.";
        else if (peak >= Decibels::gainToDecibels (ReampCapture::clipLevel))
            text = "The guitar CLIPPED the input: turn the input gain down, then measure the guitar again "
                   "(and the send after it). Nothing changed.";
        else
        {
            calibration.setGuitarPeak (peak);
            text = "Guitar peak " + String (peak, 1) + " dBFS. Keep the input gain where it is from now on.";

            if (! calibration.sendGain)
                text << " Next: plug the send cable into " << returnBox.getText() << " and press Measure send.";
        }
    }
    else
    {
        const auto level = ReampCapture::sineLevelDb (recording, probeRate);
        const auto peak = ReampCapture::peakDb (recording);

        if (peak >= Decibels::gainToDecibels (ReampCapture::clipLevel))
            text = "The send CLIPPED the input: turn the interface's volume knob down (or add a pad), then "
                   "measure the send again. Nothing changed.";
        else if (level < -70.0f)
            text = "No clear 1 kHz tone came back: is the cable from " + outputBox.getText() + " plugged into " + returnBox.getText()
                   + ", and the volume knob up? Nothing changed.";
        else
        {
            calibration.setSendGain (level - ReampCapture::probeSineDb);
            text = "Send measured: a tone played at " + String (ReampCapture::probeSineDb, 0) + " dBFS arrives at "
                 + String (level, 1) + " dBFS (" + db (*calibration.sendGain) + "). Do not touch the volume knob from now on.";
        }
    }

    capture.reset();
    applyCalibration();
    resultText.setText (text + "\n" + calStatus.getText());
    updateButtons();
}

void CaptureComponent::applyCalibration()
{
    if (! calibration.guitarPeak || ! calibration.sendGain)
    {
        calStatus.setText (String (calibration.guitarPeak ? "Guitar measured" : "Guitar not measured") + ", "
                           + (calibration.sendGain ? "send measured" : "send not measured")
                           + ". Without both, set the test level by hand.",
                           dontSendNotification);
        return;
    }

    if (! inputPeakDb)
    {
        calStatus.setText ("Guitar peak " + String (*calibration.guitarPeak, 1) + " dBFS, send " + db (*calibration.sendGain)
                           + ". Choose the input file to set the test level.", dontSendNotification);
        return;
    }

    const auto wanted = *calibration.targetLevel (inputPeakDb);
    String text = "Guitar peak " + String (*calibration.guitarPeak, 1) + " dBFS, send " + db (*calibration.sendGain) + ": ";

    if (const auto rounded = calibration.sliderLevel (inputPeakDb))
    {
        levelSlider.setValue (*rounded, dontSendNotification);
        settings.setValue (Keys::level, *rounded);
        text << "test level set to " << String (*rounded, 1) << " dB, so the pedal sees the guitar's level.";
    }
    else if (calibration.manual)
    {
        text << "the level for the guitar's level would be " << String (wanted, 1) << " dB (moved by hand).";
    }
    else if (wanted > 0.0f)
        text << "the send is " << String (wanted, 1) << " dB too quiet. Turn the volume knob UP about that much "
             << "(or use a smaller pad), then Measure send again.";
    else
        text << "the send is " << String (CaptureCalibration::minLevelDb - wanted, 1) << " dB too hot. Turn the volume knob DOWN "
             << "about that much (or add a pad), then Measure send again.";

    calStatus.setText (text, dontSendNotification);
}

void CaptureComponent::startCapture()
{
    if (! channelsChosen (true))
        return;

    auto* device = deviceManager.getCurrentAudioDevice();
    ReampCapture::Settings s;
    s.outputChannel = outputBox.getSelectedItemIndex();
    s.returnChannel = returnBox.getSelectedItemIndex();
    s.levelDb = (float) levelSlider.getValue();

    takePedal = nameEditor.getText().trim();
    takeSetting = currentSetting();
    takeSettingIndex = settingBox.getSelectedItemIndex();
    takeName = File::createLegalFileName (takePedal + (takePedal.isNotEmpty() && takeSetting.isNotEmpty() ? "_" : "")
                                          + takeSetting);

    if (takeName.isEmpty())
        takeName = "capture";

    takeNotes = notesEditor.getText().trim();
    takeDevice = describeDevice();

    if (const auto error = capture.start (s, device->getCurrentSampleRate()); error.isNotEmpty())
        return resultText.setText (error);

    probe = Probe::none;
    takeFolder = captureDirectory().getNonexistentChildFile (
        takeName + Time::getCurrentTime().formatted ("_%Y-%m-%d_%H-%M-%S"), {}, false);
    takePeak = 0.0f;
    resultText.setText ("Capturing " + takeName + ": " + outputBox.getText() + " -> pedal -> " + returnBox.getText()
                        + ". Keep everything as it is until it ends.");
    updateButtons();
}

void CaptureComponent::cancelCapture (const String& why)
{
    capture.cancel();
    probe = Probe::none;
    progress = 0.0;
    resultText.setText (why + " Nothing was saved.");
    updateButtons();
}

void CaptureComponent::timerCallback()
{
    const auto peak = capture.popReturnPeak();
    shownPeak = jmax (peak, shownPeak * 0.8f);
    returnMeter.setText ("Return " + dbfs (shownPeak), dontSendNotification);
    returnMeter.setColour (Label::textColourId, shownPeak >= ReampCapture::clipLevel ? Theme::danger
                                                : shownPeak > 0.5f ? Theme::warn : Theme::text);

    if (capture.wasStoppedByPanic())
    {
        capture.reset();
        cancelCapture ("PANIC: output cut.");
    }
    else if (capture.wasInterrupted() && (capture.isRunning() || capture.isFinished()))
    {
        cancelCapture ("STOPPED: the audio device stopped or restarted.");
        capture.reset();
        refreshChannels();
    }
    else if (capture.isRunning())
    {
        takePeak = jmax (takePeak, peak);
        progress = capture.getProgress();
    }
    else if (capture.isFinished())
    {
        progress = 1.0;

        if (capture.isProbe())
            finishProbe();
        else
            finishCapture();
        refreshChannels();
    }
}

void CaptureComponent::finishCapture()
{
    const auto& output = capture.getRecording();
    auto analysis = ReampCapture::analyse (capture.getInput(), output, capture.getInputRate());

    if (capture.wasReturnMissing())
        analysis.problems.insert (0, "the return input was not delivered by the device");

    const auto wav = takeFolder.getChildFile ("output.wav");
    const auto writeError = ReampCapture::writeWav (wav, output, capture.getInputRate());

    if (writeError.isNotEmpty())
        analysis.problems.add ("output.wav: " + writeError);

    const auto testLevel = capture.getSettings().levelDb;
    const auto iD4 = takeDevice.containsIgnoreCase ("iD4");

    // capture.json: what is needed to train and to calibrate the levels later
    auto* root = new DynamicObject();
    root->setProperty ("app", "neoul re-amp capture");
    root->setProperty ("created", Time::getCurrentTime().toISO8601 (true));
    root->setProperty ("name", takeName);
    root->setProperty ("pedal", takePedal);
    root->setProperty ("setting", takeSetting);
    root->setProperty ("knobNotes", takeNotes);
    root->setProperty ("inputFile", capture.getInputFile().getFullPathName());
    root->setProperty ("inputLooksLikeNamV3", analysis.looksLikeNamV3);
    root->setProperty ("sampleRate", capture.getInputRate());
    root->setProperty ("samples", (int64) output.size());
    root->setProperty ("device", takeDevice);
    root->setProperty ("testOutput", outputBox.getText());
    root->setProperty ("returnInput", returnBox.getText());
    root->setProperty ("testLevelDb", testLevel);

    // Levels, relative to the return input's full scale (dBFS) and, for the iD4, in dBu
    auto* levels = new DynamicObject();
    levels->setProperty ("setFromMeasurements", calibration.sliderLevel (inputPeakDb) == testLevel);

    if (inputPeakDb)
        levels->setProperty ("inputFilePeakDbfs", *inputPeakDb);
    if (calibration.guitarPeak)
        levels->setProperty ("guitarPeakDbfs", *calibration.guitarPeak);

    if (calibration.sendGain)
    {
        levels->setProperty ("sendGainDb", *calibration.sendGain);
        // Where a full-scale sample of the input file arrives at the pedal
        levels->setProperty ("pedalInputFullScaleDbfs", testLevel + *calibration.sendGain);

        if (iD4)
        {
            // NAM metadata: input = the dBu at the pedal for 0 dBFS in the file, output = the
            // return input's full scale. The iD4 is 0 dBFS = +12 dBu on both (as calibrated in this app).
            levels->setProperty ("namInputLevelDbu", 12.0f + testLevel + *calibration.sendGain);
            levels->setProperty ("namOutputLevelDbu", 12.0f);
        }
    }

    if (iD4)
        levels->setProperty ("note", "iD4: 0 dBFS = +12 dBu on the outputs and the DI input. Valid while the input "
                                     "gain and the volume knob stay where they were when measured.");

    root->setProperty ("levels", var (levels));

    auto* checks = new DynamicObject();
    checks->setProperty ("passed", analysis.passed());
    checks->setProperty ("peakDbfs", Decibels::gainToDecibels (analysis.peak, -150.0f));
    checks->setProperty ("clippedSamples", analysis.clippedSamples);

    if (analysis.noiseFloor)
        checks->setProperty ("noiseDbfs", Decibels::gainToDecibels (*analysis.noiseFloor, -150.0f));
    if (analysis.latencySamples)
        checks->setProperty ("latencySamples", *analysis.latencySamples);
    if (analysis.replicateEsr)
        checks->setProperty ("replicateEsr", *analysis.replicateEsr);

    checks->setProperty ("problems", analysis.problems.joinIntoString ("\n"));
    checks->setProperty ("notes", analysis.notes.joinIntoString ("\n"));
    root->setProperty ("checks", var (checks));

    const auto json = takeFolder.getChildFile ("capture.json");
    const auto jsonWritten = json.replaceWithText (JSON::toString (var (root)));

    // What the user reads
    String text;
    text << (analysis.passed() ? "OK - ready for training: " : "PROBLEM - capture this setting again: ") << takeName << "\n";
    text << "Return peak " << dbfs (analysis.peak);

    if (analysis.latencySamples)
        text << ", delay " << *analysis.latencySamples << " samples ("
             << String (1000.0 * *analysis.latencySamples / capture.getInputRate(), 2) << " ms)";
    if (analysis.noiseFloor)
        text << ", noise " << dbfs (*analysis.noiseFloor);
    if (analysis.replicateEsr)
        text << ", repeat ESR " << String (*analysis.replicateEsr, 5);

    text << "\n";

    for (auto& p : analysis.problems)
        text << "- " << p << "\n";
    for (auto& n : analysis.notes)
        text << "  note: " << n << "\n";

    text << (writeError.isEmpty() ? "Saved: " + wav.getFullPathName() : String ("output.wav NOT saved")) << "\n";

    if (! jsonWritten)
        text << "capture.json NOT written\n";

    // Series: an OK take moves on to the next setting
    if (analysis.passed() && writeError.isEmpty() && takeSettingIndex >= 0
        && settingBox.getSelectedItemIndex() == takeSettingIndex)
    {
        if (takeSettingIndex + 1 < settingBox.getNumItems())
        {
            settingBox.setSelectedItemIndex (takeSettingIndex + 1);
            notesEditor.clear();
            const auto hint = hintFor (currentSetting());
            text << "\nNEXT: set the pedal for '" << currentSetting() << "'" << (hint.isNotEmpty() ? " (" + hint + ")" : String())
                 << ", write the knobs in Knob notes, take a photo, then press Enter or Capture.";
            notesEditor.grabKeyboardFocus();
        }
        else
        {
            text << "\nAll " << settingBox.getNumItems() << " settings of " << (takePedal.isNotEmpty() ? takePedal : String ("this pedal"))
                 << " are done. Next pedal: change the pedal name and choose the first setting.";
        }
    }

    resultText.setText (text);
    Logger::writeToLog ("Capture " + takeName + ": " + text);
    capture.reset();
    updateButtons();
}

void CaptureComponent::updateButtons()
{
    const auto running = capture.isRunning();
    const auto device = deviceManager.getCurrentAudioDevice() != nullptr;
    const auto setting = currentSetting();

    startButton.setButtonText (setting.isNotEmpty() ? "Capture '" + setting + "'" : String ("Start capture"));
    startButton.setEnabled (! running && capture.hasInput() && device);
    guitarButton.setEnabled (! running && device);
    sendButton.setEnabled (! running && device);
    cancelButton.setEnabled (running);
    chooseButton.setEnabled (! running);

    for (auto* c : std::initializer_list<Component*> { &nameEditor, &seriesEditor, &settingBox, &notesEditor,
                                                       &outputBox, &returnBox, &levelSlider })
        c->setEnabled (! running);
}

bool CaptureComponent::keyPressed (const KeyPress& key)
{
    if (key == KeyPress::escapeKey)
    {
        engine.panic();
        return true;
    }

    if (key == KeyPress::returnKey && startButton.isEnabled())
    {
        startCapture();
        return true;
    }

    return false;
}

void CaptureComponent::paint (Graphics& g)
{
    g.fillAll (Theme::panel);
}

void CaptureComponent::resized()
{
    auto area = getLocalBounds().reduced (14);
    help.setBounds (area.removeFromTop (112));
    area.removeFromTop (6);

    auto row = [&] (int height) { auto r = area.removeFromTop (height); area.removeFromTop (6); return r; };
    constexpr int labelWidth = 120;

    {
        auto r = row (26);
        inputLabel.setBounds (r.removeFromLeft (labelWidth));
        chooseButton.setBounds (r.removeFromRight (90));
        inputFileLabel.setBounds (r.reduced (4, 0));
    }
    {
        auto r = row (26);
        outLabel.setBounds (r.removeFromLeft (labelWidth));
        outputBox.setBounds (r.removeFromLeft (180));
        r.removeFromLeft (16);
        returnLabel.setBounds (r.removeFromLeft (110));
        returnBox.setBounds (r.removeFromLeft (180));
    }
    {
        auto r = row (26);
        calLabel.setBounds (r.removeFromLeft (labelWidth));
        guitarButton.setBounds (r.removeFromLeft (130));
        r.removeFromLeft (8);
        sendButton.setBounds (r.removeFromLeft (130));
    }
    {
        auto r = row (36);
        r.removeFromLeft (labelWidth);
        calStatus.setBounds (r);
    }
    {
        auto r = row (26);
        levelLabel.setBounds (r.removeFromLeft (labelWidth));
        levelSlider.setBounds (r.removeFromLeft (300));
    }
    {
        auto r = row (26);
        nameLabel.setBounds (r.removeFromLeft (labelWidth));
        nameEditor.setBounds (r.removeFromLeft (220));
        r.removeFromLeft (16);
        seriesLabel.setBounds (r.removeFromLeft (70));
        seriesEditor.setBounds (r);
    }
    {
        auto r = row (26);
        settingLabel.setBounds (r.removeFromLeft (labelWidth));
        settingBox.setBounds (r.removeFromLeft (160));
        r.removeFromLeft (10);
        settingHint.setBounds (r);
    }
    {
        auto r = row (26);
        notesLabel.setBounds (r.removeFromLeft (labelWidth));
        notesEditor.setBounds (r);
    }
    {
        auto r = row (30);
        startButton.setBounds (r.removeFromLeft (150));
        r.removeFromLeft (8);
        cancelButton.setBounds (r.removeFromLeft (90));
        r.removeFromLeft (8);
        folderButton.setBounds (r.removeFromLeft (110));
        r.removeFromLeft (16);
        returnMeter.setBounds (r);
    }

    progressBar.setBounds (row (20));
    resultText.setBounds (area);
}

} // namespace eg
