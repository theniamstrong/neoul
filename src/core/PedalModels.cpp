#include "PedalModels.h"
#include "DspHelpers.h"

#include <limits>

namespace eg
{

using namespace juce;
using namespace dspx;

namespace
{
    //==========================================================================
    /** Real pedals clip at fixed *voltages* (diodes ~0.5-0.9 V), so the drive models work in
        volts. Calibration: 0 dBFS = +12 dBu = 4.36 V peak, a typical interface DI input at minimum
        gain. A normally played guitar (~ -20 dBFS) is then ~0.44 V, as from real pickups.
        Raising the interface's DI gain drives the models harder, like a boost in front. */
    constexpr float voltsAtFullScale = 4.36f;

    /** Base for the pedal models: runs the pedal per channel at 4x sample rate (at 2x, high
        notes through high gain alias audibly). Subclasses keep one state set per channel. */
    class OversampledPedal : public BuiltInEffect
    {
    public:
        using BuiltInEffect::BuiltInEffect;

        void prepare (double sampleRate, int maximumBlockSize) final
        {
            rate = sampleRate * 4.0;
            couplingStep = (float) -std::expm1 (-MathConstants<double>::twoPi * 8.0 / rate);
            controls.assign ((size_t) params.size(), CachedControl {});
            prepareFilters();
            oversampling.initProcessing ((size_t) maximumBlockSize);
            reset();
        }

        void reset() final
        {
            oversampling.reset();
            resetPedal();
            lastBlockWasMono = false;
            snapPending.store (true, std::memory_order_release);
        }

        void presetRestored() noexcept final { snapPending.store (true, std::memory_order_release); }

        void process (AudioBuffer<float>& buffer, int numSamples) noexcept final
        {
            const auto channels = jmin (2, buffer.getNumChannels());
            if (channels == 0 || numSamples <= 0)
                return;

            if (lastBlockWasMono && channels == 2) syncRightControls();
            lastBlockWasMono = channels == 1;

            // The preset may arrive after prepare. Only the audio thread touches DSP state.
            const auto snap = snapPending.exchange (false, std::memory_order_acquire);
            bool changed = false;
            for (int i = 0; i < params.size(); ++i)
            {
                auto& control = controls[(size_t) i];
                const auto value = params.get (i);
                control.changed = value != control.value;
                control.value = value;
                changed |= control.changed;
            }
            if (changed) updateParameters();
            if (snap) snapParameters();

            dsp::AudioBlock<float> block (buffer);
            auto sub = block.getSubsetChannelBlock (0, (size_t) channels).getSubBlock (0, (size_t) numSamples);
            auto up = oversampling.processSamplesUp (sub);

            const auto scale = worksInVolts() ? voltsAtFullScale : 1.0f;

            for (int ch = 0; ch < channels; ++ch)
            {
                auto* x = up.getChannelPointer ((size_t) ch);
                const auto n = (int) up.getNumSamples();
                FloatVectorOperations::multiply (x, scale, n);
                processChannel (ch, x, n);
                FloatVectorOperations::multiply (x, 1.0f / scale, n);
            }

            oversampling.processSamplesDown (sub);
        }

    protected:
        virtual void prepareFilters() noexcept {}       // only sample-rate-dependent coefficients
        virtual void snapParameters() noexcept = 0;     // use the targets just computed by updateParameters
        virtual void syncRightControls() noexcept = 0;  // resume the control timeline; signal histories are per channel
        virtual void resetPedal() = 0;                   // clear filter/envelope state
        virtual void updateParameters() noexcept = 0;    // first block after prepare, then on control changes
        virtual void processChannel (int channel, float* x, int numSamples) noexcept = 0;
        virtual bool worksInVolts() const noexcept { return true; }

        float p (int index) const noexcept { return controls[(size_t) index].value; }
        bool knobChanged (int index) const noexcept { return controls[(size_t) index].changed; }
        bool on (int index) const noexcept { return p (index) >= 0.5f; }

        // An 8 Hz output coupling capacitor removes the offset produced by asymmetric clipping.
        // Each nonlinear circuit keeps its own charge, including the two sides of a stacked pedal.
        float acCouple (float sample, float& dc) const noexcept
        {
            dc += couplingStep * (sample - dc);
            return sample - dc;
        }

        double rate = 192000.0;

    private:
        struct CachedControl
        {
            float value = std::numeric_limits<float>::quiet_NaN();
            bool changed = false;
        };
        std::vector<CachedControl> controls;
        std::atomic<bool> snapPending { true };
        bool lastBlockWasMono = false;
        float couplingStep = 0.0f;
        dsp::Oversampling<float> oversampling { 2, 2, dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, false };
    };

    constexpr double switchRampSeconds = 0.012;

    /** Output voicing of a drive: raising the gain knob adds saturation far more than level.
        A clipping stage alone would get about 20 dB louder over the knob's travel, which no
        volume setting survives. The default gain and `trimDb` follow the reference rigs
        measured from reference recordings: with compressor and STR in front, switching the drive on at its
        default keeps the playing level within 1 dB, and KST, DBD and KLT distort in the proportion
        1 : 2.1 : 3.4. Drives compress, so a picked single-note line comes out a few dB above it. The slopes (dB per %
        below / above the default) hold back the rise. Measured with HostCheck --render-chains and --pedal-report. */
    struct DriveVoicing
    {
        float defaultPercent, trimDb, slopeBelow, slopeAbove;

        float makeupDb (float gainPercent) const noexcept
        {
            const auto d = gainPercent - defaultPercent;
            return trimDb - d * (d < 0.0f ? slopeBelow : slopeAbove);
        }
    };

    //==========================================================================
    /** Compressor slot. "FET" follows a classic studio FET compressor (very fast attack,
        program-dependent feel, a little FET colour). "Parallel" follows the parallel compressor heard on the
        reference recordings: it lets the pick through (8 ms attack) and squashes the
        note behind it, so at the default a played guitar's loud/soft range is about halved and it comes out
        about 1.5 dB louder with its tone unchanged (a 2 dB shelf from 2.5 kHz offsets the dulling that
        squashing the note bodies brings). The Blend knob mixes the dry signal back in. */
    class CompressorPedal final : public OversampledPedal
    {
    public:
        enum { mode, amount, ratio, attack, release, level, blend };

        using OversampledPedal::OversampledPedal;

    private:
        void snapParameters() noexcept override
        {
            makeup.resetToTarget (rate, 0.05);
            mix.resetToTarget (rate, 0.05);
        }

