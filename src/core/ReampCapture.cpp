#include "ReampCapture.h"

#include <thread>

using namespace juce;

namespace eg
{

namespace
{
    // NAM v3_0_0.wav layout at 48 kHz (nam/train/core.py, _V3_DATA_INFO and _check_v3)
    constexpr int64 v3Rate = 48000;
    constexpr int64 v3BlipsStart = 480000;
    constexpr int64 v3Blips[] { 504000, 552000 };
    constexpr int64 v3NoiseStart = 492000, v3NoiseEnd = 498000;
    constexpr int64 v3Validation = 432000;   // 9 s played at both ends of the file
    constexpr int lookBefore = 1000, lookAfter = 10000;

    float maxAbs (const std::vector<float>& x, int64 start, int64 end)
    {
        float m = 0.0f;

        for (auto i = jmax ((int64) 0, start); i < jmin ((int64) x.size(), end); ++i)
            m = jmax (m, std::abs (x[(size_t) i]));

        return m;
    }

    bool looksLikeV3 (const std::vector<float>& x, double rate)
    {
        const auto n = (int64) x.size();

        return (int64) rate == v3Rate && n >= v3Blips[1] + lookAfter && n >= 2 * v3Validation
            && maxAbs (x, v3NoiseStart, v3NoiseEnd) == 0.0f
            && maxAbs (x, v3Blips[0], v3Blips[0] + 100) > 0.1f
            && maxAbs (x, v3Blips[1], v3Blips[1] + 100) > 0.1f;
    }

