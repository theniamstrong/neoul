#pragma once

#include <juce_dsp/juce_dsp.h>
#include <array>
#include <vector>

namespace eg
{
enum class ReverbMode { classic, cloud, bloom, shimmer };

constexpr float maxReverbBloomMs = 900.0f;

/** Stereo, eight-line feedback delay network. All storage is allocated in prepare(). */
class AmbientReverb
{
public:
    void prepare (double sampleRate);
    void reset() noexcept;
    void configure (ReverbMode, float decay, float damping, float modulation,
                    float bloomMs, float shimmer, float diffusion, float pitchReturn = 0.0f) noexcept;
    void process (float& left, float& right) noexcept;

private:
    class Delay
    {
    public:
        void prepare (int maximumDelay);
        void reset() noexcept;
        float read (float delay) const noexcept;
        void push (float sample) noexcept;

    private:
        std::vector<float> data;
        int writeIndex = 0;
    };

    static constexpr size_t lineCount = 8, diffuserCount = 4;
    struct Diffuser
    {
        Delay buffer;
        float samples = 0.0f;
        float process (float input, float gain) noexcept;
    };

    struct Line
    {
        Delay buffer;
        Diffuser diffuser;
        float samples = 0.0f, phase = 0.0f, phaseStep = 0.0f, filtered = 0.0f;
        juce::SmoothedValue<float> feedback;
    };

    class OctaveShifter
    {
    public:
        void prepare() noexcept;
        void reset() noexcept;
        std::array<float, 2> process (const std::array<float, 2>& input) noexcept;

    private:
        static constexpr int order = 11, length = 1 << order, hop = length / 4, mask = length - 1;
        struct Channel
        {
            std::array<float, length> input {}, output {};
            std::array<float, length / 4> previousPhase {}, outputPhase {};
            std::array<bool, length / 4> tracking {};
        };

        void transform (Channel&) noexcept;
        juce::dsp::FFT fft { order };
        std::array<Channel, 2> channels;
        std::array<float, length> window {};
        std::array<float, 2 * length> spectrum {}, shifted {};
        int position = 0;
    };

    std::array<Line, lineCount> lines;
    std::array<std::array<Diffuser, diffuserCount>, 2> diffusers;
    std::array<Delay, 2> bloomBuffers;
    OctaveShifter octaveShifter;
    juce::SmoothedValue<float> diffusionDamping, modulationDepth, bloomAmount, bloomTime, octaveAmount;
    juce::SmoothedValue<float> cloudAmount, cloudDiffusion;
    std::array<float, 2> lastWet {};
    float pitchFeedback = 0.0f;
    float rate = 48000.0f;
    bool octaveWasUsed = false;
};
} // namespace eg
