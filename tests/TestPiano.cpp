#include <juce_audio_processors/juce_audio_processors.h>

using namespace juce;

// Instrument fixture with a deterministic, velocity-sensitive tone for host MIDI and output checks.
class TestPiano final : public AudioProcessor
{
public:
    TestPiano() : AudioProcessor (BusesProperties().withOutput ("Stereo", AudioChannelSet::stereo(), true)) {}

    void prepareToPlay (double rate, int) override { sampleRate = rate; }
    void releaseResources() override { held = sounding = sustain = false; }
    bool isBusesLayoutSupported (const BusesLayout& layout) const override
    {
        return layout.getMainOutputChannelSet() == AudioChannelSet::stereo();
    }

    void processBlock (AudioBuffer<float>& output, MidiBuffer& midi) override
    {
        auto event = midi.begin();
        auto* left = output.getWritePointer (0);
        auto* right = output.getWritePointer (1);
        for (int sample = 0; sample < output.getNumSamples(); ++sample)
        {
            while (event != midi.end() && (*event).samplePosition <= sample)
            {
                const auto message = (*event).getMessage();
                if (message.isNoteOn())
                {
                    held = sounding = true;
                    note = message.getNoteNumber();
                    amplitude = 0.25f * message.getFloatVelocity();
                    step = MathConstants<double>::twoPi * MidiMessage::getMidiNoteInHertz (note) / sampleRate;
                }
                else if (message.isNoteOff() && message.getNoteNumber() == note)
                {
                    held = false;
                    sounding = sustain;
                }
                else if (message.isSustainPedalOn()) sustain = true;
                else if (message.isSustainPedalOff()) { sustain = false; sounding = held; }
                else if (message.isAllNotesOff() || message.isAllSoundOff()) held = sounding = false;
                ++event;
            }
            left[sample] = right[sample] = sounding ? amplitude * (float) std::sin (phase) : 0.0f;
            phase = std::fmod (phase + step, MathConstants<double>::twoPi);
        }
    }

    const String getName() const override { return "EG Test Piano"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    bool hasEditor() const override { return false; }
    AudioProcessorEditor* createEditor() override { return nullptr; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const String getProgramName (int) override { return {}; }
    void changeProgramName (int, const String&) override {}
    void getStateInformation (MemoryBlock&) override {}
    void setStateInformation (const void*, int) override {}

private:
    double sampleRate = 48000.0, phase = 0.0, step = 0.0;
    float amplitude = 0.0f;
    int note = -1;
    bool held = false, sounding = false, sustain = false;
};

AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new TestPiano; }
