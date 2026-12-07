#pragma once

#include "core/AudioEngine.h"
#include "CaptureCalibration.h"
#include "CapturePedals.h"

#include <juce_audio_utils/juce_audio_utils.h>

#include <optional>

namespace eg
{

/** Window for re-amp captures (NAM training data): plays NAM's standard input file into a
    pedal and records its return, then checks the take the way the NAM trainer will.

    Level calibration, once per place: "Measure guitar" listens to the guitar on the return
    input (its peak), "Measure send" plays a sine down the cable that will feed the pedal,
    plugged into the same input (what that cable, the volume knob and any pad do). From the two
    the window sets the test level so the input file reaches the pedal as hot as the guitar.

    A pedal's settings (e.g. boost, crunch, lead) are captured one after the other: an OK take
    moves on to the next setting.

    Each take goes to Documents/EGEngine Captures/<pedal>_<setting>_<date>/: output.wav (mono
    24-bit, the input file's length) and capture.json (device, channels, levels, knob notes,
    checks). Training then needs that output.wav plus the same input file. */
class CaptureComponent final : public juce::Component,
                               private juce::Timer,
                               private juce::ChangeListener
{
public:
    CaptureComponent (juce::AudioDeviceManager&, AudioEngine&, juce::PropertiesFile& settings);
    ~CaptureComponent() override;

    static juce::File captureDirectory();

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    enum class Probe { none, guitar, send };

    void timerCallback() override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;

    void chooseInput();
    void loadInput (const juce::File&);
    void refreshChannels();
    void refreshCalibrationRoute();
    void refreshSeries();
    void toggleDriveSession();
    bool openDriveSession (const juce::File&);
    bool saveDriveSession (const juce::StringArray&);
    void showDriveStep();
    void trainDrive();
    juce::String currentSetting() const;
    bool channelsChosen (bool needOutput);
    void startCapture();
    void startProbe (Probe);
    void cancelCapture (const juce::String& why);
    void finishCapture();
    void finishProbe();
    void applyCalibration();
    void updateButtons();
    void setVerdict (const juce::String&, juce::Colour);
    void layoutGuided (juce::Rectangle<int>);
    /** Starts the session of a pedal. sessionRanges (an array of { name, min, max }) are the recorded ranges of a
        session being reopened; without it, the pedal's own list entry and the ranges this PC has raised before. */
    void adoptPedal (const CapturePedal*, const juce::String& title, const juce::var& sessionRanges = {});
    void offerRaise (juce::String& text);
    void raiseStart();
    juce::String driveHint (int step) const;
    juce::String knobSetting (int step) const;
    juce::File modelFile() const;
    juce::File dataFolder() const;   // where the settings and capture-pedals.json live
    juce::String describeDevice() const;

    juce::AudioDeviceManager& deviceManager;
    AudioEngine& engine;
    ReampCapture& capture;
    juce::PropertiesFile& settings;
    CaptureCalibration calibration;

    std::unique_ptr<juce::FileChooser> fileChooser;
    juce::File takeFolder;
    juce::File driveFolder;
    juce::StringArray accepted;
    juce::String standardHelp;
    juce::ChildProcess trainer;
    bool training = false;
    int logPollTicks = 0;
    juce::Time lastTrainingLog;
    juce::String takeName, takePedal, takeSetting, takeNotes, takeDevice;
    int takeSettingIndex = -1;

    Probe probe = Probe::none;
    std::optional<float> inputPeakDb;
    double probeRate = 0.0;

    juce::Label help, inputLabel, inputFileLabel, nameLabel, seriesLabel, settingLabel, settingHint, notesLabel,
                outLabel, returnLabel, calLabel, calStatus, levelLabel, returnMeter;
    juce::TextButton chooseButton { "Choose..." },
                     guitarButton { "Measure guitar" },
                     sendButton { "Measure send" },
                     startButton { "Start capture" },
                     cancelButton { "Cancel" },
                     folderButton { "Open folder" },
                     driveButton, trainButton;
    juce::TextEditor nameEditor, seriesEditor, notesEditor, resultText;
    juce::ComboBox settingBox, outputBox, returnBox;
    juce::Slider levelSlider;
    double progress = 0.0;
    juce::ProgressBar progressBar { progress };
    float shownPeak = 0.0f, takePeak = 0.0f;

    // The Gain · Tone session's own screen: stages, wiring card, knobs and map card, return meter, verdict
    juce::Label verdict;
    juce::Rectangle<int> stepsArea, connectArea, heroArea, knobsArea, mapArea, meterArea;
    bool laidOutGuided = false;

    // The session's pedal (nullptr for a session from before the pedal list), its positions and turned knobs
    CapturePedal activePedal;   // a copy of the list entry: its recorded ranges can be raised during the session
    const CapturePedal* sessionPedal = nullptr;   // &activePedal, or nullptr for a session from before the pedal list
    juce::String pedalTitle, modelName;
    juce::StringArray drivePlan, driveHoldout, controlNames;
    juce::ComboBox pedalBox;

    // A take refused for differing from the first one: what the restore button puts back
    juce::TextButton restoreButton;
    // A take with no signal at a knob's left end: raise that knob's first position (only before any take is kept)
    juce::TextButton raiseButton;
    std::vector<std::pair<juce::String, double>> raiseTargets;
    juce::String restoreOutput, restoreReturn;
    float restoreLevel = 0.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CaptureComponent)
};

} // namespace eg
