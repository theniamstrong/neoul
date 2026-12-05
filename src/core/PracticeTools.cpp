#include "PracticeTools.h"

namespace eg
{

using namespace juce;

//==============================================================================
void Metronome::prepare (double newSampleRate)
{
    sampleRate = newSampleRate;
    clickLength = (int) (0.03 * sampleRate);   // 30 ms tick
    samplesToNextBeat = 0.0;
    beatIndex = 0;
    clickPosition = -1;
}

void Metronome::process (float* left, float* right, int numSamples, double bpm) noexcept
{
    const auto on = enabled.load();

    if (! on)
    {
        // Restart on beat 1 the next time it is switched on.
        wasEnabled = false;
        clickPosition = -1;
        return;
    }

    if (! wasEnabled)
    {
        wasEnabled = true;
        samplesToNextBeat = 0.0;
        beatIndex = 0;
    }

    const auto gain = Decibels::decibelsToGain (levelDb.load());
    const auto beatLength = sampleRate * 60.0 / jlimit ((double) Transport::minBpm, (double) Transport::maxBpm, bpm);
    const auto bar = beatsPerBar.load();

    for (int i = 0; i < numSamples; ++i)
    {
        if (samplesToNextBeat <= 0.0)
        {
            const auto accent = beatIndex % bar == 0;
            currentBeat.store (beatIndex % bar, std::memory_order_relaxed);
            clickFrequency = accent ? 1600.0f : 1000.0f;
            clickGain = gain * (accent ? 1.0f : 0.6f);
            clickPosition = 0;
            beatIndex = (beatIndex + 1) % bar;
            samplesToNextBeat += beatLength;
        }

        if (clickPosition >= 0 && clickPosition < clickLength)
        {
            const auto t = (float) clickPosition / (float) sampleRate;
            const auto s = std::sin (MathConstants<float>::twoPi * clickFrequency * t) * std::exp (-t / 0.006f) * clickGain;
            left[i] += s;
            right[i] += s;
            ++clickPosition;
        }

        samplesToNextBeat -= 1.0;
    }
}

//==============================================================================
String Looper::describe (State s)
{
    switch (s)
    {
        case State::empty:       return String::fromUTF8 ("비어 있음");
        case State::recording:   return String::fromUTF8 ("녹음 중");
        case State::playing:     return String::fromUTF8 ("재생 중");
        case State::overdubbing: return String::fromUTF8 ("오버더빙 중");
        case State::stopped:     return String::fromUTF8 ("정지");
    }

    return {};
}

void Looper::prepare (double sampleRate)
{
    const auto samples = (int) (maxSeconds * sampleRate);

    if (loop.getNumSamples() != samples)
    {
        loop.setSize (2, samples, false, true, false);
        state.store ((int) State::empty);
        length.store (0);
        position.store (0);
    }

    sampleRateForUi.store (sampleRate);
    fadeSamples = (int) (0.005 * sampleRate);
    playGain.reset (sampleRate, 0.005);
}

void Looper::finishRecording() noexcept
{
    const auto len = length.load();

    // Fade the loop edges so the wrap-around does not click.
    const auto fade = jmin (fadeSamples, len / 4);

    for (int ch = 0; ch < 2; ++ch)
    {
        auto* d = loop.getWritePointer (ch);

        for (int i = 0; i < fade; ++i)
        {
            const auto g = (float) i / (float) fade;
            d[i] *= g;
            d[len - 1 - i] *= g;
        }
    }

    position.store (0);
}

void Looper::handleCommands() noexcept
{
    const auto commands = pending.exchange (0);

    if (commands == 0)
        return;

    auto s = (State) state.load();

    if ((commands & clearBit) != 0)
    {
        s = State::empty;
        length.store (0);
        position.store (0);
    }

    if ((commands & stopBit) != 0)
    {
        if (s == State::recording)
        {
            finishRecording();
            s = length.load() > 0 ? State::stopped : State::empty;
        }
        else if (s == State::playing || s == State::overdubbing)
        {
            s = State::stopped;
        }
    }

    if ((commands & recordPlayBit) != 0)
    {
        switch (s)
        {
            case State::empty:       length.store (0); position.store (0); s = State::recording; break;
            case State::recording:   finishRecording(); s = length.load() > 0 ? State::playing : State::empty; break;
            case State::playing:     s = State::overdubbing; break;
            case State::overdubbing: s = State::playing; break;
            case State::stopped:     position.store (0); s = State::playing; break;
        }
    }

    state.store ((int) s);
}

void Looper::process (AudioBuffer<float>& io, int numSamples) noexcept
{
    handleCommands();

    auto s = (State) state.load();
    const auto audible = s == State::playing || s == State::overdubbing;
    playGain.setTargetValue (audible ? Decibels::decibelsToGain (levelDb.load()) : 0.0f);

    if (s == State::empty || (s == State::stopped && ! playGain.isSmoothing()))
        return;

    auto* l = io.getWritePointer (0);
    auto* r = io.getWritePointer (1);
    auto* loopL = loop.getWritePointer (0);
    auto* loopR = loop.getWritePointer (1);
    const auto capacity = loop.getNumSamples();
    auto len = length.load();
    auto pos = position.load();

    for (int i = 0; i < numSamples; ++i)
    {
        if (s == State::recording)
        {
            loopL[len] = l[i];
            loopR[len] = r[i];

            if (++len >= capacity)
            {
                length.store (len);
                finishRecording();
                pos = 0;
                s = State::playing;
            }

            continue;
        }

        if (len == 0)
            break;

        const auto g = playGain.getNextValue();
        const auto oldL = loopL[pos], oldR = loopR[pos];

        if (s == State::overdubbing)
        {
            loopL[pos] = oldL + l[i];
            loopR[pos] = oldR + r[i];
        }

        l[i] += oldL * g;
        r[i] += oldR * g;

        if (++pos >= len)
            pos = 0;
    }

    length.store (len);
    position.store (pos);
    state.store ((int) s);
}

//==============================================================================
PitchDetector::PitchDetector (double sr)
    : sampleRate (sr),
      decimated ((size_t) windowSize / 2),
      difference ((size_t) windowSize / 4)
{
}

float PitchDetector::detect (const float* x, int numSamples)
{
    // 2x decimation with a simple average (pitch content is far below the new Nyquist).
    const auto n = jmin (numSamples, windowSize) / 2;
    float peak = 0.0f;

    for (int i = 0; i < n; ++i)
    {
        decimated[(size_t) i] = 0.5f * (x[2 * i] + x[2 * i + 1]);
        peak = jmax (peak, std::abs (decimated[(size_t) i]));
    }

    if (peak < 0.002f)   // below about -54 dBFS: nothing to tune
        return 0.0f;

    const auto rate = sampleRate / 2.0;
    const auto minTau = (int) (rate / 1200.0);                       // up to ~1.2 kHz
    const auto maxTau = jmin ((int) (rate / 38.0), n / 2 - 1);       // down to ~38 Hz (drop tunings)
    const auto w = n - maxTau;

    // YIN: difference function, cumulative mean normalised.
    difference[0] = 1.0f;
    double runningSum = 0.0;

    for (int tau = 1; tau <= maxTau; ++tau)
    {
        double sum = 0.0;

        for (int i = 0; i < w; ++i)
        {
            const auto d = decimated[(size_t) i] - decimated[(size_t) (i + tau)];
            sum += (double) d * d;
        }

        runningSum += sum;
        difference[(size_t) tau] = runningSum > 0.0 ? (float) (sum * tau / runningSum) : 1.0f;
    }

    // First dip under the threshold, then walk to its local minimum.
    int best = -1;

    for (int tau = jmax (2, minTau); tau < maxTau; ++tau)
    {
        if (difference[(size_t) tau] < 0.15f)
        {
            while (tau + 1 < maxTau && difference[(size_t) (tau + 1)] < difference[(size_t) tau])
                ++tau;

            best = tau;
            break;
        }
    }

    if (best < 0)
        return 0.0f;

    // Parabolic interpolation for sub-sample accuracy.
    const auto a = difference[(size_t) (best - 1)], b = difference[(size_t) best], c = difference[(size_t) (best + 1)];
    const auto denominator = a + c - 2.0f * b;
    const auto shift = std::abs (denominator) > 1.0e-9f ? 0.5f * (a - c) / denominator : 0.0f;

    return (float) (rate / ((double) best + (double) shift));
}

PitchDetector::Note PitchDetector::noteFor (float frequency, float referenceA4)
{
    static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

    Note note;

    if (frequency <= 0.0f)
        return note;

    const auto midi = 69.0f + 12.0f * std::log2 (frequency / referenceA4);
    note.midi = (int) std::round (midi);
    note.cents = (midi - (float) note.midi) * 100.0f;
    note.name = String (names[(note.midi % 12 + 12) % 12]) + String (note.midi / 12 - 1);
    return note;
}

} // namespace eg
