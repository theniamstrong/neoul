#include "AmbientReverb.h"

namespace eg
{
using namespace juce;

namespace
{
    constexpr std::array lineTimesMs { 37.1f, 43.7f, 53.1f, 61.7f, 71.9f, 79.7f, 89.3f, 101.3f };
    constexpr std::array loopDiffuserTimesMs { 3.1f, 4.3f, 5.9f, 7.1f, 8.3f, 10.1f, 12.7f, 14.9f };
    constexpr std::array< std::array<float, 4>, 2> diffuserTimesMs {{
        { 4.7f, 9.1f, 13.7f, 19.3f }, { 5.9f, 10.7f, 16.1f, 22.9f }
    }};
    // A sparse, evenly spaced swell replays the pick attack several times.
    // Distribute the rising energy over two decorrelated early reflection fields.
    constexpr std::array bloomTapTimes { 0.085f, 0.118f, 0.170f, 0.193f, 0.247f, 0.281f,
        0.326f, 0.357f, 0.414f, 0.443f, 0.487f, 0.531f, 0.557f, 0.613f, 0.648f, 0.684f,
        0.739f, 0.763f, 0.808f, 0.837f, 0.884f, 0.919f, 0.963f, 0.992f };
    constexpr std::array<unsigned, 2> bloomPolarity { 0x96696au, 0x69a5c6u };
    constexpr std::array injectRight { 1.0f, -1.0f, 1.0f, -1.0f, 1.0f, -1.0f, 1.0f, -1.0f };
    constexpr std::array readLeft { 1.0f, 1.0f, -1.0f, -1.0f, 1.0f, 1.0f, -1.0f, -1.0f };
    constexpr std::array readRight { 1.0f, -1.0f, -1.0f, 1.0f, -1.0f, 1.0f, 1.0f, -1.0f };
    constexpr float matrixScale = 0.35355339f;
    constexpr float maxModulationMs = 2.1f;
}

void AmbientReverb::Delay::prepare (int maximumDelay)
{
    data.resize ((size_t) maximumDelay + 2);
    reset();
}

void AmbientReverb::Delay::reset() noexcept
{
    std::fill (data.begin(), data.end(), 0.0f);
    writeIndex = 0;
}

float AmbientReverb::Delay::read (float delay) const noexcept
{
    const auto whole = (int) delay;
    const auto size = (int) data.size();
    jassert (whole > 0 && whole < size);
    const auto tap = writeIndex - whole;
    const auto index = tap < 0 ? tap + size : tap;
    const auto previous = index == 0 ? size - 1 : index - 1;
    const auto a = data[(size_t) index];
    return a + (delay - (float) whole) * (data[(size_t) previous] - a);
}

void AmbientReverb::Delay::push (float sample) noexcept
{
    data[(size_t) writeIndex] = sample;
    if (++writeIndex == (int) data.size())
        writeIndex = 0;
}

float AmbientReverb::Diffuser::process (float input, float gain) noexcept
{
    const auto delayed = buffer.read (samples);
    const auto stored = input + gain * delayed;
    buffer.push (stored);
    return delayed - gain * stored;
}

void AmbientReverb::OctaveShifter::prepare() noexcept
{
    for (int i = 0; i < length; ++i)
        window[(size_t) i] = 0.5f - 0.5f * std::cos (MathConstants<float>::twoPi * (float) i / (float) length);
    reset();
}

void AmbientReverb::OctaveShifter::reset() noexcept
{
    for (auto& channel : channels)
    {
        channel.input.fill (0.0f);
        channel.output.fill (0.0f);
        channel.tracking.fill (false);
    }
    position = 0;
}

std::array<float, 2> AmbientReverb::OctaveShifter::process (const std::array<float, 2>& input) noexcept
{
    std::array<float, 2> output {};
    for (size_t ch = 0; ch < channels.size(); ++ch)
    {
        auto& channel = channels[ch];
        output[ch] = channel.output[(size_t) position];
        channel.output[(size_t) position] = 0.0f;
        channel.input[(size_t) position] = input[ch];
    }
    position = (position + 1) & mask;
    // Stagger the left and right FFTs so a small device block need not run both.
    if (position % hop == 0) transform (channels[0]);
    else if (position % hop == hop / 2) transform (channels[1]);
    return output;
}

void AmbientReverb::OctaveShifter::transform (Channel& channel) noexcept
{
    static constexpr auto twoPi = MathConstants<float>::twoPi;
    const auto wrap = [] (float phase) { return phase - twoPi * std::round (phase / twoPi); };
    for (int i = 0; i < length; ++i)
        spectrum[(size_t) i] = channel.input[(size_t) ((position + i) & mask)] * window[(size_t) i];
    fft.performRealOnlyForwardTransform (spectrum.data(), true);
    shifted.fill (0.0f);
    for (size_t bin = 1; bin < channel.tracking.size(); ++bin)
    {
        const auto re = spectrum[2 * bin], im = spectrum[2 * bin + 1];
        const auto energy = re * re + im * im;
        if (energy < 1.0e-12f)
        {
            channel.tracking[bin] = false;
            continue;
        }
        const auto phase = std::atan2 (im, re);
        const auto expected = twoPi * (float) (bin % 4) * 0.25f;
        const auto advance = expected + wrap (phase - channel.previousPhase[bin] - expected);
        const auto outputPhase = channel.tracking[bin] ? wrap (channel.outputPhase[bin] + 2.0f * advance) : 2.0f * phase;
        channel.outputPhase[bin] = outputPhase;
        channel.previousPhase[bin] = phase;
        channel.tracking[bin] = true;
        // A doubled bin and doubled phase advance shift the partial even when it falls between FFT bins.
        const auto highCut = jmin (1.0f, (float) (channel.tracking.size() - bin) / 24.0f);
        const auto magnitude = std::sqrt (energy) * highCut;
        shifted[4 * bin] = magnitude * std::cos (outputPhase);
        shifted[4 * bin + 1] = magnitude * std::sin (outputPhase);
    }
    fft.performRealOnlyInverseTransform (shifted.data());
    for (int i = 0; i < length; ++i)
        channel.output[(size_t) ((position + i) & mask)] += shifted[(size_t) i] * window[(size_t) i] * (2.0f / 3.0f);
}

void AmbientReverb::prepare (double sampleRate)
{
    rate = (float) sampleRate;
    const auto samplesPerMs = rate * 0.001f;
    octaveShifter.prepare();
    for (size_t i = 0; i < lines.size(); ++i)
    {
        auto& line = lines[i];
        line.samples = lineTimesMs[i] * samplesPerMs;
        line.buffer.prepare ((int) std::ceil (line.samples + maxModulationMs * samplesPerMs));
        line.diffuser.samples = (float) roundToInt (loopDiffuserTimesMs[i] * samplesPerMs);
        line.diffuser.buffer.prepare ((int) line.diffuser.samples);
        line.phaseStep = (0.11f + 0.037f * (float) i) / rate;
        line.feedback.reset (sampleRate, 0.07);
    }
    for (size_t channel = 0; channel < diffusers.size(); ++channel)
    {
        for (size_t i = 0; i < diffuserCount; ++i)
        {
            auto& diffuser = diffusers[channel][i];
            diffuser.samples = (float) roundToInt (diffuserTimesMs[channel][i] * samplesPerMs);
            diffuser.buffer.prepare ((int) diffuser.samples);
        }
        bloomBuffers[channel].prepare ((int) std::ceil (maxReverbBloomMs * samplesPerMs));
    }
    for (auto* value : { &diffusionDamping, &modulationDepth, &bloomAmount, &bloomTime, &octaveAmount,
                         &cloudAmount, &cloudDiffusion })
        value->reset (sampleRate, 0.07);
    bloomTime.setCurrentAndTargetValue (420.0f * samplesPerMs);
    reset();
}

void AmbientReverb::reset() noexcept
{
    for (size_t i = 0; i < lines.size(); ++i)
    {
        auto& line = lines[i];
        line.buffer.reset();
        line.diffuser.buffer.reset();
        line.filtered = 0.0f;
        line.phase = (float) i / (float) lines.size();
    }
    for (auto& channel : diffusers)
        for (auto& diffuser : channel)
            diffuser.buffer.reset();
    for (auto& buffer : bloomBuffers) buffer.reset();
    octaveShifter.reset();
    octaveWasUsed = false;
    lastWet = {};
}

void AmbientReverb::configure (ReverbMode mode, float decay, float damping, float modulation,
                               float bloomMs, float shimmer, float diffusion, float pitchReturn) noexcept
{
    const auto cloud = mode == ReverbMode::cloud;
    const auto rt60 = 0.65f * std::pow ((cloud ? 48.0f : 24.0f) / 0.65f, decay);
    for (auto& line : lines)
        line.feedback.setTargetValue (std::pow (10.0f, -3.0f * line.samples / (rate * rt60)));
    const auto cutoff = jmin (rate * 0.43f, (cloud ? 17000.0f : 13000.0f) * std::pow (cloud ? 0.26f : 0.14f, damping));
    diffusionDamping.setTargetValue (1.0f - std::exp (-MathConstants<float>::twoPi * cutoff / rate));
    modulationDepth.setTargetValue (modulation * maxModulationMs * rate * 0.001f);
    bloomTime.setTargetValue (bloomMs * rate * 0.001f);
    bloomAmount.setTargetValue (mode == ReverbMode::bloom ? 1.0f : 0.0f);
    octaveAmount.setTargetValue (mode == ReverbMode::shimmer ? shimmer * 0.85f : 0.0f);
    pitchFeedback = pitchReturn;
    cloudAmount.setTargetValue (cloud ? 1.0f : 0.0f);
    cloudDiffusion.setTargetValue (diffusion);
}

void AmbientReverb::process (float& left, float& right) noexcept
{
    std::array inputs { left, right };
    const auto swell = bloomAmount.getNextValue();
    const auto swellTime = bloomTime.getNextValue();
    const auto octave = octaveAmount.getNextValue();
    if (octave <= 0.0f && octaveWasUsed)
        octaveShifter.reset();
    octaveWasUsed = octave > 0.0f;
    auto pitchInput = inputs;
    if (octaveWasUsed && pitchFeedback > 0.0f)
        for (size_t ch = 0; ch < pitchInput.size(); ++ch)
            pitchInput[ch] += pitchFeedback * lastWet[ch] / (1.0f + std::abs (lastWet[ch]));
    const auto upper = octaveWasUsed ? octaveShifter.process (pitchInput) : std::array<float, 2> {};
    const auto cloud = cloudAmount.getNextValue();
    const auto diffusion = cloudDiffusion.getNextValue();
    const auto inputDiffusionMix = 1.0f + cloud * (diffusion - 1.0f);
    const auto inputDiffusionGain = 0.64f + cloud * (0.78f * diffusion - 0.64f);
    // Run the all-pass at full wet above the midpoint. Mixing it in parallel at
    // high diffusion would create cancellations on each trip around the feedback loop.
    const auto loopDiffusionMix = cloud * jmin (1.0f, diffusion * 2.0f);

    for (size_t channel = 0; channel < inputs.size(); ++channel)
    {
        auto input = inputs[channel];
        if (swell > 0.0f)
        {
            float swelled = 0.0f;
            for (size_t i = 0; i < bloomTapTimes.size(); ++i)
            {
                const float time = bloomTapTimes[i];
                const float offset = channel == 0 ? 0.0f : (i % 2 == 0 ? 0.007f : -0.009f);
                const float gain = 0.035f + 0.098f * time;
                const float tap = bloomBuffers[channel].read (swellTime * (time + offset));
                swelled += ((bloomPolarity[channel] >> i) & 1u) ? gain * tap : -gain * tap;
            }
            input += swell * (swelled - input);
        }
        input += octave * upper[channel];
        bloomBuffers[channel].push (inputs[channel]);
        auto scattered = input;
        for (auto& diffuser : diffusers[channel])
            scattered = diffuser.process (scattered, inputDiffusionGain);
        input += inputDiffusionMix * (scattered - input);
        inputs[channel] = input;
    }
    const auto depth = modulationDepth.getNextValue();
    const auto damping = diffusionDamping.getNextValue();
    std::array<float, lineCount> taps {};
    float sum = 0.0f;
    left = 0.0f;
    right = 0.0f;
    for (size_t i = 0; i < lines.size(); ++i)
    {
        auto& line = lines[i];
        const auto triangle = 1.0f - 4.0f * std::abs (line.phase - 0.5f);
        const float modulation = triangle * (1.5f - 0.5f * triangle * triangle);
        const auto sample = line.buffer.read (line.samples + depth * modulation);
        line.phase += line.phaseStep;
        if (line.phase >= 1.0f) line.phase -= 1.0f;
        line.filtered += damping * (sample - line.filtered);
        // A high shelf in the feedback keeps the Cloud's midrange from dying too
        // early while the damping still absorbs high frequencies over time.
        taps[i] = line.filtered + 0.52f * cloud * (sample - line.filtered);
        sum += taps[i];
        left += readLeft[i] * sample;
        right += readRight[i] * sample;
    }
    // A lossless Householder reflection mixes all delay lines. Per-line attenuation supplies the decay.
    const auto reflection = 2.0f * sum / (float) lineCount;
    for (size_t i = 0; i < lines.size(); ++i)
    {
        const auto input = matrixScale * (inputs[0] + injectRight[i] * inputs[1]);
        auto& line = lines[i];
        const auto reflected = reflection - taps[i];
        const auto scattered = line.diffuser.process (reflected, 0.61f);
        const auto feedback = reflected + loopDiffusionMix * (scattered - reflected);
        line.buffer.push (input + feedback * line.feedback.getNextValue());
    }
    left *= matrixScale;
    right *= matrixScale;
    lastWet = { left, right };
}
} // namespace eg
