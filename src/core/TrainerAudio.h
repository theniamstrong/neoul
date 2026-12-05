#pragma once

#include <juce_core/juce_core.h>
#include <array>
#include <atomic>
#include <cmath>

namespace eg
{
/** Single-producer queues between the device callback and the trainer window. */
class TrainerAudio
{
public:
    struct Packet
    {
        int count = 0, generation = 0;
        uint64_t firstFrame = 0;
        double sampleRate = 0, timeMs = 0;
        std::array<float, 1024> samples;
    };

    struct Tone
    {
        double timeMs = 0, frequency = 0, duration = 0;
        float gain = 0;
        bool pluck = false;
        unsigned revision = 0;
    };

    void enable (bool value) noexcept { enabled.store (value); }
    bool hasInput() const noexcept    { return inputAvailable.load(); }
    void silenceInput() noexcept      { inputAvailable.store (false); }
    void stopTones() noexcept         { toneRevision.fetch_add (1); }

    void setLatency (int input, int output) noexcept
    {
        inputLatency = juce::jmax (0, input);
        outputLatency = juce::jmax (0, output);
    }

    void deviceStopped() noexcept
    {
        inputAvailable.store (false);
        lastChannel = -1;
        stopTones();
    }

    void beginBlock (const float* input, int channel, int count, double rate) noexcept
    {
        inputAvailable.store (input != nullptr);
        if (! enabled.load() && toneQueue.getNumReady() == 0 && activeCount == 0)
            return;

        const auto now = juce::Time::getMillisecondCounterHiRes();
        outputTimeMs = now + 1000.0 * outputLatency / rate;
        if (channel != lastChannel || rate != lastRate)
        {
            ++generation;
            frame = 0;
            lastChannel = channel;
            lastRate = rate;
        }

        if (input != nullptr && enabled.load())
            for (int offset = 0; offset < count;)
            {
                const auto slot = inputQueue.write (1);
                if (slot.blockSize1 == 0)
                    break;
                auto& packet = packets[(size_t) slot.startIndex1];
                packet.count = juce::jmin (count - offset, (int) packet.samples.size());
                packet.firstFrame = frame + (uint64_t) offset;
                packet.generation = generation;
                packet.sampleRate = rate;
                packet.timeMs = now - 1000.0 * (count - offset + inputLatency) / rate;
                std::copy_n (input + offset, packet.count, packet.samples.begin());
                offset += packet.count;
            }
        frame += (uint64_t) count;
    }

    bool read (Packet& packet) noexcept
    {
        const auto slot = inputQueue.read (1);
        if (slot.blockSize1 == 0)
            return false;
        packet = packets[(size_t) slot.startIndex1];
        return true;
    }

    void schedule (Tone tone) noexcept
    {
        const auto slot = toneQueue.write (1);
        if (slot.blockSize1 != 0)
        {
            tone.revision = toneRevision.load();
            pending[(size_t) slot.startIndex1] = tone;
        }
    }

    void mix (float* left, float* right, int offset, int count, double rate) noexcept
    {
        const auto revision = toneRevision.load();
        {
            const auto slot = toneQueue.read (toneQueue.getNumReady());
            slot.forEach ([&] (int index)
            {
                const auto& tone = pending[(size_t) index];
                if (tone.revision == revision && activeCount < active.size())
                    active[activeCount++] = tone;
            });
        }
        if (activeCount == 0)
            return;

        const auto firstMs = outputTimeMs + 1000.0 * offset / rate;
        const auto endMs = firstMs + 1000.0 * count / rate;
        size_t remaining = 0;
        for (size_t index = 0; index < activeCount; ++index)
        {
            const auto tone = active[index];
            if (tone.revision != revision)
                continue;
            for (int i = 0; i < count; ++i)
            {
                const auto age = (firstMs - tone.timeMs) / 1000.0 + i / rate;
                if (age < 0 || age >= tone.duration)
                    continue;
                const auto phase = age * tone.frequency;
                const auto attack = juce::jmin (1.0, age / 0.003);
                const auto decay = std::exp (-6.0 * age / tone.duration);
                const auto wave = tone.pluck ? 4.0 * std::abs (phase - std::floor (phase + 0.5)) - 1.0
                                             : std::sin (6.283185307179586 * phase);
                const auto sample = tone.gain * (float) (attack * decay * wave);
                left[i] += sample;
                right[i] += sample;
            }
            if (endMs < tone.timeMs + 1000.0 * tone.duration)
                active[remaining++] = tone;
        }
        activeCount = remaining;
    }

private:
    static constexpr int inputCapacity = 128, toneCapacity = 32;
    std::unique_ptr<Packet[]> packets = std::make_unique<Packet[]> (inputCapacity);
    juce::AbstractFifo inputQueue { inputCapacity }, toneQueue { toneCapacity };
    std::array<Tone, toneCapacity> pending {}, active {};
    size_t activeCount = 0;
    std::atomic<bool> enabled { false }, inputAvailable { false };
    std::atomic<unsigned> toneRevision { 0 };
    int generation = 0, lastChannel = -1, inputLatency = 0, outputLatency = 0;
    uint64_t frame = 0;
    double lastRate = 0, outputTimeMs = 0;
};
} // namespace eg
