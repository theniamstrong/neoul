#include "BuiltInEffects.h"
#include "NeoulSpatial.h"
#include "AmbientReverb.h"
#include "PedalModels.h"

namespace eg
{

using namespace juce;

//==============================================================================
const BlockInfo& getBlockInfo (BlockId id)
{
    static const BlockInfo infos[numBlocks] = {
        // Shown names are abbreviations and the model line says the character, never a product (user, 2026-12-05).
        { BlockId::gate,       "gate",       "GATE", false, "" },
        { BlockId::compressor, "compressor", "COMP", false, String::fromUTF8 ("FET · 패럴렐 컴프") },
        { BlockId::str,      "str",      "STR",  false, String::fromUTF8 ("엣지 프리앰프") },
        { BlockId::kst,  "kst",  "KST",  false, String::fromUTF8 ("투명 드라이브 + 부스트") },
        { BlockId::dbd,   "dbd",   "DBD",  false, String::fromUTF8 ("앰프형 드라이브 + 부스트") },
        { BlockId::cpd,       "cpd",       "CPD",  false, String::fromUTF8 ("콘솔 드라이브 · 컴팬더") },
        { BlockId::klt,       "klt",       "KLT",  false, String::fromUTF8 ("오버드라이브 ~ 퍼즈") },
        { BlockId::modulation, "modulation", "MOD",  false, "" },
        { BlockId::delay,      "delay",      "DLY",  true,  "" },
        { BlockId::reverb,     "reverb",     "REV",  true,  "" },
        { BlockId::jry,     "jry",     "JRY",  false, String::fromUTF8 ("투명 블루스 드라이브") },
        { BlockId::kot, "kot", "KOT",  false, String::fromUTF8 ("2채널 블루스 드라이브") },
        { BlockId::oct, "oct", "OCT",  false, String::fromUTF8 ("폴리 옥타브") },
    };

    return infos[(int) id];
}

namespace
{
    // Parameter indices; must match the order in createParameterSpecs().
    namespace GateP   { enum { threshold, release }; }
    namespace ModP    { enum { mode, rate, depth, mix }; }
    namespace DelayP  { enum { time, feedback, mix, tone, modulation, mode, sync, lowCut }; }

    /** Note values for tempo sync, in beats (index matches the "sync" choices; 0 = off). */
    constexpr float syncBeats[] = { 0.0f, 1.0f, 0.75f, 0.5f, 1.0f / 3.0f, 0.25f, 2.0f };
    namespace ReverbP { enum { decay, damping, mix, predelay, lowCut, highCut, width, mode, modulation, bloom, shimmer, diffusion }; }

    dsp::ProcessSpec stereoSpec (double sampleRate, int maximumBlockSize)
    {
        return { sampleRate, (uint32) maximumBlockSize, 2 };
    }

    //==========================================================================
    class NoiseGateEffect final : public BuiltInEffect
    {
    public:
        using BuiltInEffect::BuiltInEffect;

        void prepare (double sampleRate, int maximumBlockSize) override
        {
            gate.prepare (stereoSpec (sampleRate, maximumBlockSize));
            gate.setRatio (10.0f);
            gate.setAttack (1.0f);
        }

        void reset() override { gate.reset(); }

        void process (AudioBuffer<float>& buffer, int numSamples) noexcept override
        {
            gate.setThreshold (params.get (GateP::threshold));
            gate.setRelease (params.get (GateP::release));

            dsp::AudioBlock<float> block (buffer);
            auto sub = block.getSubBlock (0, (size_t) numSamples);
            gate.process (dsp::ProcessContextReplacing<float> (sub));
        }

    private:
        dsp::NoiseGate<float> gate;
    };

    //==========================================================================
    /** Chorus / vibrato (modulated delay, L and R LFOs 90 degrees apart) or a 6-stage phaser. */
    class ModulationEffect final : public BuiltInEffect
    {
    public:
        using BuiltInEffect::BuiltInEffect;

        void prepare (double newSampleRate, int maximumBlockSize) override
        {
            sampleRate = newSampleRate;
            delay.setMaximumDelayInSamples ((int) (0.05 * sampleRate));
            delay.prepare (stereoSpec (sampleRate, maximumBlockSize));
            phaser.prepare (stereoSpec (sampleRate, maximumBlockSize));
            phaser.setCentreFrequency (900.0f);
            phaser.setFeedback (0.45f);
            depth.reset (sampleRate, 0.05);
            mix.reset (sampleRate, 0.05);
            reset();
        }

        void reset() override
        {
            delay.reset();
            phaser.reset();
            phase = 0.0;
        }

