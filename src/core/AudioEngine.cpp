#include "AudioEngine.h"

namespace eg
{

using namespace juce;

namespace
{
    void updatePeak (std::atomic<float>& peak, float value) noexcept
    {
        auto previous = peak.load (std::memory_order_relaxed);

        while (value > previous && ! peak.compare_exchange_weak (previous, value, std::memory_order_relaxed))
        {}
    }

    float outputDbToGain (float db) noexcept
    {
        return db <= AudioEngine::minOutputDb ? 0.0f : Decibels::decibelsToGain (db);
    }
}

AudioEngine::ChainOrder AudioEngine::defaultChainOrder()
{
    using B = BlockId;
    return { (int) B::gate, (int) B::compressor, (int) B::str, (int) B::oct, (int) B::kst, (int) B::dbd,
             (int) B::cpd, (int) B::klt, (int) B::jry, (int) B::kot,
             (int) B::modulation, (int) B::delay, (int) B::reverb, ampUnit };
}

bool AudioEngine::isValidOrder (const ChainOrder& order)
{
    std::array<bool, numUnits> seen {};

    for (auto unit : order)
    {
        if (! isPositiveAndBelow (unit, numUnits) || seen[(size_t) unit])
            return false;

        seen[(size_t) unit] = true;
    }

    return true;
}

uint64_t AudioEngine::pack (const ChainOrder& order) noexcept
{
    uint64_t packed = 0;

    for (size_t i = 0; i < order.size(); ++i)
        packed |= (uint64_t) (order[i] & 0xf) << (4 * i);

    return packed;
}

AudioEngine::ChainOrder AudioEngine::unpack (uint64_t packed) noexcept
{
    ChainOrder order {};

    for (size_t i = 0; i < order.size(); ++i)
        order[i] = (int) ((packed >> (4 * i)) & 0xf);

    return order;
}

void AudioEngine::setChainOrder (const ChainOrder& order) noexcept
{
    if (! isValidOrder (order))
        return;

    requestedOrder.store (pack (order));
}

AudioEngine::ChainOrder AudioEngine::getChainOrder() const noexcept
{
    return unpack (requestedOrder.load());
}

uint32_t AudioEngine::packSplit (const SplitLayout& s) noexcept
{
    static_assert (numUnits <= 16, "4 bits per chain position, 16 lane bits");

    if (! s.enabled)
        return 0;

    return 1u | (uint32_t) (s.start & 0xf) << 1 | (uint32_t) (s.end & 0xf) << 5 | (s.laneB & 0xffffu) << 9;
}

AudioEngine::SplitLayout AudioEngine::unpackSplit (uint32_t bits) noexcept
{
    SplitLayout s;
    s.enabled = (bits & 1u) != 0;
    s.start = (int) ((bits >> 1) & 0xf);
    s.end = (int) ((bits >> 5) & 0xf);
    s.laneB = (bits >> 9) & 0xffffu;
    return s;
}

bool AudioEngine::isValidSplit (const SplitLayout& s) noexcept
{
    return ! s.enabled || (s.start >= 0 && s.start < s.end && s.end <= numUnits && s.laneB < (1u << numUnits));
}

void AudioEngine::setSplit (const SplitLayout& s) noexcept
{
    if (! isValidSplit (s))
        return;

    requestedSplit.store (packSplit (s));
}

AudioEngine::SplitLayout AudioEngine::getSplit() const noexcept
{
    return unpackSplit (requestedSplit.load());
}

namespace
{
    std::vector<ParameterSpec> splitSpecs()
    {
        return { { "aLevel", "Lane A Level", -24.0f, 12.0f, 0.0f, "dB" },
                 { "bLevel", "Lane B Level", -24.0f, 12.0f, 0.0f, "dB" },
                 { "aPan",   "Lane A Balance", -100.0f, 100.0f, 0.0f, "" },
                 { "bPan",   "Lane B Balance", -100.0f, 100.0f, 0.0f, "" } };
    }
}

AudioEngine::AudioEngine()
    : requestedOrder (pack (defaultChainOrder())),
      splitParameters (splitSpecs())
{
    activeOrderPacked = requestedOrder.load();
    activeOrder = unpack (activeOrderPacked);
    activeSplitPacked = requestedSplit.load();
    activeSplit = unpackSplit (activeSplitPacked);

    for (int i = 0; i < numBlocks; ++i)
    {
        blocks[(size_t) i] = std::make_unique<ChainBlock> (blockIdFromIndex (i));
        blocks[(size_t) i]->setTransport (&transport);
    }

    prepare (48000.0, 128);
}

AudioEngine::~AudioEngine() = default;

void AudioEngine::mergeLanes (int numSamples) noexcept
{
    // Balance (not pan): a stereo lane keeps both sides; -100 = left only, +100 = right only.
    auto balance = [] (float pan, bool rightSide)
    {
        pan = jlimit (-100.0f, 100.0f, pan) / 100.0f;
        return rightSide ? jmin (1.0f, 1.0f + pan) : jmin (1.0f, 1.0f - pan);
    };

    const auto a = Decibels::decibelsToGain (splitParameters.get (laneALevel));
    const auto b = Decibels::decibelsToGain (splitParameters.get (laneBLevel));
    laneGainAL.setTargetValue (a * balance (splitParameters.get (laneAPan), false));
    laneGainAR.setTargetValue (a * balance (splitParameters.get (laneAPan), true));
    laneGainBL.setTargetValue (b * balance (splitParameters.get (laneBPan), false));
    laneGainBR.setTargetValue (b * balance (splitParameters.get (laneBPan), true));

    auto* l = work.getWritePointer (0);
    auto* r = work.getWritePointer (1);
    const auto* bl = laneBuffer.getReadPointer (0);
    const auto* br = laneBuffer.getReadPointer (1);

    for (int i = 0; i < numSamples; ++i)
    {
        l[i] = l[i] * laneGainAL.getNextValue() + bl[i] * laneGainBL.getNextValue();
        r[i] = r[i] * laneGainAR.getNextValue() + br[i] * laneGainBR.getNextValue();
    }
}

void AudioEngine::prepare (double newSampleRate, int maximumBlockSize)
{
    maximumBlockSize = jmax (1, maximumBlockSize);

    sampleRate.store (newSampleRate);
    transport.resetPosition();
    blockSize.store (maximumBlockSize);

    work.setSize (2, maximumBlockSize, false, true, true);
    laneBuffer.setSize (2, maximumBlockSize, false, true, true);

    for (auto* s : { &laneGainAL, &laneGainAR, &laneGainBL, &laneGainBR })
    {
        s->reset (newSampleRate, 0.015);
        s->setCurrentAndTargetValue (1.0f);
    }

    inputGain.reset (newSampleRate, 0.02);
    outputGain.reset (newSampleRate, 0.03);
    transitionGain.reset (newSampleRate, 0.02);
    transitionGain.setCurrentAndTargetValue (transitionMuted.load() ? 0.0f : 1.0f);
    transitionLevel.store (transitionGain.getCurrentValue());
    reorderGain.reset (newSampleRate, 0.01);
    reorderGain.setCurrentAndTargetValue (1.0f);
    activeOrderPacked = requestedOrder.load();
    activeOrder = unpack (activeOrderPacked);
    activeSplitPacked = requestedSplit.load();
    activeSplit = unpackSplit (activeSplitPacked);
    inputGain.setCurrentAndTargetValue (Decibels::decibelsToGain (inputGainDb.load()));
    // Start from silence and ramp up so a device (re)start never pops.
    outputGain.setCurrentAndTargetValue (0.0f);

    amp.prepare (newSampleRate, maximumBlockSize);
    metronome.prepare (newSampleRate);
    looper.prepare (newSampleRate);

    for (auto& block : blocks)
        block->prepare (newSampleRate, maximumBlockSize);
}

void AudioEngine::audioDeviceAboutToStart (AudioIODevice* device)
{
    prepare (device->getCurrentSampleRate(), device->getCurrentBufferSizeSamples());
    trainerAudio.setLatency (device->getInputLatencyInSamples(), device->getOutputLatencyInSamples());

    const ScopedLock sl (errorLock);
    lastDeviceError.clear();
}

void AudioEngine::audioDeviceStopped()
{
    trainerAudio.deviceStopped();
    inputRecorder.markDeviceInterrupted();
    reampCapture.markDeviceInterrupted();
    amp.release();

    for (auto& block : blocks)
        block->release();
}

void AudioEngine::audioDeviceError (const String& errorMessage)
{
    const ScopedLock sl (errorLock);
    lastDeviceError = errorMessage;
}

String AudioEngine::getLastDeviceError() const
{
    const ScopedLock sl (errorLock);
    return lastDeviceError;
}

void AudioEngine::audioDeviceIOCallbackWithContext (const float* const* inputChannelData, int numInputChannels,
                                                    float* const* outputChannelData, int numOutputChannels,
                                                    int numSamples, const AudioIODeviceCallbackContext&)
{
    processBlock (inputChannelData, numInputChannels, outputChannelData, numOutputChannels, numSamples);
}

void AudioEngine::processBlock (const float* const* inputs, int numInputs,
                                float* const* outputs, int numOutputs, int numSamples) noexcept
{
    const ScopedNoDenormals noDenormals;

    const auto channel = inputChannel.load();
    const float* input = (inputs != nullptr && isPositiveAndBelow (channel, numInputs)) ? inputs[channel] : nullptr;

    const auto board = boardMonitor.load();
    const auto first = boardFirstInput.load();
    const float* boardPair[] { nullptr, nullptr };
    if (inputs != nullptr && first + 1 < numInputs)
    {
        boardPair[0] = inputs[first];
        boardPair[1] = inputs[first + 1];
    }
    if (board && boardPair[0] != nullptr && boardPair[1] != nullptr)
        inputRecorder.push (boardPair, 2, numSamples);
    else if (! board && input != nullptr)
        inputRecorder.push (&input, 1, numSamples);

    const bool cutNow = panicRequested.exchange (false);
    if (cutNow || isPanicHeld())
    {
        reampCapture.stopForPanic();
        if (cutNow)
        {
            trainerAudio.stopTones();
            outputGain.setCurrentAndTargetValue (0.0f);
            for (int ch = 0; ch < numOutputs; ++ch)
                if (outputs[ch] != nullptr)
                    FloatVectorOperations::clear (outputs[ch], numSamples);
            return;
        }
    }
    // A re-amp capture owns the outputs; the rig resumes from silence (output ramp) afterwards.
    else if (reampCapture.process (inputs, numInputs, outputs, numOutputs, numSamples))
    {
        trainerAudio.silenceInput();
        trainerAudio.stopTones();
        outputGain.setCurrentAndTargetValue (0.0f);
        return;
    }

    // Board recording: the board's L/R go straight out (mute still silences them); the rig resumes from silence.
    if (board)
    {
        const auto silent = muted.load();
        for (int ch = 0; ch < numOutputs; ++ch)
            if (outputs[ch] != nullptr)
            {
                if (! silent && ch < 2 && boardPair[ch] != nullptr)
                    FloatVectorOperations::copy (outputs[ch], boardPair[ch], numSamples);
                else
                    FloatVectorOperations::clear (outputs[ch], numSamples);
            }
        trainerAudio.silenceInput();
        outputGain.setCurrentAndTargetValue (0.0f);
        return;
    }

    trainerAudio.beginBlock (input, channel, numSamples, sampleRate.load());
    // The device may deliver more samples than we prepared for; split into chunks.
    const auto maxChunk = work.getNumSamples();

    for (int offset = 0; offset < numSamples;)
    {
        const auto n = jmin (maxChunk, numSamples - offset);
        processChunk (input != nullptr ? input + offset : nullptr, outputs, numOutputs, offset, n);
        offset += n;
    }
}

void AudioEngine::processChunk (const float* input, float* const* outputs, int numOutputs,
                                int offset, int numSamples) noexcept
{
    transport.beginBlock (numSamples, sampleRate.load (std::memory_order_relaxed));

    //== Input stage: mono guitar in, duplicated to both chain channels
    inputGain.setTargetValue (Decibels::decibelsToGain (inputGainDb.load()));

    auto* left  = work.getWritePointer (0);
    auto* right = work.getWritePointer (1);

    if (input != nullptr)
    {
        // Raw input history for the tuner (single writer: this thread).
        auto writePos = inputWritePosition.load (std::memory_order_relaxed);

        for (int i = 0; i < numSamples; ++i)
            inputHistory[(size_t) ((writePos + (uint32_t) i) & (uint32_t) (inputHistorySize - 1))] = input[i];

        inputWritePosition.store (writePos + (uint32_t) numSamples, std::memory_order_release);

        float peak = 0.0f;

        for (int i = 0; i < numSamples; ++i)
        {
            peak = jmax (peak, std::abs (input[i]));
            left[i] = input[i] * inputGain.getNextValue();
        }

        updatePeak (inputPeak, peak);
    }
    else
    {
        FloatVectorOperations::clear (left, numSamples);
        inputGain.skip (numSamples);
    }

    FloatVectorOperations::copy (right, left, numSamples);

    //== Stomps -> amp -> modulation / delay / reverb
    // A new order is applied at the bottom of a short fade (see reorderGain below).
    const auto wantedOrder = requestedOrder.load (std::memory_order_relaxed);
    const auto wantedSplit = requestedSplit.load (std::memory_order_relaxed);
    auto differs = [&] { return wantedOrder != activeOrderPacked || wantedSplit != activeSplitPacked; };

    if (differs() && reorderGain.getCurrentValue() == 0.0f)
    {
        activeOrderPacked = wantedOrder;
        activeOrder = unpack (wantedOrder);
        activeSplitPacked = wantedSplit;
        activeSplit = unpackSplit (wantedSplit);
    }

    reorderGain.setTargetValue (differs() ? 0.0f : 1.0f);

    for (int position = 0; position < numUnits; ++position)
    {
        const auto unit = activeOrder[(size_t) position];

        if (activeSplit.enabled && position == activeSplit.start)
            for (int ch = 0; ch < 2; ++ch)
                laneBuffer.copyFrom (ch, 0, work, ch, 0, numSamples);

        auto& buffer = activeSplit.contains (position) && activeSplit.isLaneB (unit) ? laneBuffer : work;

        if (unit == ampUnit)
            amp.process (buffer, numSamples);
        else
            blocks[(size_t) unit]->process (buffer, numSamples);

        if (activeSplit.enabled && position == activeSplit.end - 1)
            mergeLanes (numSamples);
    }

    //== Looper (records the rig output, plays the loop on top), then the click track.
    //   Both sit before the master volume so it controls everything you hear.
    looper.process (work, numSamples);
    metronome.process (left, right, numSamples, transport.getBpm());
    trainerAudio.mix (left, right, offset, numSamples, sampleRate.load());

    //== Output stage
    outputGain.setTargetValue (muted.load() || tunerMuted.load() ? 0.0f : outputDbToGain (outputGainDb.load())
                                                       * Decibels::decibelsToGain (presetLevelDb.load()));
    transitionGain.setTargetValue (transitionMuted.load() ? 0.0f : 1.0f);

    for (int i = 0; i < numSamples; ++i)
    {
        const auto g = outputGain.getNextValue() * transitionGain.getNextValue() * reorderGain.getNextValue();
        left[i]  *= g;
        right[i] *= g;
    }

    transitionLevel.store (transitionGain.getCurrentValue(), std::memory_order_relaxed);

    // Safety: a misbehaving plug-in must never send NaN/Inf or full-scale garbage to headphones.
    bool nonFinite = false;
    bool clipped = false;
    float peakL = 0.0f, peakR = 0.0f;

    for (int i = 0; i < numSamples; ++i)
    {
        if (! (std::isfinite (left[i]) && std::isfinite (right[i])))
        {
            nonFinite = true;
            break;
        }

        peakL = jmax (peakL, std::abs (left[i]));
        peakR = jmax (peakR, std::abs (right[i]));
    }

    if (nonFinite)
    {
        work.clear (0, numSamples);
        peakL = peakR = 0.0f;
        nonFiniteCount.fetch_add (1, std::memory_order_relaxed);
    }
    else if (peakL > 1.0f || peakR > 1.0f)
    {
        FloatVectorOperations::clip (left,  left,  -1.0f, 1.0f, numSamples);
        FloatVectorOperations::clip (right, right, -1.0f, 1.0f, numSamples);
        clipped = true;
    }

    if (clipped)
        clipCount.fetch_add (1, std::memory_order_relaxed);

    updatePeak (outputPeak[0], jmin (peakL, 1.0f));
    updatePeak (outputPeak[1], jmin (peakR, 1.0f));

    //== Device outputs: L/R on the first two active outputs, everything else silent
    for (int ch = 0; ch < numOutputs; ++ch)
    {
        auto* out = outputs[ch];

        if (out == nullptr)
            continue;

        out += offset;

        if (ch == 0 && numOutputs == 1)
        {
            FloatVectorOperations::copy (out, left, numSamples);
            FloatVectorOperations::add (out, right, numSamples);
            FloatVectorOperations::multiply (out, 0.5f, numSamples);
        }
        else if (ch < 2)
        {
            FloatVectorOperations::copy (out, ch == 0 ? left : right, numSamples);
        }
        else
        {
            FloatVectorOperations::clear (out, numSamples);
        }
    }
}

void AudioEngine::copyRecentInput (float* destination, int numSamples) const noexcept
{
    numSamples = jmin (numSamples, inputHistorySize);
    const auto end = inputWritePosition.load (std::memory_order_acquire);
    const auto start = end - (uint32_t) numSamples;

    for (int i = 0; i < numSamples; ++i)
        destination[i] = inputHistory[(size_t) ((start + (uint32_t) i) & (uint32_t) (inputHistorySize - 1))];
}

} // namespace eg