        void syncRightControls() noexcept override
        {
            makeup.syncRightToLeft();
            mix.syncRightToLeft();
        }

        void prepareFilters() noexcept override
        {
            // Bridge adjacent rectified peaks of a low E without modulating the audio gain.
            peakHoldSamples = juce::roundToInt (rate * 0.0065);
        }

        void resetPedal() override
        {
            for (auto& e : env) e.reset();
            for (auto& e : sustain) e.reset();
            holdRemaining.fill (0);
            for (auto& f : darken) f.reset();
        }

        void updateParameters() noexcept override
        {
            fet = (int) p (mode) == 0;
            thresholdDb = fet ? -6.0f - p (amount) * 0.44f     // 0..100 % -> -6..-50 dB
                              : -10.0f - p (amount) * 0.5f;     // 0..100 % -> -10..-60 dB
            ratioValue = fet ? p (ratio) : 12.0f;

            if (fet)
            {
                const auto releaseMs = p (release);
                for (auto& e : env)
                    e.setTimes (rate, p (attack), juce::jmax (18.0f, 0.35f * releaseMs));
                // A held chord charges the slow envelope. An isolated pick mainly charges the fast one.
                for (auto& e : sustain)
                    e.setTimes (rate, 90.0, releaseMs);
            }
            else
            {
                for (auto& e : env) e.setTimes (rate, 8.0, 250.0);
                for (auto& e : sustain) e.reset();
                holdRemaining.fill (0);
            }

            if (knobChanged (mode))
                for (auto& f : darken)
                    fet ? f.setPassThrough() : f.highShelf (rate, 2500.0, 2.0);

            // Parallel: the gain the squashing takes from a played guitar (around -20 dB) is given back, so the Comp knob
            // changes the evenness more than the level.
            const auto autoMakeup = fet ? 0.0f : 0.48f * juce::jmax (0.0f, -20.0f - thresholdDb);
            makeup.setTarget (fromDb (p (level) + levelTrimDb + autoMakeup));
            mix.setTarget (p (blend) / 100.0f);
        }

        bool worksInVolts() const noexcept override { return false; }

        float fetLevel (size_t ch, float input) noexcept
        {
            auto& peak = env[ch];
            auto& hold = holdRemaining[ch];
            if (std::abs (input) >= peak.value)
            {
                peak.process (input);
                hold = peakHoldSamples;
            }
            else if (hold > 0)
                --hold;
            else
                peak.process (input);

            // Charge from the held peak, then discharge towards the input. Cascading both
            // release tails here would keep the next quiet note compressed too long.
            auto& memory = sustain[ch];
            const auto sustained = memory.process (peak.value > memory.value ? peak.value : input);
            return juce::jmax (peak.value, sustained);
        }

        void processChannel (int ch, float* x, int n) noexcept override
        {
            auto& e = env[(size_t) ch];
            auto& f = darken[(size_t) ch];

            for (int i = 0; i < n; ++i)
            {
                const auto dry = x[i];
                const auto detected = fet ? fetLevel ((size_t) ch, dry) : e.process (dry);
                const auto g = fromDb (compressorGainDb (toDb (detected), thresholdDb, ratioValue));
                auto wet = dry * g;
                wet = fet ? rail (wet * 1.2f, 1.5f) / 1.2f : f.process (wet);

                const auto m = mix.next (ch);
                x[i] = (dry * (1.0f - m) + wet * m) * makeup.next (ch);
            }
        }

        static constexpr float levelTrimDb = -2.5f;   // default Level at unity for a played guitar

        std::array<Envelope, 2> env;
        std::array<Envelope, 2> sustain;
        std::array<int, 2> holdRemaining {};
        int peakHoldSamples = 0;
        std::array<Biquad, 2> darken;
        Smoothed2 makeup, mix;
        bool fet = true;
        float thresholdDb = -20.0f, ratioValue = 4.0f;
    };

    //==========================================================================
    /** Always-on edge-of-breakup preamp. The limiter catches hard playing, the asymmetric
        stage colours the pick attack, and the post-drive boost sets how hard the amp is hit. */
    class EdgePreampPedal final : public OversampledPedal
    {
    public:
        enum { limit, drive, tone, boost, level };

        using OversampledPedal::OversampledPedal;

    private:
        void snapParameters() noexcept override
        {
            driveGain.resetToTarget (rate, 0.05);
            output.resetToTarget (rate, 0.05);
        }

        void syncRightControls() noexcept override
        {
            driveGain.syncRightToLeft();
            output.syncRightToLeft();
        }

        void resetPedal() override
        {
            for (auto& e : env) e.reset();
            for (auto& f : toneFilter) f.reset();
            outputDc.fill (0.0f);
        }

        void updateParameters() noexcept override
        {
            const auto limitAmount = p (limit) * 0.01f;
            const auto limiting = limitAmount * limitAmount;
            thresholdDb = 4.0f - 30.0f * limiting;   // dBV on the calibrated DI
            ratio = 1.0f + 9.0f * limiting;
            for (auto& e : env) e.setTimes (rate, 13.0 - 12.0 * limitAmount, 85.0);
            if (knobChanged (tone))
                for (auto& f : toneFilter) f.lowPass (rate, percentToFrequency (p (tone), 2000.0f, 14000.0f));

            // Reserve the middle of the knob for touch-sensitive playing. The upper range
            // still pushes the stage into saturation as a lead drive.
            const auto driveAmount = p (drive) * 0.01f;
            const auto driveDb = driveAmount * (4.0f + 24.0f * driveAmount * driveAmount);
            driveGain.setTarget (fromDb (driveDb));
            // Match small-signal gain around the stored -13 dB Level setting. Once the
            // stage clips, extra drive produces less output and needs less compensation.
            const auto compensationDb = driveDb - 0.45f * jmax (0.0f, driveDb - 7.0f);
            output.setTarget (fromDb (p (level) + 14.5f - compensationDb + p (boost)));
        }

        void processChannel (int ch, float* x, int n) noexcept override
        {
            auto& e = env[(size_t) ch];
            auto& f = toneFilter[(size_t) ch];

            for (int i = 0; i < n; ++i)
            {
                // Limiter
                const auto g = fromDb (compressorGainDb (toDb (e.process (x[i])), thresholdDb, ratio, 4.0f));
                auto y = x[i] * g;

                // Harmonic drive, roughly level-compensated
                const auto dg = driveGain.next (ch);
                constexpr float headroomVolts = 1.6f;
                y = headroomVolts * asymClip (y * (dg / headroomVolts), 0.065f);

                // Tone, then clean boost (op-amp rails far above guitar level)
                y = f.process (y) * output.next (ch);
                x[i] = acCouple (rail (y, 8.0f), outputDc[(size_t) ch]);
            }
        }

