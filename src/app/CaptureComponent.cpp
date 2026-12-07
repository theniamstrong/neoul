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
    static constexpr auto driveSession = "captureDriveSession";
    static constexpr auto capturePedal = "captureKnobPedal";
}

namespace
{
    constexpr double guitarSeconds = 10.0;
    // A session made before the pedal list (Gain and Tone of any pedal)
    const StringArray legacyHoldout { "g2.5_t2.5", "g7.5_t7.5" };
    const StringArray legacyPlan { "g0_t0", "g0_t5", "g0_t10", "g5_t10", "g5_t5", "g5_t0",
                                   "g10_t0", "g10_t5", "g10_t10", legacyHoldout[0], legacyHoldout[1] };

    String ko (const char* text) { return String::fromUTF8 (text); }

    // A plan label such as "g5_t2.5" as knob positions, 0 (fully left) to 1 (fully right)
    Point<float> drivePosition (const String& label)
    {
        const auto gain = label.fromFirstOccurrenceOf ("g", false, false).upToFirstOccurrenceOf ("_", false, false);
        const auto tone = label.fromLastOccurrenceOf ("t", false, false);
        return { (float) gain.getDoubleValue() / 10.0f, (float) tone.getDoubleValue() / 10.0f };
    }

    // A pedal knob turns about 300 degrees: fully left at seven o'clock, the middle at twelve, fully right at five
    float knobAngle (float position) { return MathConstants<float>::pi * 5.0f / 3.0f * (position - 0.5f); }

    String clockText (float position)
    {
        const auto halfHours = roundToInt ((12.0 + knobAngle (position) * 6.0 / MathConstants<double>::pi) * 2.0);
        const auto hour = (halfHours / 2 - 1) % 12 + 1;
        return String (hour) + ko (halfHours % 2 != 0 ? "시 반" : "시");
    }


    // The take checks (ReampCapture) in plain words
    String plainProblem (const String& p)
    {
        if (p.startsWith ("CLIPPED"))
            return ko ("소리가 찌그러졌습니다(클리핑). 페달 Volume, 인터페이스 입력 게인 또는 테스트 레벨을 낮추세요.");
        if (p.startsWith ("NO SIGNAL"))
            return ko ("리턴 입력에 소리가 없습니다. 케이블, 페달 전원과 스위치, 리턴 입력 선택을 확인하세요.");
        if (p.startsWith ("the repeat"))
            return ko ("처음과 끝에 같은 소리를 보냈는데 다르게 돌아왔습니다. 잡음·험, 노브를 건드림, 소리 끊김 중 하나입니다.");
        if (p.startsWith ("the latency blips"))
            return ko ("타이밍 신호가 돌아오지 않았습니다. 리턴 소리가 너무 작거나 잡음이 큽니다.");
        if (p.startsWith ("the return arrives before"))
            return ko ("리턴이 테스트 신호보다 먼저 왔습니다. 고른 리턴 입력이 페달이 꽂힌 입력이 아닙니다.");
        if (p.startsWith ("the return input was not delivered"))
            return ko ("오디오 장치가 리턴 입력을 보내지 않았습니다.");
        if (p.startsWith ("the recording is"))
            return ko ("녹음 길이가 테스트 신호와 다릅니다.");
        if (p.startsWith ("the return peaks at"))
            return ko ("리턴이 찌그러지기 직전까지 큽니다.");
        if (p.startsWith ("noise between"))
            return ko ("잡음이 큰 편입니다. 잡음도 페달 소리와 함께 학습됩니다.");
        if (p.startsWith ("the input is not NAM"))
            return ko ("NAM 표준 입력이 아니라 타이밍·반복 검사를 건너뛰었습니다.");
        return p;
    }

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

        if (s.contains ("boost")) return ko ("Gain 낮게, Level 높게, Tone은 평소대로");
        if (s.contains ("crunch")) return ko ("Gain 가운데, Level은 켜고 끌 때 크기가 같게");
        if (s.contains ("lead")) return ko ("Gain 높게, Level은 켜고 끌 때 크기가 같게");
        return {};
    }

    String rangeKey (const CapturePedal& pedal, const String& knob) { return "captureMin|" + pedal.id + "|" + knob; }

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

String CaptureComponent::driveHint (int step) const
{
    if (! isPositiveAndBelow (step, drivePlan.size()))
        return ko ("녹음 완료");
    const auto p = drivePosition (drivePlan[step]);
    String text = String (step + 1) + " / " + String (drivePlan.size())
                + (driveHoldout.contains (drivePlan[step]) ? ko ("   검증") : ko ("   학습"));
    for (int k = 0; k < controlNames.size(); ++k)
        text << "     " << controlNames[k] << " " << roundToInt (100 * (k == 0 ? p.x : p.y)) << "%";
    return text;
}

String CaptureComponent::knobSetting (int step) const
{
    // Every control of the pedal for one position, as the take records it
    const auto p = drivePosition (drivePlan[step]);
    StringArray parts;
    if (sessionPedal != nullptr)
    {
        int turnedIndex = 0;
        for (const auto& c : sessionPedal->controls)
        {
            const auto value = c.fixed.isNotEmpty() ? c.fixed
                             : [&] { const auto v = turnedIndex++ == 0 ? p.x : p.y;
                                     return String (roundToInt (100 * v)) + "% (" + clockText (v) + ")"; }();
            parts.add (c.name + " " + value);
        }
    }
    else
        for (int k = 0; k < controlNames.size(); ++k)
            parts.add (controlNames[k] + " " + String (roundToInt (100 * (k == 0 ? p.x : p.y))) + "%");
    return parts.joinIntoString (", ");
}

File CaptureComponent::dataFolder() const
{
    return settings.getFile().getParentDirectory();
}

File CaptureComponent::modelFile() const
{
    return driveFolder.getChildFile (modelName.isNotEmpty() ? modelName : String ("Drive.nam"));
}

