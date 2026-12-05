#pragma once

#include "BuiltInEffects.h"
#include "HostedPluginSlot.h"
#include "NamSlot.h"

namespace eg
{

/** One stomp position in the chain: a built-in effect, *or* up to three external VST3s in
    series (e.g. a pedal-capture plug-in followed by an EQ), *or* a NAM capture of the real pedal
    (.nam), plus a click-free on/off and optional spill-over ("trails").

    A NAM capture is mono: it plays the sum of both sides and feeds the result to both (before
    the stereo effects, where drive pedals sit, the two sides are the same anyway).

    Switching uses a single gain g ramped over ~15 ms (0 = off, 1 = on):
      normal :  y = E(x) * g + x * (1 - g)      effect output crossfaded with dry
      trails :  y = E(x * g) + x * (1 - g)      only the effect *input* is faded, so echoes
                                                and reverb tails ring out after switching off.
    The trails form assumes the effect passes its dry signal at unity (true for the built-in
    delay/reverb; for a VST3 set its dry level to 0 dB / "dry kill" off, or turn trails off).

    When a non-trails block is fully off it is not processed at all and is reset, so it costs
    nothing and starts clean. Nothing is unloaded or rebuilt when toggling.

    Threading: setters are lock-free atomics (any thread). prepare() and the VST3 slot's
    load/unload are message-thread. process() is audio-thread and never allocates.
*/
class ChainBlock
{
public:
    enum class Source { builtIn = 0, external = 1, nam = 2 };

    explicit ChainBlock (BlockId);

    /** Set the shared tempo source before loading hosted effects. */
    void setTransport (Transport* transport) noexcept
    {
        builtIn->setTransport (transport);
        for (auto& slot : pluginSlots)
            slot.setPlayHead (transport);
    }

    BlockId getId() const noexcept                     { return id; }
    void presetRestored() noexcept                     { builtIn->presetRestored(); }
    const BlockInfo& getInfo() const noexcept          { return getBlockInfo (id); }

    BlockParameters& getParameters() noexcept          { return parameters; }
    const BlockParameters& getParameters() const noexcept { return parameters; }
    static constexpr int maxPlugins = 3;
    HostedPluginSlot& getPluginSlot (int index = 0) noexcept             { return pluginSlots[(size_t) index]; }
    const HostedPluginSlot& getPluginSlot (int index = 0) const noexcept { return pluginSlots[(size_t) index]; }

    /** The NAM capture used by Source::nam (load/clear on the message thread). */
    NamSlot& getNam() noexcept                         { return nam; }
    const NamSlot& getNam() const noexcept             { return nam; }

    static constexpr float minNamTrimDb = -24.0f, maxNamTrimDb = 12.0f;

    /** The player marks a VST3 source as an actual capture/emulation of the real pedal;
        anything else is shown as a substitute. */
    void setMarkedAuthentic (bool isAuthentic) noexcept { markedAuthentic.store (isAuthentic); }
    bool isMarkedAuthentic() const noexcept             { return markedAuthentic.load(); }

    void setEnabled (bool shouldBeOn) noexcept         { enabled.store (shouldBeOn); }
    bool isEnabled() const noexcept                    { return enabled.load(); }
    void toggle() noexcept                             { enabled.store (! enabled.load()); }

    void setTrails (bool shouldSpill) noexcept         { trails.store (shouldSpill); }
    bool hasTrails() const noexcept                    { return trails.load(); }

    /** Selecting `external` with no VST3 loaded, or `nam` with no model, passes the signal through. */
    void setSource (Source s) noexcept                 { source.store ((int) s); }
    Source getSource() const noexcept                  { return (Source) source.load(); }

    /** True while the block is producing any audible effect (on, or ramping, or a tail ringing). */
    bool isActive() const noexcept                     { return active.load (std::memory_order_relaxed); }

    void prepare (double sampleRate, int maximumBlockSize);
    void release();
    void process (juce::AudioBuffer<float>& stereo, int numSamples) noexcept;

    /** Knobs shown on the card while a VST3 is the source: which hosted parameters (plug-in
        slot + the plug-in's parameter ID) and a label. Message thread only; the audio side
        never looks at it. */
    struct PluginKnob
    {
        int slot = 0;
        juce::String paramId, label;
        bool operator== (const PluginKnob& o) const { return slot == o.slot && paramId == o.paramId && label == o.label; }
    };

    static constexpr int maxPluginKnobs = 6;
    const std::vector<PluginKnob>& getPluginKnobs() const noexcept   { return pluginKnobs; }
    bool addPluginKnob (PluginKnob);
    void removePluginKnob (int index);

    /** <Block id="delay" on="1" trails="1" source="0" nam="path" namTrim="0"><Params .../><Knob slot="0" param=".." label=".."/></Block>
        The external plug-in itself (description + state) is persisted by the app layer. The NAM
        capture is stored as its file path and loaded here when it differs from the current one
        (no path clears it); a problem such as a moved file is appended to `problems`. */
    juce::ValueTree toValueTree() const;
    void fromValueTree (const juce::ValueTree&, juce::StringArray* problems = nullptr);

    static constexpr double rampSeconds = 0.015;

private:
    void runEffect (int effectSource, juce::AudioBuffer<float>& buffer, int numSamples) noexcept;

    const BlockId id;
    BlockParameters parameters;
    std::unique_ptr<BuiltInEffect> builtIn;
    std::array<HostedPluginSlot, maxPlugins> pluginSlots;
    NamSlot nam { NamSlot::Calibration::pedal };
    std::atomic<bool> markedAuthentic { false };
    std::vector<PluginKnob> pluginKnobs;

    std::atomic<bool> enabled { false }, trails { false }, active { false };
    std::atomic<int> source { (int) Source::builtIn };

    juce::AudioBuffer<float> dry;
    juce::SmoothedValue<float> mix;
    int lastSource = 0;
    bool builtInIsReset = true;
    int silentTailSamples = 0;
    int tailTimeoutSamples = 48000;
};

} // namespace eg
