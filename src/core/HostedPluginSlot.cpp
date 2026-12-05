#include "HostedPluginSlot.h"

namespace eg
{

using namespace juce;

HostedPluginSlot::HostedPluginSlot (bool isInstrument) : instrument (isInstrument) {}

HostedPluginSlot::~HostedPluginSlot()
{
    if (plugin != nullptr)
        plugin->releaseResources();
}

void HostedPluginSlot::configureLayout (AudioPluginInstance& p)
{
    configureLayout (p, false);
}

void HostedPluginSlot::configureLayout (AudioPluginInstance& p, bool instrument)
{
    const auto mono = AudioChannelSet::mono();
    const auto stereo = AudioChannelSet::stereo();

    auto makeLayout = [&p] (const AudioChannelSet& in, const AudioChannelSet& out)
    {
        auto layout = p.getBusesLayout();

        for (auto& bus : layout.inputBuses)  bus = AudioChannelSet::disabled();
        for (auto& bus : layout.outputBuses) bus = AudioChannelSet::disabled();

        if (! layout.inputBuses.isEmpty())  layout.inputBuses.getReference (0) = in;
        if (! layout.outputBuses.isEmpty()) layout.outputBuses.getReference (0) = out;

        return layout;
    };

    if (instrument)
    {
        const auto disabled = AudioChannelSet::disabled();
        if (p.setBusesLayout (makeLayout (disabled, stereo)) || p.setBusesLayout (makeLayout (disabled, mono)))
            return;
    }

    const std::pair<AudioChannelSet, AudioChannelSet> candidates[] = { { mono, stereo },
                                                                       { stereo, stereo },
                                                                       { mono, mono } };

    for (const auto& [in, out] : candidates)
        if (p.setBusesLayout (makeLayout (in, out)))
            return;

    // Keep whatever the plug-in defaults to; process() adapts to any channel count.
}

void HostedPluginSlot::prepareInstance (AudioPluginInstance& p) const
{
    p.setPlayHead (playHead);
    p.setRateAndBufferSizeDetails (currentSampleRate, currentBlockSize);
    p.setNonRealtime (false);
    p.prepareToPlay (currentSampleRate, currentBlockSize);
}

std::unique_ptr<AudioPluginInstance> HostedPluginSlot::setPlugin (std::unique_ptr<AudioPluginInstance> newPlugin)
{
    if (newPlugin != nullptr)
    {
        configureLayout (*newPlugin, instrument);
        prepareInstance (*newPlugin);
    }

    const auto neededChannels = newPlugin != nullptr
                              ? jmax (2, newPlugin->getTotalNumInputChannels(), newPlugin->getTotalNumOutputChannels())
                              : 2;

    {
        const SpinLock::ScopedLockType sl (swapLock);
        std::swap (plugin, newPlugin);

        if (scratch.getNumChannels() < neededChannels || scratch.getNumSamples() < currentBlockSize)
            scratch.setSize (neededChannels, currentBlockSize, false, true, true);

        latencySamples.store (plugin != nullptr ? plugin->getLatencySamples() : 0);
    }

    if (newPlugin != nullptr)
        newPlugin->releaseResources();

    return newPlugin;
}

std::unique_ptr<AudioPluginInstance> HostedPluginSlot::releasePlugin()
{
    return setPlugin (nullptr);
}

void HostedPluginSlot::prepare (double sampleRate, int maximumBlockSize)
{
    const SpinLock::ScopedLockType sl (swapLock);

    currentSampleRate = sampleRate;
    currentBlockSize = jmax (1, maximumBlockSize);

    const auto neededChannels = plugin != nullptr
                              ? jmax (2, plugin->getTotalNumInputChannels(), plugin->getTotalNumOutputChannels())
                              : 2;

    scratch.setSize (jmax (neededChannels, scratch.getNumChannels()), currentBlockSize, false, true, true);
    midi.ensureSize (256);

    if (plugin != nullptr)
    {
        plugin->releaseResources();
        prepareInstance (*plugin);
        latencySamples.store (plugin->getLatencySamples());
    }
}

void HostedPluginSlot::release()
{
    const SpinLock::ScopedLockType sl (swapLock);

    if (plugin != nullptr)
        plugin->releaseResources();
}

void HostedPluginSlot::process (AudioBuffer<float>& stereo, int numSamples) noexcept
{
    render (stereo, numSamples, nullptr);
}

void HostedPluginSlot::process (AudioBuffer<float>& stereo, int numSamples, MidiBuffer& messages) noexcept
{
    render (stereo, numSamples, &messages);
}

void HostedPluginSlot::render (AudioBuffer<float>& stereo, int numSamples, MidiBuffer* messages) noexcept
{
    jassert (stereo.getNumChannels() >= 2);

    const SpinLock::ScopedTryLockType sl (swapLock);

    if (! sl.isLocked())
    {
        // Plug-in is being swapped or re-prepared on the message thread: never wait.
        stereo.clear (0, numSamples);
        return;
    }

    if (plugin == nullptr || bypassed.load())
        return;

    auto& p = *plugin;
    const auto numIn  = p.getTotalNumInputChannels();
    const auto numOut = p.getTotalNumOutputChannels();
    const auto numChannels = jmax (numIn, numOut, 1);

    if (numChannels > scratch.getNumChannels() || numSamples > scratch.getNumSamples())
    {
        jassertfalse;
        stereo.clear (0, numSamples);
        return;
    }

    for (int ch = 0; ch < numChannels; ++ch)
    {
        if (ch < numIn)
            scratch.copyFrom (ch, 0, stereo, jmin (ch, 1), 0, numSamples);
        else
            scratch.clear (ch, 0, numSamples);
    }

    if (numIn == 1)
    {
        // A mono-input plug-in placed after stereo effects gets the mono sum, not just the left side.
        scratch.applyGain (0, 0, numSamples, 0.5f);
        scratch.addFrom (0, 0, stereo, 1, 0, numSamples, 0.5f);
    }

    if (messages == nullptr)
    {
        midi.clear();
        messages = &midi;
    }

    // Refers to the preallocated scratch channels: no heap allocation here.
    AudioBuffer<float> view (scratch.getArrayOfWritePointers(), numChannels, numSamples);

    {
        const ScopedLock callbackLock (p.getCallbackLock());

        if (p.isSuspended())
        {
            stereo.clear (0, numSamples);
            return;
        }

        p.processBlock (view, *messages);
    }

    if (numOut <= 0 || outputHeld.load())
    {
        stereo.clear (0, numSamples);
    }
    else if (numOut == 1)
    {
        stereo.copyFrom (0, 0, view, 0, 0, numSamples);
        stereo.copyFrom (1, 0, view, 0, 0, numSamples);
    }
    else
    {
        stereo.copyFrom (0, 0, view, 0, 0, numSamples);
        stereo.copyFrom (1, 0, view, 1, 0, numSamples);
    }

    latencySamples.store (p.getLatencySamples(), std::memory_order_relaxed);
}

String HostedPluginSlot::describeLayout() const
{
    if (plugin == nullptr)
        return "-";

    return String (plugin->getTotalNumInputChannels()) + " in / "
         + String (plugin->getTotalNumOutputChannels()) + " out";
}

} // namespace eg