    String dbText (float gain)
    {
        return String (Decibels::gainToDecibels (gain, -150.0f), 1) + " dBFS";
    }
}

String ReampCapture::loadInput (const File& file)
{
    if (isRunning())
        return "A capture is running.";

    WavAudioFormat wav;
    std::unique_ptr<AudioFormatReader> reader;

    if (auto stream = file.createInputStream())
        reader.reset (wav.createReaderFor (stream.release(), true));

    if (reader == nullptr)
        return "Not a readable WAV file: " + file.getFullPathName();

    if (reader->numChannels != 1)
        return file.getFileName() + " has " + String (reader->numChannels) + " channels; the NAM input is mono.";

    if (reader->lengthInSamples <= 0 || reader->lengthInSamples > (int64) (maxInputSeconds * reader->sampleRate))
        return file.getFileName() + " is empty or longer than " + String ((int) (maxInputSeconds / 60)) + " minutes.";

    AudioBuffer<float> buffer (1, (int) reader->lengthInSamples);

    if (! reader->read (&buffer, 0, buffer.getNumSamples(), 0, true, false))
        return "Could not read " + file.getFileName();

    std::vector<float> samples (buffer.getReadPointer (0), buffer.getReadPointer (0) + buffer.getNumSamples());
    return setInput (std::move (samples), reader->sampleRate, file);
}

String ReampCapture::setInput (std::vector<float> samples, double sampleRate, const File& source)
{
    if (isRunning())
        return "A capture is running.";

    if (samples.empty() || sampleRate <= 0.0)
        return "The test signal is empty.";

    // On cancellation a callback may still be reading the previous signal.
    while (busy.load())
        std::this_thread::yield();
    signal = std::move (samples);
    inputRate = sampleRate;
    inputFile = source;
    reset();
    return {};
}

void ReampCapture::clearInput()
{
    if (isRunning())
        return;
    while (busy.load())
        std::this_thread::yield();
    signal.clear();
    inputFile = File();
    inputRate = 0.0;
    reset();
}

String ReampCapture::start (const Settings& newSettings, double deviceSampleRate)
{
    if (isRunning())
        return "A capture is already running.";

    if (signal.empty())
        return "Choose the NAM input file first.";

    if (deviceSampleRate <= 0.0)
        return "The audio device is not running.";

    if ((int64) deviceSampleRate != (int64) inputRate)
        return "The device runs at " + String (deviceSampleRate, 0) + " Hz but the input file is "
             + String (inputRate, 0) + " Hz. Set the device to " + String (inputRate, 0) + " Hz (Audio Settings).";

    // A cancelled run may still be inside process(); its block ends within one callback.
    for (int i = 0; i < 200 && busy.load(); ++i)
        std::this_thread::sleep_for (std::chrono::milliseconds (1));

    settings = newSettings;
    gain = Decibels::decibelsToGain (jlimit (-40.0f, 0.0f, settings.levelDb));
    playing = &signal;
    probing = false;
    recording.assign (signal.size(), 0.0f);
    position.store (0);
    interrupted.store (false);
    returnMissing.store (false);
    returnPeak.store (0.0f);
    state.store (State::running);
    return {};
}

String ReampCapture::startProbe (std::vector<float> probeSignal, const Settings& newSettings, double deviceSampleRate)
{
    if (isRunning())
        return "A capture is already running.";

    if (deviceSampleRate <= 0.0)
        return "The audio device is not running.";

    if (probeSignal.empty())
        return "The measurement signal is empty.";

    for (int i = 0; i < 200 && busy.load(); ++i)
        std::this_thread::sleep_for (std::chrono::milliseconds (1));

    settings = newSettings;
    gain = 1.0f;
    probe = std::move (probeSignal);
    playing = &probe;
    probing = true;
    recording.assign (probe.size(), 0.0f);
    position.store (0);
    interrupted.store (false);
    returnMissing.store (false);
    returnPeak.store (0.0f);
    state.store (State::running);
    return {};
}

void ReampCapture::cancel() noexcept
{
    auto expected = State::running;
    state.compare_exchange_strong (expected, State::idle);
}

void ReampCapture::reset() noexcept
{
    if (! isRunning())
        state.store (State::idle);
}

void ReampCapture::stopForPanic() noexcept
{
    auto expected = State::running;
    state.compare_exchange_strong (expected, State::panicked);
}

double ReampCapture::getProgress() const noexcept
{
    return playing->empty() ? 0.0 : (double) position.load() / (double) playing->size();
}

void ReampCapture::markDeviceInterrupted() noexcept
{
    if (isRunning())
        interrupted.store (true);
}

bool ReampCapture::process (const float* const* inputs, int numInputs, float* const* outputs, int numOutputs,
                            int numSamples) noexcept
{
    busy.store (true);

    if (state.load() != State::running)
    {
        busy.store (false);
        return false;
    }

    const auto& sig = *playing;
    const auto total = (int64) sig.size();
    const auto pos = position.load (std::memory_order_relaxed);
    const auto n = (int) jmin ((int64) numSamples, total - pos);
    const float* ret = (inputs != nullptr && isPositiveAndBelow (settings.returnChannel, numInputs))
                         ? inputs[settings.returnChannel] : nullptr;

    for (int ch = 0; ch < numOutputs; ++ch)
        if (outputs[ch] != nullptr)
            FloatVectorOperations::clear (outputs[ch], numSamples);

    if (isPositiveAndBelow (settings.outputChannel, numOutputs) && outputs[settings.outputChannel] != nullptr)
        FloatVectorOperations::copyWithMultiply (outputs[settings.outputChannel], sig.data() + pos, gain, n);

    float peak = 0.0f;

    if (ret != nullptr)
    {
        FloatVectorOperations::copy (recording.data() + pos, ret, n);
        peak = FloatVectorOperations::findMaximum (ret, n);
        peak = jmax (peak, -FloatVectorOperations::findMinimum (ret, n));
    }
    else
    {
        returnMissing.store (true);
    }

    auto previous = returnPeak.load (std::memory_order_relaxed);
    while (peak > previous && ! returnPeak.compare_exchange_weak (previous, peak, std::memory_order_relaxed)) {}

    position.store (pos + n, std::memory_order_relaxed);

    if (pos + n >= total)
    {
        auto expected = State::running;
        state.compare_exchange_strong (expected, State::finished);
    }

    busy.store (false);
    return true;
}

String ReampCapture::writeWav (const File& file, const std::vector<float>& samples, double sampleRate)
{
    if (file.exists())
        return file.getFileName() + " already exists.";

    if (const auto created = file.getParentDirectory().createDirectory(); created.failed())
        return created.getErrorMessage();

    std::unique_ptr<OutputStream> stream = file.createOutputStream();

    if (stream == nullptr)
        return "Could not create " + file.getFullPathName();

    WavAudioFormat wav;
    auto writer = wav.createWriterFor (stream, AudioFormatWriter::Options{}
                                                   .withSampleRate (sampleRate)
                                                   .withNumChannels (1)
                                                   .withBitsPerSample (24));

    if (writer == nullptr)
    {
        stream.reset();
        file.deleteFile();
        return "Could not write a WAV file.";
    }

    const float* channels[] { samples.data() };
    const auto ok = writer->writeFromFloatArrays (channels, 1, (int) samples.size());
    writer.reset();

    if (! ok)
        return "Writing " + file.getFileName() + " failed.";

    // Judge the file itself: a full disk shows up as a short read-back
    if (auto in = file.createInputStream())
        if (std::unique_ptr<AudioFormatReader> reader (wav.createReaderFor (in.release(), true));
            reader != nullptr && reader->lengthInSamples == (int64) samples.size())
            return {};

    return file.getFileName() + " did not read back whole.";
}

std::vector<float> ReampCapture::makeSine (double sampleRate, double seconds, float levelDb, double frequency)
{
    const auto n = (size_t) jmax (1.0, seconds * sampleRate);
    const auto fade = jmin (n / 2, (size_t) (0.01 * sampleRate));
    const auto amplitude = Decibels::decibelsToGain (levelDb);
    std::vector<float> x (n);

    for (size_t i = 0; i < n; ++i)
    {
        auto g = amplitude;

        if (i < fade)
            g *= (float) i / (float) fade;
        else if (n - 1 - i < fade)
            g *= (float) (n - 1 - i) / (float) fade;

        x[i] = g * (float) std::sin (MathConstants<double>::twoPi * frequency * (double) i / sampleRate);
    }

    return x;
}

std::vector<float> ReampCapture::makeDriveInput()
{
    // The two identical 9 s passages and the two isolated timing impulses use the
    // existing re-amp alignment and repeatability checks. The middle passage is new.
    std::vector<float> signal (30 * v3Rate, 0.0f);
    Random random (47111);
    const double notes[] { 82.41, 110.0, 146.83, 196.0, 246.94, 329.63, 440.0 };
    for (int section = 0; section < 2; ++section)
    {
        const int offset = (section == 0 ? 0 : 12) * (int) v3Rate;
        for (int hit = 0; hit < 16; ++hit)
        {
            const auto onset = offset + (int) v3Rate / 4 + hit * (int) v3Rate / 2;
            const auto root = notes[(hit + 3 * section) % std::size (notes)];
            const auto level = 0.09 + 0.74 * ((hit * 5 + section) % 8) / 7.0;
            double noise = 0.0;
            for (int i = 0; i < (int) v3Rate / 2; ++i)
            {
                const auto t = (double) i / v3Rate;
                const auto phase = MathConstants<double>::twoPi * root * t;
                noise += 0.24 * ((2 * random.nextDouble() - 1) - noise);
                const auto picked = 0.55 * std::sin (phase) + 0.16 * std::sin (2 * phase)
                                  + 0.10 * std::sin (3 * phase) + 0.07 * std::sin (5 * phase);
                const auto chord = 0.44 * picked + 0.26 * std::sin (1.4983 * phase) + 0.20 * std::sin (2.52 * phase);
                const auto input = hit % 4 == 3 ? noise : (hit % 4 == 2 ? chord : picked) + noise * std::exp (-45 * t);
                const auto envelope = jmin (1.0, i / 36.0, (v3Rate / 2 - i) / 240.0) * std::exp (-3 * t);
                signal[(size_t) (onset + i)] = (float) (level * envelope * input);
            }
        }
    }
    for (auto blip : v3Blips)
        signal[(size_t) blip] = 0.5f;
    std::copy_n (signal.begin(), v3Validation, signal.end() - v3Validation);
    return signal;
}

float ReampCapture::sineLevelDb (const std::vector<float>& y, double sampleRate)
{
    // Skip the round trip and the fades: the middle half of the recording
    const auto n = y.size();
    const auto start = n / 4, end = n - n / 4;
    if (end <= start || sampleRate <= 2000.0)
        return -150.0f;

    // Quadrature correlation measures the tone independently of cable latency and polarity.
    const auto step = MathConstants<double>::twoPi * 1000.0 / sampleRate;
    double inPhase = 0.0, quadrature = 0.0, energy = 0.0;
    for (auto i = start; i < end; ++i)
    {
        const double sample = y[i];
        const double phase = step * (double) (i - start);
        inPhase += sample * std::cos (phase);
        quadrature += sample * std::sin (phase);
        energy += sample * sample;
    }

    const auto count = (double) (end - start);
    const auto toneEnergy = 2.0 * (inPhase * inPhase + quadrature * quadrature) / count;
    // Require 10 dB of tone above everything else in the measurement window.
    if (! std::isfinite (energy) || toneEnergy <= 10.0 * jmax (0.0, energy - toneEnergy))
        return -150.0f;

    return Decibels::gainToDecibels ((float) std::sqrt (2.0 * toneEnergy / count), -150.0f);
}

float ReampCapture::peakDb (const std::vector<float>& y)
{
    return Decibels::gainToDecibels (maxAbs (y, 0, (int64) y.size()), -150.0f);
}

ReampCapture::Analysis ReampCapture::analyse (const std::vector<float>& input, const std::vector<float>& y,
                                              double sampleRate)
{
    Analysis a;
    const auto n = (int64) y.size();

    for (auto s : y)
    {
        const auto level = std::abs (s);
        a.peak = jmax (a.peak, level);

        if (level >= clipLevel)
            ++a.clippedSamples;
    }

    if (y.size() != input.size())
        a.problems.add ("the recording is " + String (n) + " samples, the input " + String ((int64) input.size()));

    if (a.clippedSamples > 0)
        a.problems.add ("CLIPPED: " + String (a.clippedSamples) + " samples at full scale (the NAM trainer refuses "
                        "clipped output). Lower the return: the pedal's volume, the input gain on the interface, "
                        "or the test level.");
    else if (a.peak < Decibels::decibelsToGain (-50.0f))
        a.problems.add ("NO SIGNAL on the return (peak " + dbText (a.peak) + "): check the cables, the pedal's power "
                        "and footswitch, and which input is the return.");
    else if (a.peak > Decibels::decibelsToGain (-1.0f))
        a.notes.add ("the return peaks at " + dbText (a.peak) + ", close to clipping");

    a.looksLikeNamV3 = looksLikeV3 (input, sampleRate);

    if (! a.looksLikeNamV3)
    {
        a.notes.add ("the input is not NAM's standard v3_0_0.wav (48 kHz): latency and repeat checks skipped");
        return a;
    }

    // Latency, as the trainer calibrates it: average the two blip windows of the output and
    // take the first sample above the background noise.
    const auto background = maxAbs (y, v3NoiseStart, v3NoiseEnd);
    a.noiseFloor = background;
    const auto threshold = jmax (background + 0.0003f, 1.001f * background);

    for (int k = 0; k < lookBefore + lookAfter; ++k)
    {
        float sum = 0.0f;

        for (auto blip : v3Blips)
            sum += y[(size_t) (blip - lookBefore + k)];

        if (std::abs (sum / (float) std::size (v3Blips)) > threshold)
        {
            a.latencySamples = k - lookBefore;
            break;
        }
    }

    if (! a.latencySamples.has_value())
        a.problems.add ("the latency blips (at 10.5 s and 11.5 s) did not come back above the noise: the NAM "
                        "trainer cannot find the delay");
    else if (*a.latencySamples <= -lookBefore)
        a.problems.add ("the return arrives before the test signal: the return input is not the pedal");

    if (background > Decibels::decibelsToGain (-50.0f))
        a.notes.add ("noise between the blips " + dbText (background) + " (hum or hiss is learned with the pedal)");

    // The 9 s the file plays at its start and again at its end must come back the same
    double error = 0.0, energy = 0.0;

    for (int64 i = 0; i < v3Validation; ++i)
    {
        const auto target = (double) y[(size_t) (n - v3Validation + i)];
        const auto d = (double) y[(size_t) i] - target;
        error += d * d;
        energy += target * target;
    }

    if (energy > 0.0)
    {
        a.replicateEsr = error / energy;

        if (*a.replicateEsr > maxReplicateEsr)
            a.problems.add ("the repeat at the start and the end does not match (ESR " + String (*a.replicateEsr, 4)
                            + ", the trainer allows " + String (maxReplicateEsr, 2) + "): noise, hum, a knob moved, "
                            "a dropout or the device drifting");
    }

    return a;
}

} // namespace eg
