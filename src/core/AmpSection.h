#pragma once

#include "BlockParameters.h"
#include "CabinetIR.h"
#include "HostedPluginSlot.h"
#include "NamSlot.h"

namespace eg
{

/** Dual amp: two amp lanes run in parallel on the same signal, each with its own on/off,
    input trim, level and pan, and are summed.

    Each lane is:  input trim -> amp source -> cabinet IR (optional) -> level/pan
    - Amp source: an embedded NAM model (.nam) or a hosted VST3 amp plug-in. A loaded NAM
      model takes precedence; the app keeps only one of the two loaded per lane.
    - Cabinet IR: for amp-only captures (most NAM "DI" captures, amp-only plug-in captures). Its on/off is
      a footswitch (remembered per scene) and fades over 15 ms.

    - A single amp takes the mono sum. With two active amps, their pan separation sets
      how much of the stereo input reaches each lane; hard left/right keeps both channels.
    - Only amps that are switched on *and* loaded are heard; an empty slot is silent, never dry.
    - With no amp active at all (both off, nothing loaded, or the whole section bypassed) the
      section passes the signal through, ramped so switching never clicks.

    Threading as for ChainBlock: parameters/flags are atomics; process() is audio-thread only.
*/
class AmpSection
{
public:
    enum Param { aOn, bOn, aLevel, bLevel, aPan, bPan, aCab, bCab, aInput, bInput };
    static constexpr int numAmps = 2;

    AmpSection();

    HostedPluginSlot& getSlot (int index) noexcept             { return slots[(size_t) index]; }
    const HostedPluginSlot& getSlot (int index) const noexcept { return slots[(size_t) index]; }
    NamSlot& getNam (int index) noexcept                       { return nams[(size_t) index]; }
    const NamSlot& getNam (int index) const noexcept           { return nams[(size_t) index]; }
    CabinetIR& getCabinet (int index) noexcept                 { return cabinets[(size_t) index]; }
    const CabinetIR& getCabinet (int index) const noexcept     { return cabinets[(size_t) index]; }
    BlockParameters& getParameters() noexcept                  { return parameters; }
    const BlockParameters& getParameters() const noexcept      { return parameters; }

    /** Whole-section bypass (the amp footswitch). */
    void setEnabled (bool shouldBeOn) noexcept    { enabled.store (shouldBeOn); }
    bool isEnabled() const noexcept               { return enabled.load(); }

    bool isAmpOn (int index) const noexcept       { return parameters.get (index == 0 ? aOn : bOn) >= 0.5f; }
    bool isCabOn (int index) const noexcept       { return parameters.get (index == 0 ? aCab : bCab) >= 0.5f; }

    /** A lane makes sound only with a NAM model or a VST3 loaded. */
    bool hasAmpSource (int index) const noexcept
    {
        return nams[(size_t) index].isLoaded() || slots[(size_t) index].getPlugin() != nullptr;
    }
    int getLatencySamples() const noexcept;
    bool isAnyOutputHeld() const noexcept;

    void prepare (double sampleRate, int maximumBlockSize);
    void release();
    void process (juce::AudioBuffer<float>& stereo, int numSamples) noexcept;

    /** <Amp on="1" aNam=".." bNam=".." aIr=".." bIr=".."><Params .../></Amp>
        NAM models and IRs are stored as file paths; the hosted plug-ins are persisted by the app layer. */
    juce::ValueTree toValueTree() const;

    /** Loads NAM models / IRs that differ from the current ones (a missing property clears the
        lane, as in presets made before NAM support). Problems (e.g. a moved file) are appended
        to `problems`; that lane is then left empty. */
    void fromValueTree (const juce::ValueTree&, juce::StringArray* problems = nullptr);

    static constexpr auto key = "amp";

private:
    std::array<HostedPluginSlot, numAmps> slots;
    std::array<NamSlot, numAmps> nams;
    std::array<CabinetIR, numAmps> cabinets;
    BlockParameters parameters;
    std::atomic<bool> enabled { true };

    std::array<juce::AudioBuffer<float>, numAmps> ampBuffers;
    juce::AudioBuffer<float> dry;
    std::array<juce::SmoothedValue<float>, numAmps> ampGain, panLeft, panRight, inputTrim, cabMix;
    juce::SmoothedValue<float> dryGain, sectionMix, inputSpread;
};

} // namespace eg
