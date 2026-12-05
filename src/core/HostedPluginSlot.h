#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>
#include <memory>

namespace eg
{

/** Holds one externally hosted plug-in (e.g. an amp) inside the fixed signal chain.

    Threading:
    - setPlugin / releasePlugin / getPlugin / prepare are message-thread only.
    - process() is audio-thread only. It never blocks: if the slot is being swapped
      it outputs silence for that block instead of waiting.

    The audio thread always sees the slot as stereo (2 channels). Mono-input
    plug-ins get the left channel, mono-output plug-ins are copied to both sides.
*/
class HostedPluginSlot
{
public:
    explicit HostedPluginSlot (bool instrument = false);
    ~HostedPluginSlot();

    /** Configures a freshly created instance, prepares it and swaps it in.
        Returns the previously loaded instance so the caller can destroy it on the
        message thread after closing any editor that belongs to it. */
    std::unique_ptr<juce::AudioPluginInstance> setPlugin (std::unique_ptr<juce::AudioPluginInstance> newPlugin);

    /** Removes the plug-in from the chain and hands it back for destruction. */
    std::unique_ptr<juce::AudioPluginInstance> releasePlugin();

    juce::AudioPluginInstance* getPlugin() const noexcept { return plugin.get(); }
    /** Playhead must outlive the slot. Set before loading a plug-in. */
    void setPlayHead (juce::AudioPlayHead* source) noexcept { playHead = source; }

    /** (Re)prepares the hosted plug-in for a new device configuration. */
    void prepare (double sampleRate, int maximumBlockSize);
    void release();

    /** Processes a stereo buffer in place. numSamples must be <= the prepared block size. */
    void process (juce::AudioBuffer<float>& stereo, int numSamples) noexcept;
    void process (juce::AudioBuffer<float>& stereo, int numSamples, juce::MidiBuffer& messages) noexcept;

    void setBypassed (bool shouldBypass) noexcept { bypassed.store (shouldBypass); }
    bool isBypassed() const noexcept               { return bypassed.load(); }

    /** Keeps the plug-in running but outputs silence, e.g. while its saved state is restored. */
    void setOutputHeld (bool shouldHold) noexcept  { outputHeld.store (shouldHold); }
    bool isOutputHeld() const noexcept             { return outputHeld.load(); }

    /** Plug-in reported latency in samples (0 if none loaded). */
    int getLatencySamples() const noexcept         { return latencySamples.load(); }

    /** Human readable "in -> out" channel description for the status line. */
    juce::String describeLayout() const;

    /** Chooses the best main bus layout for a guitar chain: mono->stereo,
        stereo->stereo, then mono->mono. Extra (side-chain) buses are disabled. */
    static void configureLayout (juce::AudioPluginInstance&);

private:
    static void configureLayout (juce::AudioPluginInstance&, bool instrument);
    void prepareInstance (juce::AudioPluginInstance&) const;
    void render (juce::AudioBuffer<float>&, int numSamples, juce::MidiBuffer*) noexcept;

    const bool instrument;
    juce::AudioPlayHead* playHead = nullptr;
    std::unique_ptr<juce::AudioPluginInstance> plugin;
    juce::SpinLock swapLock;

    double currentSampleRate = 48000.0;
    int currentBlockSize = 128;

    juce::AudioBuffer<float> scratch;
    juce::MidiBuffer midi;

    std::atomic<bool> bypassed { false };
    std::atomic<bool> outputHeld { false };
    std::atomic<int> latencySamples { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HostedPluginSlot)
};

} // namespace eg