        std::array<Envelope, 2> env;
        std::array<Biquad, 2> toneFilter;
        std::array<float, 2> outputDc {};
        Smoothed2 driveGain, output;
        float thresholdDb = 0.0f, ratio = 1.0f;
    };

    //==========================================================================
    /** Two independent circuits (drive and boost) with their own footswitches and an order
        switch, as on KST and DBD. Footswitches and order changes
        are ramped so they never click. */
    class DualCircuitPedal : public OversampledPedal
    {
    protected:
        DualCircuitPedal (const BlockParameters& p, int driveOnIndex, int boostOnIndex, int orderIndex)
            : OversampledPedal (p), driveOnParam (driveOnIndex), boostOnParam (boostOnIndex), orderParam (orderIndex) {}

        virtual float driveSample (int ch, float x) noexcept = 0;
        virtual float boostSample (int ch, float x) noexcept = 0;
        virtual void updateCircuits() noexcept = 0;

        Smoothed2 driveLevel, boostLevel;

    private:
        void snapParameters() noexcept override
        {
            driveMix.reset (rate, switchRampSeconds, on (driveOnParam) ? 1.0f : 0.0f);
            boostMix.reset (rate, switchRampSeconds, on (boostOnParam) ? 1.0f : 0.0f);
            for (auto& order : orders)
            {
                order.boostFirst = wantBoostFirst;
                order.wet.reset (rate, switchRampSeconds);
                order.wet.setCurrentAndTargetValue (1.0f);
            }
            for (auto* level : { &driveLevel, &boostLevel })
                level->resetToTarget (rate, switchRampSeconds);
        }

        void syncRightControls() noexcept override
        {
            driveLevel.syncRightToLeft();
            boostLevel.syncRightToLeft();
            driveMix.syncRightToLeft();
            boostMix.syncRightToLeft();
            orders[1] = orders[0];
        }

        void updateParameters() noexcept override
        {
            driveMix.setTarget (on (driveOnParam) ? 1.0f : 0.0f);
            boostMix.setTarget (on (boostOnParam) ? 1.0f : 0.0f);

            wantBoostFirst = (int) p (orderParam) == 1;

            updateCircuits();
        }

        void processChannel (int ch, float* x, int n) noexcept override
        {
            auto& order = orders[(size_t) ch];
            order.wet.setTargetValue (order.boostFirst == wantBoostFirst ? 1.0f : 0.0f);

            const auto runCircuits = [this, ch] (float input, bool boostFirst)
            {
                const auto d = driveMix.next (ch);
                const auto b = boostMix.next (ch);
                const auto drive = [&] (float sample) { return driveSample (ch, sample) * d + sample * (1.0f - d); };
                const auto boost = [&] (float sample) { return boostSample (ch, sample) * b + sample * (1.0f - b); };
                return boostFirst ? drive (boost (input)) : boost (drive (input));
            };

            if (! order.wet.isSmoothing() && order.wet.getCurrentValue() == 1.0f)
            {
                for (int i = 0; i < n; ++i)
                    x[i] = runCircuits (x[i], order.boostFirst);
                return;
            }

            for (int i = 0; i < n; ++i)
            {
                const auto dry = x[i];
                const auto y = runCircuits (dry, order.boostFirst);
                const auto o = order.wet.getNextValue();
                x[i] = y * o + dry * (1.0f - o);
                if (o == 0.0f && order.boostFirst != wantBoostFirst)
                {
                    order.boostFirst = wantBoostFirst;
                    order.wet.setTargetValue (1.0f);
                }
            }
        }

        struct OrderFade { bool boostFirst = false; SmoothedValue<float> wet; };
        const int driveOnParam, boostOnParam, orderParam;
        Smoothed2 driveMix, boostMix;
        std::array<OrderFade, 2> orders;
        bool wantBoostFirst = false;
    };

    //==========================================================================
    /** KST: a transparent drive with asymmetric four-diode clipping and plenty of clean
        signal, plus a tape-preamp-style boost that lifts lows and highs and slightly softens
        the mids. */
    class ClearDrivePedal final : public DualCircuitPedal
    {
    public:
        enum { driveOn, boostOn, order, gain, tone, output, boost };

        explicit ClearDrivePedal (const BlockParameters& p) : DualCircuitPedal (p, driveOn, boostOn, order) {}

    private:
        struct State { Biquad clipHighPass, rollOff, toneShelf, boostLow, boostMid, boostHigh; float driveDc = 0.0f; };

        void resetPedal() override
        {
            for (auto& s : state)
            {
                s.driveDc = 0.0f;
                for (auto* f : { &s.clipHighPass, &s.rollOff, &s.toneShelf, &s.boostLow, &s.boostMid, &s.boostHigh })
                    f->reset();
            }
        }

        void prepareFilters() noexcept override
        {
            for (auto& s : state)
            {
                s.clipHighPass.highPass (rate, 180.0);
                s.rollOff.lowPass (rate, 7500.0);
                s.boostLow.lowShelf (rate, 120.0, 2.0);
                s.boostMid.peak (rate, 700.0, -1.5, 0.7);
                s.boostHigh.highShelf (rate, 3500.0, 2.5);
            }
        }

        void updateCircuits() noexcept override
        {
            driveGain = fromDb (6.0f + p (gain) * 0.34f);
            driveLevel.setTarget (fromDb (p (output) + voicing.makeupDb (p (gain))));
            boostLevel.setTarget (fromDb (p (boost)));
            if (knobChanged (tone))
                for (auto& s : state)
                    s.toneShelf.highShelf (rate, 2000.0, (p (tone) - 50.0f) / 50.0f * 6.0f);
        }

        static float fourDiodes (float v) noexcept
        {
            // Asymmetric diode pairs: ~0.6 V one way, ~0.9 V the other.
            return v >= 0.0f ? 0.6f * std::tanh (v / 0.6f) : 0.9f * std::tanh (v / 0.9f);
        }

        float driveSample (int ch, float x) noexcept override
        {
            auto& s = state[(size_t) ch];
            const auto clipped = s.rollOff.process (fourDiodes (s.clipHighPass.process (x) * driveGain));
            return s.toneShelf.process (0.4f * x + acCouple (clipped, s.driveDc)) * driveLevel.next (ch);
        }

