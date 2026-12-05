#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace sai
{
using Stereo = std::array<float, 2>;

template <size_t N>
class Room
{
public:
    void prepare (double rate, const std::array<double, N>& delays, float seconds, float widthIn, float dampingIn)
    {
        sampleRate = rate;
        width = widthIn;
        damping = dampingIn;
        pickupScale = 1.0f / std::sqrt (float (N) * (1.0f + width * width));
        for (size_t i = 0; i < N; ++i)
            lines[i].assign (std::max (1, int (std::round (rate * delays[i] / 1000.0))), 0.0f);
        at.fill (0);
        previous.fill (0);
        decay = 0.0f;
        setDecay (seconds);
        gain = target;
        slew = 1.0f - float (std::exp (-1.0 / (rate * 0.018)));
    }

    void reset()
    {
        for (auto& line : lines) std::fill (line.begin(), line.end(), 0.0f);
        at.fill (0);
        previous.fill (0);
        gain = target;
    }

    void setDecay (float seconds)
    {
        if (seconds == decay) return;
        decay = seconds;
        for (size_t i = 0; i < N; ++i)
            target[i] = float (std::pow (10.0, -3.0 * lines[i].size() / (sampleRate * seconds)));
    }

    Stereo tick (Stereo input) noexcept
    {
        constexpr int left[] = {1,1,-1,-1,1,-1,1,-1}, right[] = {1,-1,1,-1,-1,-1,1,1};
        constexpr int mid[] = {1,-1,-1,1,-1,1,-1,1}, side[] = {1,1,-1,-1,1,1,-1,-1};
        const auto inputScale = 1.0f / std::sqrt (float (N));
        std::array<float, N> feedback;
        float m = 0, s = 0, sum = 0;
        for (size_t i = 0; i < N; ++i)
        {
            const float tap = lines[i][at[i]];
            m += mid[i] * tap;
            s += side[i] * tap;
            gain[i] += slew * (target[i] - gain[i]);
            feedback[i] = gain[i] * (tap + damping * (previous[i] - tap));
            previous[i] = tap;
            sum += feedback[i];
        }
        for (size_t i = 0; i < N; ++i)
        {
            lines[i][at[i]] = (left[i] * input[0] + right[i] * input[1]) * inputScale
                              + feedback[i] - (2.0f / float (N)) * sum;
            if (++at[i] == lines[i].size()) at[i] = 0;
        }
        return {pickupScale * (m + width * s), pickupScale * (m - width * s)};
    }

private:
    std::array<std::vector<float>, N> lines;
    std::array<size_t, N> at {};
    std::array<float, N> previous {}, gain {}, target {};
    double sampleRate = 48000;
    float decay = 0, width = 0, pickupScale = 0, damping = 0, slew = 0;
};

class Reverb
{
public:
    void prepare (double rate, float gap, float tail)
    {
        sampleRate = rate;
        hop = std::max (1, int (std::round (rate / 1000)));
        crossfadeSamples = std::max (1, int (std::round (rate * 0.025)));
        nearRoom.prepare (rate, {7.3,11.9,17.3,19.7}, 0.85f, 0.35f, 0.36f);
        farRoom.prepare (rate, {23.9,31.3,38.1,43.7,52.1,61.7,70.3,79.7}, tail, 0.82f, 0.24f);
        history.assign (size_t (std::ceil (rate * 1.565)) + 2, {});
        reset (gap);
    }

    void reset (float gap)
    {
        nearRoom.reset();
        farRoom.reset();
        std::fill (history.begin(), history.end(), Stereo {});
        write = 0;
        oldTap = newTap = tapForGap (gap);
        crossfade = crossfadeSamples;
        framesSincePick = 2000;
        frame = 0;
        energy = {};
        fast = slow = delta = 0;
        gate = nextGate = 1;
        armed = true;
    }

    void setTail (float seconds) { farRoom.setDecay (seconds); }

    Stereo tick (Stereo in, float gapMs, float response, float& passage) noexcept
    {
        gate += delta;
        energy[0] += in[0] * in[0];
        energy[1] += in[1] * in[1];
        if (++frame == hop)
        {
            const float rms = std::sqrt (std::max (energy[0], energy[1]) / float (hop));
            energy = {};
            frame = 0;
            fast += 0.39f * (rms - fast);
            slow += 0.022f * (rms - slow);
            framesSincePick = std::min (2000, framesSincePick + 1);
            if (fast < 1.14f * slow + 0.0004f) armed = true;
            if (armed && framesSincePick >= 45 && fast > 1.55f * slow + 0.001f)
            {
                framesSincePick = 0;
                armed = false;
            }
            const float ramp = std::clamp ((framesSincePick - gapMs) / 120.0f, 0.0f, 1.0f);
            gate = nextGate;
            nextGate = std::max (ramp * ramp * (3.0f - 2.0f * ramp), gate - 0.2f);
            delta = (nextGate - gate) / float (hop);
            if (crossfade == crossfadeSamples && newTap != tapForGap (gapMs))
            {
                oldTap = newTap;
                newTap = tapForGap (gapMs);
                crossfade = 0;
            }
        }
        passage = 1.0f - response * (1.0f - std::clamp (gate, 0.0f, 1.0f));
        const auto near = nearRoom.tick (in);
        const auto& recent = history[(write + history.size() - newTap) % history.size()];
        Stereo memory = recent;
        if (crossfade < crossfadeSamples)
        {
            const auto& old = history[(write + history.size() - oldTap) % history.size()];
            const float t = float (++crossfade) / float (crossfadeSamples);
            for (size_t ch = 0; ch < 2; ++ch) memory[ch] = old[ch] + t * (recent[ch] - old[ch]);
        }
        history[write] = near;
        if (++write == history.size()) write = 0;
        const auto far = farRoom.tick ({passage * (0.45f * near[0] + 0.85f * memory[0]),
                                        passage * (0.45f * near[1] + 0.85f * memory[1])});
        return {0.42f * near[0] + 1.30f * far[0], 0.42f * near[1] + 1.30f * far[1]};
    }

private:
    size_t tapForGap (float ms) const { return size_t (std::round (sampleRate * (ms + 65.0) / 1000.0)); }
    Room<4> nearRoom;
    Room<8> farRoom;
    std::vector<Stereo> history;
    size_t write = 0, oldTap = 0, newTap = 0;
    int frame = 0, hop = 48, framesSincePick = 2000, crossfade = 0, crossfadeSamples = 1;
    double sampleRate = 48000;
    Stereo energy {};
    float fast = 0, slow = 0, gate = 1, nextGate = 1, delta = 0;
    bool armed = true;
};
}
