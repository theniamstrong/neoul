#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

#include <atomic>
#include <memory>

namespace eg
{

/** Writes the raw guitar input to a mono 32-bit float WAV (or two inputs to a stereo one, for a pedalboard's L/R out): the samples the device delivered,
    before the input gain and everything after it, so a take can be measured and re-amped
    later at the level it really had.

    push() runs on the audio thread: it copies into a FIFO that a background thread empties
    to disk, and it never allocates, touches the disk or waits (a try-lock it can only lose
    during stop(), which by then discards the block anyway). Everything else is message thread.

    A take is only usable if it has no holes, so stop() reports what went wrong instead of
    leaving it to be noticed later: samples the disk could not keep up with, a device that
    stopped mid-take, and a file that does not read back at the length that was recorded.
*/
class InputRecorder
{
public:
    static constexpr double maxSeconds = 30.0 * 60.0;   // ~400 MB; a forgotten take stops here
    static constexpr float clipLevel = 0.999f;

    struct Result
    {
        juce::File file;
        double sampleRate = 0.0;
        juce::int64 samples = 0, droppedSamples = 0, clippedSamples = 0;
        float peak = 0.0f;
        bool deviceInterrupted = false;
        bool readsBackComplete = false;

        double getSeconds() const noexcept { return sampleRate > 0.0 ? (double) samples / sampleRate : 0.0; }
        bool isComplete() const noexcept   { return samples > 0 && droppedSamples == 0 && ! deviceInterrupted && readsBackComplete; }
    };

    /** The FIFO holds this many samples: ~5 s at 48 kHz, far more than a disk stall. */
    explicit InputRecorder (int fifoSamples = 1 << 18);
    ~InputRecorder();

    /** Refuses a file that already exists. Returns an empty string, or what went wrong. */
    juce::String start (const juce::File& newFile, double sampleRate, int numChannels = 1);
    int getNumChannels() const noexcept { return channelCount; }

    /** Finishes the file. A take that captured nothing leaves no file behind. */
    Result stop();

    bool isRecording() const noexcept { return threadedWriter != nullptr; }
    double getSeconds() const noexcept;

    /** True when the take has to end: the device stopped, or maxSeconds was reached. */
    bool needsStopping() const noexcept;

    //== Audio thread ================================================================
    /** Takes exactly as many channels as the take was started with; anything else is ignored. */
    void push (const float* const* channels, int numChannels, int numSamples) noexcept;
    void push (const float* samples, int numSamples) noexcept { push (&samples, 1, numSamples); }

    /** Any thread. Nothing more is recorded: a restarted device may run at another rate,
        and the gap would be invisible in the file. */
    void markDeviceInterrupted() noexcept { deviceInterrupted.store (true); }

private:
    const int fifoSize;
    juce::TimeSliceThread writerThread { "EG input recorder" };
    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> threadedWriter;
    juce::SpinLock writerLock;

    juce::File currentFile;
    double currentRate = 0.0;
    int channelCount = 1;
    std::atomic<juce::int64> samplesWritten { 0 };
    std::atomic<bool> deviceInterrupted { false };

    // Audio thread only while recording; read by stop() once it has taken the writer away
    juce::int64 droppedSamples = 0, clippedSamples = 0;
    float peak = 0.0f;

    JUCE_DECLARE_NON_COPYABLE (InputRecorder)
};

} // namespace eg
