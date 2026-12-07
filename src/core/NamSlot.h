#pragma once

#include "nam/NamModel.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <atomic>
#include <memory>

namespace eg
{

/** One embedded NAM model (.nam file): an amp lane's amp, or a pedal block's capture - the
    alternative to a hosted VST3.

    Levels:
    - Input calibration (both): when the file states the dBu level of its 0 dBFS input, the
      signal is scaled so that the capture sees the same voltage as the real gear did. The rig
      assumes 0 dBFS = +12 dBu at the interface (a typical interface DI input at minimum gain), as the pedal
      models do.
    - Amp output: models that state their loudness are brought to -18 dB, as the NAM plug-in does.
    - Pedal output: a pedal's level is part of its sound, so it is never normalised. When the file
      states the dBu of its 0 dBFS output, the output is put back on the rig's +12 dBu scale (a
      capture recorded the way the capture guide says, at +12 dBu, is left as it is). A trim on top
      sets the level by ear.

    Threading as HostedPluginSlot: load/clear/prepare on the message thread (or device start),
    process() on the audio thread; it never blocks (silence while a swap is in progress).
*/
class NamSlot
{
public:
    enum class Calibration { amp, pedal };

    explicit NamSlot (Calibration c = Calibration::amp) : calibration (c) {}
    ~NamSlot();

    /** Loads and prepares a model, then swaps it in. Returns an error text, empty on success. */
    juce::String load (const juce::File& file);
    void clear();

    bool isLoaded() const noexcept                 { return loaded.load(); }
    juce::File getFile() const                     { return file; }
    juce::String getName() const                   { return file.getFileNameWithoutExtension(); }
    juce::String describe() const;

    /** True if the model was trained at another rate and cannot adapt (it then sounds wrong). */
    bool hasSampleRateMismatch() const noexcept    { return rateMismatch.load(); }

    /** Extra output level, any thread (applied from the next block). */
    void setTrimDb (float db) noexcept             { trimDb.store (db); }
    float getTrimDb() const noexcept               { return trimDb.load(); }
    bool hasDriveControls() const noexcept         { return conditioned.load(); }
    /** The knobs a knob capture turns, by the pedal's own names (one or two); set on the message thread. */
    const juce::StringArray& getControlNames() const noexcept { return controlNames; }
    float getDriveGain() const noexcept            { return driveGain.load(); }
    float getDriveTone() const noexcept            { return driveTone.load(); }
    void setDriveGain (float value) noexcept       { driveGain.store (juce::jlimit (0.0f, 10.0f, value)); }
    void setDriveTone (float value) noexcept       { driveTone.store (juce::jlimit (0.0f, 10.0f, value)); }

    void prepare (double sampleRate, int maximumBlockSize);

    /** Mono in place. numSamples must be <= the prepared block size. */
    void process (float* mono, int numSamples) noexcept;

    static constexpr double interfaceDbuAtFullScale = 12.0;
    static constexpr double targetLoudnessDb = -18.0;

private:
    void updateRateCheck();

    const Calibration calibration;
    std::atomic<float> trimDb { 0.0f };
    std::atomic<float> driveGain { 5.0f }, driveTone { 5.0f };
    std::atomic<bool> conditioned { false };
    juce::StringArray controlNames;

    std::unique_ptr<NamModel> model;
    juce::SpinLock swapLock;
    juce::File file;

    double currentSampleRate = 48000.0;
    int currentBlockSize = 128;
    float inputGain = 1.0f, outputGain = 1.0f;
    juce::HeapBlock<float> scratch;
    int scratchSize = 0;

    std::atomic<bool> loaded { false }, rateMismatch { false };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (NamSlot)
};

} // namespace eg
