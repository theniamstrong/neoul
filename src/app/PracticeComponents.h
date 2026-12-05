#pragma once

#include "Rig.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace eg
{

/** Strip with the practice tools: tuner, metronome (tempo, tap, click level) and, optionally, the looper. */
class PracticeBar final : public juce::Component
{
public:
    explicit PracticeBar (Rig&, bool withLooper = true);

    std::function<void()> onSettingsChanged;   // metronome level / looper level (saved by the main screen)

    void refresh();
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void styleSmallSlider (juce::Slider&, double min, double max, double value);

    Rig& rig;
    const bool showLooper;
    juce::TextButton tunerButton { juce::String::fromUTF8 ("튜너 (U)") },
                     metronomeButton { juce::String::fromUTF8 ("클릭 (J)") },
                     minusButton { juce::String::fromUTF8 ("−") }, plusButton { "+" },
                     tapButton { juce::String::fromUTF8 ("탭 (H)") },
                     recordButton { juce::String::fromUTF8 ("녹음 (L)") },
                     stopButton { juce::String::fromUTF8 ("정지 (K)") },
                     clearButton { juce::String::fromUTF8 ("지우기") };
    juce::Label tempoLabel, bpmValue, clickLabel, looperLabel, looperInfo, loopLevelLabel;
    juce::Slider clickLevel, loopLevel;
    juce::Rectangle<int> beatLightArea;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PracticeBar)
};

//==============================================================================
/** Full-size tuner shown over the chain while tuning (the output is muted meanwhile). */
class TunerOverlay final : public juce::Component
{
public:
    explicit TunerOverlay (Rig&);
    // Opaque: nothing of the chain shows through while tuning.

    /** Feed the latest detected frequency (0 = no clear pitch). */
    void setReading (float frequency);

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    Rig& rig;
    juce::TextButton closeButton { juce::String::fromUTF8 ("튜너 닫기 (U)") };
    float shownFrequency = 0.0f, smoothedCents = 0.0f;
    PitchDetector::Note note;
    int framesWithoutPitch = 0;
};

} // namespace eg
