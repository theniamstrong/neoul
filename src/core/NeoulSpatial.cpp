#include "NeoulSpatial.h"
#include "SaiReverb.h"
#include "AmbientReverb.h"

namespace eg
{
using namespace juce;

void addSpatialParameters (BlockId id, std::vector<ParameterSpec>& specs)
{
    if (*spatialPedal (id) == 0) return;
    specs.push_back (ParameterSpec::choice ("engineModel", "Pedal", { getBlockInfo (id).name, spatialPedal (id) }, 1));
    if (id == BlockId::reverb)
        specs.insert (specs.end(), {
            { "saiGap", "Gap / Pre-delay", 0, 1500, 45, "ms", 120 }, { "saiResponse", "Response", 0, 100, 90, "%" },
            { "saiTail", "Tail", 0.7f, 48, 3.2f, "s" }, { "saiMix", "Mix", 0, 100, 30, "%" },
            ParameterSpec::choice ("saiVoice", "Voice", { "Original", "Cloud", "Bloom", "Shimmer", "Hall" }, 1),
            { "saiTone", "Tone", 0, 100, 55, "%" }, { "saiMod", "Modulation", 0, 100, 24, "%" } });
    else if (id == BlockId::delay)
        specs.insert (specs.end(), {
            { "gyeolTime", "Time", 20, 2500, 500, "ms", 400 }, { "gyeolWeave", "Weave", 0, 100, 80, "%" },
            { "gyeolRepeats", "Repeats", 0, 100, 48, "%" }, { "gyeolMix", "Mix", 0, 100, 30, "%" },
            ParameterSpec::choice ("gyeolSync", "Sync", { "Free", "1/4", "1/8 dotted", "1/8", "1/8 triplet", "1/16", "1/2" }),
            ParameterSpec::choice ("gyeolVoice", "Voice", { "Original", "Digital", "Dual", "Tape", "Bucket", "Reverse", "Duck" }, 1),
            { "gyeolTone", "Tone", 0, 100, 100, "%" },
            ParameterSpec::choice ("gyeolRouting", "Dual Routing", { "Series", "Parallel" }),
            { "gyeolLowCut", "Low Cut", 0, 1000, 0, "Hz", 150 } });
    else
        specs.insert (specs.end(), {
            { "naraeRate", "Rate", 0.1f, 8, 1.5f, "Hz", 1.5f }, { "naraeDepth", "Depth", 0, 100, 80, "%" },
            { "naraeTravel", "Travel", 0, 100, 75, "%" }, { "naraeMix", "Mix", 0, 100, 85, "%" },
            ParameterSpec::choice ("naraeMode", "Mode", { "Trem", "Chorus", "Vibrato", "Harmonic Trem", "Phaser", "Flanger", "Rotary" }, 3),
            ParameterSpec::choice ("naraeSync", "Sync", { "Free", "Tap (1/4)" }) });
}

namespace
{
struct MappedControl { const char* key; float value; };

MappedControl legacyControl (BlockId id, const String& key, float v, int mode)
{
    if (id == BlockId::modulation)
    {
        if (key == "mode") return { "naraeMode", v < 0.5f ? 1.0f : v < 1.5f ? 4.0f : 2.0f };
        if (key == "rate") return { "naraeRate", v };
        if (key == "depth") return { "naraeDepth", v };
        if (key == "mix") return { "naraeMix", v };
    }
    if (id == BlockId::delay)
    {
        if (key == "time") return { "gyeolTime", v };
        if (key == "sync") return { "gyeolSync", v };
        if (key == "feedback") return { "gyeolRepeats", v };
        if (key == "mix") return { "gyeolMix", v };
        if (key == "tone") return { "gyeolTone", v };
        if (key == "lowcut") return { "gyeolLowCut", v };
        if (key == "mode") return { "gyeolWeave", v >= 0.5f ? 100.0f : 0.0f };
    }
    if (id == BlockId::reverb)
    {
        if (key == "mode") return { "saiVoice", v < 0.5f ? 4.0f : v };
        if (key == "mix") return { "saiMix", v };
        if (key == "predelay") return { "saiGap", v };
        if (key == "modulation") return { "saiMod", v };
        if (key == "damping") return { "saiTone", 100.0f - v };
        if (key == "decay")
        {
            const float longest = mode == 1 ? 48.0f : mode == 0 ? 12.0f : 24.0f;
            return { "saiTail", 0.65f * std::pow (longest / 0.65f, jlimit (0.0f, 1.0f, v * 0.01f)) };
        }
        if (key == "diffusion" && mode == 1) return { "saiResponse", v };
        if (key == "bloom" && mode == 2) return { "saiResponse", 100.0f * (v - 25.0f) / (maxReverbBloomMs - 25.0f) };
        if (key == "shimmer" && mode == 3) return { "saiResponse", v };
    }
    return { nullptr, 0.0f };
}
}

ValueTree restoredSpatialParameters (BlockId id, const ValueTree& saved, ValueTree scenes)
{
    const String prefix (spatialPedal (id));
    if (prefix.isEmpty() || saved.getNumProperties() == 0) return saved;
    for (int i = 0; i < saved.getNumProperties(); ++i)
        if (saved.getPropertyName (i).toString().startsWith (prefix)) return saved;

    auto result = saved.createCopy();
    const int mode = saved.getProperty ("mode", 0);
    if (id == BlockId::delay) result.setProperty ("gyeolVoice", 1.0f, nullptr);
    const auto apply = [&] (const Identifier& key, float value) {
        const auto control = legacyControl (id, key.toString(), value, mode);
        if (control.key != nullptr) result.setProperty (control.key, control.value, nullptr);
    };
    apply ("mode", (float) mode);
    for (int i = 0; i < saved.getNumProperties(); ++i)
    {
        const auto key = saved.getPropertyName (i);
        apply (key, (float) saved.getProperty (key));
    }

    // Scene values are stored in the original units too. Convert only on the
    // private preset copy, preserving an explicitly authored neoul override.
    const auto unit = getBlockInfo (id).key;
    for (auto scene : scenes)
    {
        int sceneMode = mode;
        for (const auto& o : scene)
            if (o.hasType ("Override") && o["block"].toString() == unit && o["param"].toString() == "mode")
                sceneMode = (int) o["value"];
        for (auto o : scene)
        {
            if (! o.hasType ("Override") || o["block"].toString() != unit) continue;
            const auto mapped = legacyControl (id, o["param"].toString(), (float) o["value"], sceneMode);
            if (mapped.key == nullptr) continue;
            bool explicitValue = false;
            for (const auto& other : scene)
                if (other["block"].toString() == unit && other["param"].toString() == mapped.key) explicitValue = true;
            if (! explicitValue)
            {
                o.setProperty ("param", mapped.key, nullptr);
                o.setProperty ("value", mapped.value, nullptr);
            }
        }
    }
    return result;
}

namespace
{
using Ramp = SmoothedValue<float>;
using Stereo = std::array<float, 2>;
constexpr double tau = MathConstants<double>::twoPi;

double echoSeconds (int sync, float milliseconds, const Transport* transport)
{
    constexpr double beats[] { 0, 1, 0.75, 0.5, 1.0 / 3, 0.25, 2 };
    return sync ? beats[sync] * (transport ? transport->secondsPerBeat() : 0.5) : milliseconds * 0.001;
}

class Sai final : public BuiltInEffect
{
public:
    explicit Sai (const BlockParameters& p) : BuiltInEffect (p), first (p.indexOf ("saiGap")) {}
    void prepare (double sr, int) override
    {
        room.prepare (sr, params.get (first), params.get (first + 2));
        response.reset (sr, 0.015);
        mix.reset (sr, 0.015);
    }
    void reset() override
    {
        room.setTail (params.get (first + 2));
        room.reset (params.get (first));
        response.setCurrentAndTargetValue (params.get (first + 1) * 0.01f);
        mix.setCurrentAndTargetValue (params.get (first + 3) * 0.01f);
    }
    void process (AudioBuffer<float>& b, int n) noexcept override
    {
        const float gap = params.get (first);
        response.setTargetValue (params.get (first + 1) * 0.01f);
        room.setTail (params.get (first + 2));
        mix.setTargetValue (params.get (first + 3) * 0.01f);
        auto* l = b.getWritePointer (0);
        auto* r = b.getWritePointer (1);
        for (int i = 0; i < n; ++i)
        {
            float passage;
            const auto wet = room.tick ({ l[i], r[i] }, gap, response.getNextValue(), passage);
            const float amount = mix.getNextValue();
            l[i] += amount * wet[0];
            r[i] += amount * wet[1];
        }
    }
private:
    const int first;
    sai::Reverb room;
    Ramp response, mix;
};

struct Stems { Stereo pick {}, body {}; };
struct EchoTaps
{
    int period = 0, offset = 0;
    bool operator!= (const EchoTaps& other) const { return period != other.period || offset != other.offset; }
};

class Gyeol final : public BuiltInEffect
{
public:
    explicit Gyeol (const BlockParameters& p) : BuiltInEffect (p), first (p.indexOf ("gyeolTime")) {}
    void prepare (double rate, int) override
    {
        sr = rate;
        history.resize ((size_t) std::ceil (rate * 2.5 * 120.0 / Transport::minBpm) + 2);
        ahead.resize ((size_t) jmax (1, roundToInt (rate * 0.004)));
        window.resize ((size_t) jmax (1, roundToInt (rate * 0.038)));
        for (size_t i = 0; i < window.size(); ++i)
        {
            const auto ms = i * 1000.0 / rate;
            const auto rise = jlimit (0.0, 1.0, ms / 2.0), fall = jlimit (0.0, 1.0, (ms - 14.0) / 24.0);
            window[i] = (float) (0.25 * (1.0 - std::cos (0.5 * tau * rise)) * (1.0 + std::cos (0.5 * tau * fall)));
        }
        hop = jmax (1, roundToInt (rate / 1000));
        rearm = roundToInt (rate * 0.042);
        fadeLength = jmax (1, roundToInt (rate * 0.020));
        mix.reset (rate, 0.015);
        repeats.reset (rate, 0.015);
    }
    void reset() override
    {
        std::fill (ahead.begin(), ahead.end(), Stereo {});
        write = available = aheadAt = frame = 0;
        age = rearm;
        fast = slow = 0;
        energy = {};
        armed = true;
        fade = fadeLength;
        current = old = taps();
        repeats.setCurrentAndTargetValue (params.get (first + 2) * 0.01f);
        mix.setCurrentAndTargetValue (params.get (first + 3) * 0.01f);
    }
    void process (AudioBuffer<float>& b, int n) noexcept override
    {
        const auto wanted = taps();
        repeats.setTargetValue (params.get (first + 2) * 0.01f);
        mix.setTargetValue (params.get (first + 3) * 0.01f);
        auto* l = b.getWritePointer (0);
        auto* r = b.getWritePointer (1);
        for (int i = 0; i < n; ++i)
        {
            if (fade == fadeLength && current != wanted)
            {
                old = current;
                current = wanted;
                fade = 0;
            }
            const float g = repeats.getNextValue(), amount = mix.getNextValue();
            auto input = split ({ l[i], r[i] });
            auto loop = read (2 * current.period);
            auto wet = echo (current, g);
            if (fade < fadeLength)
            {
                const float t = float (++fade) / float (fadeLength);
                const auto previous = read (2 * old.period);
                const auto prevWet = echo (old, g);
                for (int ch = 0; ch < 2; ++ch)
                {
                    wet[ch] = prevWet[ch] + t * (wet[ch] - prevWet[ch]);
                    loop.pick[ch] = previous.pick[ch] + t * (loop.pick[ch] - previous.pick[ch]);
                    loop.body[ch] = previous.body[ch] + t * (loop.body[ch] - previous.body[ch]);
                }
            }
            for (int ch = 0; ch < 2; ++ch)
            {
                input.pick[ch] += g * g * loop.pick[ch];
                input.body[ch] += g * g * loop.body[ch];
            }
            history[(size_t) write] = input;
            if (++write == (int) history.size()) write = 0;
            available = jmin (available + 1, (int) history.size());
            l[i] += amount * wet[0];
            r[i] += amount * wet[1];
        }
    }
private:
    EchoTaps taps() const
    {
        const auto sync = roundToInt (params.get (first + 4));
        const auto seconds = echoSeconds (sync, params.get (first), transport);
        const int period = roundToInt (sr * seconds);
        return { period, roundToInt (period * params.get (first + 1) * 0.005) };
    }
    Stems split (Stereo in) noexcept
    {
        const auto delayed = ahead[(size_t) aheadAt];
        ahead[(size_t) aheadAt] = in;
        if (++aheadAt == (int) ahead.size()) aheadAt = 0;
        for (int ch = 0; ch < 2; ++ch) energy[ch] += in[ch] * in[ch];
        const auto mask = age < (int) window.size() ? window[(size_t) age] : 0.0f;
        age = jmin (age + 1, rearm);
        if (++frame == hop)
        {
            const float level = std::sqrt (jmax (energy[0], energy[1]) / float (hop));
            energy = {};
            frame = 0;
            fast += 0.45f * (level - fast);
            slow += 0.025f * (level - slow);
            if (fast < slow * 1.15f + 0.0004f) armed = true;
            if (armed && age >= rearm && fast > slow * 1.5f + 0.001f)
            {
                armed = false;
                age = 0;
            }
        }
        Stems s;
        for (int ch = 0; ch < 2; ++ch)
        {
            s.pick[ch] = delayed[ch] * mask;
            s.body[ch] = delayed[ch] - s.pick[ch];
        }
        return s;
    }
    const Stems& read (int delay) const noexcept
    {
        if (delay > available) return zero;
        auto index = write - delay;
        if (index < 0) index += (int) history.size();
        return history[(size_t) index];
    }
    Stereo echo (EchoTaps t, float g) const noexcept
    {
        const int firstTap = t.period - (int) ahead.size(), secondTap = firstTap + t.period;
        const auto& p1 = read (firstTap).pick;
        const auto& b1 = read (firstTap + t.offset).body;
        const auto& b2 = read (secondTap).body;
        const auto& p2 = read (secondTap + t.offset).pick;
        Stereo wet;
        for (int ch = 0; ch < 2; ++ch) wet[ch] = p1[ch] + b1[ch] + g * (p2[ch] + b2[ch]);
        return wet;
    }
    const int first;
    double sr = 48000;
    std::vector<Stems> history;
    const Stems zero {};
    std::vector<Stereo> ahead;
    std::vector<float> window;
    Stereo energy {};
    EchoTaps current, old;
    Ramp mix, repeats;
    float fast = 0, slow = 0;
    int write = 0, available = 0, aheadAt = 0, age = 0, frame = 0, hop = 1, rearm = 1, fade = 0, fadeLength = 1;
    bool armed = true;
};

// The balance control reaches equal dry and effect near three o'clock, then
// removes the direct path. This also permits a fully wet parallel return.
float pedalMix (float dry, float wet, float knob) noexcept
{
    constexpr float equal = 0.8f;
    return dry * jmin (1.0f, (1.0f - knob) / (1.0f - equal)) + wet * jmin (1.0f, knob / equal);
}

class SaiAmbient final : public BuiltInEffect
{
public:
    explicit SaiAmbient (const BlockParameters& p) : BuiltInEffect (p), first (p.indexOf ("saiGap")) {}

