#pragma once

#include "BlockParameters.h"
#include "Transport.h"

#include <juce_dsp/juce_dsp.h>

namespace eg
{

// Longest sync value is a half note. Include the delay's maximum wow excursion.
constexpr float delayWowSeconds = 0.0025f;
constexpr double maxDelaySeconds = 2.0 * 60.0 / Transport::minBpm + delayWowSeconds;

/** The stomp blocks of the rig. Their *processing order* is free (see AudioEngine chain order);
    this enum is only an identity. Never reorder or renumber: indices are used as ids. */
enum class BlockId
{
    gate,
    compressor,
    str,
    kst,
    dbd,
    cpd,
    klt,
    modulation,
    delay,
    reverb,
    jry,       // appended: block indices are stable
    kot,
    oct
};

constexpr int numBlocks = 13;

struct BlockInfo
{
    BlockId id;
    juce::String key;        // id used in saved presets (renamed once, in 1.0.2) - do not rename again
    juce::String name;
    bool trailsByDefault;    // delay/reverb: keep echoes ringing when switched off
    juce::String modelOf;    // the character the model line shows ("" = generic effect)
};

const BlockInfo& getBlockInfo (BlockId);
inline BlockId blockIdFromIndex (int index) noexcept { return (BlockId) index; }

std::vector<ParameterSpec> createParameterSpecs (BlockId);

/** A built-in effect. Processes a stereo buffer in place and always returns the *complete*
    signal. Delay and reverb keep the dry signal at unity and add the wet signal on top, which
    is what lets ChainBlock implement spill-over ("trails") by fading only their input.
    Every effect handles true stereo, because blocks can be placed anywhere in the chain.

    prepare/reset: message thread (or audio-device start). process: audio thread, no allocation.
*/
class BuiltInEffect
{
public:
    explicit BuiltInEffect (const BlockParameters& p) : params (p) {}
    virtual ~BuiltInEffect() = default;

    virtual void prepare (double sampleRate, int maximumBlockSize) = 0;
    virtual void reset() = 0;
    virtual void process (juce::AudioBuffer<float>& stereo, int numSamples) noexcept = 0;

    /** Called after a complete preset, including scene overrides, has been restored. */
    virtual void presetRestored() noexcept {}

    /** Tempo source for tempo-synced effects (set once by the engine). */
    void setTransport (const Transport* t) noexcept { transport = t; }

protected:
    const BlockParameters& params;
    const Transport* transport = nullptr;
};

std::unique_ptr<BuiltInEffect> createBuiltInEffect (BlockId, const BlockParameters&);

/** Maps 0..100 % onto an exponential frequency range. */
inline float percentToFrequency (float percent, float lowHz, float highHz) noexcept
{
    return lowHz * std::pow (highHz / lowHz, juce::jlimit (0.0f, 100.0f, percent) / 100.0f);
}

} // namespace eg
