#include "InputRecorder.h"

using namespace juce;

namespace eg
{

InputRecorder::InputRecorder (int fifoSamples)
    : fifoSize (fifoSamples)
{
}

InputRecorder::~InputRecorder()
{
    stop();
}

String InputRecorder::start (const File& newFile, double sampleRate, int numChannels)
{
    if (isRecording())
        return "Already recording.";

    if (newFile.exists())
        return "Not recorded: " + newFile.getFileName() + " already exists.";

    if (sampleRate <= 0.0)
        return "Not recorded: the audio device is not running.";

    if (const auto created = newFile.getParentDirectory().createDirectory(); created.failed())
        return "Not recorded: " + created.getErrorMessage();

    std::unique_ptr<OutputStream> stream = newFile.createOutputStream();

    if (stream == nullptr)
        return "Not recorded: could not create " + newFile.getFullPathName();

    WavAudioFormat wav;
    auto writer = wav.createWriterFor (stream, AudioFormatWriter::Options{}
                                                   .withSampleRate (sampleRate)
                                                   .withNumChannels (jlimit (1, 2, numChannels))
                                                   .withBitsPerSample (32)
                                                   .withSampleFormat (AudioFormatWriterOptions::SampleFormat::floatingPoint));

    if (writer == nullptr)
    {
        stream.reset();
        newFile.deleteFile();   // the empty file made just above
        return "Not recorded: could not write a WAV file.";
    }

    samplesWritten.store (0);
    deviceInterrupted.store (false);
    droppedSamples = clippedSamples = 0;
    peak = 0.0f;
    currentFile = newFile;
    currentRate = sampleRate;
    channelCount = jlimit (1, 2, numChannels);

    writerThread.startThread();
    auto threaded = std::make_unique<AudioFormatWriter::ThreadedWriter> (writer.release(), writerThread, fifoSize);

    const SpinLock::ScopedLockType lock (writerLock);
    threadedWriter = std::move (threaded);
    return {};
}

InputRecorder::Result InputRecorder::stop()
{
    Result result;

    if (! isRecording())
        return result;

    std::unique_ptr<AudioFormatWriter::ThreadedWriter> finished;

    {
        const SpinLock::ScopedLockType lock (writerLock);
        finished = std::move (threadedWriter);
    }

    result.file = currentFile;
    result.sampleRate = currentRate;
    result.samples = samplesWritten.load();
    result.droppedSamples = droppedSamples;
    result.clippedSamples = clippedSamples;
    result.peak = peak;
    result.deviceInterrupted = deviceInterrupted.load();

    finished.reset();   // flushes what is left and closes the file
    writerThread.stopThread (2000);

    if (result.samples == 0)
    {
        currentFile.deleteFile();   // the header-only file this take created
        return result;
    }

    // The writer cannot report a failed disk write, so judge the file itself
    WavAudioFormat wav;

    if (auto stream = currentFile.createInputStream())
        if (std::unique_ptr<AudioFormatReader> reader (wav.createReaderFor (stream.release(), true)); reader != nullptr)
            result.readsBackComplete = reader->lengthInSamples == result.samples;

    return result;
}

double InputRecorder::getSeconds() const noexcept
{
    return currentRate > 0.0 ? (double) samplesWritten.load() / currentRate : 0.0;
}

bool InputRecorder::needsStopping() const noexcept
{
    return isRecording() && (deviceInterrupted.load() || getSeconds() >= maxSeconds);
}

void InputRecorder::push (const float* const* channels, int numChannels, int numSamples) noexcept
{
    const SpinLock::ScopedTryLockType lock (writerLock);

    if (! lock.isLocked() || threadedWriter == nullptr || deviceInterrupted.load() || numChannels != channelCount)
        return;

    if (! threadedWriter->write (channels, numSamples))
    {
        droppedSamples += numSamples;
        return;
    }

    for (int ch = 0; ch < numChannels; ++ch)
        for (int i = 0; i < numSamples; ++i)
        {
            const auto level = std::abs (channels[ch][i]);
            peak = jmax (peak, level);

            if (level >= clipLevel)
                ++clippedSamples;
        }

    samplesWritten.fetch_add (numSamples, std::memory_order_relaxed);
}

} // namespace eg