    void prepare (double sr, int block) override
    {
        rate = sr;
        pre.setMaximumDelayInSamples (int (std::ceil (sr * 1.6)) + 2);
        pre.prepare ({ sr, (uint32) block, 2 });
        constexpr std::array<float, 3> scatterMs { 11.3f, 19.7f, 32.9f };
        for (size_t j = 0; j < scatter.size(); ++j)
        {
            scatterTimes[j] = { float (sr * 0.001 * scatterMs[j]), float (sr * 0.00108 * scatterMs[j]) };
            scatter[j].setMaximumDelayInSamples (int (std::ceil (scatterTimes[j][1])) + 1);
            scatter[j].prepare ({sr, (uint32) block, 2});
        }
        tank.prepare (sr);
        gap.reset (sr, 0.035);
        mix.reset (sr, 0.015);
        cloud.reset (sr, 0.04);
        hall.reset (sr, 0.04);
        level.reset (sr, 0.04);
    }

    void reset() override
    {
        pre.reset();
        for (auto& line : scatter) line.reset();
        tank.reset();
        const int voice = roundToInt (params.get (first + 4));
        cloud.setCurrentAndTargetValue (voice == 1 ? 1.0f : 0.0f);
        hall.setCurrentAndTargetValue (voice == 4 ? 1.0f : 0.0f);
        level.setCurrentAndTargetValue (wetLevel (voice));
        gap.setCurrentAndTargetValue (float (rate * 0.001) * params.get (first));
        mix.setCurrentAndTargetValue (0.01f * params.get (first + 3));
    }