        void process (AudioBuffer<float>& buffer, int numSamples) noexcept override
        {
            const auto mode = (int) params.get (ModP::mode);
            const auto rate = params.get (ModP::rate);
            depth.setTargetValue (params.get (ModP::depth) / 100.0f);
            mix.setTargetValue (params.get (ModP::mix) / 100.0f);

            if (mode == 1)
            {
                phaser.setRate (rate);
                phaser.setDepth (depth.getTargetValue());
                phaser.setMix (mix.getTargetValue());
                depth.skip (numSamples);
                mix.skip (numSamples);

                dsp::AudioBlock<float> block (buffer);
                auto sub = block.getSubBlock (0, (size_t) numSamples);
                phaser.process (dsp::ProcessContextReplacing<float> (sub));
                return;
            }

            const auto vibrato = mode == 2;
            const auto increment = MathConstants<double>::twoPi * rate / sampleRate;
            const auto baseMs = vibrato ? 4.0f : 8.0f;
            const auto maxSweepMs = vibrato ? 3.0f : 5.0f;
            const auto msToSamples = (float) (sampleRate / 1000.0);

            auto* l = buffer.getWritePointer (0);
            auto* r = buffer.getWritePointer (1);

            for (int i = 0; i < numSamples; ++i)
            {
                const auto d = depth.getNextValue();
                const auto m = mix.getNextValue();
                const auto lfoL = (float) std::sin (phase);
                const auto lfoR = (float) std::sin (phase + MathConstants<double>::halfPi);
                phase += increment;

                if (phase >= MathConstants<double>::twoPi)
                    phase -= MathConstants<double>::twoPi;

                const auto delayL = (baseMs + maxSweepMs * d * 0.5f * (1.0f + lfoL)) * msToSamples;
                const auto delayR = (baseMs + maxSweepMs * d * 0.5f * (1.0f + lfoR)) * msToSamples;

                delay.pushSample (0, l[i]);
                delay.pushSample (1, r[i]);
                const auto wetL = delay.popSample (0, delayL);
                const auto wetR = delay.popSample (1, delayR);

                if (vibrato)
                {
                    l[i] = wetL;
                    r[i] = wetR;
                }
                else
                {
                    // 100 % mix = classic 50/50 chorus blend.
                    l[i] = l[i] * (1.0f - 0.5f * m) + wetL * 0.5f * m;
                    r[i] = r[i] * (1.0f - 0.5f * m) + wetR * 0.5f * m;
                }
            }
        }

    private:
        double sampleRate = 48000.0, phase = 0.0;
        dsp::DelayLine<float, dsp::DelayLineInterpolationTypes::Lagrange3rd> delay { 4800 };
        dsp::Phaser<float> phaser;
        SmoothedValue<float> depth, mix;
    };

    //==========================================================================
    /** Stereo / ping-pong digital delay with a darkening, softly saturated feedback path and
        a little wow. Dry stays at unity; wet is added (needed for trails). */
    class DelayEffect final : public BuiltInEffect
    {
    public:
        using BuiltInEffect::BuiltInEffect;

        void prepare (double newSampleRate, int maximumBlockSize) override
        {
            sampleRate = newSampleRate;
            delay.setMaximumDelayInSamples ((int) std::ceil (maxDelaySeconds * sampleRate) + 1);
            delay.prepare (stereoSpec (sampleRate, maximumBlockSize));

            const dsp::ProcessSpec spec { sampleRate, (uint32) maximumBlockSize, 2 };
            toneFilter.prepare (spec);
            toneFilter.setType (dsp::FirstOrderTPTFilterType::lowpass);
            lowCutFilter.prepare (spec);
            lowCutFilter.setType (dsp::FirstOrderTPTFilterType::highpass);

            // Time changes glide (tape-like pitch bend) instead of clicking.
            timeSamples.reset (sampleRate, 0.25);
            timeSamples.setCurrentAndTargetValue (delayMs() * 0.001f * (float) sampleRate);
            feedback.reset (sampleRate, 0.05);
            mix.reset (sampleRate, 0.05);
            lowCutMix.reset (sampleRate, 0.015);
            lowCutMix.setCurrentAndTargetValue (params.get (DelayP::lowCut) > 0.0f ? 1.0f : 0.0f);
            reset();
        }

        void reset() override
        {
            delay.reset();
            toneFilter.reset();
            lowCutFilter.reset();
            wowPhase = 0.0;
        }