CaptureComponent::CaptureComponent (AudioDeviceManager& dm, AudioEngine& e, PropertiesFile& s)
    : deviceManager (dm), engine (e), capture (e.getReampCapture()), settings (s), calibration (s)
{
    help.setText (ko ("1. NAM 입력 파일(input.wav, 48 kHz)을 고르세요.\n"
                      "2. 레벨은 장소·배선마다 한 번: 기타를 리턴 입력에 꽂고 '기타 재기'를 누른 뒤 10초 동안 가장 세게 치세요. "
                      "그다음 페달에 넣을 케이블(패드가 있으면 패드까지)을 리턴 입력에 꽂고 '송출 재기'를 누르세요. "
                      "테스트 레벨이 저절로 맞춰집니다. 그 뒤로는 입력 게인과 볼륨 노브를 건드리지 마세요.\n"
                      "3. 테스트 출력 → 페달 → 리턴 입력으로 연결하고 헤드폰·스피커를 줄인 뒤, 페달을 맞추고 캡처(또는 Enter)를 누르세요. "
                      "한 번에 약 3분이고, 통과하면 다음 세팅으로 넘어갑니다."),
                  dontSendNotification);
    help.setColour (Label::textColourId, Theme::text);
    standardHelp = help.getText();
    help.setFont (FontOptions (13.0f));
    help.setJustificationType (Justification::topLeft);
    addAndMakeVisible (help);

    styleLabel (inputLabel, ko ("NAM 입력 파일"));
    styleLabel (nameLabel, ko ("페달 이름"));
    styleLabel (seriesLabel, ko ("세팅"));
    styleLabel (settingLabel, ko ("지금 녹음할 세팅"));
    styleLabel (settingHint, {});
    styleLabel (notesLabel, ko ("노브 메모"));
    styleLabel (outLabel, ko ("테스트 출력"));
    styleLabel (returnLabel, ko ("리턴 입력"));
    styleLabel (calLabel, ko ("레벨"));
    styleLabel (levelLabel, ko ("테스트 레벨"));
    styleLabel (inputFileLabel, ko ("(없음)"));
    guitarButton.setButtonText (ko ("기타 재기"));
    sendButton.setButtonText (ko ("송출 재기"));
    cancelButton.setButtonText (ko ("취소"));
    folderButton.setButtonText (ko ("폴더 열기"));
    addChildComponent (raiseButton);
    raiseButton.onClick = [this] { raiseStart(); };
    restoreButton.setButtonText (ko ("첫 설정으로 복원"));
    addChildComponent (restoreButton);
    restoreButton.onClick = [this]
    {
        const auto select = [] (ComboBox& box, const String& text)
        {
            for (int i = 0; i < box.getNumItems(); ++i)
                if (box.getItemText (i) == text)
                    return box.setSelectedItemIndex (i, sendNotification);
        };
        select (outputBox, restoreOutput);
        select (returnBox, restoreReturn);
        levelSlider.setValue (restoreLevel, sendNotification);
        restoreButton.setVisible (false);
        setVerdict (ko ("테스트 출력 · 리턴 입력 · 테스트 레벨을 첫 녹음 값으로 되돌렸습니다 · 녹음을 누르세요"), Theme::ok);
        resultText.clear();
    };
    chooseButton.setButtonText (ko ("고르기…"));
    verdict.setFont (FontOptions (17.0f, Font::bold));
    verdict.setJustificationType (Justification::centredLeft);
    verdict.setMinimumHorizontalScale (1.0f);
    addChildComponent (verdict);
    for (auto* b : { &startButton, &trainButton })
    {
        b->setColour (TextButton::buttonColourId, Theme::accent);
        b->setColour (TextButton::textColourOffId, Theme::accentInk);
    }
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

    nameEditor.setTextToShowWhenEmpty (ko ("예: 드라이브 페달"), Theme::dimText);
    nameEditor.setText (settings.getValue (Keys::pedal), false);
    nameEditor.onTextChange = [this] { settings.setValue (Keys::pedal, nameEditor.getText()); updateButtons(); };

    seriesEditor.setTextToShowWhenEmpty (ko ("쉼표로 구분. 비우면 페달 이름으로 한 번만"), Theme::dimText);
    seriesEditor.setText (settings.getValue (Keys::series, "boost, crunch, lead"), false);
    seriesEditor.onTextChange = [this] { settings.setValue (Keys::series, seriesEditor.getText()); refreshSeries(); };

    settingBox.onChange = [this]
    {
        settingHint.setText (driveFolder == File() ? hintFor (currentSetting()) : driveHint (accepted.size()),
                             dontSendNotification);
        updateButtons();
    };

    notesEditor.setTextToShowWhenEmpty (ko ("예: Vol 1시, Drive 10시, Tone 12시, 모드 OD (사진도 찍어 두세요)"), Theme::dimText);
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
    levelSlider.setTooltip (ko ("'기타 재기'와 '송출 재기'로 저절로 맞춰집니다. 0 dB는 파일을 그대로 내보냅니다."));
    levelSlider.onValueChange = [this]
    {
        settings.setValue (Keys::level, levelSlider.getValue());
        calibration.setManual (true);
        applyCalibration();
    };

    outputBox.onChange = [this] { settings.setValue (Keys::output, outputBox.getText()); refreshCalibrationRoute(); };
    returnBox.onChange = [this] { settings.setValue (Keys::ret, returnBox.getText()); refreshCalibrationRoute(); };

    guitarButton.setTooltip (ko ("기타를 리턴 입력에 꽂고 10초 동안 가장 세게 치세요(그동안 소리는 들리지 않습니다)"));
    sendButton.setTooltip (ko ("페달에 넣을 케이블을 리턴 입력에 꽂으세요. 1 kHz 소리를 2초 내보내고 돌아온 크기를 잽니다"));
    chooseButton.onClick = [this] { chooseInput(); };
    addAndMakeVisible (driveButton);
    addAndMakeVisible (trainButton);
    addAndMakeVisible (pedalBox);
    for (size_t i = 0; i < capturePedals (dataFolder()).size(); ++i)
    {
        const auto& pedal = capturePedals (dataFolder())[i];
        pedalBox.addItem (pedal.title() + "   (" + pedal.turned().joinIntoString (" · ") + ")", (int) i + 1);
    }
    pedalBox.setTextWhenNothingSelected (ko ("캡처할 페달 고르기"));
    pedalBox.setSelectedItemIndex (jmax (0, settings.getIntValue (Keys::capturePedal, 0)), dontSendNotification);
    pedalBox.onChange = [this] { settings.setValue (Keys::capturePedal, pedalBox.getSelectedItemIndex()); };
    driveButton.onClick = [this] { toggleDriveSession(); };
    trainButton.setButtonText (String::fromUTF8 ("모델 학습"));
    trainButton.onClick = [this] { trainDrive(); };
    guitarButton.onClick = [this] { startProbe (Probe::guitar); };
    sendButton.onClick = [this] { startProbe (Probe::send); };
    startButton.onClick = [this] { startCapture(); };
    cancelButton.onClick = [this] { cancelCapture (ko ("취소했습니다.")); };
    folderButton.onClick = [this]
    {
        const auto folder = driveFolder.isDirectory() ? driveFolder
                           : takeFolder.isDirectory() ? takeFolder : captureDirectory();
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
    const auto previousSession = settings.getValue (Keys::driveSession);
    if (previousSession.isNotEmpty())
        openDriveSession (File (previousSession));
    deviceManager.addChangeListener (this);
    updateButtons();
    setSize (780, 800);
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

    if (driveFolder == File())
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
        // By default the pedal comes back on the input the guitar is played through: the guitar measured there and
        // the gain it went through are then what a model trained from the takes will hear.
        fill (returnBox, device->getInputChannelNames(), device->getActiveInputChannels(),
              settings.getValue (Keys::ret), engine.getInputChannel());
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

bool CaptureComponent::saveDriveSession (const StringArray& takes)
{
    auto* data = new DynamicObject;
    var manifest (data);
    data->setProperty ("pedal", pedalTitle);
    if (sessionPedal != nullptr)
    {
        data->setProperty ("pedalId", sessionPedal->id);
        auto* fixed = new DynamicObject;
        for (const auto& c : sessionPedal->controls)
            if (c.fixed.isNotEmpty())
                fixed->setProperty (c.name, c.fixed);
        data->setProperty ("fixed", var (fixed));
    }
    Array<var> ranges;
    if (sessionPedal != nullptr)
        for (const auto& c : sessionPedal->controls)
            if (c.fixed.isEmpty())
            {
                auto* r = new DynamicObject;
                r->setProperty ("name", c.name);
                r->setProperty ("min", c.minPercent);
                r->setProperty ("max", c.maxPercent);
                ranges.add (var (r));
            }
    data->setProperty ("ranges", var (ranges));
    data->setProperty ("controls", var (controlNames));
    data->setProperty ("model", modelName);
    data->setProperty ("settings", var (drivePlan));
    data->setProperty ("holdout", var (driveHoldout));
    data->setProperty ("accepted", var (takes));
    return driveFolder.getChildFile ("session.json").replaceWithText (JSON::toString (manifest));
}

void CaptureComponent::adoptPedal (const CapturePedal* pedal, const String& title, const var& sessionRanges)
{
    if (pedal != nullptr)
    {
        activePedal = *pedal;
        sessionPedal = &activePedal;
        if (sessionRanges.isArray())
            activePedal.applyRanges (sessionRanges);
        else
            for (auto& c : activePedal.controls)
                if (c.fixed.isEmpty() && settings.containsKey (rangeKey (activePedal, c.name)))
                    c.minPercent = jlimit (0.0, 80.0, settings.getDoubleValue (rangeKey (activePedal, c.name)));
    }
    else
        sessionPedal = nullptr;

    pedal = sessionPedal;
    pedalTitle = pedal != nullptr ? pedal->title() : title;
    drivePlan = pedal != nullptr ? pedal->plan() : legacyPlan;
    driveHoldout = pedal != nullptr ? pedal->holdout() : legacyHoldout;
    controlNames = pedal != nullptr ? pedal->turned() : StringArray { "Gain", "Tone" };
    modelName = pedal != nullptr ? File::createLegalFileName (pedalTitle.replace (String::fromUTF8 (" · "), " ")) + ".nam"
                                 : String ("Drive.nam");
}

bool CaptureComponent::openDriveSession (const File& folder)
{
    const auto data = JSON::parse (folder.getChildFile ("session.json"));
    const auto list = data.getProperty ("accepted", var());
    const auto plan = data.getProperty ("settings", var());
    const auto name = data.getProperty ("pedal", "").toString();
    const auto* pedal = findCapturePedal (dataFolder(), data.getProperty ("pedalId", "").toString());
    const auto savedRanges = data.getProperty ("ranges", var());
    const auto ranges = savedRanges.isArray() ? savedRanges : var (Array<var>());   // an older session: the full travel
    CapturePedal candidate;
    if (pedal != nullptr)
    {
        candidate = *pedal;
        candidate.applyRanges (ranges);
    }
    const auto expected = pedal != nullptr ? candidate.plan() : legacyPlan;
    const auto input = folder.getChildFile ("input.wav");
    if (name.isEmpty() || ! list.isArray() || list.size() > expected.size() || ! plan.equalsWithSameType (var (expected))
        || ! input.existsAsFile())
    {
        resultText.setText (String::fromUTF8 ("캡처 세션을 읽을 수 없습니다. ") + folder.getFullPathName());
        return false;
    }
    if (const auto error = capture.loadInput (input); error.isNotEmpty())
    {
        resultText.setText (error);
        return false;
    }
    driveFolder = folder;
    adoptPedal (pedal, name, ranges);
    if (const auto saved = data.getProperty ("model", "").toString(); saved.isNotEmpty())
        modelName = saved;
    lastTrainingLog = {};
    accepted.clear();
    for (const auto& item : *list.getArray())
        accepted.add (item.toString());
    nameEditor.setText (pedalTitle, false);
    seriesEditor.setText (ko ("학습 ") + String (drivePlan.size() - 2) + ko ("곳 + 검증 2곳"), false);
    inputFileLabel.setText (String::fromUTF8 ("내장 테스트 신호 · 30초 · 48 kHz"), dontSendNotification);
    inputPeakDb = ReampCapture::peakDb (capture.getInput());
    applyCalibration();
    settingBox.clear (dontSendNotification);
    for (int i = 0; i < drivePlan.size(); ++i)
        settingBox.addItem (drivePlan[i], i + 1);
    settings.setValue (Keys::driveSession, folder.getFullPathName());
    showDriveStep();
    if (modelFile().existsAsFile())
    {
        setVerdict (ko ("학습 완료 · 드라이브 블록의 'NAM 파일 열기…'로 ") + modelName + ko ("을 여세요"), Theme::ok);
        resultText.setText (folder.getChildFile ("training.log").loadFileAsString().fromLastOccurrenceOf ("[{", true, false)
                            + "\n" + modelFile().getFullPathName());
    }
    else if (accepted.size() == drivePlan.size())
    {
        setVerdict (String (drivePlan.size()) + ko ("곳 녹음 완료 · '모델 학습'을 누르세요"), Theme::accent);
        resultText.clear();
    }
    else
    {
        setVerdict (accepted.isEmpty() ? ko ("먼저 연결하고 레벨을 맞춘 뒤, 위 그림대로 노브를 맞추고 녹음을 누르세요")
                                       : ko ("이어서 녹음합니다 · 위 그림대로 노브를 맞추고 녹음을 누르세요"), Theme::text);
        resultText.setText (sessionPedal != nullptr ? sessionPedal->note : String());
    }
    return true;
}

void CaptureComponent::showDriveStep()
{
    settingBox.setSelectedItemIndex (accepted.size() < drivePlan.size() ? accepted.size() : -1, dontSendNotification);
    settingHint.setText (driveHint (accepted.size()), dontSendNotification);
    updateButtons();
}

/** A take without signal at the first position of a knob that is at its left end: many knobs (a volume, a boost) are
    silent there. Offer to start those knobs 20 points higher, as long as no take is kept (the positions of the kept
    takes would no longer be the plan's). The raise is remembered on this PC for the next session of the pedal. */
void CaptureComponent::offerRaise (String& text)
{
    raiseTargets.clear();
    if (sessionPedal == nullptr || ! isPositiveAndBelow (takeSettingIndex, drivePlan.size()))
        return;

    if (! accepted.isEmpty())
    {
        text << ko ("\n이미 녹음을 마친 위치가 있어 범위를 바꿀 수 없습니다. 케이블 · 페달 전원 · 스위치를 확인하고 같은 위치를 다시 녹음하세요. "
                    "범위가 문제라면 '세션 나가기'로 나가 같은 페달을 새로 시작한 뒤 올리세요.");
        return;
    }

    raiseTargets = sessionPedal->raisedStarts (drivePlan[takeSettingIndex]);
    StringArray names;
    for (const auto& [knob, newMin] : raiseTargets)
        names.add (knob + " " + String (roundToInt (newMin)) + "%");

    if (raiseTargets.empty())
    {
        text << ko ("\n이 위치는 노브가 맨 왼쪽이 아닌데도 소리가 없습니다. 케이블 · 페달 전원 · 스위치를 확인하세요.");
        return;
    }

    raiseButton.setButtonText (ko ("시작 위치 올리기 (+20%)"));
    raiseButton.setVisible (true);
    restoreButton.setVisible (false);
    text << ko ("\n노브가 맨 왼쪽 끝에서 소리가 꺼지는 페달이면 '시작 위치 올리기'를 누르세요. ") << names.joinIntoString (", ")
         << ko ("부터 녹음하도록 위치를 다시 정합니다. 케이블 · 전원 · 스위치 문제라면 그것부터 확인하세요.");
}

void CaptureComponent::raiseStart()
{
    if (sessionPedal == nullptr || driveFolder == File() || ! accepted.isEmpty() || raiseTargets.empty())
        return;

    StringArray names;
    for (const auto& [knob, newMin] : raiseTargets)
    {
        activePedal.setMinPercent (knob, newMin);
        settings.setValue (rangeKey (activePedal, knob), newMin);
        names.add (knob + " " + String (roundToInt (newMin)) + "%");
    }

    drivePlan = activePedal.plan();
    driveHoldout = activePedal.holdout();
    saveDriveSession ({});
    settingBox.clear (dontSendNotification);
    for (int i = 0; i < drivePlan.size(); ++i)
        settingBox.addItem (drivePlan[i], i + 1);
    raiseTargets.clear();
    raiseButton.setVisible (false);
    showDriveStep();
    setVerdict (ko ("위치를 다시 정했습니다 · ") + names.joinIntoString (", ") + ko ("부터 · 노브를 맞추고 녹음을 누르세요"), Theme::ok);
    resultText.setText (ko ("이 PC는 다음에 이 페달을 시작할 때도 같은 위치부터 녹음합니다. 그래도 소리가 없으면 한 번 더 올릴 수 있습니다."));
    repaint();
}

void CaptureComponent::toggleDriveSession()
{
    if (driveFolder != File())
    {
        driveFolder = File();
        accepted.clear();
        settings.removeValue (Keys::driveSession);
        help.setText (standardHelp, dontSendNotification);
        seriesEditor.setText (settings.getValue (Keys::series, "boost, crunch, lead"), false);
        refreshSeries();
        const File previous (settings.getValue (Keys::inputFile));
        if (previous.existsAsFile())
            loadInput (previous);
        else
        {
            capture.clearInput();
            inputFileLabel.setText ("(none)", dontSendNotification);
            inputPeakDb.reset();
            applyCalibration();
        }
        resultText.setText (String::fromUTF8 ("캡처를 세션 폴더에 보관했습니다."));
        verdict.setVisible (false);
        updateButtons();
        return;
    }
    const auto chosen = pedalBox.getSelectedItemIndex();
    if (! isPositiveAndBelow (chosen, (int) capturePedals (dataFolder()).size()))
        return resultText.setText (ko ("캡처할 페달을 고르세요."));
    adoptPedal (&capturePedals (dataFolder())[(size_t) chosen], {});
    const auto folder = captureDirectory().getNonexistentChildFile (
        File::createLegalFileName (pedalTitle.replace (String::fromUTF8 (" · "), " "))
            + Time::getCurrentTime().formatted ("_%Y-%m-%d_%H-%M-%S"), {}, false);
    if (const auto error = ReampCapture::writeWav (folder.getChildFile ("input.wav"), ReampCapture::makeDriveInput(), 48000);
        error.isNotEmpty())
        return resultText.setText (error);
    driveFolder = folder;
    const bool saved = saveDriveSession ({});
    driveFolder = File();
    if (! saved)
        return resultText.setText (String::fromUTF8 ("세션 파일을 저장할 수 없습니다. ") + folder.getFullPathName());
    openDriveSession (folder);
}

void CaptureComponent::trainDrive()
{
    if (const auto model = modelFile(); model.existsAsFile())
    {
        model.revealToUser();
        return;
    }
    auto toolsDir = File::getSpecialLocation (File::currentExecutableFile).getSiblingFile ("conditional_drive");
    const auto script = toolsDir.getChildFile ("run_session.py");
    if (! script.existsAsFile())
        return resultText.setText (String::fromUTF8 ("학습기를 찾을 수 없습니다. ") + script.getFullPathName());
    const auto python = SystemStats::getEnvironmentVariable ("NEOUL_TRAIN_PYTHON",
        toolsDir.getChildFile ("python.txt").loadFileAsString().trim());
    if (! trainer.start (StringArray { python.isEmpty() ? String ("python") : python, "-u", script.getFullPathName(),
                                       driveFolder.getFullPathName() }, 0))
        return resultText.setText (String::fromUTF8 ("Python을 실행할 수 없습니다. NEOUL_TRAIN_PYTHON에 학습용 Python 경로를 지정하세요."));
    training = true;
    setVerdict (ko ("학습 중 · 녹음한 ") + String (drivePlan.size() - 2) + ko ("곳으로 모델을 만들고 있습니다"), Theme::warn);
    resultText.setText (ko ("학습이 끝나면 검증용 2곳에서 실제 녹음과 얼마나 다른지 여기에 나옵니다."));
    updateButtons();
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
        resultText.setText (ko ("소리 끊기(패닉)가 켜져 있습니다. 끈 뒤에 재거나 녹음하세요."));
        return false;
    }

    if (deviceManager.getCurrentAudioDevice() == nullptr)
    {
        resultText.setText (ko ("켜진 오디오 장치가 없습니다(설정 › 오디오)."));
        return false;
    }

    if ((needOutput && outputBox.getSelectedItemIndex() < 0) || returnBox.getSelectedItemIndex() < 0)
    {
        resultText.setText (ko ("테스트 출력과 리턴 입력을 고르세요. 목록에 없으면 오디오 설정에서 그 채널을 켜세요."));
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
                          ? returnBox.getText() + ko ("에서 10초 동안 듣습니다. 지금 가장 세게 치세요(코드를 세게, 가장 큰 픽업으로). "
                                                     "그동안 소리는 들리지 않습니다.")
                          : outputBox.getText() + ko ("으로 1 kHz 소리를 2초 내보내고 ") + returnBox.getText()
                            + ko ("에서 잽니다. 페달에 넣을 케이블이 이 입력에 꽂혀 있어야 합니다."));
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
        text = ko ("오디오 장치가 리턴 입력을 보내지 않아 재지 못했습니다.");
    }
    else if (kind == Probe::guitar)
    {
        const auto peak = ReampCapture::peakDb (recording);

        if (peak < -40.0f)
            text = ko ("기타 소리가 거의 없습니다(가장 큰 소리 ") + String (peak, 1) + " dBFS). " + returnBox.getText()
                   + ko ("에 기타가 꽂혀 있고 볼륨이 올라가 있나요? 바뀐 것은 없습니다.");
        else if (peak >= Decibels::gainToDecibels (ReampCapture::clipLevel))
            text = ko ("기타 소리가 입력에서 찌그러졌습니다. 입력 게인을 내리고 기타를 다시 재세요(그다음 송출도). 바뀐 것은 없습니다.");
        else
        {
            calibration.setGuitarPeak (peak);
            text = ko ("기타 가장 큰 소리 ") + String (peak, 1) + ko (" dBFS. 이제부터 입력 게인은 그대로 두세요.");

            if (! calibration.sendGain)
                text << ko (" 다음: 페달에 넣을 케이블을 ") << returnBox.getText() << ko ("에 꽂고 '송출 재기'를 누르세요.");
        }
    }
    else
    {
        const auto level = ReampCapture::sineLevelDb (recording, probeRate);
        const auto peak = ReampCapture::peakDb (recording);

        if (peak >= Decibels::gainToDecibels (ReampCapture::clipLevel))
            text = ko ("송출 소리가 입력에서 찌그러졌습니다. 인터페이스 볼륨 노브를 내리고(또는 패드를 끼우고) 송출을 다시 재세요. 바뀐 것은 없습니다.");
        else if (level < -70.0f)
            text = ko ("1 kHz 소리가 돌아오지 않았습니다. ") + outputBox.getText() + ko ("의 케이블이 ") + returnBox.getText()
                   + ko ("에 꽂혀 있고 볼륨 노브가 올라가 있나요? 바뀐 것은 없습니다.");
        else
        {
            calibration.setSendGain (level - ReampCapture::probeSineDb);
            text = ko ("송출 측정 완료: ") + String (ReampCapture::probeSineDb, 0) + ko (" dBFS로 보낸 소리가 ")
                 + String (level, 1) + " dBFS (" + db (*calibration.sendGain) + ko (")로 도착합니다. 이제부터 볼륨 노브는 그대로 두세요.");
        }
    }

    capture.reset();
    applyCalibration();
    resultText.setText (text + "\n" + calStatus.getText());
    updateButtons();
}