        float boostSample (int ch, float x) noexcept override
        {
            auto& s = state[(size_t) ch];
            const auto y = s.boostHigh.process (s.boostMid.process (s.boostLow.process (x * boostLevel.next (ch))));
            return rail (y, 4.0f);   // 9 V pedal rails
        }

        static constexpr DriveVoicing voicing { 43.0f, -3.9f, 0.117f, 0.103f };

        std::array<State, 2> state;
        float driveGain = 1.0f;
    };

    //==========================================================================
    /** DBD: an amp-like overdrive (Gain, Volume, Low/High EQ, 3-way Voice high-cut) and a
        boost whose Input control moves from thin/clean to full with added harmonics. */
    class AmpDrivePedal final : public DualCircuitPedal
    {
    public:
        enum { driveOn, boostOn, order, gain, volume, low, high, voice, boost, input };

        explicit AmpDrivePedal (const BlockParameters& p) : DualCircuitPedal (p, driveOn, boostOn, order) {}

    private:
        struct State
        {
            Biquad clipHighPass, rollOff, lowShelf, highShelf, voiceCut, boostHighPass;
            float driveDc = 0.0f, boostDc = 0.0f;
        };

        void resetPedal() override
        {
            for (auto& s : state)
            {
                for (auto* f : { &s.clipHighPass, &s.rollOff, &s.lowShelf, &s.highShelf, &s.voiceCut, &s.boostHighPass })
                    f->reset();
                s.driveDc = s.boostDc = 0.0f;
            }
        }

        void prepareFilters() noexcept override
        {
            for (auto& s : state)
            {
                s.clipHighPass.highPass (rate, 200.0);
                s.rollOff.lowPass (rate, 7500.0);
            }
        }

        void updateCircuits() noexcept override
        {
            driveGain = fromDb (12.0f + p (gain) * 0.33f);   // 12..45 dB
            driveLevel.setTarget (fromDb (p (volume) + voicing.makeupDb (p (gain))));
            boostLevel.setTarget (fromDb (p (boost)));
            saturation = 1.0f + p (input) * 0.02f;            // 1..3

            const auto voiceSetting = (int) p (voice);

            for (auto& s : state)
            {
                if (knobChanged (low))   s.lowShelf.lowShelf (rate, 150.0, p (low));
                if (knobChanged (high))  s.highShelf.highShelf (rate, 2500.0, p (high));
                if (knobChanged (input)) s.boostHighPass.highPass (rate, 300.0 - p (input) * 2.6);
                if (knobChanged (voice))
                {
                    if (voiceSetting == 0)      s.voiceCut.lowPass (rate, 3500.0);
                    else if (voiceSetting == 1) s.voiceCut.lowPass (rate, 6000.0);
                    else                        s.voiceCut.setPassThrough();
                }
            }
        }

        float driveSample (int ch, float x) noexcept override
        {
            auto& s = state[(size_t) ch];
            const auto clipped = s.rollOff.process (0.55f * std::tanh (s.clipHighPass.process (x) * driveGain / 0.55f));   // silicon diodes
            auto y = 0.3f * x + clipped;
            y = s.voiceCut.process (s.highShelf.process (s.lowShelf.process (y)));
            return acCouple (y * driveLevel.next (ch), s.driveDc);
        }

        float boostSample (int ch, float x) noexcept override
        {
            auto& s = state[(size_t) ch];
            const auto y = s.boostHighPass.process (x) * boostLevel.next (ch);
            return acCouple (rail (y * saturation, 4.0f) / saturation, s.boostDc);
        }

        static constexpr DriveVoicing voicing { 39.0f, -6.5f, 0.0875f, 0.0735f };

        std::array<State, 2> state;
        float driveGain = 1.0f, saturation = 1.0f;
    };

    //==========================================================================
    /** CPD: console overdrive, a soft-knee compressor and its matching expander, followed by
        a clean output boost. Circuit levels and time constants are model voicings. */
    class ConsoleDrivePedal final : public OversampledPedal
    {
    public:
        enum { compand, boost, tone, level };

        using OversampledPedal::OversampledPedal;

    private:
        struct State
        {
            Envelope compEnv, expEnv;
            Biquad presence, bandwidth, toneShelf;
            float outputDc = 0.0f;
        };

        void snapParameters() noexcept override
        {
            for (auto* control : { &driveRoot, &compression, &expansion, &output })
                control->resetToTarget (rate, 0.05);
        }

        void syncRightControls() noexcept override
        {
            for (auto* control : { &driveRoot, &compression, &expansion, &output })
                control->syncRightToLeft();
        }

        void resetPedal() override
        {
            for (auto& s : state)
            {
                s.compEnv.reset(); s.expEnv.reset();
                s.presence.reset(); s.bandwidth.reset(); s.toneShelf.reset();
                s.outputDc = 0.0f;
            }
        }

        void prepareFilters() noexcept override
        {
            for (auto& s : state)
            {
                s.compEnv.setTimes (rate, 5.0, 95.0);
                s.expEnv.setTimes (rate, 7.0, 100.0);
                s.presence.peak (rate, 1650.0, 1.2, 0.7);
                s.bandwidth.lowPass (rate, 10500.0);
            }
        }

        void updateParameters() noexcept override
        {
            const auto amount = p (compand) / 100.0f;
            const auto driveDb = amount * (48.0f - 16.0f * amount);
            const auto slope = 0.5f * amount;   // 1:1 at minimum, 2:1 at maximum
            driveRoot.setTarget (fromDb (0.5f * driveDb));
            compression.setTarget (slope);
            // Recover most of the encoder's dB slope; leave a little compression for sustain.
            expansion.setTarget (0.82f * slope / (1.0f - slope));
            if (knobChanged (tone))
                for (auto& s : state)
                    s.toneShelf.highShelf (rate, 3000.0, (p (tone) - 50.0f) / 50.0f * 6.0f);
            output.setTarget (fromDb (0.30f * p (boost) + p (level)));
        }

        // Both sidechains use the console knee as their reference, a -12 dB threshold and a 6 dB knee.
        static float aboveKneeDb (float envelope) noexcept
        {
            if (envelope <= 0.17782794f) return 0.0f;   // below the start of the knee (-15 dB)
            const auto intoKnee = toDb (envelope) + 15.0f;
            return intoKnee < 6.0f ? intoKnee * intoKnee / 12.0f : intoKnee - 3.0f;
        }

