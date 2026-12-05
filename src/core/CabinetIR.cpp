#include "CabinetIR.h"

#include <juce_audio_formats/juce_audio_formats.h>

namespace eg
{

using namespace juce;

CabinetIR::CabinetIR()
    : convolution (dsp::Convolution::Latency { 0 })
{
}

String CabinetIR::load (const File& newFile)
{
    if (! newFile.existsAsFile())
        return "Cabinet IR not found: " + newFile.getFullPathName();

    AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<AudioFormatReader> reader (formats.createReaderFor (newFile));

    if (reader == nullptr || reader->sampleRate <= 0 || reader->lengthInSamples <= 0)
        return "Not a readable audio file: " + newFile.getFileName();

    const auto length = (int) jmin<int64> (reader->lengthInSamples, (int64) (reader->sampleRate * maxLengthSeconds));
    AudioBuffer<float> stereo ((int) jmax (1u, reader->numChannels), length);
    reader->read (&stereo, 0, length, 0, true, true);

    // Mono: average of all channels.
    AudioBuffer<float> mono (1, length);
    mono.clear();

    for (int ch = 0; ch < stereo.getNumChannels(); ++ch)
        mono.addFrom (0, 0, stereo, ch, 0, length, 1.0f / (float) stereo.getNumChannels());

    // Unit energy, so broadband material keeps its level whatever the file's own gain.
    // (Convolution's own Normalise::yes targets 0.125, about -18 dB - far too quiet here.)
    double sumSquares = 0.0;

    for (int i = 0; i < length; ++i)
        sumSquares += (double) mono.getSample (0, i) * mono.getSample (0, i);

    if (sumSquares < 1.0e-12)
        return "Impulse response is silent: " + newFile.getFileName();

    mono.applyGain ((float) (1.0 / std::sqrt (sumSquares)));

    {
        const SpinLock::ScopedLockType sl (convolutionLock);
        convolution.loadImpulseResponse (std::move (mono), reader->sampleRate,
                                         dsp::Convolution::Stereo::no, dsp::Convolution::Trim::yes,
                                         dsp::Convolution::Normalise::no);
    }

    file = newFile;
    loaded.store (true);
    return {};
}

int CabinetIR::getCurrentIRSize() const
{
    const SpinLock::ScopedLockType sl (convolutionLock);
    return convolution.getCurrentIRSize();
}

void CabinetIR::clear()
{
    loaded.store (false);
    file = File();
}

void CabinetIR::prepare (double sampleRate, int maximumBlockSize)
{
    maxBlock = jmax (1, maximumBlockSize);
    const SpinLock::ScopedLockType sl (convolutionLock);
    convolution.prepare ({ sampleRate, (uint32) maxBlock, 1 });
    prepared.store (true);
}

void CabinetIR::process (float* mono, int numSamples) noexcept
{
    if (! loaded.load() || ! prepared.load() || numSamples > maxBlock)
        return;

    const SpinLock::ScopedTryLockType sl (convolutionLock);

    if (! sl.isLocked())
    {
        // An IR is being handed over this very moment: a short gap beats an uncabbed blip.
        FloatVectorOperations::clear (mono, numSamples);
        return;
    }

    float* channels[] = { mono };
    dsp::AudioBlock<float> block (channels, 1, (size_t) numSamples);
    convolution.process (dsp::ProcessContextReplacing<float> (block));
}

} // namespace eg