void CaptureComponent::applyCalibration()
{
    calStatus.setColour (Label::textColourId, Theme::text);

    if (! calibration.guitarPeak || ! calibration.sendGain)
    {
        calStatus.setText (String (calibration.guitarPeak ? ko ("기타 ✓") : ko ("기타 아직")) + " · "
                           + (calibration.sendGain ? ko ("송출 ✓") : ko ("송출 아직"))
                           + ko (" — 둘 다 재야 페달에 기타와 같은 세기로 들어갑니다."),
                           dontSendNotification);
        calStatus.setColour (Label::textColourId, Theme::warn);
        return;
    }

    if (! inputPeakDb)
    {
        calStatus.setText (ko ("기타 ") + String (*calibration.guitarPeak, 1) + ko (" dBFS, 송출 ") + db (*calibration.sendGain)
                           + ko (". 입력 파일을 고르면 테스트 레벨이 정해집니다."), dontSendNotification);
        return;
    }

    const auto wanted = *calibration.targetLevel (inputPeakDb);
    String text = ko ("기타 ") + String (*calibration.guitarPeak, 1) + ko (" dBFS, 송출 ") + db (*calibration.sendGain) + ": ";

    if (const auto rounded = calibration.sliderLevel (inputPeakDb))
    {
        levelSlider.setValue (*rounded, dontSendNotification);
        settings.setValue (Keys::level, *rounded);
        text << ko ("✓ 테스트 레벨 ") << String (*rounded, 1) << ko (" dB. 페달에 기타와 같은 세기로 들어갑니다.");
        calStatus.setColour (Label::textColourId, Theme::ok);
    }
    else if (calibration.manual)
    {
        text << ko ("기타와 같은 세기는 ") << String (wanted, 1) << ko (" dB입니다(손으로 옮김).");
    }
    else
    {
        text << (wanted > 0.0f ? ko ("송출이 ") + String (wanted, 1) + ko (" dB 작습니다. 볼륨 노브를 그만큼 올리고(또는 패드를 빼고)")
                               : ko ("송출이 ") + String (CaptureCalibration::minLevelDb - wanted, 1)
                                     + ko (" dB 큽니다. 볼륨 노브를 그만큼 내리고(또는 패드를 끼우고)"))
             << ko (" 송출을 다시 재세요.");
        calStatus.setColour (Label::textColourId, Theme::warn);
    }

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

    if (driveFolder != File() && ! accepted.isEmpty())
    {
        // Every take of one model must have been made the same way: say which setting differs, and offer to put back
        // what the app can (the two channels and the test level; the audio device is changed in the audio settings)
        const auto first = JSON::parse (driveFolder.getChildFile (accepted[0]).getChildFile ("capture.json"));
        const auto firstDevice = first.getProperty ("device", "").toString();
        const auto firstOutput = first.getProperty ("testOutput", "").toString();
        const auto firstReturn = first.getProperty ("returnInput", "").toString();
        const auto firstLevel = (float) first.getProperty ("testLevelDb", -100.0);
        StringArray different;
        if (firstDevice != takeDevice)
            different.add (ko ("오디오 장치: 첫 녹음 ") + firstDevice + ko (" → 지금 ") + takeDevice
                           + ko (" (설정 › 오디오에서 바꿉니다)"));
        if (firstOutput != outputBox.getText())
            different.add (ko ("테스트 출력: 첫 녹음 ") + firstOutput + ko (" → 지금 ") + outputBox.getText());
        if (firstReturn != returnBox.getText())
            different.add (ko ("리턴 입력: 첫 녹음 ") + firstReturn + ko (" → 지금 ") + returnBox.getText());
        if (std::abs (firstLevel - s.levelDb) > 0.01f)
            different.add (ko ("테스트 레벨: 첫 녹음 ") + String (firstLevel, 1) + ko (" dB → 지금 ") + String (s.levelDb, 1) + " dB");

        if (! different.isEmpty())
        {
            restoreOutput = firstOutput;
            restoreReturn = firstReturn;
            restoreLevel = firstLevel;
            raiseButton.setVisible (false);
            restoreButton.setVisible (true);
            setVerdict (ko ("✗ 첫 녹음과 설정이 다릅니다 · '첫 설정으로 복원'을 누르세요"), Theme::danger);
            return resultText.setText (ko ("한 모델에 들어가는 녹음은 모두 같은 조건이어야 합니다. 첫 녹음과 다른 것:\n- ")
                                       + different.joinIntoString ("\n- ")
                                       + ko ("\n\n'첫 설정으로 복원'은 테스트 출력 · 리턴 입력 · 테스트 레벨을 되돌립니다. 입력 게인과 볼륨 노브도 "
                                             "첫 녹음 때 자리에 있어야 합니다. 첫 녹음 뒤에 그 노브를 돌렸다면, 지금까지의 녹음은 조건이 달라 "
                                             "'세션 나가기'로 나가 같은 페달을 새로 시작하세요."));
        }
    }
    restoreButton.setVisible (false);

    if (const auto error = capture.start (s, device->getCurrentSampleRate()); error.isNotEmpty())
        return resultText.setText (error);

    probe = Probe::none;
    takeFolder = (driveFolder == File() ? captureDirectory() : driveFolder).getNonexistentChildFile (
        takeName + Time::getCurrentTime().formatted ("_%Y-%m-%d_%H-%M-%S"), {}, false);
    takePeak = 0.0f;
    resultText.setText (ko ("녹음 중: ") + takeName + "  (" + outputBox.getText() + ko (" → 페달 → ") + returnBox.getText() + ")");
    if (driveFolder != File())
        setVerdict (ko ("● 녹음 중 · 끝날 때까지 노브와 케이블을 건드리지 마세요"), Theme::danger);
    updateButtons();
}

