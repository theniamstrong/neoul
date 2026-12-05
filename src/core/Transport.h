#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <array>
#include <atomic>

namespace eg
{

/** Shared musical time for the metronome, built-in effects and hosted effects.
    BPM is atomic. Playhead position belongs to the audio callback. */
class Transport final : public juce::AudioPlayHead
{
public:
    static constexpr float minBpm = 30.0f, maxBpm = 300.0f;

    void setBpm (float newBpm) noexcept      { bpm.store (juce::jlimit (minBpm, maxBpm, newBpm)); }
    float getBpm() const noexcept            { return bpm.load (std::memory_order_relaxed); }
    double secondsPerBeat() const noexcept   { return 60.0 / (double) getBpm(); }

    void resetPosition() noexcept
    {
        samples = 0;
        ppq = 0.0;
        position = {};
    }

    void beginBlock (int numSamples, double sampleRate) noexcept
    {
        const auto blockBpm = (double) getBpm();
        const auto blockSeconds = numSamples / sampleRate;
        position.setBpm (blockBpm);
        position.setTimeInSamples (samples);
        position.setTimeInSeconds (samples / sampleRate);
        position.setPpqPosition (ppq);
        position.setIsPlaying (true);

        samples += numSamples;
        ppq += blockSeconds * blockBpm / 60.0;
    }

    juce::Optional<PositionInfo> getPosition() const override { return position; }

private:
    std::atomic<float> bpm { 120.0f };
    PositionInfo position;
    int64_t samples = 0;
    double ppq = 0.0;
};

/** Tap tempo: average of the last few intervals; a pause longer than 2 s starts over.
    Message thread only. */
class TapTempo
{
public:
    /** Registers a tap at `nowMs`; returns the new tempo once two taps are in, else 0. */
    float tap (double nowMs)
    {
        if (count > 0 && nowMs - times[(size_t) ((count - 1) % maxTaps)] > 2000.0)
            count = 0;

        times[(size_t) (count % maxTaps)] = nowMs;
        ++count;

        if (count < 2)
            return 0.0f;

        const auto used = juce::jmin (count, maxTaps);
        const auto first = times[(size_t) ((count - used) % maxTaps)];
        const auto last = times[(size_t) ((count - 1) % maxTaps)];
        const auto interval = (last - first) / (double) (used - 1);

        return interval > 0.0 ? (float) (60000.0 / interval) : 0.0f;
    }

    void reset() noexcept { count = 0; }

private:
    static constexpr int maxTaps = 5;
    std::array<double, maxTaps> times {};
    int count = 0;
};

} // namespace eg
