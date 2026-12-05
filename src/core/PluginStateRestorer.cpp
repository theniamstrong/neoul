#include "PluginStateRestorer.h"
#include "PluginLibrary.h"

namespace eg
{

using namespace juce;

void PluginStateRestorer::start (AudioPluginInstance& p, MemoryBlock stateToApply,
                                 bool waitForInitialisation, Completion onDone, double verifyAfterMs)
{
    cancel();
    verifyDelayMs = verifyAfterMs;

    plugin = &p;
    state = std::move (stateToApply);
    completion = std::move (onDone);
    attempts = 0;
    startMs = Time::getMillisecondCounterHiRes();

    if (waitForInitialisation)
    {
        phase = Phase::waitingForInit;
        initialSize = PluginLibrary::getState (p).getSize();
    }
    else
    {
        apply();
    }

    startTimer (pollMs);
}

void PluginStateRestorer::cancel()
{
    stopTimer();
    plugin = nullptr;
    completion = nullptr;
}

void PluginStateRestorer::apply()
{
    PluginLibrary::setState (*plugin, state);
    ++attempts;
    appliedMs = Time::getMillisecondCounterHiRes();
    phase = Phase::verifying;
}

void PluginStateRestorer::timerCallback()
{
    if (plugin == nullptr)
    {
        stopTimer();
        return;
    }

    const auto now = Time::getMillisecondCounterHiRes();

    if (phase == Phase::waitingForInit)
    {
        if (PluginLibrary::getState (*plugin).getSize() != initialSize || now - startMs >= initFallbackMs)
            apply();

        return;
    }

    if (now - appliedMs < verifyDelayMs)
        return;

    // Byte identity is too strict (some plug-ins embed per-instance data); the full size coming back
    // is the evidence that the plug-in accepted the state instead of reverting to a default.
    const auto readBack = PluginLibrary::getState (*plugin).getSize();

    if (readBack == state.getSize())
    {
        finish (true, "restored saved state (" + String ((int) state.getSize()) + " bytes, "
                        + String ((now - startMs) / 1000.0, 1) + " s, attempt " + String (attempts) + ")");
        return;
    }

    if (attempts < maxAttempts)
    {
        apply();
        return;
    }

    finish (false, "saved state was not kept by the plug-in (expected " + String ((int) state.getSize())
                     + " bytes, plug-in reports " + String ((int) readBack) + " bytes after "
                     + String (attempts) + " attempts)");
}

void PluginStateRestorer::finish (bool ok, const String& message)
{
    stopTimer();
    plugin = nullptr;

    if (auto done = std::move (completion))
        done (ok, message);
}

} // namespace eg