        void processChannel (int ch, float* x, int n) noexcept override
        {
            auto& s = state[(size_t) ch];

            for (int i = 0; i < n; ++i)
            {
                constexpr float consoleKneeVolts = 1.6f;
                const auto root = driveRoot.next (ch);
                const auto driven = s.presence.process (x[i]) * (root * root / consoleKneeVolts);
                // Retain some slope past the console's knee so a harder pick still sounds louder.
                const auto console = s.bandwidth.process (0.07f * driven + 0.93f * asymClip (driven, 0.12f));
                const auto reductionDb = compression.next (ch) * aboveKneeDb (s.compEnv.process (console));
                const auto encoded = rail (console * fromDb (-reductionDb), 2.5f);
                const auto restoreDb = expansion.next (ch) * aboveKneeDb (s.expEnv.process (encoded));
                const auto decoded = encoded * fromDb (restoreDb);
                // Use the same instantaneous drive for level compensation during knob moves.
                const auto trim = consoleKneeVolts / (1.0f + 1.5f * (root - 1.0f));
                x[i] = acCouple (s.toneShelf.process (decoded * trim), s.outputDc) * output.next (ch);
            }
        }

        std::array<State, 2> state;
        Smoothed2 driveRoot, compression, expansion, output;
    };

    //==========================================================================
    /** KLT: one pedal covering low-gain overdrive through fuzz, with a Bias control that
        starves the fuzz into a sputtering, gated decay. */
    class BiasDrivePedal final : public OversampledPedal
    {
    public:
        enum { mode, gain, bias, tone, level };

        using OversampledPedal::OversampledPedal;

    private:
        struct State { Biquad clipHighPass, fuzzHighPass, toneFilter; Envelope gateEnv; float gate = 1.0f, outputDc = 0.0f; };

        void snapParameters() noexcept override
        {
            output.resetToTarget (rate, 0.05);
        }

        void syncRightControls() noexcept override { output.syncRightToLeft(); }

        void prepareFilters() noexcept override
        {
            gateCoefficient = (float) std::exp (-1.0 / (rate * 0.003));   // 3 ms gate movement
            for (auto& s : state)
            {
                s.clipHighPass.highPass (rate, 200.0);
                s.fuzzHighPass.highPass (rate, 80.0);
                s.gateEnv.setTimes (rate, 1.0, 50.0);
            }
        }

        void resetPedal() override
        {
            for (auto& s : state)
            {
                s.clipHighPass.reset(); s.fuzzHighPass.reset(); s.toneFilter.reset();
                s.gateEnv.reset(); s.gate = 1.0f;
                s.outputDc = 0.0f;
            }
        }

        void updateParameters() noexcept override
        {
            fuzz = (int) p (mode) == 1;
            const auto g = p (gain);
            driveGain = fuzz ? fromDb (30.0f + g * 0.3f) : fromDb (g * 0.63f);   // fuzz 30..60 dB, OD 0..63 dB
            deadZone = fuzz ? p (bias) * 0.004f : 0.0f;                         // 0..0.4 of full scale
            gateThreshold = fuzz && p (bias) > 0.0f ? fromDb (jmin (-57.0f + p (bias) * 0.5f, -18.0f)) : 0.0f;   // -57..-18 dBV: closes on decaying notes, never on the attack of a played one

            if (knobChanged (tone))
                for (auto& s : state)
                    s.toneFilter.lowPass (rate, percentToFrequency (p (tone), 1000.0f, 8000.0f));

            output.setTarget (fromDb (p (level) + (fuzz ? fuzzVoicing : driveVoicing).makeupDb (g)));
        }

        void processChannel (int ch, float* x, int n) noexcept override
        {
            auto& s = state[(size_t) ch];

            for (int i = 0; i < n; ++i)
            {
                const auto in = x[i];
                float y;

                if (! fuzz)
                {
                    const auto clipped = 0.5f * asymClip (s.clipHighPass.process (in) * driveGain / 0.5f, 0.1f);   // ~0.5 V
                    y = 0.25f * in + clipped;
                }
                else
                {
                    const auto filtered = s.fuzzHighPass.process (in);
                    auto u = std::tanh (filtered * driveGain / 0.45f);   // transistor fuzz, ~0.45 V

                    // Starved bias: a dead zone around zero (crossover sputter)...
                    if (deadZone > 0.0f)
                        u = (u >= 0.0f ? 1.0f : -1.0f) * jmax (0.0f, std::abs (u) - deadZone) / (1.0f - deadZone);

                    u = u >= 0.0f ? u : 0.8f * u;

                    // ...and a gate that closes as the note decays.
                    const auto target = s.gateEnv.process (filtered) >= gateThreshold ? 1.0f : 0.0f;
                    s.gate = target + gateCoefficient * (s.gate - target);
                    y = u * s.gate * 0.45f;
                }

                x[i] = acCouple (s.toneFilter.process (y), s.outputDc) * output.next (ch);
            }
        }

        static constexpr DriveVoicing driveVoicing { 60.0f, -6.8f, 0.15f, 0.04f };
        static constexpr DriveVoicing fuzzVoicing { 40.0f, -8.2f, 0.0f, 0.0f };

        std::array<State, 2> state;
        Smoothed2 output;
        bool fuzz = false;
        float driveGain = 1.0f, deadZone = 0.0f, gateThreshold = 0.0f, gateCoefficient = 0.99f;
    };

    //==========================================================================
    /** One classic British-blues-style overdrive stage (the basis of JRY and of each KOT
        side): low-cut and mid-forward voicing into an op-amp gain stage whose clipping
        depends on the mode - none (boost), diodes in the feedback loop (soft, lots of clean
        signal left: overdrive) or diodes to ground (harder: distortion). */
    struct BluesStage
    {
        enum Mode { boost, overdrive, distortion };

        Biquad inputHighPass, preEmphasis, feedbackRollOff, toneFilter;
        float gain = 1.0f;
        Mode mode = overdrive;

        void reset() noexcept
        {
            for (auto* f : { &inputHighPass, &preEmphasis, &feedbackRollOff, &toneFilter })
                f->reset();
        }

        void prepare (double rate) noexcept
        {
            inputHighPass.highPass (rate, 90.0);
            preEmphasis.lowShelf (rate, 500.0, -5.0);       // less bass into the clipping: tight, open lows
            feedbackRollOff.lowPass (rate, 7500.0);
        }

        void setDrive (float drivePercent, Mode m) noexcept
        {
            mode = m;
            gain = fromDb (drivePercent * (m == boost ? 0.2f : 0.4f));
        }

        void setTone (double rate, float tonePercent) noexcept
        {
            toneFilter.highShelf (rate, 1800.0, (tonePercent - 50.0f) / 50.0f * 9.0f);
        }

