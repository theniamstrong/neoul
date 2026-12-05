#pragma once

#include <juce_dsp/juce_dsp.h>

#include <atomic>

namespace eg
{

/** Cabinet impulse response for one amp lane (mono .wav/.aiff, any length/rate).

    Uses juce::dsp::Convolution: the file is read on the calling thread, prepared (resampled,
    partitioned) on Convolution's background thread and swapped in by process() with a short
    crossfade, so loading while playing does not click and process() never allocates.
    Zero latency. The IR is normalised to unit energy so different cabinets land at similar levels.

    load/clear/prepare: message thread (or device start). process(): audio thread.
    juce::dsp::Convolution does not allow its methods to interleave, so every call to it is
    made under convolutionLock. The audio thread only tries the lock and never waits: the
    message thread holds it just for the wait-free loadImpulseResponse() call.
*/
class CabinetIR
{
public:
    CabinetIR();

    /** Returns an error text, empty on success. */
    juce::String load (const juce::File& file);
    void clear();

    bool isLoaded() const noexcept              { return loaded.load(); }
    juce::File getFile() const                  { return file; }
    juce::String getName() const                { return file.getFileNameWithoutExtension(); }

    /** Length of the IR currently in use by the audio thread, in samples (0 until swapped in). */
    int getCurrentIRSize() const;

    void prepare (double sampleRate, int maximumBlockSize);

    /** Mono in place. Passes the signal through while no IR is loaded. */
    void process (float* mono, int numSamples) noexcept;

    static constexpr double maxLengthSeconds = 1.0;   // longer files are trimmed

private:
    juce::dsp::Convolution convolution;
    mutable juce::SpinLock convolutionLock;
    juce::File file;
    std::atomic<bool> loaded { false }, prepared { false };
    int maxBlock = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CabinetIR)
};

} // namespace eg