    void process (AudioBuffer<float>& b, int n) noexcept override
    {
        const int voice = roundToInt (params.get (first + 4));
        const auto mode = voice == 4 ? ReverbMode::classic : (ReverbMode) jlimit (1, 3, voice);
        const float response = 0.01f * params.get (first + 1);
        const float maxTail = mode == ReverbMode::cloud ? 48.0f : 24.0f;
        const float seconds = params.get (first + 2);
        // The diffuse Cloud and Bloom fields ring beyond the nominal decay.
        const float tankSeconds = mode == ReverbMode::cloud ? 1.48f * seconds
                                : mode == ReverbMode::bloom ? 1.40f * seconds
                                : mode == ReverbMode::shimmer ? 0.9f * seconds
                                                             : 1.45f * seconds * float (std::pow (rate / 48000.0, 0.17));
        const float decay = std::log (tankSeconds / 0.65f) / std::log (maxTail / 0.65f);
        tank.configure (mode, decay, 1.0f - params.get (first + 5) * 0.01f, params.get (first + 6) * 0.01f,
                        25.0f + (maxReverbBloomMs - 25.0f) * response, response, response, 0.32f);
        gap.setTargetValue (float (rate * 0.001) * params.get (first));
        mix.setTargetValue (0.01f * params.get (first + 3));
        cloud.setTargetValue (mode == ReverbMode::cloud ? 1.0f : 0.0f);
        hall.setTargetValue (voice == 4 ? 1.0f : 0.0f);
        level.setTargetValue (wetLevel (voice));
        auto* l = b.getWritePointer (0);
        auto* r = b.getWritePointer (1);
        for (int i = 0; i < n; ++i)
        {
            const auto lag = gap.getNextValue();
            pre.pushSample (0, l[i]);
            pre.pushSample (1, r[i]);
            Stereo reflections {};
            const auto hallAmount = hall.getNextValue();
            if (hallAmount > 0)
                for (int ch = 0; ch < 2; ++ch)
                {
                    const float scale = float (rate * 0.001) * (0.5f + 0.5f * response);
                    reflections[ch] = 0.20f * pre.popSample (ch, lag + scale * (ch == 0 ? 13 : 19), false)
                                    + 0.15f * pre.popSample (1 - ch, lag + scale * (ch == 0 ? 37 : 43), false)
                                    - 0.10f * pre.popSample (ch, lag + scale * (ch == 0 ? 67 : 79), false);
                }
            auto left = pre.popSample (0, lag), right = pre.popSample (1, lag);
            const Stereo early { left, right };
            const auto density = cloud.getNextValue();
            Stereo spread = early;
            for (size_t j = 0; j < scatter.size(); ++j)
                for (int ch = 0; ch < 2; ++ch)
                {
                    const float delayed = scatter[j].popSample (ch, scatterTimes[j][ch]);
                    const float stored = spread[ch] + 0.59f * delayed;
                    scatter[j].pushSample (ch, stored);
                    spread[ch] = delayed - 0.59f * stored;
                }
            left += density * (spread[0] - left);
            right += density * (spread[1] - right);
            tank.process (left, right);
            const auto amount = mix.getNextValue(), gain = level.getNextValue();
            l[i] = pedalMix (l[i], gain * left + density * 0.02f * early[0] + hallAmount * reflections[0], amount);
            r[i] = pedalMix (r[i], gain * right + density * 0.02f * early[1] + hallAmount * reflections[1], amount);
        }
    }
private:
    static float wetLevel (int voice) noexcept { return voice == 3 ? 0.43f : voice == 2 ? 0.70f : 0.81f; }
    const int first;
    double rate = 48000;
    dsp::DelayLine<float> pre;
    std::array<dsp::DelayLine<float>, 3> scatter;
    std::array<Stereo, 3> scatterTimes {};
    AmbientReverb tank;
    Ramp gap, mix, cloud, hall, level;
};

class GyeolDelay final : public BuiltInEffect
{
public:
    explicit GyeolDelay (const BlockParameters& p) : BuiltInEffect (p), first (p.indexOf ("gyeolTime")) {}
    void prepare (double sr, int block) override
    {
        rate = sr;
        delay.setMaximumDelayInSamples (int (std::ceil (sr * 1.5 * maxDelaySeconds)) + 2);
        delay.prepare ({ sr, (uint32) block, 2 });
        secondDelay.setMaximumDelayInSamples (int (std::ceil (sr * maxDelaySeconds)) + 2);
        secondDelay.prepare ({ sr, (uint32) block, 2 });
        feedback.reset (sr, 0.02);
        crossfeed.reset (sr, 0.02);
        dual.reset (sr, 0.02);
        series.reset (sr, 0.02);
        reverse.reset (sr, 0.025);
        duck.reset (sr, 0.025);
        cutRate.reset (sr, 0.025);
        cutAmount.reset (sr, 0.025);
        duckAttack = float (-std::expm1 (-1.0 / (sr * 0.005)));
        mix.reset (sr, 0.015);
        tapBlend.reset (sr, 0.02);
        tape.reset (sr, 0.025);
        bucket.reset (sr, 0.025);
        tone.reset (sr, 0.025);
        bassCut = float (-std::expm1 (-tau * 85 / sr));
    }
    void reset() override
    {
        delay.reset();
        secondDelay.reset();
        high = low = secondLow = wetBass = {};
        bucketInput = bucketFiltered = bucketHeld = bucketPrevious = {};
        clockPhase = 0;
        reversePhase = duckEnvelope = 0;
        phase = 0;
        current = previous = taps();
        tapBlend.setCurrentAndTargetValue (1);
        update (true);
    }
    void process (AudioBuffer<float>& b, int n) noexcept override
    {
        update (false);
        const auto wanted = taps();
        const float weave = params.get (first + 1) * 0.01f;
        // A fixed 4096-stage bucket brigade slows its clock when delay time increases.
        const double clockStep = jmin (1.0, 4096.0 / wanted[0]);
        const float antiAlias = float (-std::expm1 (-tau * 0.38 * clockStep));
        const float release = float (-std::expm1 (-1.0 / (rate * (0.08 + 0.7 * weave))));
        const double grainFraction = 0.15 + 0.35 * weave;
        for (int i = 0; i < n; ++i)
        {
            if (! tapBlend.isSmoothing() && current != wanted)
            {
                previous = current;
                current = wanted;
                tapBlend.setCurrentAndTargetValue (0);
                tapBlend.setTargetValue (1);
            }
            const auto t = tapBlend.getNextValue(), g = feedback.getNextValue(), amount = mix.getNextValue();
            const auto magnetic = tape.getNextValue(), analogue = bucket.getNextValue(), lp = tone.getNextValue();
            clockPhase += clockStep;
            const bool clockEdge = clockPhase >= 1.0;
            if (clockEdge) clockPhase -= 1.0;
            const auto second = dual.getNextValue(), cascade = series.getNextValue();
            const auto reverseMix = reverse.getNextValue(), duckMix = duck.getNextValue();
            const float cut = cutRate.getNextValue(), removeBass = cutAmount.getNextValue();
            const auto inputPeak = jmax (std::abs (b.getSample (0, i)), std::abs (b.getSample (1, i)));
            duckEnvelope += (inputPeak > duckEnvelope ? duckAttack : release) * (inputPeak - duckEnvelope);
            const float duckGain = 1.0f / (1.0f + (8.0f + 56.0f * weave) * duckEnvelope);
            const float reverseWindow = reverseMix > 0 ? float (0.5 - 0.5 * std::cos (tau * reversePhase)) : 0;
            const auto wow = magnetic > 0 ? magnetic * weave * rate * 0.0007
                             * (std::sin (phase) + 0.16 * std::sin (phase * 13)) : 0.0;
            phase += tau * 0.63 / rate;
            if (phase >= tau) phase -= tau;
            Stereo repeats {}, input {};
            for (int ch = 0; ch < 2; ++ch)
            {
                const auto read = [&] (dsp::DelayLine<float>& line, size_t head, float motion) {
                    const float old = t < 1 ? line.popSample (ch, jmax (1.0f, previous[head] + motion), false) : 0.0f;
                    return old + t * (line.popSample (ch, jmax (1.0f, current[head] + motion)) - old);
                };
                float backward = 0;
                if (reverseMix > 0)
                {
                    // Read both grains backwards at the original pitch. Their Hann windows sum to one.
                    const double adjacent = reversePhase < 0.5 ? reversePhase + 0.5 : reversePhase - 0.5;
                    const auto period = previous[0] + t * (current[0] - previous[0]);
                    const float a = delay.popSample (ch, float (period * (1.0 + grainFraction * (2.0 * reversePhase - 1.0))), false);
                    const float bHead = delay.popSample (ch, float (period * (1.0 + grainFraction * (2.0 * adjacent - 1.0))), false);
                    backward = bHead + reverseWindow * (a - bHead);
                }
                float tap = read (delay, 0, float (wow));
                tap += reverseMix * (backward - tap);
                if (analogue > 0)
                    tap += analogue * (tap * (std::abs (tap) + 0.02f) - tap);
                low[ch] += lp * (tap - low[ch]);
                high[ch] += bassCut * (low[ch] - high[ch]);
                auto wet = low[ch] - magnetic * 0.85f * high[ch];
                const float colour = magnetic + analogue;
                if (colour > 0)
                {
                    const float drive = 1.0f + (magnetic + 1.7f * analogue) * weave;
                    wet += colour * (std::tanh (drive * wet) / drive - wet);
                }
                const float dry = b.getSample (ch, i);
                repeats[ch] = wet;
                input[ch] = dry;
                const float head2 = read (secondDelay, 1, 0);
                secondLow[ch] += lp * (head2 - secondLow[ch]);
                secondDelay.pushSample (ch, second * (dry + cascade * (wet - dry) + g * secondLow[ch]));
                wet += second * (ch == 1 ? 1.0f : cascade) * (secondLow[ch] - wet);
                wet *= 1.0f + duckMix * (duckGain - 1.0f);
                wetBass[ch] += cut * (wet - wetBass[ch]);
                wet -= removeBass * wetBass[ch];
                b.setSample (ch, i, pedalMix (dry, 0.82f * wet, amount));
            }
            const auto width = crossfeed.getNextValue();
            for (int ch = 0; ch < 2; ++ch)
            {
                float record = input[ch] + g * (repeats[ch] + width * (repeats[1 - ch] - repeats[ch]));
                if (analogue > 0)
                {
                    bucketInput[ch] += antiAlias * (record - bucketInput[ch]);
                    bucketFiltered[ch] += antiAlias * (bucketInput[ch] - bucketFiltered[ch]);
                    if (clockEdge)
                    {
                        bucketPrevious[ch] = bucketHeld[ch];
                        bucketHeld[ch] = std::copysign (std::sqrt (std::abs (bucketFiltered[ch]) + 0.0001f) - 0.01f, bucketFiltered[ch]);
                    }
                    // Reconstruct the clocked signal before expansion so each
                    // repeat doesn't introduce another staircase into a guitar note.
                    const float reconstructed = bucketPrevious[ch] + float (clockPhase) * (bucketHeld[ch] - bucketPrevious[ch]);
                    record += analogue * (reconstructed - record);
                }
                delay.pushSample (ch, record);
            }
            reversePhase += 1.0 / (grainFraction * (previous[0] + t * (current[0] - previous[0])));
            if (reversePhase >= 1.0) reversePhase -= 1.0;
        }
    }
private:
    Stereo taps() const noexcept
    {
        const float samples = float (rate * echoSeconds (roundToInt (params.get (first + 4)), params.get (first), transport));
        // The second loop can follow the first or run beside it on the right channel.
        const float ratio = roundToInt (params.get (first + 5)) == 2 ? 1.0f - params.get (first + 1) * 0.005f : 1.0f;
        return { samples, samples * ratio };
    }
    void update (bool snap)
    {
        const int voice = roundToInt (params.get (first + 5));
        const auto set = [snap] (Ramp& ramp, float v) {
            if (snap) ramp.setCurrentAndTargetValue (v); else ramp.setTargetValue (v);
        };
        const float brightness = params.get (first + 6) * 0.01f;
        const float top = voice == 4 ? 3400.0f : voice == 3 ? 6700.0f : 18000.0f;
        const auto hz = 700.0f * std::pow (top / 700.0f, brightness);
        set (tone, voice <= 2 && brightness == 1 ? 1.0f : float (-std::expm1 (-tau * hz / rate)));
        set (tape, voice == 3 ? 1.0f : 0.0f);
        set (bucket, voice == 4 ? 1.0f : 0.0f);
        const float f = params.get (first + 2) * 0.01f;
        const float cleanFeedback = f * (0.5f + f * (0.25f + 0.13f * f * f)) + 0.12f * std::pow (f, 24.0f);
        set (feedback, voice == 1 ? cleanFeedback : voice == 2 ? 0.8f * cleanFeedback + 0.2f * f
                                                                 : 0.5f * (f + cleanFeedback));
        set (crossfeed, voice == 1 ? 0.005f * params.get (first + 1) : 0.0f);
        set (dual, voice == 2 ? 1.0f : 0.0f);
        set (series, params.get (first + 7) < 0.5f ? 1.0f : 0.0f);
        set (reverse, voice == 5 ? 1.0f : 0.0f);
        set (duck, voice == 6 ? 1.0f : 0.0f);
        const float cut = params.get (first + 8);
        set (cutRate, float (-std::expm1 (-tau * jmax (10.0f, cut) / rate)));
        set (cutAmount, jmin (1.0f, cut * 0.1f));
        set (mix, params.get (first + 3) * 0.01f);
    }
    const int first;
    double rate = 48000, phase = 0, clockPhase = 0, reversePhase = 0;
    float bassCut = 0, duckAttack = 0, duckEnvelope = 0;
    dsp::DelayLine<float> delay, secondDelay;
    Ramp mix, feedback, tone, tape, bucket, tapBlend, crossfeed, dual, series, reverse, duck, cutRate, cutAmount;
    Stereo current {}, previous {}, low {}, high {}, secondLow {}, wetBass {};
    Stereo bucketInput {}, bucketFiltered {}, bucketHeld {}, bucketPrevious {};
};

class Narae final : public BuiltInEffect
{
public:
    explicit Narae (const BlockParameters& p) : BuiltInEffect (p), first (p.indexOf ("naraeRate")) {}
    void prepare (double rate, int block) override
    {
        sr = rate;
        lowCoeff = (float) -std::expm1 (-tau * 280 / sr);
        upperCoeff = (float) -std::expm1 (-tau * 1600 / sr);
        hornInertia = float (-std::expm1 (-1.0 / (rate * 0.22)));
        drumInertia = float (-std::expm1 (-1.0 / (rate * 0.65)));
        history.resize ((size_t) std::ceil (rate * 0.017) + 2);
        flangeDelay.setMaximumDelayInSamples ((int) std::ceil (rate * 0.005) + 2);
        flangeDelay.prepare ({rate, (uint32) block, 2});
        for (auto& ramp : controls) ramp.reset (rate, 0.015);
        for (auto& ramp : modes) ramp.reset (rate, 0.015);
    }
    void reset() override
    {
        low = upper = flangeBass = {};
        phaserState = {};
        phaserReturn = {};
        flangeDelay.reset();
        flangeFeedback = {};
        std::fill (history.begin(), history.end(), Bands {});
        write = 0;
        phase = 0;
        update (true);
        hornPhase = drumPhase = 0;
        hornHz = controls[0].getCurrentValue();
        drumHz = 0.73f * hornHz;
    }
    void process (AudioBuffer<float>& b, int n) noexcept override
    {
        update (false);
        for (int i = 0; i < n; ++i)
        {
            const float hz = controls[0].getNextValue(), depth = controls[1].getNextValue();
            const float travel = controls[2].getNextValue(), mix = controls[3].getNextValue();
            const float trem = modes[0].getNextValue(), chorus = modes[1].getNextValue(), vibrato = modes[2].getNextValue();
            const float harmonic = modes[3].getNextValue(), phaser = modes[4].getNextValue(), flange = modes[5].getNextValue();
            const float rotary = modes[6].getNextValue();
            hornHz += hornInertia * (hz - hornHz);
            drumHz += drumInertia * (0.73f * hz - drumHz);
            const double sweep = depth * std::min (0.0045, pitchSlope / (tau * hz));
            for (int ch = 0; ch < 2; ++ch)
            {
                const float x = b.getSample (ch, i);
                low[ch] += lowCoeff * (x - low[ch]);
                upper[ch] += upperCoeff * (x - upper[ch]);
                auto& bands = history[(size_t) write][ch];
                bands = { low[ch], upper[ch] - low[ch], x - upper[ch] };
                float delta = 0;
                const auto wave = float (std::cos (phase + (ch == 0 ? 0.0 : tau * 0.25 * travel)));
                if (trem > 0)
                    delta -= trem * x * depth * 0.5f * (1.0f - wave);
                if (chorus > 0 || vibrato > 0)
                {
                    // All partials of a note share the same moving delay head.
                    // Splitting their motion creates a shifting comb inside chords.
                    const auto fullBand = [&] (double lag) {
                        return read (ch, 0, lag) + read (ch, 1, lag) + read (ch, 2, lag);
                    };
                    if (chorus > 0) delta += 0.5f * chorus * (fullBand (sr * (depth * 0.012 + 0.48 * sweep * wave)) - x);
                    if (vibrato > 0) delta += vibrato * (fullBand (sr * (depth * 0.006 + sweep * wave)) - x);
                }
                if (harmonic > 0)
                {
                    // Complementary bands sum back to the dry sample at the
                    // centre of the sweep, including at the crossover frequency.
                    delta += harmonic * depth * 0.78f * wave * (2.0f * low[ch] - x);
                }
                if (phaser > 0)
                {
                    const auto hzCentre = 800.0 * std::exp2 (1.65 * depth * wave);
                    const auto k = float (std::tan (MathConstants<double>::pi * jmin (hzCentre / sr, 0.45)));
                    const auto a = (k - 1.0f) / (k + 1.0f);
                    auto shifted = x + (0.22f + 0.28f * travel) * phaserReturn[ch];
                    for (auto& z : phaserState[ch])
                    {
                        const auto y = a * shifted + z;
                        z = shifted - a * y;
                        shifted = y;
                    }
                    phaserReturn[ch] = shifted;
                    delta += phaser * depth * (0.68f * shifted - 0.32f * x);
                }
                else
                {
                    phaserState[ch].fill (0);
                    phaserReturn[ch] = 0;
                }
                if (flange > 0)
                {
                    const auto lag = sr * (0.0025 + 0.0022 * depth * wave);
                    const float delayed = flangeDelay.popSample (ch, float (lag));
                    flangeFeedback[ch] += 0.6f * (delayed - flangeFeedback[ch]);
                    flangeDelay.pushSample (ch, x + 0.55f * travel * flangeFeedback[ch]);
                    const float comb = delayed - x;
                    flangeBass[ch] += lowCoeff * (comb - flangeBass[ch]);
                    delta += flange * depth * 0.5f * (comb - 0.88f * flangeBass[ch]);
                }
                else
                {
                    flangeDelay.popSample (ch, 1.0f);
                    flangeDelay.pushSample (ch, x);
                    flangeFeedback[ch] = 0;
                    flangeBass[ch] = 0;
                }
                if (rotary > 0)
                {
                    const double mic = (ch == 0 ? -1 : 1) * travel * tau * 0.22;
                    const auto drum = std::sin (drumPhase - mic), horn = std::sin (hornPhase + mic);
                    const auto drumLag = sr * (0.0022 + 0.0013 * drum);
                    const auto hornLag = sr * (0.0016 + 0.0011 * horn);
                    const float lows = read (ch, 0, drumLag) + 0.45f * read (ch, 1, drumLag);
                    const float highs = read (ch, 2, hornLag) + 0.55f * read (ch, 1, hornLag);
                    const auto rotor = float (lows * (0.85 + 0.15 * std::cos (drumPhase - mic))
                                            + highs * (0.70 + 0.30 * std::cos (hornPhase + mic)));
                    delta += rotary * depth * (rotor - x);
                }
                b.setSample (ch, i, x + mix * delta);
            }
            phase += tau * hz / sr;
            if (phase >= tau) phase -= tau;
            hornPhase += tau * hornHz / sr;
            drumPhase += tau * drumHz / sr;
            if (hornPhase >= tau) hornPhase -= tau;
            if (drumPhase >= tau) drumPhase -= tau;
            if (++write == (int) history.size()) write = 0;
        }
    }
private:
    using Bands = std::array<std::array<float, 3>, 2>;
    void update (bool snap)
    {
        const auto set = [snap] (Ramp& r, float v)
        {
            if (snap) r.setCurrentAndTargetValue (v);
            else r.setTargetValue (v);
        };
        set (controls[0], params.get (first + 5) >= 0.5f
            ? (transport ? transport->getBpm() : 120.0f) / 60.0f : params.get (first));
        for (int i = 1; i < 4; ++i) set (controls[i], params.get (first + i) * 0.01f);
        const int mode = roundToInt (params.get (first + 4));
        for (size_t i = 0; i < modes.size(); ++i) set (modes[i], (int) i == mode ? 1.0f : 0.0f);
    }
    float read (int ch, int band, double delay) const noexcept
    {
        const int whole = (int) delay;
        auto index = write - whole;
        if (index < 0) index += (int) history.size();
        const auto previous = index == 0 ? (int) history.size() - 1 : index - 1;
        const float a = history[(size_t) index][ch][band];
        return a + (float) (delay - whole) * (history[(size_t) previous][ch][band] - a);
    }
    const int first;
    const double pitchSlope = std::exp2 (36.0 / 1200.0) - 1;
    double sr = 48000, phase = 0, hornPhase = 0, drumPhase = 0;
    float hornHz = 0, drumHz = 0, hornInertia = 0, drumInertia = 0;
    Stereo low {}, upper {}, flangeBass {};
    float lowCoeff = 0, upperCoeff = 0;
    std::array<Ramp, 4> controls;
    std::array<Ramp, 7> modes;
    std::array<std::array<float, 4>, 2> phaserState {};
    dsp::DelayLine<float> flangeDelay;
    Stereo flangeFeedback {}, phaserReturn {};
    std::vector<Bands> history;
    int write = 0;
};

// Both models are prepared off the audio thread. Only a changeover runs them together.
class SpatialSlot final : public BuiltInEffect
{
public:
    SpatialSlot (const BlockParameters& p, const char* key, std::unique_ptr<BuiltInEffect> a, std::unique_ptr<BuiltInEffect> b)
        : BuiltInEffect (p), selector (p.indexOf (key)), models { std::move (a), std::move (b) } {}
    void prepare (double sr, int blockSize) override
    {
        scratch.setSize (2, blockSize);
        blend.reset (sr, 0.012);
        for (auto& model : models)
        {
            model->setTransport (transport);
            model->prepare (sr, blockSize);
        }
        reset();
    }
    void reset() override
    {
        for (auto& model : models) model->reset();
        blend.setCurrentAndTargetValue (params.get (selector) >= 0.5f ? 1.0f : 0.0f);
    }
    void presetRestored() noexcept override
    {
        for (auto& model : models) model->presetRestored();
    }
    void process (AudioBuffer<float>& b, int n) noexcept override
    {
        const auto selected = params.get (selector) >= 0.5f ? 1 : 0;
        for (auto& model : models) model->setTransport (transport);
        if (blend.getTargetValue() != float (selected) && ! blend.isSmoothing())
            models[selected]->reset();
        blend.setTargetValue ((float) selected);
        if (! blend.isSmoothing())
        {
            models[selected]->process (b, n);
            return;
        }
        for (int ch = 0; ch < 2; ++ch) scratch.copyFrom (ch, 0, b, ch, 0, n);
        models[0]->process (b, n);
        models[1]->process (scratch, n);
        for (int i = 0; i < n; ++i)
        {
            const auto t = blend.getNextValue();
            for (int ch = 0; ch < 2; ++ch)
            {
                const float a = b.getSample (ch, i);
                b.setSample (ch, i, a + t * (scratch.getSample (ch, i) - a));
            }
        }
    }
private:
    const int selector;
    std::array<std::unique_ptr<BuiltInEffect>, 2> models;
    AudioBuffer<float> scratch;
    Ramp blend;
};
}

std::unique_ptr<BuiltInEffect> withSpatialPedal (BlockId id, const BlockParameters& params, std::unique_ptr<BuiltInEffect> legacy)
{
    std::unique_ptr<BuiltInEffect> modern;
    switch (id)
    {
        case BlockId::reverb:
            modern = std::make_unique<SpatialSlot> (params, "saiVoice", std::make_unique<Sai> (params), std::make_unique<SaiAmbient> (params));
            break;
        case BlockId::delay:
            modern = std::make_unique<SpatialSlot> (params, "gyeolVoice", std::make_unique<Gyeol> (params), std::make_unique<GyeolDelay> (params));
            break;
        case BlockId::modulation: modern = std::make_unique<Narae> (params); break;
        default:                  return legacy;
    }
    // The older slot effect is no longer played (see usesSpatialPedal); only neoul's own pedal remains.
    legacy.reset();
    return modern;
}
}
