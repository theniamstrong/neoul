#pragma once

#include "core/TrainerAudio.h"
#include <juce_gui_extra/juce_gui_extra.h>

namespace eg
{
#if EG_PIANO_APP
class PianoPluginHost;
#endif
class TrainerWindow final : public juce::DocumentWindow, private juce::Timer
{
public:
    TrainerWindow (TrainerAudio&, std::function<void()> showAudioSettings, juce::File webData = {},
                   bool pianoMode = false);
    ~TrainerWindow() override;
    void open();
    void closeButtonPressed() override;
    static bool isAvailable();

private:
    void timerCallback() override;
    juce::WebBrowserComponent::Options makeOptions();
    void emit (const juce::Identifier&, const juce::var&);

    TrainerAudio& audio;
    std::function<void()> showAudioSettings;
    juce::File profile;
#if EG_PIANO_APP
    std::unique_ptr<PianoPluginHost> pianoHost;
#endif
    class PianoMidi;
    std::unique_ptr<PianoMidi> piano;
    juce::WebBrowserComponent* browser = nullptr;
    bool streaming = false;
    bool reportedInput = false;
};
} // namespace eg