        float process (float x) noexcept
        {
            const auto clean = preEmphasis.process (inputHighPass.process (x));
            const auto v = clean * gain;
            auto y = v;

            switch (mode)
            {
                case boost:      y = rail (v, 4.0f); break;
                case overdrive:  y = 0.35f * clean + 0.55f * std::tanh (v / 0.55f); break;
                case distortion: y = 0.5f * asymClip (v / 0.5f, 0.05f); break;
            }

            return toneFilter.process (feedbackRollOff.process (y));
        }
    };

    //==========================================================================
    /** JRY: a refined blues overdrive (Volume, Gain, Treble, Bass) - low to medium gain, very
        touch-sensitive, plenty of clean in the mix. */
    class BluesDrivePedal final : public OversampledPedal
    {
    public:
        enum { volume, gain, treble, bass };

        using OversampledPedal::OversampledPedal;

    private:
        struct State { BluesStage stage; Biquad preBass, postBass; float outputDc = 0.0f; };

        void snapParameters() noexcept override { output.resetToTarget (rate, 0.05); }
        void syncRightControls() noexcept override { output.syncRightToLeft(); }

        void prepareFilters() noexcept override
        {
            for (auto& s : state) s.stage.prepare (rate);
        }

        void resetPedal() override
        {
            for (auto& s : state) { s.stage.reset(); s.preBass.reset(); s.postBass.reset(); s.outputDc = 0.0f; }
        }

        void updateParameters() noexcept override
        {
            // Split the Bass control around the diodes. Cutting bass leaves room for upper
            // notes in a chord; the post shelf keeps the full low-gain EQ range.
            const auto halfBassDb = (p (bass) - 50.0f) * (4.5f / 50.0f);
            for (auto& s : state)
            {
                if (knobChanged (gain)) s.stage.setDrive (p (gain), BluesStage::overdrive);
                if (knobChanged (treble)) s.stage.setTone (rate, p (treble));
                if (knobChanged (bass))
                {
                    s.preBass.lowShelf (rate, 160.0, halfBassDb);
                    s.postBass.lowShelf (rate, 160.0, halfBassDb);
                }
            }

            output.setTarget (fromDb (p (volume) + voicing.makeupDb (p (gain))));
        }

        void processChannel (int ch, float* x, int n) noexcept override
        {
            auto& s = state[(size_t) ch];

            for (int i = 0; i < n; ++i)
                x[i] = acCouple (s.postBass.process (s.stage.process (s.preBass.process (x[i]))) * output.next (ch), s.outputDc);
        }

        static constexpr DriveVoicing voicing { 35.0f, -1.7f, 0.154f, 0.137f };

        std::array<State, 2> state;
        Smoothed2 output;
    };

    //==========================================================================
    /** KOT: two blues-overdrive sides, each with Volume, Drive, Tone, its own footswitch and
        a mode (boost / overdrive / distortion, internal switches on such pedals). The yellow
        (right, input) side feeds the red (left) side by default. */
    class TwinBluesPedal final : public DualCircuitPedal
    {
    public:
        enum { redOn, yellowOn, chain, redVolume, redDrive, redTone, redMode, yellowVolume, yellowDrive, yellowTone, yellowMode };

        // DualCircuitPedal's "boost" circuit is the yellow side; "boost first" = yellow first.
        explicit TwinBluesPedal (const BlockParameters& p) : DualCircuitPedal (p, redOn, yellowOn, chain) {}

    private:
        struct State { BluesStage red, yellow; float redDc = 0.0f, yellowDc = 0.0f; };

        void prepareFilters() noexcept override
        {
            for (auto& s : state) { s.red.prepare (rate); s.yellow.prepare (rate); }
        }

        void resetPedal() override
        {
            for (auto& s : state) { s.red.reset(); s.yellow.reset(); s.redDc = s.yellowDc = 0.0f; }
        }

        void updateCircuits() noexcept override
        {
            for (auto& s : state)
            {
                if (knobChanged (redDrive) || knobChanged (redMode))
                    s.red.setDrive (p (redDrive), (BluesStage::Mode) (int) p (redMode));
                if (knobChanged (yellowDrive) || knobChanged (yellowMode))
                    s.yellow.setDrive (p (yellowDrive), (BluesStage::Mode) (int) p (yellowMode));
                if (knobChanged (redTone)) s.red.setTone (rate, p (redTone));
                if (knobChanged (yellowTone)) s.yellow.setTone (rate, p (yellowTone));
            }

            driveLevel.setTarget (fromDb (p (redVolume) + voicing.makeupDb (p (redDrive))));
            boostLevel.setTarget (fromDb (p (yellowVolume) + voicing.makeupDb (p (yellowDrive))));
        }

        float driveSample (int ch, float x) noexcept override
        {
            auto& s = state[(size_t) ch];
            return acCouple (s.red.process (x), s.redDc) * driveLevel.next (ch);
        }

        float boostSample (int ch, float x) noexcept override
        {
            auto& s = state[(size_t) ch];
            return acCouple (s.yellow.process (x), s.yellowDc) * boostLevel.next (ch);
        }

        static constexpr DriveVoicing voicing { 40.0f, -3.0f, 0.1725f, 0.123f };

        std::array<State, 2> state;
    };

    //==========================================================================
    /** OCT: a polyphonic octave generator with a three-voice mixer: one octave down, the dry signal and
        one octave up, each with its own volume. Tone works as the Filter mode says: a resonant low pass or high
        pass on the two octave voices, or a tilt of all three (flat in the middle).

        The octaves come from a delay line read at half and at double speed through two crossfaded windows (a
        time-domain pitch shifter), so a chord shifts as a whole. Each window restarts where its signal lines up
        with the other window's (the best match within 10 ms), otherwise the two would partly cancel. The down
        voice lags about 25 ms on average, the up voice about 10 ms. The voices are made from the sum of both
        channels and added to each. */
    class OctavePedal final : public BuiltInEffect
    {
    public:
        enum { sub, up, dry, tone, filter };
        enum { lowPass, highPass, tilt };

        using BuiltInEffect::BuiltInEffect;

        void prepare (double sampleRate, int) override
        {
            rate = sampleRate;
            downWindow = (float) (0.040 * rate);
            upWindow = (float) (0.012 * rate);
            search = (int) (0.010 * rate);
            history.assign ((size_t) nextPowerOfTwo ((int) downWindow + search + matchLength + 8), 0.0f);
            mask = (int) history.size() - 1;
            for (auto* g : { &subGain, &upGain, &dryGain })
                g->reset (rate, 0.03);
            reset();
        }