void CaptureComponent::cancelCapture (const String& why)
{
    capture.cancel();
    probe = Probe::none;
    progress = 0.0;
    resultText.setText (why + ko (" 저장한 것은 없습니다."));
    if (driveFolder != File())
        setVerdict (ko ("녹음을 멈췄습니다 · 같은 위치를 다시 녹음하세요"), Theme::warn);
    updateButtons();
}

void CaptureComponent::setVerdict (const String& text, Colour colour)
{
    verdict.setText (text, dontSendNotification);
    verdict.setColour (Label::textColourId, colour);
    verdict.setVisible (driveFolder != File());
}

void CaptureComponent::timerCallback()
{
    if (driveFolder != File() && accepted.size() == drivePlan.size() && ++logPollTicks >= 15)
    {
        logPollTicks = 0;
        const auto file = driveFolder.getChildFile ("training.log");
        const auto modified = file.getLastModificationTime();
        if (file.existsAsFile() && modified != lastTrainingLog)
        {
            lastTrainingLog = modified;
            StringArray lines;
            lines.addLines (file.loadFileAsString().trimEnd());
            resultText.setText (lines.joinIntoString ("\n", jmax (0, lines.size() - 5))
                                + (modelFile().existsAsFile()
                                    ? "\n" + modelFile().getFullPathName() : String()));
            updateButtons();
        }
    }
    if (training && ! trainer.isRunning())
    {
        training = false;
        auto log = driveFolder.getChildFile ("training.log").loadFileAsString();
        const auto model = modelFile();
        if (model.existsAsFile())
        {
            log = log.fromLastOccurrenceOf ("[{", true, false) + "\n" + model.getFullPathName();
            setVerdict (ko ("✓ 학습 완료 · 드라이브 블록의 'NAM 파일 열기…'로 ") + modelName + ko ("을 여세요"), Theme::ok);
        }
        else
        {
            if (log.isEmpty())
                log = String::fromUTF8 ("학습기를 시작하지 못했습니다. Python 경로와 torch, numpy, scipy 설치를 확인하세요.");
            setVerdict (ko ("✗ 학습이 끝나지 않았습니다 · 아래 기록을 확인하세요"), Theme::danger);
        }
        resultText.setText (log.getLastCharacters (3000));
        updateButtons();
    }
    const auto peak = capture.popReturnPeak();
    const auto before = shownPeak;
    shownPeak = jmax (peak, shownPeak * 0.8f);
    if (driveFolder != File() && (shownPeak != before || capture.isRunning()))
        repaint (meterArea);
    returnMeter.setText (ko ("리턴 ") + dbfs (shownPeak), dontSendNotification);
    returnMeter.setColour (Label::textColourId, shownPeak >= ReampCapture::clipLevel ? Theme::danger
                                                : shownPeak > 0.5f ? Theme::warn : Theme::text);

    if (capture.wasStoppedByPanic())
    {
        capture.reset();
        cancelCapture (ko ("패닉: 출력을 끊었습니다."));
    }
    else if (capture.wasInterrupted() && (capture.isRunning() || capture.isFinished()))
    {
        cancelCapture (ko ("멈춤: 오디오 장치가 멈췄거나 다시 시작했습니다."));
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
    if (driveFolder != File() && isPositiveAndBelow (takeSettingIndex, drivePlan.size()))
        root->setProperty ("knobs", knobSetting (takeSettingIndex));
    root->setProperty ("inputFile", capture.getInputFile().getFullPathName());
    root->setProperty ("inputLooksLikeNamV3", analysis.looksLikeNamV3);
    root->setProperty ("sampleRate", capture.getInputRate());
    root->setProperty ("samples", (int64) output.size());
    root->setProperty ("device", takeDevice);
    root->setProperty ("testOutput", outputBox.getText());
    root->setProperty ("returnInput", returnBox.getText());
    root->setProperty ("testLevelDb", testLevel);

    // Levels, relative to the return input's full scale (dBFS)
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

        // NAM metadata: input = the level at the pedal for 0 dBFS in the file, output = the return input's full
        // scale, both against the app's reference of 0 dBFS = +12 dBu (NamSlot::interfaceDbuAtFullScale). On any
        // interface this plays the model at the drive it was captured at, when the guitar comes in through the input
        // and gain the guitar was measured on (the iD4 really is +12 dBu, so there the values are also absolute).
        levels->setProperty ("namInputLevelDbu", 12.0f + testLevel + *calibration.sendGain);
        levels->setProperty ("namOutputLevelDbu", 12.0f);
    }

    levels->setProperty ("note", iD4 ? "iD4: 0 dBFS = +12 dBu on the outputs and the DI input. Valid while the input "
                                       "gain and the volume knob stay where they were when measured."
                                     : "Levels relative to the return input (as if 0 dBFS = +12 dBu). Play the guitar "
                                       "through the input and gain it was measured on; keep the output level as measured.");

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
    text << (analysis.passed() ? ko ("통과 · 학습에 쓸 수 있습니다: ") : ko ("다시 녹음하세요: ")) << takeName << "\n";
    text << ko ("가장 큰 소리 ") << dbfs (analysis.peak);

    if (analysis.latencySamples)
        text << ko (", 지연 ") << String (1000.0 * *analysis.latencySamples / capture.getInputRate(), 2) << " ms";
    if (analysis.noiseFloor)
        text << ko (", 잡음 ") << dbfs (*analysis.noiseFloor);
    if (analysis.replicateEsr)
        text << ko (", 처음·끝 차이 ") << String (100.0 * *analysis.replicateEsr, 2) << ko ("% (허용 ")
             << String (100.0 * ReampCapture::maxReplicateEsr, 0) << "%)";

    text << "\n";

    for (auto& p : analysis.problems)
        text << "- " << plainProblem (p) << "\n";
    for (auto& n : analysis.notes)
        text << ko ("  참고: ") << plainProblem (n) << "\n";

    text << (writeError.isEmpty() ? ko ("저장: ") + wav.getFullPathName() : ko ("output.wav를 저장하지 못했습니다")) << "\n";

    raiseButton.setVisible (false);
    if (driveFolder != File() && ! analysis.passed()
        && std::any_of (analysis.problems.begin(), analysis.problems.end(), [] (const String& p) { return p.startsWith ("NO SIGNAL"); }))
        offerRaise (text);

    if (! jsonWritten)
        text << ko ("capture.json을 저장하지 못했습니다\n");

    if (driveFolder != File())
    {
        const auto where = isPositiveAndBelow (takeSettingIndex, drivePlan.size()) ? String (takeSettingIndex + 1) + ko ("번 위치") : takeName;
        if (! analysis.passed())
            setVerdict (ko ("✗ ") + where + ko (" 다시 녹음 · ")
                          + (analysis.problems.isEmpty() ? String() : plainProblem (analysis.problems[0]).upToFirstOccurrenceOf (".", false, false)),
                        Theme::danger);
        else if (accepted.size() + 1 >= drivePlan.size())
            setVerdict (ko ("✓ ") + String (drivePlan.size()) + ko ("곳 녹음 완료 · '모델 학습'을 누르세요"), Theme::ok);
        else
            setVerdict (ko ("✓ ") + where + ko (" 통과 · 다음 위치로 노브를 돌리세요"), Theme::ok);
    }

    // Series: an OK take moves on to the next setting
    if (driveFolder != File() && analysis.passed() && writeError.isEmpty() && jsonWritten)
    {
        auto takes = accepted;
        takes.add (takeFolder.getFileName());
        if (saveDriveSession (takes))
        {
            accepted = takes;
            showDriveStep();
            text << "\n" << (accepted.size() == drivePlan.size() ? String::fromUTF8 ("녹음 완료. ‘모델 학습’을 누르세요.")
                                                                 : driveHint (accepted.size()));
        }
        else
            text << "\n" << String::fromUTF8 ("세션 기록을 저장하지 못했습니다. 저장 공간을 확인하고 이 위치를 다시 녹음하세요.");
    }
    else if (driveFolder == File() && analysis.passed() && writeError.isEmpty() && jsonWritten && takeSettingIndex >= 0
        && settingBox.getSelectedItemIndex() == takeSettingIndex)
    {
        if (takeSettingIndex + 1 < settingBox.getNumItems())
        {
            settingBox.setSelectedItemIndex (takeSettingIndex + 1);
            notesEditor.clear();
            const auto hint = hintFor (currentSetting());
            text << ko ("\n다음: 페달을 '") << currentSetting() << "'" << (hint.isNotEmpty() ? " (" + hint + ")" : String())
                 << ko ("에 맞추고 노브 메모를 적은 뒤(사진도) Enter나 캡처를 누르세요.");
            notesEditor.grabKeyboardFocus();
        }
        else
        {
            text << "\n" << (takePedal.isNotEmpty() ? takePedal : ko ("이 페달")) << ko ("의 세팅 ") << settingBox.getNumItems()
                 << ko ("개를 모두 녹음했습니다. 다음 페달은 이름을 바꾸고 첫 세팅을 고르세요.");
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

    const bool guided = driveFolder != File();
    const bool full = guided && accepted.size() == drivePlan.size();
    startButton.setButtonText (guided ? ko ("●  이 위치 녹음 (30초)")
                                      : setting.isNotEmpty() ? "'" + setting + ko ("' 캡처") : ko ("캡처 시작"));
    startButton.setEnabled (! running && ! full && capture.hasInput() && device);
    guitarButton.setEnabled (! running && device);
    sendButton.setEnabled (! running && device);
    cancelButton.setEnabled (running);
    chooseButton.setEnabled (! running && ! guided);
    driveButton.setButtonText (String::fromUTF8 (guided ? "세션 나가기" : "노브 캡처 시작"));
    pedalBox.setVisible (! guided);
    if (guided)   // leaving a session is not the main action
    {
        driveButton.removeColour (TextButton::buttonColourId);
        driveButton.removeColour (TextButton::textColourOffId);
    }
    else
    {
        driveButton.setColour (TextButton::buttonColourId, Theme::accent);
        driveButton.setColour (TextButton::textColourOffId, Theme::accentInk);
    }
    pedalBox.setEnabled (! running && ! training);
    driveButton.setEnabled (! running && ! training);
    trainButton.setVisible (guided);
    trainButton.setEnabled (full && ! training);
    if (guided)
        trainButton.setButtonText (String::fromUTF8 (full && modelFile().existsAsFile()
                                                   ? "모델 위치 열기" : "모델 학습"));

    for (auto* c : std::initializer_list<Component*> { &notesEditor, &outputBox, &returnBox, &levelSlider })
        c->setEnabled (! running);
    for (auto* c : std::initializer_list<Component*> { &nameEditor, &seriesEditor, &settingBox })
        c->setEnabled (! running && ! guided);

    // The Gain · Tone session draws its own guide (steps, knobs, map) in place of the general form
    for (auto* c : std::initializer_list<Component*> { &help, &inputLabel, &inputFileLabel, &chooseButton, &nameLabel,
                                                       &nameEditor, &seriesLabel, &seriesEditor, &settingLabel,
                                                       &settingBox, &settingHint, &notesLabel, &notesEditor, &returnMeter })
        c->setVisible (! guided);
    verdict.setVisible (guided);
    if (! guided)
    {
        restoreButton.setVisible (false);
        raiseButton.setVisible (false);
    }
    progressBar.setVisible (! guided || running);
    if (guided != laidOutGuided)
    {
        laidOutGuided = guided;
        resized();
    }
    repaint();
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

namespace
{
    // A pedal knob drawn at a position (0..1): the scale from seven to five o'clock, the reached part lit
    void drawKnob (Graphics& g, Rectangle<float> box, float position, bool lit)
    {
        const auto centre = box.getCentre();
        const auto radius = jmin (box.getWidth(), box.getHeight()) * 0.5f - 30.0f;
        const auto at = [&] (float angle, float r) { return centre + Point<float> (r * std::sin (angle), -r * std::cos (angle)); };

        Path track;
        track.addCentredArc (centre.x, centre.y, radius + 9.0f, radius + 9.0f, 0.0f, knobAngle (0.0f), knobAngle (1.0f), true);
        g.setColour (Theme::panelBorder);
        g.strokePath (track, PathStrokeType (4.0f, PathStrokeType::curved, PathStrokeType::rounded));

        if (lit)
        {
            Path reached;
            reached.addCentredArc (centre.x, centre.y, radius + 9.0f, radius + 9.0f, 0.0f, knobAngle (0.0f), knobAngle (position), true);
            g.setColour (Theme::accent);
            g.strokePath (reached, PathStrokeType (4.0f, PathStrokeType::curved, PathStrokeType::rounded));
        }

        g.setFont (FontOptions (11.0f));
        for (auto tick : { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f })
        {
            g.setColour (Theme::dimText);
            g.drawLine (Line<float> (at (knobAngle (tick), radius + 3.0f), at (knobAngle (tick), radius + 15.0f)), 1.5f);
            if (tick == 0.0f || tick == 0.5f || tick == 1.0f)
                g.drawText (String (roundToInt (tick * 100)), Rectangle<float> (30.0f, 14.0f).withCentre (at (knobAngle (tick), radius + 25.0f)),
                            Justification::centred);
        }

        const auto body = Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (centre);
        g.setGradientFill (ColourGradient (Colour (0xffe4e1da), centre.x - radius * 0.4f, centre.y - radius * 0.5f,
                                           Colour (0xff86827b), centre.x + radius * 0.6f, centre.y + radius * 0.8f, true));
        g.fillEllipse (body);
        g.setColour (Colour (0xff5e5a54));
        g.drawEllipse (body, 1.5f);

        g.setColour (Theme::accentInk.withAlpha (lit ? 1.0f : 0.35f));
        g.drawLine (Line<float> (at (knobAngle (position), radius * 0.25f), at (knobAngle (position), radius * 0.88f)), 5.0f);
    }
}

void CaptureComponent::paint (Graphics& g)
{
    g.fillAll (Theme::panel);
    if (driveFolder == File())
        return;

    const auto step = accepted.size();
    const auto total = drivePlan.size();
    const bool full = step >= total;
    const bool levelled = calibration.guitarPeak && calibration.sendGain;
    const bool trained = modelFile().existsAsFile();

    // Title and the four stages, each pending, current or done
    {
        auto header = stepsArea;
        g.setColour (Theme::text);
        g.setFont (FontOptions (19.0f, Font::bold));
        g.drawText (ko ("노브 캡처  ·  ") + pedalTitle, header.removeFromTop (28).withTrimmedRight (130),
                    Justification::centredLeft);
        header.removeFromTop (8);

        enum { pending, current, done };
        const std::pair<String, int> stages[] {
            { ko ("연결 · 레벨"), levelled ? done : current },
            { ko ("위치별 녹음  ") + String (jmin (step, total)) + " / " + String (total), full ? done : levelled ? current : pending },
            { ko (training ? "모델 학습 중" : "모델 학습"), trained ? done : full ? current : pending },
            { ko ("드라이브 블록에서 열기"), trained ? current : pending } };

        const auto width = (header.getWidth() - 3 * 8) / 4;
        for (int i = 0; i < 4; ++i)
        {
            auto pill = header.removeFromLeft (width).toFloat();
            header.removeFromLeft (8);
            const auto state = stages[i].second;
            g.setColour (state == current ? Theme::accent : state == done ? Theme::accentSoft : Theme::background);
            g.fillRoundedRectangle (pill, Theme::controlRadius);
            g.setColour (state == done ? Theme::ok : state == current ? Theme::accent : Theme::panelBorder);
            g.drawRoundedRectangle (pill.reduced (0.5f), Theme::controlRadius, 1.0f);

            auto inner = pill.reduced (10.0f, 0.0f);
            const auto dot = inner.removeFromLeft (22.0f).withSizeKeepingCentre (22.0f, 22.0f);
            const auto ink = state == current ? Theme::accentInk : state == done ? Theme::ok : Theme::dimText;
            g.setColour (ink);
            g.drawEllipse (dot.reduced (1.0f), 1.5f);
            g.setFont (FontOptions (12.0f, Font::bold));
            g.drawText (state == done ? String::fromUTF8 ("✓") : String (i + 1), dot, Justification::centred);
            inner.removeFromLeft (8.0f);
            g.setColour (state == current ? Theme::accentInk : state == done ? Theme::text : Theme::dimText);
            g.setFont (FontOptions (13.5f, state == current ? Font::bold : Font::plain));
            g.drawFittedText (stages[i].first, inner.toNearestInt(), Justification::centredLeft, 1, 0.85f);
        }
    }

    // Cards with their titles
    const auto card = [&] (Rectangle<int> r, const String& title, const String& right)
    {
        g.setColour (Theme::background);
        g.fillRoundedRectangle (r.toFloat(), Theme::cardRadius);
        g.setColour (Theme::panelBorder);
        g.drawRoundedRectangle (r.toFloat().reduced (0.5f), Theme::cardRadius, 1.0f);
        auto top = r.reduced (14, 0).removeFromTop (30);
        g.setFont (FontOptions (14.0f, Font::bold));
        g.setColour (Theme::text);
        g.drawText (title, top, Justification::centredLeft);
        g.setFont (FontOptions (13.0f));
        g.setColour (Theme::dimText);
        g.drawText (right, top, Justification::centredRight);
    };
    card (connectArea, ko ("1  연결하고 레벨 맞추기"), ko ("테스트 출력 → 페달 입력 · 페달 출력 → 리턴 입력"));

    const auto target = drivePosition (drivePlan[jmin (step, total - 1)]);
    const bool holdout = ! full && driveHoldout.contains (drivePlan[step]);
    card (heroArea, full ? ko ("2  위치별 녹음 완료") : controlNames.size() == 1 ? ko ("2  노브를 이 위치로 돌리세요") : ko ("2  두 노브를 이 위치로 돌리세요"),
          full ? String() : String (step + 1) + " / " + String (total) + (holdout ? ko ("  ·  검증용(학습에 안 씀)") : ko ("  ·  학습용")));

    // The knobs to turn, drawn at the position to set, and every other control where it stays
    const auto turnedCount = jmax (1, controlNames.size());
    {
        auto area = knobsArea;
        g.setFont (FontOptions (12.0f));
        g.setColour (Theme::dimText);
        g.drawText (ko ("노브 왼쪽 끝 0% · 가운데 50% · 오른쪽 끝 100%"), area.removeFromBottom (18), Justification::centred);

        StringArray fixed;
        if (sessionPedal != nullptr)
            for (const auto& c : sessionPedal->controls)
                if (c.fixed.isNotEmpty())
                    fixed.add (c.name + " " + c.fixed);
        if (! fixed.isEmpty())
        {
            auto strip = area.removeFromBottom (52).reduced (0, 4);
            g.setFont (FontOptions (12.0f, Font::bold));
            g.setColour (Theme::warn);
            g.drawText (ko ("끝까지 고정"), strip.removeFromLeft (70), Justification::centredLeft);
            // Chips, wrapped onto a second line when they do not fit
            auto line = strip.removeFromTop (strip.getHeight() / 2);
            g.setFont (FontOptions (12.5f));
            for (const auto& item : fixed)
            {
                const auto width = (int) GlyphArrangement::getStringWidth (g.getCurrentFont(), item) + 18;
                if (width > line.getWidth() && line.getY() < strip.getY())
                    line = strip;
                auto chip = line.removeFromLeft (width).reduced (0, 2).toFloat();
                line.removeFromLeft (6);
                g.setColour (Theme::raised);
                g.fillRoundedRectangle (chip, 6.0f);
                g.setColour (Theme::text);
                g.drawText (item, chip, Justification::centred);
            }
        }

        const auto width = area.getWidth() / turnedCount;
        for (int k = 0; k < turnedCount; ++k)
        {
            const auto position = k == 0 ? target.x : target.y;
            auto column = area.removeFromLeft (width);
            if (turnedCount == 1)
                column = column.withSizeKeepingCentre (jmin (column.getWidth(), 260), column.getHeight());
            auto text = column.removeFromBottom (44);
            drawKnob (g, column.toFloat(), full ? 0.5f : position, ! full);
            g.setColour (Theme::text);
            g.setFont (FontOptions (16.0f, Font::bold));
            g.drawText (controlNames[k], text.removeFromTop (22), Justification::centred);
            g.setColour (full ? Theme::dimText : Theme::accent);
            g.setFont (FontOptions (15.0f, Font::bold));
            g.drawText (full ? ko ("완료") : String (roundToInt (position * 100)) + "%   " + clockText (position) + ko (" 방향"),
                        text, Justification::centred);
        }
    }

    // Every position on a map (two knobs: a square, one knob: a line): done, now, still to record
    {
        auto area = mapArea;
        g.setFont (FontOptions (12.0f));
        g.setColour (Theme::dimText);
        g.drawText (ko ("●  학습 ") + String (total - 2) + ko ("곳     ◆  검증 2곳(사이값 확인)"), area.removeFromBottom (20), Justification::centred);
        area.removeFromBottom (4);
        auto plot = area.withTrimmedLeft (42).withTrimmedBottom (40).withTrimmedTop (30).withTrimmedRight (18).toFloat();
        if (plot.getWidth() > plot.getHeight())
            plot = plot.withSizeKeepingCentre (plot.getHeight(), plot.getHeight());
        const bool line = turnedCount == 1;
        if (line)
            plot = plot.withSizeKeepingCentre (plot.getWidth(), 0.0f);

        const auto point = [&] (Point<float> p) { return Point<float> (plot.getX() + p.x * plot.getWidth(),
                                                                       line ? plot.getCentreY() : plot.getBottom() - p.y * plot.getHeight()); };
        g.setColour (Theme::panelBorder);
        for (auto v : { 0.0f, 0.5f, 1.0f })
        {
            if (! line)
            {
                g.drawLine (Line<float> (point ({ v, 0.0f }), point ({ v, 1.0f })), 1.0f);
                g.drawLine (Line<float> (point ({ 0.0f, v }), point ({ 1.0f, v })), 1.0f);
            }
        }
        if (line)
            g.drawLine (Line<float> (point ({ 0.0f, 0.5f }), point ({ 1.0f, 0.5f })), 2.0f);
        g.setColour (Theme::dimText);
        g.setFont (FontOptions (11.0f));
        for (auto v : { 0.0f, 0.5f, 1.0f })
        {
            g.drawText (String (roundToInt (v * 100)), Rectangle<float> (30.0f, 14.0f).withCentre (point ({ v, 0.0f }).translated (0.0f, 22.0f)), Justification::centred);
            if (! line)
                g.drawText (String (roundToInt (v * 100)), Rectangle<float> (26.0f, 14.0f).withCentre (point ({ 0.0f, v }).translated (-30.0f, 0.0f)), Justification::centredRight);
        }
        g.setFont (FontOptions (12.0f, Font::bold));
        g.drawText (controlNames[0] + String::fromUTF8 (" →"), Rectangle<float> (plot.getX(), point ({ 0.0f, 0.0f }).y + 30.0f, plot.getWidth(), 16.0f), Justification::centred);
        if (! line)
            g.drawText (String::fromUTF8 ("↑ ") + controlNames[1], Rectangle<float> (plot.getX() - 42.0f, plot.getY() - 30.0f, 120.0f, 14.0f), Justification::centredLeft);

        for (int i = 0; i < total; ++i)
        {
            auto centre = point (drivePosition (drivePlan[i]));
            const bool isHoldout = driveHoldout.contains (drivePlan[i]);
            if (line && isHoldout)
                centre = centre.translated (0.0f, -30.0f);   // the check positions sit above the line
            const auto state = i < step ? 2 : i == step ? 1 : 0;
            Path mark;
            if (isHoldout)
            {
                mark.addRectangle (Rectangle<float> (17.0f, 17.0f).withCentre ({}));
                mark.applyTransform (AffineTransform::rotation (MathConstants<float>::pi / 4.0f).translated (centre));
            }
            else
                mark.addEllipse (Rectangle<float> (22.0f, 22.0f).withCentre (centre));

            if (state == 1)
            {
                g.setColour (Theme::accent.withAlpha (0.25f));
                g.fillEllipse (Rectangle<float> (36.0f, 36.0f).withCentre (centre));
            }
            g.setColour (state == 2 ? Theme::ok : state == 1 ? Theme::accent : Theme::background);
            g.fillPath (mark);
            g.setColour (state == 0 ? Theme::dimText : state == 2 ? Theme::ok : Theme::accent);
            g.strokePath (mark, PathStrokeType (1.5f));
            g.setColour (state == 0 ? Theme::dimText : Theme::accentInk);
            g.setFont (FontOptions (11.0f, Font::bold));
            g.drawText (state == 2 ? String::fromUTF8 ("✓") : String (i + 1), Rectangle<float> (22.0f, 22.0f).withCentre (centre), Justification::centred);
        }
    }

    // The return level: what the pedal sends back, with the clipping end marked
    {
        auto area = meterArea;
        g.setColour (Theme::dimText);
        g.setFont (FontOptions (13.0f));
        g.drawText (ko ("리턴 크기"), area.removeFromLeft (70), Justification::centredLeft);
        const auto level = Decibels::gainToDecibels (shownPeak, -60.0f);
        auto value = area.removeFromRight (90);
        auto bar = area.toFloat().reduced (0.0f, 5.0f);
        g.setColour (Theme::raised);
        g.fillRoundedRectangle (bar, 4.0f);
        const auto colour = shownPeak >= ReampCapture::clipLevel ? Theme::danger : level > -6.0f ? Theme::warn : Theme::ok;
        g.setColour (colour);
        g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * jlimit (0.0f, 1.0f, (level + 60.0f) / 60.0f)), 4.0f);
        g.setColour (Theme::danger.withAlpha (0.6f));
        g.fillRect (bar.withLeft (bar.getRight() - 3.0f));
        g.setColour (shownPeak > 0.0f ? colour : Theme::dimText);
        g.drawText (shownPeak > 0.0f ? String (level, 1) + " dB" : ko ("소리 없음"), value, Justification::centredRight);
    }
}

void CaptureComponent::resized()
{
    auto area = getLocalBounds().reduced (14);
    if (driveFolder != File())
        return layoutGuided (area);

    {
        // Knob capture of a listed pedal comes first: it is the usual way to capture a drive
        auto r = area.removeFromTop (34);
        pedalBox.setBounds (r.removeFromLeft (400));
        r.removeFromLeft (8);
        driveButton.setBounds (r.removeFromLeft (160));
        area.removeFromTop (14);
    }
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

    {
        auto r = row (28);
        trainButton.setBounds (r.removeFromLeft (120));
    }
    progressBar.setBounds (row (20));
    resultText.setBounds (area);
}

void CaptureComponent::layoutGuided (Rectangle<int> area)
{
    stepsArea = area.removeFromTop (68);
    driveButton.setBounds (stepsArea.getRight() - 120, stepsArea.getY(), 120, 28);
    area.removeFromTop (10);

    // 1: wiring and levels
    connectArea = area.removeFromTop (136);
    {
        auto inner = connectArea.reduced (14, 0);
        inner.removeFromTop (32);
        auto r = inner.removeFromTop (26);
        outLabel.setBounds (r.removeFromLeft (80));
        outputBox.setBounds (r.removeFromLeft (180));
        r.removeFromLeft (24);
        returnLabel.setBounds (r.removeFromLeft (70));
        returnBox.setBounds (r.removeFromLeft (180));
        inner.removeFromTop (8);
        r = inner.removeFromTop (26);
        calLabel.setBounds (r.removeFromLeft (80));
        guitarButton.setBounds (r.removeFromLeft (110));
        r.removeFromLeft (8);
        sendButton.setBounds (r.removeFromLeft (110));
        r.removeFromLeft (24);
        levelLabel.setBounds (r.removeFromLeft (80));
        levelSlider.setBounds (r);
        inner.removeFromTop (4);
        r = inner.removeFromTop (40);
        r.removeFromLeft (80);
        calStatus.setBounds (r);
    }
    area.removeFromTop (10);

    // 2: the knobs to set and where this take sits among all of them
    heroArea = area.removeFromTop (330);
    {
        auto inner = heroArea.reduced (14, 0);
        inner.removeFromTop (32);
        inner.removeFromBottom (10);
        mapArea = inner.removeFromRight (inner.getHeight() + 10);
        knobsArea = inner.withTrimmedRight (16);
    }
    area.removeFromTop (12);

    {
        auto r = area.removeFromTop (40);
        startButton.setBounds (r.removeFromLeft (230));
        r.removeFromLeft (8);
        cancelButton.setBounds (r.removeFromLeft (80));
        r.removeFromLeft (8);
        folderButton.setBounds (r.removeFromLeft (100));
        r.removeFromLeft (8);
        raiseButton.setBounds (r.getX(), r.getY(), 170, r.getHeight());   // shares the place of the restore button
        restoreButton.setBounds (r.removeFromLeft (170));
        trainButton.setBounds (r.removeFromRight (150));
    }
    area.removeFromTop (8);
    meterArea = area.removeFromTop (24);
    progressBar.setBounds (area.removeFromTop (12));
    area.removeFromTop (8);
    verdict.setBounds (area.removeFromTop (28));
    area.removeFromTop (4);
    resultText.setBounds (area);
}

} // namespace eg
