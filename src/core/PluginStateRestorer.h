#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace eg
{

/** Applies a saved state to a freshly created plug-in at the right moment.

    Measured with a commercial amp plug-in: right after creation its state is a 218-byte placeholder and it
    finishes initialising ~0.8 s later on the message thread. State set before that point is
    discarded. So this waits until the plug-in's state changes from its creation-time value
    (or a fallback timeout passes, for plug-ins that are ready immediately), applies the state,
    then reads it back and retries if the plug-in did not keep it.

    Message thread only.
*/
class PluginStateRestorer final : private juce::Timer
{
public:
    using Completion = std::function<void (bool succeeded, const juce::String& message)>;

    ~PluginStateRestorer() override { cancel(); }

    /** waitForInitialisation = false applies straight away (plug-in already running).
        verifyAfterMs: how long to let the plug-in settle before reading the state back. */
    void start (juce::AudioPluginInstance&, juce::MemoryBlock stateToApply,
                bool waitForInitialisation, Completion onDone, double verifyAfterMs = defaultVerifyDelayMs);

    void cancel();
    bool isActive() const noexcept { return plugin != nullptr; }
    bool isWaitingForInitialisation() const noexcept { return plugin != nullptr && phase == Phase::waitingForInit; }

    static constexpr int pollMs = 50;
    static constexpr double initFallbackMs = 2000.0;
    static constexpr double defaultVerifyDelayMs = 600.0;
    static constexpr int maxAttempts = 3;

private:
    void timerCallback() override;
    void apply();
    void finish (bool ok, const juce::String& message);

    enum class Phase { waitingForInit, verifying };

    juce::AudioPluginInstance* plugin = nullptr;
    juce::MemoryBlock state;
    Completion completion;
    Phase phase = Phase::waitingForInit;
    size_t initialSize = 0;
    double startMs = 0.0, appliedMs = 0.0, verifyDelayMs = defaultVerifyDelayMs;
    int attempts = 0;
};

} // namespace eg
