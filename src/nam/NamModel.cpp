#include "NamModel.h"

#include "NAM/dsp.h"
#include "NAM/get_dsp.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace eg
{

struct NamModel::Impl
{
    std::unique_ptr<nam::DSP> dsp;

    // Pointer tables and spare output channels, sized in reset() so process() never allocates.
    std::vector<NAM_SAMPLE*> inputs, outputs;
    std::vector<std::vector<NAM_SAMPLE>> spareOutputs;
    std::array<std::vector<NAM_SAMPLE>, 2> controls;
    std::array<float, 2> previous {};
    float slew = 1.0f;
    bool firstBlock = true;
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
        if (data.metadata.contains ("neoul_controls"))
        {
            if (data.metadata["neoul_controls"] != nlohmann::json::array ({ "gain", "tone" })
                || dsp->NumInputChannels() != 3 || dsp->NumOutputChannels() != 1)
            {
                error = "unsupported capture control layout";
                return {};
            }
            model->conditioned = true;
            // The pedal's own names for the two knobs; one name: the pedal has a single knob
            model->controlNames = { "Gain", "Tone" };
            if (const auto& names = data.metadata.value ("neoul_control_names", nlohmann::json());
                names.is_array() && (names.size() == 1 || names.size() == 2)
                && std::all_of (names.begin(), names.end(), [] (const auto& n) { return n.is_string(); }))
                model->controlNames = names.get<std::vector<std::string>>();
        }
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
    if (conditioned)
    {
        for (auto& control : impl->controls)
            control.resize ((size_t) maximumBlockSize);
        impl->firstBlock = true;
        impl->slew = (float) -std::expm1 (-1.0 / (0.004 * sampleRate));
    }
    impl->spareOutputs.assign ((size_t) std::max (0, dsp.NumOutputChannels() - 1),
                               std::vector<NAM_SAMPLE> ((size_t) maximumBlockSize));

    for (size_t i = 1; i < impl->outputs.size(); ++i)
        impl->outputs[i] = impl->spareOutputs[i - 1].data();
}

void NamModel::process (const float* input, float* output, int numSamples, float gain, float tone) noexcept
{
    // Untagged multi-input captures retain their original mono guitar routing.
    for (auto& in : impl->inputs)
        in = const_cast<float*> (input);
    if (conditioned)
    {
        const std::array<float, 2> target { gain, tone };
        for (size_t k = 0; k < target.size(); ++k)
        {
            auto value = impl->firstBlock ? target[k] : impl->previous[k];
            auto* control = impl->controls[k].data();
            for (int i = 0; i < numSamples; ++i)
            {
                value += impl->slew * (target[k] - value);
                control[i] = value;
            }
            impl->previous[k] = value;
            impl->inputs[k + 1] = control;
        }
        impl->firstBlock = false;
    }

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
