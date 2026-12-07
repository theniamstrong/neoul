#include "NamSlot.h"

namespace eg
{

using namespace juce;

NamSlot::~NamSlot() = default;

String NamSlot::load (const File& newFile)
{
    if (! newFile.existsAsFile())
        return "NAM model not found: " + newFile.getFullPathName();

    std::string error;
    auto newModel = NamModel::load (std::filesystem::u8path (newFile.getFullPathName().toStdString()), error);

    if (newModel == nullptr)
        return "Could not load " + newFile.getFileName() + ": " + String (error);
    if (newModel->hasDriveControls() && calibration != Calibration::pedal)
        return "Load this Gain/Tone capture in a pedal slot.";

    try
    {
        newModel->reset (currentSampleRate, currentBlockSize);
    }
    catch (const std::exception& e)
    {
        return "Could not prepare " + newFile.getFileName() + ": " + String (e.what());
    }

    const auto in = newModel->hasInputLevel()
                      ? Decibels::decibelsToGain ((float) (interfaceDbuAtFullScale - newModel->getInputLevelDbu()))
                      : 1.0f;
    auto out = 1.0f;

    if (calibration == Calibration::amp && newModel->hasLoudness())
        out = Decibels::decibelsToGain ((float) (targetLoudnessDb - newModel->getLoudnessDb()));
    else if (calibration == Calibration::pedal && newModel->hasOutputLevel())
        out = Decibels::decibelsToGain ((float) (newModel->getOutputLevelDbu() - interfaceDbuAtFullScale));

    {
        const SpinLock::ScopedLockType sl (swapLock);

        if (scratchSize < currentBlockSize)   // loaded before the first prepare()
        {
            scratch.allocate ((size_t) currentBlockSize, true);
            scratchSize = currentBlockSize;
        }

        std::swap (model, newModel);
        conditioned.store (model->hasDriveControls());
        controlNames.clear();
        for (const auto& name : model->getControlNames())
            controlNames.add (String::fromUTF8 (name.c_str()));
        inputGain = in;
        outputGain = out;
        file = newFile;
        loaded.store (true);
        updateRateCheck();
    }

    newModel.reset();   // the previous model, destroyed here on the message thread
    return {};
}

void NamSlot::clear()
{
    std::unique_ptr<NamModel> old;

    {
        const SpinLock::ScopedLockType sl (swapLock);
        std::swap (model, old);
        file = File();
        loaded.store (false);
        conditioned.store (false);
        controlNames.clear();
        rateMismatch.store (false);
    }
}

String NamSlot::describe() const
{
    if (! isLoaded())
        return {};

    String text = "NAM " + String (model->getArchitecture());

    if (const auto rate = model->getExpectedSampleRate(); rate > 0)
        text << ", trained at " << String (rate / 1000.0, 1) << " kHz";

    if (! model->hasInputLevel())
        text << ", no input calibration";

    if (calibration == Calibration::pedal && ! model->hasOutputLevel())
        text << ", no output calibration";

    return text;
}

void NamSlot::updateRateCheck()
{
    const auto expected = model != nullptr ? model->getExpectedSampleRate() : -1.0;
    rateMismatch.store (model != nullptr && expected > 0 && std::abs (expected - currentSampleRate) > 1.0
                        && ! model->supportsArbitrarySampleRate());
}

void NamSlot::prepare (double sampleRate, int maximumBlockSize)
{
    const SpinLock::ScopedLockType sl (swapLock);
    currentSampleRate = sampleRate;
    currentBlockSize = jmax (1, maximumBlockSize);

    if (scratchSize < currentBlockSize)
    {
        scratch.allocate ((size_t) currentBlockSize, true);
        scratchSize = currentBlockSize;
    }

    if (model != nullptr)
        model->reset (currentSampleRate, currentBlockSize);

    updateRateCheck();
}

void NamSlot::process (float* mono, int numSamples) noexcept
{
    const SpinLock::ScopedTryLockType sl (swapLock);

    if (! sl.isLocked() || model == nullptr || numSamples > scratchSize)
    {
        FloatVectorOperations::clear (mono, numSamples);
        return;
    }

    FloatVectorOperations::multiply (scratch.get(), mono, inputGain, numSamples);
    model->process (scratch.get(), mono, numSamples, driveGain.load() * 0.1f, driveTone.load() * 0.1f);
    FloatVectorOperations::multiply (mono, outputGain * Decibels::decibelsToGain (trimDb.load()), numSamples);
}

} // namespace eg
