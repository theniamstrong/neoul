#pragma once

#include "AmpSection.h"
#include "ChainBlock.h"
#include "InputRecorder.h"
#include "PracticeTools.h"
#include "ReampCapture.h"
#include "Transport.h"
#include "TrainerAudio.h"

#include <array>

#include <juce_audio_devices/juce_audio_devices.h>

#include <atomic>

namespace eg
{

/** The real-time signal chain, driven directly by the audio device.

    Chain:  selected mono input -> input gain -> [10 stomp blocks + dual amp, in any order]
            -> master volume -> safety clip -> first two device outputs.

    The order is free (setChainOrder). Changing it fades the output out for ~10 ms on the
    audio thread, swaps the order and fades back in. Blocks are switched with ramps, never
    inserted/removed, so nothing is rebuilt or reloaded while playing.

    All controls are lock-free atomics read once per block and smoothed on the
    audio thread. Nothing in the callback allocates, touches the disk or waits on a lock.
    The class is platform independent; it only depends on juce::AudioIODeviceCallback.
*/
class AudioEngine final : public juce::AudioIODeviceCallback
{
public:
    AudioEngine();
    ~AudioEngine() override;

    /** The dual amp (two amp slots in parallel). */
    AmpSection& getAmp() noexcept                          { return amp; }
    const AmpSection& getAmp() const noexcept              { return amp; }

    ChainBlock& getBlock (BlockId id) noexcept             { return *blocks[(size_t) id]; }
    const ChainBlock& getBlock (BlockId id) const noexcept { return *blocks[(size_t) id]; }

    //== Practice tools ==============================================================
    Transport& getTransport() noexcept       { return transport; }
    const Transport& getTransport() const noexcept { return transport; }
    Metronome& getMetronome() noexcept       { return metronome; }
    Looper& getLooper() noexcept             { return looper; }
    TrainerAudio& getTrainerAudio() noexcept { return trainerAudio; }

    /** Records the raw selected input to a WAV (see InputRecorder). */
    InputRecorder& getInputRecorder() noexcept { return inputRecorder; }

    /** Board recording: two neighbouring inputs (a pedalboard's L/R out, from setBoardInputs) are recorded as a
        stereo take and played straight to the first two outputs instead of the rig, so what is heard is what is
        recorded. */
    void setBoardInputs (int firstIndex) noexcept { boardFirstInput.store (juce::jmax (0, firstIndex)); }
    int getBoardInputs() const noexcept           { return boardFirstInput.load(); }
    void setBoardMonitor (bool on) noexcept { boardMonitor.store (on); }
    bool isBoardMonitoring() const noexcept  { return boardMonitor.load(); }

    /** Re-amp capture for NAM training: while it runs it owns the device outputs (see ReampCapture). */
    ReampCapture& getReampCapture() noexcept { return reampCapture; }

    /** Tuner: silences the output while tuning (the input keeps being analysed). */
    void setTunerMute (bool shouldMute) noexcept { tunerMuted.store (shouldMute); }
    bool isTunerMuted() const noexcept           { return tunerMuted.load(); }

    /** Copies the most recent raw guitar input (before any processing) for the tuner.
        Message thread; the audio thread keeps writing, which at worst blurs one analysis. */
    void copyRecentInput (float* destination, int numSamples) const noexcept;

    //== Chain order =================================================================
    /** A chain position holds a block (0 .. numBlocks-1) or the amp (ampUnit). */
    static constexpr int ampUnit = numBlocks;
    static constexpr int numUnits = numBlocks + 1;
    using ChainOrder = std::array<int, numUnits>;

    static ChainOrder defaultChainOrder();
    static bool isValidOrder (const ChainOrder&);

    /** Any thread. Invalid orders (not a permutation) are ignored. */
    void setChainOrder (const ChainOrder&) noexcept;
    ChainOrder getChainOrder() const noexcept;

    /** Parallel split: the chain positions [start, end) run as two lanes fed with the same
        signal. Units whose bit is set in laneB run in lane B, the others in lane A (in chain
        order within each lane); an empty lane is a dry path. At `end` the lanes are merged
        with the "split" parameters (level and balance per lane). Changing the layout uses the
        same 10 ms fade as a re-order. Units are tracked by id, so they keep their lane when
        they move. */
    struct SplitLayout
    {
        bool enabled = false;
        int start = 0, end = 0;   // chain positions, start < end <= numUnits
        uint32_t laneB = 0;       // bit per unit

        bool isLaneB (int unit) const noexcept      { return ((laneB >> unit) & 1u) != 0; }
        bool contains (int position) const noexcept { return enabled && position >= start && position < end; }
        bool operator== (const SplitLayout& o) const noexcept
        {
            return enabled == o.enabled && (! enabled || (start == o.start && end == o.end && laneB == o.laneB));
        }
        bool operator!= (const SplitLayout& o) const noexcept { return ! operator== (o); }
    };

    static bool isValidSplit (const SplitLayout&) noexcept;
    /** Any thread. An invalid layout is ignored. */
    void setSplit (const SplitLayout&) noexcept;
    SplitLayout getSplit() const noexcept;

    enum SplitParam { laneALevel, laneBLevel, laneAPan, laneBPan };
    BlockParameters& getSplitParameters() noexcept             { return splitParameters; }
    const BlockParameters& getSplitParameters() const noexcept { return splitParameters; }
    static constexpr auto splitKey = "split";

    //== Controls (any thread) =====================================================
    /** Index into the device's *active* input channels. */
    void setInputChannel (int index) noexcept   { inputChannel.store (index); }
    int getInputChannel() const noexcept         { return inputChannel.load(); }

