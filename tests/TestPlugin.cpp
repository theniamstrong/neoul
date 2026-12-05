// Minimal VST3 used only to verify the hosting path (scan, load, process, editor, state)
// when no commercial plug-in is installed. Deterministic: soft-clip drive followed by an output trim.

#include <juce_audio_utils/juce_audio_utils.h>

using namespace juce;

class EGTestPluginProcessor final : public AudioProcessor
{
public:
    EGTestPluginProcessor()
        : AudioProcessor (BusesProperties().withInput  ("Input",  AudioChannelSet::stereo(), true)
                                           .withOutput ("Output", AudioChannelSet::stereo(), true)),
          params (*this, nullptr, "EGTest",
                  { std::make_unique<AudioParameterFloat> (ParameterID { "drive", 1 }, "Drive", 0.0f, 24.0f, 0.0f),
                    std::make_unique<AudioParameterFloat> (ParameterID { "trim", 1 }, "Trim", -24.0f, 0.0f, -6.0f) })
    {
        drive = params.getRawParameterValue ("drive");
        trim  = params.getRawParameterValue ("trim");
    }

    bool isBusesLayoutSupported (const BusesLayout& layout) const override
    {
        const auto in  = layout.getMainInputChannelSet();
        const auto out = layout.getMainOutputChannelSet();
        const auto ok = [] (const AudioChannelSet& s) { return s == AudioChannelSet::mono() || s == AudioChannelSet::stereo(); };
        return ok (in) && ok (out) && in.size() <= out.size();
    }

    void prepareToPlay (double, int) override {}
    void releaseResources() override {}

    void processBlock (AudioBuffer<float>& buffer, MidiBuffer&) override
    {
        const auto numIn = getTotalNumInputChannels();
        const auto numOut = getTotalNumOutputChannels();

        for (int ch = numIn; ch < numOut; ++ch)
            buffer.copyFrom (ch, 0, buffer, 0, 0, buffer.getNumSamples());

        const auto pre = Decibels::decibelsToGain (drive->load());
        const auto post = Decibels::decibelsToGain (trim->load());

        for (int ch = 0; ch < numOut; ++ch)
        {
            auto* d = buffer.getWritePointer (ch);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                d[i] = std::tanh (d[i] * pre) * post;
        }
    }

    AudioProcessorEditor* createEditor() override { return new GenericAudioProcessorEditor (*this); }
    bool hasEditor() const override               { return true; }

    const String getName() const override         { return "EG Test Plugin"; }
    bool acceptsMidi() const override             { return false; }
    bool producesMidi() const override            { return false; }
    double getTailLengthSeconds() const override  { return 0.0; }

    int getNumPrograms() override                 { return 1; }
    int getCurrentProgram() override              { return 0; }
    void setCurrentProgram (int) override         {}
    const String getProgramName (int) override    { return "Default"; }
    void changeProgramName (int, const String&) override {}

    void getStateInformation (MemoryBlock& dest) override
    {
        if (auto xml = params.copyState().createXml())
            copyXmlToBinary (*xml, dest);
    }

    void setStateInformation (const void* data, int size) override
    {
        if (auto xml = getXmlFromBinary (data, size))
            params.replaceState (ValueTree::fromXml (*xml));
    }

private:
    AudioProcessorValueTreeState params;
    std::atomic<float>* drive = nullptr;
    std::atomic<float>* trim = nullptr;
};

AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new EGTestPluginProcessor();
}
