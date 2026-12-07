#include "ChainBlock.h"
#include "AmbientReverb.h"
#include "DspHelpers.h"
#include "NeoulSpatial.h"

namespace eg
{

using namespace juce;

ChainBlock::ChainBlock (BlockId blockId)
    : id (blockId),
      parameters (createParameterSpecs (blockId)),
      builtIn (createBuiltInEffect (blockId, parameters))
{
    trails.store (getInfo().trailsByDefault);
}

void ChainBlock::prepare (double sampleRate, int maximumBlockSize)
{
    maximumBlockSize = jmax (1, maximumBlockSize);

    dry.setSize (3, maximumBlockSize, false, true, true);   // channel 2 holds the per-sample ramp
    mix.reset (sampleRate, rampSeconds);
    mix.setCurrentAndTargetValue (enabled.load() ? 1.0f : 0.0f);

    builtIn->prepare (sampleRate, maximumBlockSize);
    builtIn->reset();
    builtInIsReset = true;
    silentTailSamples = 0;
    // A quiet interval can span a delay repeat or the reverb's pre-delay and bloom ramp.
    const auto silentSeconds = id == BlockId::delay ? 1.5 * 120.0 / Transport::minBpm
                             : id == BlockId::reverb ? 1.5 + 0.001 * maxReverbBloomMs + 0.4
                                                     : 1.0;
    tailTimeoutSamples = (int) std::ceil (silentSeconds * sampleRate) + maximumBlockSize;

    for (auto& slot : pluginSlots)
        slot.prepare (sampleRate, maximumBlockSize);

    nam.prepare (sampleRate, maximumBlockSize);
}

void ChainBlock::release()
{
    for (auto& slot : pluginSlots)
        slot.release();
}

void ChainBlock::runEffect (int effectSource, AudioBuffer<float>& buffer, int numSamples) noexcept
{
    if (effectSource == (int) Source::builtIn)
    {
        builtIn->process (buffer, numSamples);
        builtInIsReset = false;
    }
    else if (effectSource == (int) Source::external)
    {
        for (auto& slot : pluginSlots)
            slot.process (buffer, numSamples);   // an empty slot passes through
    }
    else if (nam.isLoaded())
    {
        auto* left = buffer.getWritePointer (0);
        auto* right = buffer.getWritePointer (1);

        FloatVectorOperations::add (left, right, numSamples);
        FloatVectorOperations::multiply (left, 0.5f, numSamples);
        nam.process (left, numSamples);
        FloatVectorOperations::copy (right, left, numSamples);
    }
}

void ChainBlock::process (AudioBuffer<float>& buffer, int numSamples) noexcept
{
    const auto on = enabled.load();
    const auto spill = trails.load();
    const auto src = source.load();

    if (src != lastSource)
    {
        // Changing the source is an editing action, not a performance one: switch at once,
        // and start the built-in effect from a clean state next time it is used.
        lastSource = src;
        builtIn->reset();
        builtInIsReset = true;
        silentTailSamples = 0;
    }

    mix.setTargetValue (on ? 1.0f : 0.0f);
    const auto fullyOff = ! on && ! mix.isSmoothing();

    if (fullyOff)
    {
        // No trails, or the tail has died away: true bypass at zero cost.
        const auto tailFinished = silentTailSamples >= tailTimeoutSamples;

        if (! spill || tailFinished || (src == (int) Source::builtIn && builtInIsReset))
        {
            if (src == (int) Source::builtIn && ! builtInIsReset)
            {
                builtIn->reset();
                builtInIsReset = true;
            }

            active.store (false, std::memory_order_relaxed);
            return;
        }
    }
    else
    {
        silentTailSamples = 0;
    }

    active.store (true, std::memory_order_relaxed);

    // One bad sample would stay in a filter's state for good and silence the block: keep it out.
    dspx::clearIfNotFinite (buffer, numSamples);

    auto* gains = dry.getWritePointer (2);

    for (int i = 0; i < numSamples; ++i)
        gains[i] = mix.getNextValue();

    for (int ch = 0; ch < 2; ++ch)
        dry.copyFrom (ch, 0, buffer, ch, 0, numSamples);

    if (spill)
    {
        // y = E(x * g) + x * (1 - g)
        for (int ch = 0; ch < 2; ++ch)
            FloatVectorOperations::multiply (buffer.getWritePointer (ch), gains, numSamples);

        runEffect (src, buffer, numSamples);

        if (fullyOff)
        {
            // Only the tail is left: buffer = E(0). Track when it has decayed to silence.
            const auto tailPeak = jmax (buffer.getMagnitude (0, 0, numSamples), buffer.getMagnitude (1, 0, numSamples));
            silentTailSamples = tailPeak < 1.0e-5f ? silentTailSamples + numSamples : 0;
        }

        for (int ch = 0; ch < 2; ++ch)
        {
            auto* out = buffer.getWritePointer (ch);
            const auto* d = dry.getReadPointer (ch);

            for (int i = 0; i < numSamples; ++i)
                out[i] += d[i] * (1.0f - gains[i]);
        }
    }
    else
    {
        // y = E(x) * g + x * (1 - g)
        runEffect (src, buffer, numSamples);

        for (int ch = 0; ch < 2; ++ch)
        {
            auto* out = buffer.getWritePointer (ch);
            const auto* d = dry.getReadPointer (ch);

            for (int i = 0; i < numSamples; ++i)
                out[i] = out[i] * gains[i] + d[i] * (1.0f - gains[i]);
        }
    }

    // The effect itself went bad: start it again rather than leave it silent for good.
    if (dspx::clearIfNotFinite (buffer, numSamples) && src == (int) Source::builtIn)
    {
        builtIn->reset();
        builtInIsReset = true;
    }
}

ValueTree ChainBlock::toValueTree() const
{
    ValueTree tree ("Block");
    tree.setProperty ("id", getInfo().key, nullptr);
    tree.setProperty ("on", isEnabled(), nullptr);
    tree.setProperty ("trails", hasTrails(), nullptr);
    tree.setProperty ("source", (int) getSource(), nullptr);
    tree.setProperty ("authentic", isMarkedAuthentic(), nullptr);

    if (nam.isLoaded())
        tree.setProperty ("nam", nam.getFile().getFullPathName(), nullptr);

    tree.setProperty ("namTrim", nam.getTrimDb(), nullptr);
    if (nam.hasDriveControls())
    {
        tree.setProperty ("namGain", nam.getDriveGain(), nullptr);
        tree.setProperty ("namTone", nam.getDriveTone(), nullptr);
    }
    tree.appendChild (parameters.toValueTree(), nullptr);

    for (const auto& k : pluginKnobs)
    {
        ValueTree knob ("Knob");
        knob.setProperty ("slot", k.slot, nullptr);
        knob.setProperty ("param", k.paramId, nullptr);
        knob.setProperty ("label", k.label, nullptr);
        tree.appendChild (knob, nullptr);
    }

    return tree;
}

bool ChainBlock::addPluginKnob (PluginKnob knob)
{
    if ((int) pluginKnobs.size() >= maxPluginKnobs || ! isPositiveAndBelow (knob.slot, maxPlugins) || knob.paramId.isEmpty())
        return false;

    for (const auto& k : pluginKnobs)
        if (k.slot == knob.slot && k.paramId == knob.paramId)
            return false;

    pluginKnobs.push_back (std::move (knob));
    return true;
}

void ChainBlock::removePluginKnob (int index)
{
    if (isPositiveAndBelow (index, (int) pluginKnobs.size()))
        pluginKnobs.erase (pluginKnobs.begin() + index);
}

void ChainBlock::fromValueTree (const ValueTree& tree, StringArray* problems)
{
    setEnabled (tree.getProperty ("on", isEnabled()));
    setTrails (tree.getProperty ("trails", hasTrails()));

    const auto savedSource = (int) tree.getProperty ("source", (int) getSource());
    setSource (savedSource == (int) Source::external ? Source::external
               : savedSource == (int) Source::nam    ? Source::nam
                                                     : Source::builtIn);
    setMarkedAuthentic (tree.getProperty ("authentic", false));

    // The capture belongs to the preset (none saved = none, as in presets made before it)
    if (const auto namPath = tree.getProperty ("nam").toString(); namPath.isEmpty())
    {
        nam.clear();
    }
    else if (! nam.isLoaded() || nam.getFile() != File (namPath))
    {
        if (const auto error = nam.load (File (namPath)); error.isNotEmpty())
        {
            nam.clear();

            if (problems != nullptr)
                problems->add (getInfo().name + ": " + error);
        }
    }

    nam.setTrimDb (jlimit (minNamTrimDb, maxNamTrimDb, (float) tree.getProperty ("namTrim", 0.0f)));
    nam.setDriveGain (tree.getProperty ("namGain", 5.0f));
    nam.setDriveTone (tree.getProperty ("namTone", 5.0f));

    const auto params = restoredSpatialParameters (id, tree.getChildWithName ("Params"));
    if (const auto selector = parameters.indexOf ("engineModel"); selector >= 0)
        for (int i = selector + 1; i < parameters.size(); ++i)
            if (! params.hasProperty (parameters.spec (i).id))
                parameters.set (i, parameters.spec (i).defaultValue);

    // A preset written before the neoul pedals used the original slot processor.
    if (const auto model = parameters.indexOf ("engineModel"); model >= 0 && ! params.hasProperty ("engineModel"))
        parameters.set (model, 0.0f);

    // Missing voice IDs belong to the original neoul pedals, even if the
    // previously loaded preset used a newer voice.
    for (const auto* key : { "saiVoice", "gyeolVoice", "gyeolRouting", "naraeMode" })
        if (const auto index = parameters.indexOf (key); index >= 0 && ! params.hasProperty (key))
            parameters.set (index, 0.0f);

    // Sessions saved before delay low cut was added had a full-range echo.
    if (id == BlockId::delay && ! params.hasProperty ("lowcut"))
        parameters.set (parameters.indexOf ("lowcut"), 0.0f);

    if (id == BlockId::reverb)
        for (const auto* key : { "mode", "modulation", "bloom", "shimmer", "diffusion" })
            if (! params.hasProperty (key))
            {
                const auto index = parameters.indexOf (key);
                parameters.set (index, parameters.spec (index).defaultValue);
            }

    if (params.isValid())
        parameters.fromValueTree (params);

    // Card knobs belong to the preset: replaced as a whole (none in the tree = none).
    pluginKnobs.clear();

    for (const auto& child : tree)
        if (child.hasType ("Knob"))
            addPluginKnob ({ (int) child.getProperty ("slot", 0), child.getProperty ("param").toString(),
                             child.getProperty ("label").toString() });
}

} // namespace eg
