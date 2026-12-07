#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

#include <atomic>
#include <optional>
#include <vector>

namespace eg
{

/** Re-amp capture for NAM training: plays a test signal (normally NAM's standard input file,
    v3_0_0.wav) out of one device output into the pedal, and records the pedal's return on one
    device input, sample for sample, in the same audio callbacks. The recording therefore has
    exactly the input file's length and starts at the same sample, which is what the NAM
    trainer expects of output.wav (it measures the round-trip delay itself, from the blips).

    While a capture runs the engine sends nothing else to the device: the rig is not processed,
    the chosen output carries the test signal only and every other output is silent.

    process() runs on the audio thread. It never allocates or touches the disk: start()
    allocates the whole recording up front (~35 MB for the 3 minute v3 file) and the message
    thread reads it only after the audio thread has published `finished`.

    analyse() repeats the checks the NAM trainer makes on output.wav (nam/train/core.py and
    nam/data.py), so a bad take is noticed while the pedal is still at hand:
      - a sample at full scale ("Output clipped.")
      - the latency blips (v3: 10.5 s and 11.5 s) must trigger, from -1000 to +9999 samples
      - the 9 s that the v3 file plays both at its start and at its end must come back the
        same: ESR <= 0.01, or the trainer refuses the data (noise, hum, drift, a dropout)
*/
class ReampCapture
{
public:
    static constexpr double maxInputSeconds = 10.0 * 60.0;
    static constexpr float clipLevel = 0.999f;       // the trainer fails at 1.0; leave 24-bit rounding room
    static constexpr double maxReplicateEsr = 0.01;  // nam/train/core.py _check_v3

    struct Settings
    {
        int outputChannel = 0;   // index into the device's *active* outputs
        int returnChannel = 0;   // index into the device's *active* inputs
        float levelDb = 0.0f;    // test signal level; 0 dB plays the file as it is
    };

    struct Analysis
    {
        float peak = 0.0f;
        juce::int64 clippedSamples = 0;
        bool looksLikeNamV3 = false;
        std::optional<float> noiseFloor;     // max |sample| between the v3 blips' noise window
        std::optional<int> latencySamples;   // what the trainer's blip calibration finds
        std::optional<double> replicateEsr;  // start vs end repeat
        juce::StringArray problems, notes;

        bool passed() const noexcept { return problems.isEmpty(); }
    };

    ReampCapture() = default;

    //== Message thread ==============================================================
    /** Reads a mono WAV into memory. Refused while a capture runs. Empty string, or the error. */
    juce::String loadInput (const juce::File&);
    void clearInput();
    /** For tests and other sources: uses these samples as the test signal. */
    juce::String setInput (std::vector<float> samples, double sampleRate, const juce::File& source = {});

    bool hasInput() const noexcept                  { return ! signal.empty(); }
    const juce::File& getInputFile() const noexcept { return inputFile; }
    double getInputRate() const noexcept            { return inputRate; }
    juce::int64 getInputLength() const noexcept     { return (juce::int64) signal.size(); }
    const std::vector<float>& getInput() const noexcept { return signal; }

    /** The device must run at the input's rate. Empty string, or why not. */
    juce::String start (const Settings&, double deviceSampleRate);

    /** A short measurement run instead of a take: plays `probeSignal` as it is (Settings::levelDb
        is ignored) and records the return, the same way. All zeros = listen only (e.g. measure the
        guitar's peak on the return input). The loaded input file is kept. */
    juce::String startProbe (std::vector<float> probeSignal, const Settings&, double deviceSampleRate);
    bool isProbe() const noexcept { return probing; }
    void cancel() noexcept;

    bool isRunning() const noexcept  { return state.load() == State::running; }
    bool isFinished() const noexcept { return state.load() == State::finished; }
    bool wasStoppedByPanic() const noexcept { return state.load() == State::panicked; }
    void stopForPanic() noexcept;
    double getProgress() const noexcept;
    const Settings& getSettings() const noexcept { return settings; }

    /** Peak of the return since the last call (for a meter). */
    float popReturnPeak() noexcept { return returnPeak.exchange (0.0f); }

    /** After isFinished(): the recording (the input's length) and whether it is whole. */
    const std::vector<float>& getRecording() const noexcept { return recording; }
    bool wasInterrupted() const noexcept   { return interrupted.load(); }
    bool wasReturnMissing() const noexcept { return returnMissing.load(); }

    /** Back to idle so a new capture can start (keeps the input). */
    void reset() noexcept;

    /** Mono 24-bit PCM at the input's rate (what the trainer reads with wavio). */
    static juce::String writeWav (const juce::File&, const std::vector<float>&, double sampleRate);

    static Analysis analyse (const std::vector<float>& input, const std::vector<float>& output, double sampleRate);

    //== Level calibration (all levels in dB relative to the return input's full scale) ==
    static constexpr float probeSineDb = -12.0f;
    static constexpr double probeSineSeconds = 2.0;

    /** A 1 kHz sine at `levelDb` peak, with 10 ms fades. */
    static std::vector<float> makeSine (double sampleRate, double seconds, float levelDb, double frequency = 1000.0);
    static std::vector<float> makeDriveInput();
    /** Peak dBFS of the 1 kHz send tone. Returns -150 when it does not dominate the return. */
    static float sineLevelDb (const std::vector<float>& recording, double sampleRate);
    static float peakDb (const std::vector<float>&);

    /** The test level that makes the input file's peak reach the pedal as hot as the guitar
        does: guitarPeakDb is the guitar's peak on the return input, pathGainDb what the cable
        from the test output does to a signal (measured into the same input). */
    static float testLevelFor (float guitarPeakDb, float inputPeakDb, float pathGainDb) noexcept
    {
        return guitarPeakDb - inputPeakDb - pathGainDb;
    }

    //== Audio thread ================================================================
    /** Returns false when no capture is running (the engine then plays the rig as usual).
        Otherwise it fills every output and the engine must not touch them. */
    bool process (const float* const* inputs, int numInputs, float* const* outputs, int numOutputs,
                  int numSamples) noexcept;

    /** Any thread: the device stopped, so the take has a hole. */
    void markDeviceInterrupted() noexcept;

private:
    enum class State { idle, running, finished, panicked };

    std::vector<float> signal, probe, recording;
    const std::vector<float>* playing = &signal;
    bool probing = false;
    juce::File inputFile;
    double inputRate = 0.0;
    Settings settings;
    float gain = 1.0f;

    std::atomic<State> state { State::idle };
    std::atomic<juce::int64> position { 0 };
    std::atomic<bool> interrupted { false }, returnMissing { false }, busy { false };
    std::atomic<float> returnPeak { 0.0f };

    JUCE_DECLARE_NON_COPYABLE (ReampCapture)
};

} // namespace eg
