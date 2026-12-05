#pragma once

#include "PluginSlotController.h"
#include "core/PianoPerformance.h"
#include <juce_audio_devices/juce_audio_devices.h>

namespace eg
{
class PianoPluginHost final : private juce::AudioIODeviceCallback
{
public:
    explicit PianoPluginHost (juce::File settingsFile);
    ~PianoPluginHost() override;

    std::function<void (const juce::var&)> onState;
    void initialise();
    void scan();
    void browse (juce::Component&);
    void select (const juce::String& id);
    void openEditor() { controller.openEditor(); }
    void setVolume (float gain);
    void send (juce::MidiMessage);
    void releaseNotes();
    juce::var state() const;

private:
    void load (const juce::PluginDescription&);
    void remember();
    void notify();
    void audioDeviceIOCallbackWithContext (const float* const*, int, float* const*, int, int,
                                           const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice*) override;
    void audioDeviceStopped() override;

    juce::File settings;
    juce::ValueTree session { "PianoInstruments" };
    PluginLibrary library;
    HostedPluginSlot slot { true };
    juce::AudioDeviceManager output;
    juce::MidiMessageCollector input;
    juce::MidiBuffer messages;
    juce::AudioBuffer<float> stereo;
    std::atomic<bool> outputReady { false }, instrumentReady { false };
    std::atomic<float> volume { 0.62f };
    float lastGain = 0.62f;
    piano::PeakLimiter limiter;
    PluginSlotController controller;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::String active, error;
    bool initialised = false;
};
}