        void reset() override
        {
            std::fill (history.begin(), history.end(), 0.0f);
            write = 0;
            downVoice = upVoice = Voice {};
            octaveFilter.reset();
            for (auto& f : tiltFilters) f.reset();
            cached.fill (-1.0f);
            snap = true;
        }

        void presetRestored() noexcept override { snap = true; }

        void process (AudioBuffer<float>& buffer, int numSamples) noexcept override
        {
            const auto channels = jmin (2, buffer.getNumChannels());
            if (channels == 0 || numSamples <= 0 || history.empty())
                return;

            updateControls();
            const auto mode = (int) cached[filter];
            auto* left = buffer.getWritePointer (0);
            auto* right = channels > 1 ? buffer.getWritePointer (1) : nullptr;

            for (int i = 0; i < numSamples; ++i)
            {
                history[(size_t) (write & mask)] = right != nullptr ? 0.5f * (left[i] + right[i]) : left[i];
                auto octave = subGain.getNextValue() * shifted (downVoice, downWindow, 0.5f / downWindow, true)
                            + upGain.getNextValue() * shifted (upVoice, upWindow, 1.0f / upWindow, false);
                if (mode != tilt)
                    octave = octaveFilter.process (octave);
                const auto d = dryGain.getNextValue();
                left[i] = d * left[i] + octave;
                if (right != nullptr)
                    right[i] = d * right[i] + octave;
                if (mode == tilt)
                {
                    left[i] = tiltFilters[1].process (tiltFilters[0].process (left[i]));
                    if (right != nullptr)
                        right[i] = tiltFilters[3].process (tiltFilters[2].process (right[i]));
                }
                ++write;
            }
        }

    private:
        struct Voice
        {
            std::array<float, 2> phase { 0.0f, 0.5f };
            std::array<int, 2> offset {};
        };

        /** Two read taps half a window apart, each faded in and out with sin^2 so the jumps at the window ends are
            silent. Down: the delay grows from 0 to the window (half speed); up: it shrinks from the window to 0. */
        float shifted (Voice& v, float window, float step, bool down) noexcept
        {
            float sum = 0.0f;
            for (size_t k = 0; k < 2; ++k)
            {
                const auto p = v.phase[k];
                const auto weight = std::sin (MathConstants<float>::pi * p);
                sum += weight * weight * read ((down ? p : 1.0f - p) * window + (float) v.offset[k]);
                v.phase[k] += step;
                if (v.phase[k] >= 1.0f)
                {
                    v.phase[k] -= 1.0f;
                    const auto other = 1 - k;
                    const auto otherDelay = (int) ((down ? v.phase[other] : 1.0f - v.phase[other]) * window) + v.offset[other];
                    v.offset[k] = bestOffset (otherDelay, down ? 0 : (int) window);
                }
            }
            return sum;
        }

        /** The extra delay (0 .. 10 ms) at which a restarting window's recent signal best matches the other window's. */
        int bestOffset (int otherDelay, int baseDelay) const noexcept
        {
            auto best = -std::numeric_limits<float>::max();
            int chosen = 0;
            for (int o = 0; o < search; ++o)
            {
                float c = 0.0f;
                for (int j = 0; j < matchLength; ++j)
                    c += history[(size_t) ((write - otherDelay - j) & mask)] * history[(size_t) ((write - baseDelay - o - j) & mask)];
                if (c > best) { best = c; chosen = o; }
            }
            return chosen;
        }

        float read (float delay) const noexcept
        {
            const auto position = (float) write - delay;
            const auto base = (int) std::floor (position);
            const auto frac = position - (float) base;
            const auto a = history[(size_t) (base & mask)];
            const auto b = history[(size_t) ((base + 1) & mask)];
            return a + frac * (b - a);
        }

        // A volume knob: 0 is silent, 71 % unity, 100 % +6 dB
        static float volume (float percent) noexcept { const auto x = percent / 100.0f; return 2.0f * x * x; }

        void updateControls() noexcept
        {
            bool filtersChanged = false;
            for (int i = 0; i < (int) cached.size(); ++i)
            {
                const auto value = params.get (i);
                if (value == cached[(size_t) i])
                    continue;
                cached[(size_t) i] = value;
                filtersChanged |= i == tone || i == filter;
            }

            subGain.setTargetValue (volume (cached[sub]));
            upGain.setTargetValue (volume (cached[up]));
            dryGain.setTargetValue (volume (cached[dry]));
            if (snap)
            {
                for (auto* g : { &subGain, &upGain, &dryGain })
                    g->setCurrentAndTargetValue (g->getTargetValue());
                snap = false;
            }

            if (! filtersChanged)
                return;
            const auto t = cached[tone];
            switch ((int) cached[filter])
            {
                case lowPass:  octaveFilter.lowPass (rate, percentToFrequency (t, 150.0f, 10000.0f), 1.8); break;
                case highPass: octaveFilter.highPass (rate, percentToFrequency (t, 40.0f, 3000.0f), 1.8); break;
                default:
                {
                    const auto tiltDb = (t - 50.0f) * (8.0f / 50.0f);
                    for (size_t ch = 0; ch < 2; ++ch)
                    {
                        tiltFilters[2 * ch].lowShelf (rate, 700.0, -tiltDb);
                        tiltFilters[2 * ch + 1].highShelf (rate, 1400.0, tiltDb);
                    }
                }
            }
        }