        void process (AudioBuffer<float>& buffer, int numSamples) noexcept override
        {
            timeSamples.setTargetValue (delayMs() * 0.001f * (float) sampleRate);
            feedback.setTargetValue (params.get (DelayP::feedback) / 100.0f);
            mix.setTargetValue (params.get (DelayP::mix) / 100.0f);
            toneFilter.setCutoffFrequency (percentToFrequency (params.get (DelayP::tone), 1000.0f, 12000.0f));
            const auto lowCutHz = params.get (DelayP::lowCut);
            lowCutMix.setTargetValue (lowCutHz > 0.0f ? 1.0f : 0.0f);
            if (lowCutHz > 0.0f)
                lowCutFilter.setCutoffFrequency (jmin (lowCutHz, (float) sampleRate * 0.45f));
            const auto filterEchoes = lowCutMix.isSmoothing() || lowCutMix.getTargetValue() > 0.0f;

            const auto wowDepth = params.get (DelayP::modulation) / 100.0f * delayWowSeconds * (float) sampleRate;
            const auto wowIncrement = MathConstants<double>::twoPi * 0.6 / sampleRate;
            const auto pingPong = (int) params.get (DelayP::mode) == 1;

            auto* l = buffer.getWritePointer (0);
            auto* r = buffer.getWritePointer (1);

            for (int i = 0; i < numSamples; ++i)
            {
                const auto wow = wowDepth * 0.5f * (1.0f + (float) std::sin (wowPhase));
                wowPhase += wowIncrement;

                if (wowPhase >= MathConstants<double>::twoPi)
                    wowPhase -= MathConstants<double>::twoPi;

                const auto d = jmax (1.0f, timeSamples.getNextValue() + wow);
                const auto fb = feedback.getNextValue();
                const auto m = mix.getNextValue();

                auto wetL = toneFilter.processSample (0, delay.popSample (0, d));
                auto wetR = toneFilter.processSample (1, delay.popSample (1, d));

                // Filter both the audible echo and what feeds the next repeat. The dry signal
                // stays at unity, including when the delay is used with trails.
                if (filterEchoes)
                {
                    const auto cut = lowCutMix.getNextValue();
                    wetL += cut * (lowCutFilter.processSample (0, wetL) - wetL);
                    wetR += cut * (lowCutFilter.processSample (1, wetR) - wetR);
                }

                // tanh keeps high feedback from running away.
                if (pingPong)
                {
                    delay.pushSample (0, std::tanh (0.5f * (l[i] + r[i]) + fb * wetR));
                    delay.pushSample (1, std::tanh (fb * wetL));
                }
                else
                {
                    delay.pushSample (0, std::tanh (l[i] + fb * wetL));
                    delay.pushSample (1, std::tanh (r[i] + fb * wetR));
                }

                l[i] += m * wetL;
                r[i] += m * wetR;
            }
        }

    private:
        /** Free time, or a note value at the current tempo. */
        float delayMs() const noexcept
        {
            const auto syncIndex = jlimit (0, (int) std::size (syncBeats) - 1, (int) params.get (DelayP::sync));

            if (syncIndex == 0 || transport == nullptr)
                return params.get (DelayP::time);

            return syncBeats[syncIndex] * (float) transport->secondsPerBeat() * 1000.0f;
        }

        double sampleRate = 48000.0, wowPhase = 0.0;
        dsp::DelayLine<float, dsp::DelayLineInterpolationTypes::Lagrange3rd> delay;
        dsp::FirstOrderTPTFilter<float> toneFilter, lowCutFilter;
        SmoothedValue<float> timeSamples, feedback, mix, lowCutMix;
    };

    //==========================================================================
    /** Shared pre-delay and wet filters around the classic or ambient tank. Dry stays at unity. */
    class ReverbEffect final : public BuiltInEffect
    {
    public:
        using BuiltInEffect::BuiltInEffect;

        void prepare (double newSampleRate, int maximumBlockSize) override
        {
            sampleRate = newSampleRate;
            const auto spec = stereoSpec (sampleRate, maximumBlockSize);

            wet.setSize (2, maximumBlockSize, false, true, true);
            ambientWet.setSize (2, maximumBlockSize, false, true, true);
            preDelay.setMaximumDelayInSamples ((int) (0.25 * sampleRate));
            preDelay.prepare (spec);
            reverb.prepare (spec);
            ambient.prepare (sampleRate);
            lowCut.prepare (spec);
            lowCut.setType (dsp::FirstOrderTPTFilterType::highpass);
            highCut.prepare (spec);
            highCut.setType (dsp::FirstOrderTPTFilterType::lowpass);
            mix.reset (sampleRate, 0.05);
            preDelaySamples.reset (sampleRate, 0.1);
            ambientBlend.reset (sampleRate, 0.12);
            width.reset (sampleRate, 0.05);
            reset();
        }

