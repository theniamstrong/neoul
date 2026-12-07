#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace eg
{

/** Thin wrapper around one NeuralAmpModelerCore model (.nam file).

    NeuralAmpModelerCore needs C++20, so it is compiled in its own library and only this
    plain C++ interface is visible to the rest of the app (which stays C++17).

    - load() and reset() may allocate and take time: message thread (or device start) only.
    - process() is real-time safe once reset() was called with a block size >= numSamples.
*/
class NamModel
{
public:
    ~NamModel();

    /** Returns nullptr and fills `error` if the file cannot be read or is not a supported model. */
    static std::unique_ptr<NamModel> load (const std::filesystem::path& file, std::string& error);

    void reset (double sampleRate, int maximumBlockSize);
    void process (const float* input, float* output, int numSamples, float gain = 0.5f, float tone = 0.5f) noexcept;
    bool hasDriveControls() const noexcept { return conditioned; }
    const std::vector<std::string>& getControlNames() const noexcept { return controlNames; }

    /** Sample rate the model was trained at (-1 if the file does not say). */
    double getExpectedSampleRate() const noexcept;
    bool supportsArbitrarySampleRate() const noexcept;

    /** dBu of the capture's 0 dBFS input, if the file states it (NAM "input calibration"). */
    bool hasInputLevel() const noexcept;
    double getInputLevelDbu() const noexcept;

    /** dBu of the capture's 0 dBFS output, if the file states it (NAM "output calibration"). */
    bool hasOutputLevel() const noexcept;
    double getOutputLevelDbu() const noexcept;

    /** Output loudness for a standard test input, if known (used to normalise models). */
    bool hasLoudness() const noexcept;
    double getLoudnessDb() const noexcept;

    const std::string& getArchitecture() const noexcept { return architecture; }

private:
    NamModel();

    struct Impl;
    std::unique_ptr<Impl> impl;
    std::string architecture;
    bool conditioned = false;
    std::vector<std::string> controlNames;
};

} // namespace eg