        double rate = 48000.0;
        static constexpr int matchLength = 256;
        float downWindow = 1920.0f, upWindow = 576.0f;
        int search = 480;
        Voice downVoice, upVoice;
        std::vector<float> history;
        int mask = 0, write = 0;
        Biquad octaveFilter;
        std::array<Biquad, 4> tiltFilters;
        std::array<float, 5> cached {};
        SmoothedValue<float> subGain, upGain, dryGain;
        bool snap = true;
    };
}

//==============================================================================
std::vector<ParameterSpec> createPedalParameterSpecs (BlockId id)
{
    switch (id)
    {
        case BlockId::compressor:
            return { ParameterSpec::choice ("mode", "Mode", { "FET", "Parallel" }),
                     { "amount",  "Comp",         0.0f,  100.0f,  50.0f, "%" },
                     { "ratio",   "FET Ratio",    2.0f,   20.0f,   4.0f, ":1", 6.0f },
                     { "attack",  "FET Attack",   0.05f,  20.0f,   0.8f, "ms", 2.0f },
                     { "release", "FET Release", 30.0f, 1200.0f, 250.0f, "ms", 250.0f },
                     { "level",   "Level",      -12.0f,   24.0f,   4.0f, "dB" },
                     { "blend",   "Blend",        0.0f,  100.0f, 100.0f, "%" } };

        case BlockId::str:
            return { { "limit", "Limit",   0.0f, 100.0f, 40.0f, "%" },
                     { "drive", "Drive",   0.0f, 100.0f, 50.0f, "%" },
                     { "tone",  "Tone",    0.0f, 100.0f, 60.0f, "%" },
                     { "boost", "Boost",   0.0f,  31.0f,  0.0f, "dB" },
                     { "level", "Level", -24.0f,  12.0f, -13.0f, "dB" } };

        case BlockId::kst:
            return { ParameterSpec::footswitch ("driveOn", "Drive", true),
                     ParameterSpec::footswitch ("boostOn", "Boost", false),
                     ParameterSpec::choice ("order", "Order", { "Drive > Boost", "Boost > Drive" }),
                     { "gain",   "Gain",     0.0f, 100.0f, 43.0f, "%" },
                     { "tone",   "Tone",     0.0f, 100.0f, 50.0f, "%" },
                     { "output", "Output", -24.0f,  12.0f, -11.0f, "dB" },
                     { "boost",  "Boost",    0.0f,  20.0f,  8.0f, "dB" } };

        // The boost runs into the drive by default, a gain boost as the reference rigs use it (docs/reference): about
        // 1.3x the distortion at the same level. "Drive > Boost" makes it a volume boost after the drive instead.
        case BlockId::dbd:
            return { ParameterSpec::footswitch ("driveOn", "Drive", true),
                     ParameterSpec::footswitch ("boostOn", "Boost", false),
                     ParameterSpec::choice ("order", "Order", { "Drive > Boost", "Boost > Drive" }, 1),
                     { "gain",   "Gain",     0.0f, 100.0f, 39.0f, "%" },
                     { "volume", "Volume", -24.0f,  12.0f, -8.0f, "dB" },
                     { "low",    "Low",    -10.0f,  10.0f,  0.0f, "dB" },
                     { "high",   "High",   -10.0f,  10.0f,  0.0f, "dB" },
                     ParameterSpec::choice ("voice", "Voice", { "Dark", "Warm", "Flat" }, 2),
                     { "boost",  "Boost",    0.0f,  20.0f,  3.5f, "dB" },
                     { "input",  "Input",    0.0f, 100.0f, 50.0f, "%" } };

        case BlockId::cpd:
            return { { "compand", "Compand", 0.0f, 100.0f, 50.0f, "%" },
                     { "boost",   "Boost",   0.0f, 100.0f, 30.0f, "%" },
                     { "tone",    "Tone",    0.0f, 100.0f, 50.0f, "%" },
                     { "level",   "Level", -24.0f,  12.0f, -13.0f, "dB" } };

        case BlockId::jry:
            return { { "volume", "Volume", -24.0f, 12.0f, -6.0f, "dB" },
                     { "gain",   "Gain",     0.0f, 100.0f, 35.0f, "%" },
                     { "treble", "Treble",   0.0f, 100.0f, 50.0f, "%" },
                     { "bass",   "Bass",     0.0f, 100.0f, 50.0f, "%" } };

        case BlockId::kot:
        {
            const StringArray modes { "Boost", "Overdrive", "Distortion" };
            return { ParameterSpec::footswitch ("redOn", "Red", true),
                     ParameterSpec::footswitch ("yellowOn", "Yellow", false),
                     ParameterSpec::choice ("chain", "Signal flow", { "Red > Yellow", "Yellow > Red" }, 1),
                     { "redVolume",    "Red Volume",    -24.0f, 12.0f, -6.0f, "dB" },
                     { "redDrive",     "Red Drive",       0.0f, 100.0f, 40.0f, "%" },
                     { "redTone",      "Red Tone",        0.0f, 100.0f, 50.0f, "%" },
                     ParameterSpec::choice ("redMode", "Red Mode (DIP)", modes, 1),
                     { "yellowVolume", "Yellow Volume", -24.0f, 12.0f, -6.0f, "dB" },
                     { "yellowDrive",  "Yellow Drive",    0.0f, 100.0f, 30.0f, "%" },
                     { "yellowTone",   "Yellow Tone",     0.0f, 100.0f, 50.0f, "%" },
                     ParameterSpec::choice ("yellowMode", "Yellow Mode (DIP)", modes, 1) };
        }

        // OCT: the three volumes, as on the pedal (71 % = unity), Tone and the Filter button's three modes
        case BlockId::oct:
            return { { "sub",  "Sub Octave", 0.0f, 100.0f, 50.0f, "%" },
                     { "up",   "Octave Up",  0.0f, 100.0f,  0.0f, "%" },
                     { "dry",  "Dry",        0.0f, 100.0f, 71.0f, "%" },
                     { "tone", "Tone",       0.0f, 100.0f, 50.0f, "%" },
                     ParameterSpec::choice ("filter", "Filter", { "Low Pass", "High Pass", "Tone" }, 2) };

        case BlockId::klt:
            return { ParameterSpec::choice ("mode", "Mode", { "Overdrive", "Fuzz" }),
                     { "gain",  "Gain",    0.0f, 100.0f, 60.0f, "%" },
                     { "bias",  "Bias",    0.0f, 100.0f,  0.0f, "%" },
                     { "tone",  "Tone",    0.0f, 100.0f, 55.0f, "%" },
                     { "level", "Level", -24.0f,  12.0f, -8.0f, "dB" } };

        default:
            return {};
    }
}

std::unique_ptr<BuiltInEffect> createPedalEffect (BlockId id, const BlockParameters& params)
{
    switch (id)
    {
        case BlockId::compressor: return std::make_unique<CompressorPedal> (params);
        case BlockId::str:        return std::make_unique<EdgePreampPedal> (params);
        case BlockId::oct:        return std::make_unique<OctavePedal> (params);
        case BlockId::kst:        return std::make_unique<ClearDrivePedal> (params);
        case BlockId::dbd:        return std::make_unique<AmpDrivePedal> (params);
        case BlockId::cpd:        return std::make_unique<ConsoleDrivePedal> (params);
        case BlockId::klt:        return std::make_unique<BiasDrivePedal> (params);
        case BlockId::jry:        return std::make_unique<BluesDrivePedal> (params);
        case BlockId::kot:        return std::make_unique<TwinBluesPedal> (params);
        default:                  return {};
    }
}

} // namespace eg
