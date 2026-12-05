#pragma once

#include "Transport.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <atomic>
#include <vector>

namespace eg
{

/** Click track: a short sine "tick" on every beat, higher and louder on beat 1.
    Controls are atomics; process() runs on the audio thread and never allocates. */
class Metronome
{
public:
    void prepare (double sampleRate);
    void process (float* left, float* right, int numSamples, double bpm) noexcept;

    void setEnabled (bool shouldBeOn) noexcept   { enabled.store (shouldBeOn); }
    bool isEnabled() const noexcept              { return enabled.load(); }
    void setLevelDb (float db) noexcept          { levelDb.store (db); }
    float getLevelDb() const noexcept            { return levelDb.load(); }
    void setBeatsPerBar (int beats) noexcept     { beatsPerBar.store (juce::jlimit (1, 12, beats)); }
    int getBeatsPerBar() const noexcept          { return beatsPerBar.load(); }

    /** 0-based beat within the bar that sounded last (for a blinking UI light). */
    int getCurrentBeat() const noexcept          { return currentBeat.load (std::memory_order_relaxed); }

private:
    std::atomic<bool> enabled { false };
    std::atomic<float> levelDb { -12.0f };
    std::atomic<int> beatsPerBar { 4 }, currentBeat { 0 };

    double sampleRate = 48000.0, samplesToNextBeat = 0.0;
    int beatIndex = 0, clickPosition = -1, clickLength = 1440;
    float clickFrequency = 1000.0f, clickGain = 0.0f;
    bool wasEnabled = false;
};

//==============================================================================
/** Single-button looper like a looper pedal: record -> play -> overdub -> play ..., plus
    stop and clear. It records the processed rig output (before the master volume) and
    plays the loop back on top of what you play live.

    The loop memory is allocated in prepare() (never on the audio thread). Commands are
    atomic requests picked up by the audio thread at the next block. Loop edges get a short
    fade so the loop point does not click.
*/
class Looper
{
public:
    enum class State { empty, recording, playing, overdubbing, stopped };

    static constexpr double maxSeconds = 60.0;

    void prepare (double sampleRate);
    void process (juce::AudioBuffer<float>& io, int numSamples) noexcept;

    // Any thread
    void pressRecordPlay() noexcept  { pending.fetch_or (recordPlayBit); }
    void pressStop() noexcept        { pending.fetch_or (stopBit); }
    void pressClear() noexcept       { pending.fetch_or (clearBit); }

    void setLevelDb (float db) noexcept { levelDb.store (db); }
    float getLevelDb() const noexcept   { return levelDb.load(); }

    State getState() const noexcept          { return (State) state.load(); }
    double getLengthSeconds() const noexcept { return (double) length.load() / sampleRateForUi.load(); }
    double getPositionSeconds() const noexcept
    {
        return (double) (getState() == State::recording ? length.load() : position.load()) / sampleRateForUi.load();
    }

    static juce::String describe (State);

private:
    enum : int { recordPlayBit = 1, stopBit = 2, clearBit = 4 };

    void handleCommands() noexcept;
    void finishRecording() noexcept;

    juce::AudioBuffer<float> loop;
    std::atomic<int> pending { 0 }, state { (int) State::empty }, length { 0 }, position { 0 };
    std::atomic<double> sampleRateForUi { 48000.0 };
    std::atomic<float> levelDb { 0.0f };
    juce::SmoothedValue<float> playGain;
    int fadeSamples = 240;
};

//==============================================================================
/** Monophonic pitch detection (YIN) for the tuner. Runs on the message thread on a copy of
    the recent input; works on a 2x-decimated signal so a low E (and drop tunings) fits. */
class PitchDetector
{
public:
    explicit PitchDetector (double sampleRate);

    /** Returns the fundamental in Hz, or 0 if no clear pitch (silence, noise, chords). */
    float detect (const float* samples, int numSamples);

    /** Nearest note for a frequency: name (e.g. "E2"), and offset in cents (-50..+50). */
    struct Note { juce::String name; float cents = 0.0f; int midi = 0; };
    static Note noteFor (float frequency, float referenceA4 = 440.0f);

    static constexpr int windowSize = 8192;     // input samples analysed (~170 ms at 48 kHz)

private:
    double sampleRate;
    std::vector<float> decimated, difference;
};

} // namespace eg