        void reset() override
        {
            preDelay.reset();
            reverb.reset();
            ambient.reset();
            lowCut.reset();
            highCut.reset();
            ambientBlend.setCurrentAndTargetValue (mode() == ReverbMode::classic ? 0.0f : 1.0f);
            width.setCurrentAndTargetValue (params.get (ReverbP::width) / 100.0f);
            classicWasUsed = ambientWasUsed = false;
        }

        void process (AudioBuffer<float>& buffer, int numSamples) noexcept override
        {
            const auto selected = mode();
            ambientBlend.setTargetValue (selected == ReverbMode::classic ? 0.0f : 1.0f);
            const auto classicActive = ambientBlend.getCurrentValue() < 1.0f || ambientBlend.getTargetValue() < 1.0f;
            const auto ambientActive = ambientBlend.getCurrentValue() > 0.0f || ambientBlend.getTargetValue() > 0.0f;
            if (! classicActive && classicWasUsed) reverb.reset();
            if (! ambientActive && ambientWasUsed) ambient.reset();
            classicWasUsed = classicActive;
            ambientWasUsed = ambientActive;
            const auto decay = params.get (ReverbP::decay) / 100.0f;
            const auto damping = params.get (ReverbP::damping) / 100.0f;
            const auto spread = params.get (ReverbP::width) / 100.0f;
            if (classicActive)
            {
                Reverb::Parameters p;
                p.roomSize = jmap (decay, 0.3f, 0.98f);
                p.damping = damping;
                p.width = spread;
                p.wetLevel = 1.0f / 3.0f;   // JUCE scales wet by 3: unity wet, mixed below
                p.dryLevel = 0.0f;
                p.freezeMode = 0.0f;
                reverb.setParameters (p);
            }
            if (ambientActive)
                ambient.configure (selected, decay, damping, params.get (ReverbP::modulation) / 100.0f,
                                   params.get (ReverbP::bloom), params.get (ReverbP::shimmer) / 100.0f,
                                   params.get (ReverbP::diffusion) / 100.0f);

            lowCut.setCutoffFrequency (params.get (ReverbP::lowCut));
            highCut.setCutoffFrequency (jmin (params.get (ReverbP::highCut), (float) sampleRate * 0.48f));
            mix.setTargetValue (params.get (ReverbP::mix) / 100.0f);
            preDelaySamples.setTargetValue (params.get (ReverbP::predelay) * 0.001f * (float) sampleRate);
            width.setTargetValue (spread);

            auto* l = buffer.getWritePointer (0);
            auto* r = buffer.getWritePointer (1);
            auto* wl = wet.getWritePointer (0);
            auto* wr = wet.getWritePointer (1);
            auto* al = ambientWet.getWritePointer (0);
            auto* ar = ambientWet.getWritePointer (1);
            for (int i = 0; i < numSamples; ++i)
            {
                const auto d = preDelaySamples.getNextValue();
                preDelay.pushSample (0, l[i]);
                preDelay.pushSample (1, r[i]);
                auto left = preDelay.popSample (0, d);
                auto right = preDelay.popSample (1, d);
                if (classicActive)
                {
                    wl[i] = left;
                    wr[i] = right;
                }
                if (ambientActive)
                {
                    ambient.process (left, right);
                    const auto mid = 0.5f * (left + right);
                    const auto w = width.getNextValue();
                    al[i] = mid + w * (left - mid);
                    ar[i] = mid + w * (right - mid);
                }
            }

            if (classicActive)
            {
                auto sub = dsp::AudioBlock<float> (wet).getSubBlock (0, (size_t) numSamples);
                reverb.process (dsp::ProcessContextReplacing<float> (sub));
            }
            if (! ambientActive) width.skip (numSamples);

            for (int i = 0; i < numSamples; ++i)
            {
                const auto m = mix.getNextValue();
                const auto blend = ambientBlend.getNextValue();
                const auto wetLeft = (classicActive ? (1.0f - blend) * wl[i] : 0.0f) + (ambientActive ? blend * al[i] : 0.0f);
                const auto wetRight = (classicActive ? (1.0f - blend) * wr[i] : 0.0f) + (ambientActive ? blend * ar[i] : 0.0f);
                l[i] += m * highCut.processSample (0, lowCut.processSample (0, wetLeft));
                r[i] += m * highCut.processSample (1, lowCut.processSample (1, wetRight));
            }
        }

    private:
        ReverbMode mode() const noexcept { return (ReverbMode) roundToInt (params.get (ReverbP::mode)); }

