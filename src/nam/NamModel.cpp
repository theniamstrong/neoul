#include "NamModel.h"

#include "NAM/dsp.h"
#include "NAM/get_dsp.h"

#include <algorithm>
#include <vector>

namespace eg
{

struct NamModel::Impl
{
    std::unique_ptr<nam::DSP> dsp;

    // Pointer tables and spare output channels, sized in reset() so process() never allocates.
    std::vector<NAM_SAMPLE*> inputs, outputs;
    std::vector<std::vector<NAM_SAMPLE>> spareOutputs;
};

NamModel::NamModel() : impl (std::make_unique<Impl>()) {}
NamModel::~NamModel() = default;

std::unique_ptr<NamModel> NamModel::load (const std::filesystem::path& file, std::string& error)
{
    try
    {
        nam::dspData data;
        nam::DspLoadOptions options;
        options.prewarm = false;   // reset() prewarms at the real sample rate / block size

        auto dsp = nam::get_dsp (file, data, options);

        if (dsp == nullptr)
        {
            error = "not a supported model";
            return {};
        }

        if (dsp->NumInputChannels() < 1 || dsp->NumOutputChannels() < 1)
        {
            error = "model has no audio input/output";
            return {};
        }

        std::unique_ptr<NamModel> model (new NamModel());
        model->impl->dsp = std::move (dsp);
        model->impl->dsp->SetPrewarmOnReset (true);
        model->architecture = data.architecture;
        return model;
    }
    catch (const std::exception& e)
    {
        error = e.what();
    }
    catch (...)
    {
        error = "unknown error while reading the model";
    }

    return {};
}

void NamModel::reset (double sampleRate, int maximumBlockSize)
{
    auto& dsp = *impl->dsp;
    maximumBlockSize = std::max (1, maximumBlockSize);
    dsp.Reset (sampleRate, maximumBlockSize);

    impl->inputs.assign ((size_t) dsp.NumInputChannels(), nullptr);
    impl->outputs.assign ((size_t) dsp.NumOutputChannels(), nullptr);
    impl->spareOutputs.assign ((size_t) std::max (0, dsp.NumOutputChannels() - 1),
                               std::vector<NAM_SAMPLE> ((size_t) maximumBlockSize));

    for (size_t i = 1; i < impl->outputs.size(); ++i)
        impl->outputs[i] = impl->spareOutputs[i - 1].data();
}

void NamModel::process (const float* input, float* output, int numSamples) noexcept
{
    // Every model input gets the (mono) guitar; only the first output is used.
    for (auto& in : impl->inputs)
        in = const_cast<float*> (input);

    impl->outputs[0] = output;
    impl->dsp->process (impl->inputs.data(), impl->outputs.data(), numSamples);
}

double NamModel::getExpectedSampleRate() const noexcept     { return impl->dsp->GetExpectedSampleRate(); }
bool NamModel::supportsArbitrarySampleRate() const noexcept { return impl->dsp->SupportsArbitrarySampleRate(); }
bool NamModel::hasInputLevel() const noexcept               { return impl->dsp->HasInputLevel(); }
double NamModel::getInputLevelDbu() const noexcept          { return impl->dsp->HasInputLevel() ? impl->dsp->GetInputLevel() : 0.0; }
bool NamModel::hasOutputLevel() const noexcept              { return impl->dsp->HasOutputLevel(); }
double NamModel::getOutputLevelDbu() const noexcept         { return impl->dsp->HasOutputLevel() ? impl->dsp->GetOutputLevel() : 0.0; }
bool NamModel::hasLoudness() const noexcept                 { return impl->dsp->HasLoudness(); }
double NamModel::getLoudnessDb() const noexcept             { return impl->dsp->HasLoudness() ? impl->dsp->GetLoudness() : 0.0; }

} // namespace eg
