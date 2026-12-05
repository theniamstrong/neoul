#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <array>
#include <cmath>

namespace eg::dspx
{

inline bool allFinite (const float* x, int numSamples) noexcept
{
    for (int i = 0; i < numSamples; ++i)
        if (! std::isfinite (x[i]))
            return false;

    return true;
}

/** Clears the first two channels if either holds a NaN or Inf. Returns true if it did. */
inline bool clearIfNotFinite (juce::AudioBuffer<float>& stereo, int numSamples) noexcept
{
    if (allFinite (stereo.getReadPointer (0), numSamples) && allFinite (stereo.getReadPointer (1), numSamples))
        return false;

    stereo.clear (0, 0, numSamples);
    stereo.clear (1, 0, numSamples);
    return true;
}

/** RBJ-cookbook biquad. Coefficients are computed in place (juce::dsp::IIR::Coefficients
    allocates, which is not allowed on the audio thread). */
struct Biquad
{
    float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
    float z1 = 0.0f, z2 = 0.0f;

    void reset() noexcept { z1 = z2 = 0.0f; }

    float process (float x) noexcept
    {
        const auto y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }

    void setPassThrough() noexcept { b0 = 1.0f; b1 = b2 = a1 = a2 = 0.0f; }

    void lowPass (double sr, double f, double q = 0.7071)  noexcept { pass (sr, f, q, false); }
    void highPass (double sr, double f, double q = 0.7071) noexcept { pass (sr, f, q, true); }

    void peak (double sr, double f, double gainDb, double q) noexcept
    {
        const auto A = std::pow (10.0, gainDb / 40.0);
        const auto w = juce::MathConstants<double>::twoPi * clampFrequency (sr, f) / sr;
        const auto alpha = std::sin (w) / (2.0 * q);
        const auto c = std::cos (w);
        set (1.0 + alpha * A, -2.0 * c, 1.0 - alpha * A, 1.0 + alpha / A, -2.0 * c, 1.0 - alpha / A);
    }

    void lowShelf (double sr, double f, double gainDb) noexcept  { shelf (sr, f, gainDb, false); }
    void highShelf (double sr, double f, double gainDb) noexcept { shelf (sr, f, gainDb, true); }

private:
    static double clampFrequency (double sr, double f) noexcept { return juce::jlimit (10.0, sr * 0.45, f); }

    void set (double nb0, double nb1, double nb2, double na0, double na1, double na2) noexcept
    {
        b0 = (float) (nb0 / na0); b1 = (float) (nb1 / na0); b2 = (float) (nb2 / na0);
        a1 = (float) (na1 / na0); a2 = (float) (na2 / na0);
    }

    void pass (double sr, double f, double q, bool high) noexcept
    {
        const auto w = juce::MathConstants<double>::twoPi * clampFrequency (sr, f) / sr;
        const auto c = std::cos (w);
        const auto alpha = std::sin (w) / (2.0 * q);

        if (high)
            set ((1.0 + c) / 2.0, -(1.0 + c), (1.0 + c) / 2.0, 1.0 + alpha, -2.0 * c, 1.0 - alpha);
        else
            set ((1.0 - c) / 2.0, 1.0 - c, (1.0 - c) / 2.0, 1.0 + alpha, -2.0 * c, 1.0 - alpha);
    }

    void shelf (double sr, double f, double gainDb, bool high) noexcept
    {
        const auto A = std::pow (10.0, gainDb / 40.0);
        const auto w = juce::MathConstants<double>::twoPi * clampFrequency (sr, f) / sr;
        const auto c = std::cos (w);
        const auto alpha = std::sin (w) / 2.0 * std::sqrt (2.0);   // S = 1
        const auto k = 2.0 * std::sqrt (A) * alpha;

        if (high)
            set (A * ((A + 1) + (A - 1) * c + k), -2 * A * ((A - 1) + (A + 1) * c), A * ((A + 1) + (A - 1) * c - k),
                 (A + 1) - (A - 1) * c + k, 2 * ((A - 1) - (A + 1) * c), (A + 1) - (A - 1) * c - k);
        else
            set (A * ((A + 1) - (A - 1) * c + k), 2 * A * ((A - 1) - (A + 1) * c), A * ((A + 1) - (A - 1) * c - k),
                 (A + 1) + (A - 1) * c + k, -2 * ((A - 1) + (A + 1) * c), (A + 1) + (A - 1) * c - k);
    }
};

/** Peak envelope follower with separate attack/release times. */
struct Envelope
{
    float attack = 0.0f, release = 0.0f, value = 0.0f;

    void setTimes (double sr, double attackMs, double releaseMs) noexcept
    {
        attack  = (float) std::exp (-1.0 / (sr * juce::jmax (0.001, attackMs) * 0.001));
        release = (float) std::exp (-1.0 / (sr * juce::jmax (0.001, releaseMs) * 0.001));
    }

    float process (float input) noexcept
    {
        const auto x = std::abs (input);
        value = x + (x > value ? attack : release) * (value - x);
        return value;
    }

    void reset() noexcept { value = 0.0f; }
};

inline float toDb (float gain) noexcept   { return 20.0f * std::log10 (juce::jmax (gain, 1.0e-6f)); }
inline float fromDb (float db) noexcept   { return std::pow (10.0f, db * 0.05f); }

/** Downward compressor gain (dB, <= 0) with a soft knee. */
inline float compressorGainDb (float levelDb, float thresholdDb, float ratio, float kneeDb = 6.0f) noexcept
{
    const auto over = levelDb - thresholdDb;

    if (over <= -kneeDb * 0.5f)
        return 0.0f;

    const auto slope = 1.0f / ratio - 1.0f;

    if (over >= kneeDb * 0.5f)
        return slope * over;

    const auto x = over + kneeDb * 0.5f;
    return slope * x * x / (2.0f * kneeDb);
}

/** Downward expander gain (dB, <= 0): below the threshold the level falls `ratio` times faster. */
inline float expanderGainDb (float levelDb, float thresholdDb, float ratio) noexcept
{
    return levelDb < thresholdDb ? (levelDb - thresholdDb) * (ratio - 1.0f) : 0.0f;
}

/** Asymmetric soft clipper (even harmonics), zero output for zero input. */
inline float asymClip (float x, float bias) noexcept
{
    return std::tanh (x + bias) - std::tanh (bias);
}

/** Rail-limited stage: linear well below `rail`, saturating softly towards it. */
inline float rail (float x, float r) noexcept
{
    return r * std::tanh (x / r);
}

/** Per-channel smoothed value pair (each channel advances independently). */
struct Smoothed2
{
    std::array<juce::SmoothedValue<float>, 2> v;

    void reset (double sr, double seconds, float value) noexcept
    {
        for (auto& s : v) { s.reset (sr, seconds); s.setCurrentAndTargetValue (value); }
    }

    void resetToTarget (double sr, double seconds) noexcept
    {
        for (auto& s : v) s.reset (sr, seconds);   // JUCE resets current to the existing target
    }

    void setTarget (float target) noexcept   { for (auto& s : v) s.setTargetValue (target); }
    void syncRightToLeft() noexcept          { v[1] = v[0]; }
    float next (int channel) noexcept         { return v[(size_t) channel].getNextValue(); }
};

} // namespace eg::dspx
