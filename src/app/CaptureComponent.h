#pragma once

#include "core/AudioEngine.h"
#include "CaptureCalibration.h"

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
    juce::String currentSetting() const;
    bool channelsChosen (bool needOutput);
    void startCapture();
    void startProbe (Probe);
    void cancelCapture (const juce::String& why);
    void finishCapture();
    void finishProbe();
    void applyCalibration();
    void updateButtons();
    juce::String describeDevice() const;

    juce::AudioDeviceManager& deviceManager;
    AudioEngine& engine;
    ReampCapture& capture;
    juce::PropertiesFile& settings;
    CaptureCalibration calibration;

    std::unique_ptr<juce::FileChooser> fileChooser;
    juce::File takeFolder;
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
                     folderButton { "Open folder" };
    juce::TextEditor nameEditor, seriesEditor, notesEditor, resultText;
    juce::ComboBox settingBox, outputBox, returnBox;
    juce::Slider levelSlider;
    double progress = 0.0;
    juce::ProgressBar progressBar { progress };
    float shownPeak = 0.0f, takePeak = 0.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CaptureComponent)
};

} // namespace eg