    void setInputGainDb (float db) noexcept      { inputGainDb.store (db); }
    float getInputGainDb() const noexcept        { return inputGainDb.load(); }

    void setOutputGainDb (float db) noexcept     { outputGainDb.store (db); }
    float getOutputGainDb() const noexcept       { return outputGainDb.load(); }

    void setMuted (bool shouldMute) noexcept
    {
        muted.store (shouldMute);
        if (! shouldMute)
            panicHeld.store (false);
    }
    bool isPanicHeld() const noexcept            { return panicHeld.load(); }
    bool isMuted() const noexcept                { return muted.load(); }

    /** Per-preset output trim, applied on top of the master volume. */
    void setPresetLevelDb (float db) noexcept    { presetLevelDb.store (juce::jlimit (-24.0f, 12.0f, db)); }
    float getPresetLevelDb() const noexcept      { return presetLevelDb.load(); }

    /** Short fade used while a preset is being switched (plug-in states replaced).
        getTransitionLevel() reports the current fade gain (0 = fully faded out). */
    void setTransitionMuted (bool shouldMute) noexcept { transitionMuted.store (shouldMute); }
    float getTransitionLevel() const noexcept          { return transitionLevel.load (std::memory_order_relaxed); }

    /** Emergency cut: silences the very next block without a ramp and latches mute. */
    void panic() noexcept                        { muted.store (true); panicHeld.store (true); panicRequested.store (true); }

    //== Meters (read and reset from the UI thread) ================================
    float popInputPeak() noexcept                { return inputPeak.exchange (0.0f); }
    float popOutputPeak (int channel) noexcept   { return outputPeak[channel & 1].exchange (0.0f); }

    /** Number of blocks where the output had to be clipped or contained NaN/Inf. */
    int getClipCount() const noexcept            { return clipCount.load(); }
    int getNonFiniteCount() const noexcept       { return nonFiniteCount.load(); }

    double getSampleRate() const noexcept        { return sampleRate.load(); }
    int getBlockSize() const noexcept            { return blockSize.load(); }

    static constexpr float minOutputDb = -60.0f;
    static constexpr float defaultOutputDb = 0.0f;   // first start; later starts use the last level, never above this

    //== Offline use (tests): call these directly instead of a device ==============
    void prepare (double sampleRate, int maximumBlockSize);
    void processBlock (const float* const* inputs, int numInputs,
                       float* const* outputs, int numOutputs, int numSamples) noexcept;

    //== juce::AudioIODeviceCallback ===============================================
    void audioDeviceIOCallbackWithContext (const float* const* inputChannelData, int numInputChannels,
                                           float* const* outputChannelData, int numOutputChannels,
                                           int numSamples,
                                           const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice*) override;
    void audioDeviceStopped() override;
    void audioDeviceError (const juce::String& errorMessage) override;

    /** Last error reported by the device driver (message thread may read it). */
    juce::String getLastDeviceError() const;

private:
    void processChunk (const float* input, float* const* outputs, int numOutputs,
                       int offset, int numSamples) noexcept;

    Transport transport;
    AmpSection amp;
    std::array<std::unique_ptr<ChainBlock>, numBlocks> blocks;

    Metronome metronome;
    Looper looper;
    InputRecorder inputRecorder;
    ReampCapture reampCapture;
    TrainerAudio trainerAudio;
    std::atomic<bool> tunerMuted { false };

    static constexpr int inputHistorySize = 1 << 14;   // ~340 ms at 48 kHz
    std::vector<float> inputHistory = std::vector<float> ((size_t) inputHistorySize, 0.0f);
    std::atomic<uint32_t> inputWritePosition { 0 };

    // Order and split layout are requested separately; the audio thread fades out whenever
    // either differs from what is running and adopts both at the bottom of the same fade.
    static uint64_t pack (const ChainOrder&) noexcept;
    static ChainOrder unpack (uint64_t) noexcept;
    static uint32_t packSplit (const SplitLayout&) noexcept;
    static SplitLayout unpackSplit (uint32_t) noexcept;
    std::atomic<uint64_t> requestedOrder;
    std::atomic<uint32_t> requestedSplit { 0 };
    uint64_t activeOrderPacked = 0;
    uint32_t activeSplitPacked = 0;
    ChainOrder activeOrder {};
    SplitLayout activeSplit;
    juce::SmoothedValue<float> reorderGain;

    BlockParameters splitParameters;
    juce::AudioBuffer<float> laneBuffer;
    juce::SmoothedValue<float> laneGainAL, laneGainAR, laneGainBL, laneGainBR;
    void mergeLanes (int numSamples) noexcept;

    juce::AudioBuffer<float> work;   // stereo, sized in prepare()
    juce::SmoothedValue<float> inputGain, outputGain, transitionGain;

    std::atomic<int> inputChannel { 0 };
    std::atomic<bool> boardMonitor { false };
    std::atomic<int> boardFirstInput { 0 };
    std::atomic<float> inputGainDb { 0.0f };
    std::atomic<float> outputGainDb { defaultOutputDb };
    std::atomic<bool> muted { false };
    std::atomic<bool> panicRequested { false }, panicHeld { false };
    std::atomic<float> presetLevelDb { 0.0f };
    std::atomic<bool> transitionMuted { false };
    std::atomic<float> transitionLevel { 1.0f };

    std::atomic<float> inputPeak { 0.0f };
    std::atomic<float> outputPeak[2] { 0.0f, 0.0f };
    std::atomic<int> clipCount { 0 }, nonFiniteCount { 0 };

    std::atomic<double> sampleRate { 48000.0 };
    std::atomic<int> blockSize { 128 };

    mutable juce::CriticalSection errorLock;
    juce::String lastDeviceError;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AudioEngine)
};

} // namespace eg