        double sampleRate = 48000.0;
        AudioBuffer<float> wet, ambientWet;
        dsp::DelayLine<float, dsp::DelayLineInterpolationTypes::Linear> preDelay { 12000 };
        dsp::Reverb reverb;
        AmbientReverb ambient;
        dsp::FirstOrderTPTFilter<float> lowCut, highCut;
        SmoothedValue<float> mix, preDelaySamples, ambientBlend, width;
        bool classicWasUsed = false, ambientWasUsed = false;
    };
}

//==============================================================================
static std::vector<ParameterSpec> baseParameterSpecs (BlockId id)
{
    switch (id)
    {
        case BlockId::gate:
            return { { "threshold", "Threshold", -90.0f, -20.0f, -60.0f, "dB" },
                     { "release",   "Release",    10.0f, 500.0f, 100.0f, "ms", 100.0f } };

        case BlockId::modulation:
        {
            ParameterSpec mode { "mode", "Mode", 0.0f, 2.0f, 0.0f, "" };
            mode.choices = { "Chorus", "Phaser", "Vibrato" };
            return { mode,
                     { "rate",  "Rate",  0.05f,   8.0f,  0.8f, "Hz", 1.0f },
                     { "depth", "Depth", 0.0f,  100.0f, 50.0f, "%" },
                     { "mix",   "Mix",   0.0f,  100.0f, 60.0f, "%" } };
        }

        case BlockId::delay:
        {
            ParameterSpec mode { "mode", "Mode", 0.0f, 1.0f, 0.0f, "" };
            mode.choices = { "Stereo", "Ping-Pong" };
            return { { "time",       "Time",      20.0f, 2000.0f, 400.0f, "ms", 400.0f },
                     { "feedback",   "Feedback",   0.0f,   95.0f,  35.0f, "%" },
                     { "mix",        "Mix",        0.0f,  100.0f,  35.0f, "%" },
                     { "tone",       "Tone",       0.0f,  100.0f,  55.0f, "%" },
                     { "modulation", "Mod",        0.0f,  100.0f,  15.0f, "%" },
                     mode,
                     ParameterSpec::choice ("sync", "Sync", { "Off (Time)", "1/4", "1/8 dotted", "1/8", "1/8 triplet", "1/16", "1/2" }),
                     { "lowcut",     "Echo Low Cut", 0.0f, 600.0f,   0.0f, "Hz", 180.0f } };
        }

        case BlockId::reverb:
            return { { "decay",    "Decay",      0.0f,   100.0f,   60.0f, "%" },
                     { "damping",  "Damping",    0.0f,   100.0f,   40.0f, "%" },
                     { "mix",      "Mix",        0.0f,   100.0f,   30.0f, "%" },
                     { "predelay", "Pre-delay",  0.0f,   200.0f,   20.0f, "ms", 40.0f },
                     { "lowcut",   "Low Cut",   20.0f,   600.0f,  150.0f, "Hz", 150.0f },
                     { "highcut",  "High Cut", 2000.0f, 16000.0f, 7000.0f, "Hz", 6000.0f },
                     { "width",    "Width",      0.0f,   100.0f,  100.0f, "%" },
                     ParameterSpec::choice ("mode", "Mode", { "Classic", "Cloud", "Bloom", "Shimmer" }),
                     { "modulation", "Mod",     0.0f,   100.0f,   32.0f, "%" },
                     { "bloom",     "Bloom",  120.0f, maxReverbBloomMs, 420.0f, "ms", 360.0f },
                     { "shimmer", "Octave Up", 0.0f,   100.0f,   45.0f, "%" },
                     { "diffusion", "Cloud Diffusion", 0.0f, 100.0f, 82.0f, "%" } };

        default:
            return createPedalParameterSpecs (id);
    }
}

std::vector<ParameterSpec> createParameterSpecs (BlockId id)
{
    auto specs = baseParameterSpecs (id);
    addSpatialParameters (id, specs);
    return specs;
}

std::unique_ptr<BuiltInEffect> createBuiltInEffect (BlockId id, const BlockParameters& params)
{
    switch (id)
    {
        case BlockId::gate:       return std::make_unique<NoiseGateEffect> (params);
        case BlockId::modulation: return withSpatialPedal (id, params, std::make_unique<ModulationEffect> (params));
        case BlockId::delay:      return withSpatialPedal (id, params, std::make_unique<DelayEffect> (params));
        case BlockId::reverb:     return withSpatialPedal (id, params, std::make_unique<ReverbEffect> (params));
        default:                  return createPedalEffect (id, params);
    }
}

} // namespace eg
