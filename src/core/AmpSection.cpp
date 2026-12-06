#include "AmpSection.h"
#include "DspHelpers.h"

namespace eg
{

using namespace juce;

namespace
{
    std::vector<ParameterSpec> ampSpecs()
    {
        return { ParameterSpec::footswitch ("aOn", "Amp A", true),
                 ParameterSpec::footswitch ("bOn", "Amp B", true),
                 { "aLevel", "A Level", -24.0f, 12.0f, 0.0f, "dB" },
                 { "bLevel", "B Level", -24.0f, 12.0f, 0.0f, "dB" },
                 { "aPan",   "A Pan", -100.0f, 100.0f, -50.0f, "" },
                 { "bPan",   "B Pan", -100.0f, 100.0f,  50.0f, "" },
                 ParameterSpec::footswitch ("aCab", "A Cab", true),
                 ParameterSpec::footswitch ("bCab", "B Cab", true),
                 { "aInput", "A Input", -12.0f, 12.0f, 0.0f, "dB" },
                 { "bInput", "B Input", -12.0f, 12.0f, 0.0f, "dB" } };
    }

    /** Equal-power pan, normalised so centre = unity on both sides. */
    std::pair<float, float> panGains (float pan) noexcept
    {
        const auto angle = (jlimit (-100.0f, 100.0f, pan) + 100.0f) / 200.0f * MathConstants<float>::halfPi;
        return { std::cos (angle) * MathConstants<float>::sqrt2, std::sin (angle) * MathConstants<float>::sqrt2 };
    }
}

AmpSection::AmpSection()
    : parameters (ampSpecs())
{
}

int AmpSection::getLatencySamples() const noexcept
{
    return jmax (slots[0].getLatencySamples(), slots[1].getLatencySamples());
}

bool AmpSection::isAnyOutputHeld() const noexcept
{
    return slots[0].isOutputHeld() || slots[1].isOutputHeld();
}

void AmpSection::prepare (double sampleRate, int maximumBlockSize)
{
    maximumBlockSize = jmax (1, maximumBlockSize);

    for (int i = 0; i < numAmps; ++i)
    {
        slots[(size_t) i].prepare (sampleRate, maximumBlockSize);
        nams[(size_t) i].prepare (sampleRate, maximumBlockSize);
        cabinets[(size_t) i].prepare (sampleRate, maximumBlockSize);
        ampBuffers[(size_t) i].setSize (2, maximumBlockSize, false, true, true);

        for (auto* s : { &ampGain[(size_t) i], &panLeft[(size_t) i], &panRight[(size_t) i],
                         &inputTrim[(size_t) i], &cabMix[(size_t) i] })
            s->reset (sampleRate, 0.015);

        inputTrim[(size_t) i].setCurrentAndTargetValue (Decibels::decibelsToGain (parameters.get (i == 0 ? aInput : bInput)));
        cabMix[(size_t) i].setCurrentAndTargetValue (isCabOn (i) && cabinets[(size_t) i].isLoaded() ? 1.0f : 0.0f);
    }

    dry.setSize (3, maximumBlockSize, false, true, true);
    inputSpread.reset (sampleRate, 0.015);
    inputSpread.setCurrentAndTargetValue (0.0f);
    dryGain.reset (sampleRate, 0.015);
    sectionMix.reset (sampleRate, 0.015);
    sectionMix.setCurrentAndTargetValue (enabled.load() ? 1.0f : 0.0f);
}

void AmpSection::release()
{
    for (auto& s : slots)
        s.release();
}

void AmpSection::process (AudioBuffer<float>& buffer, int numSamples) noexcept
{
    bool active[numAmps];
    auto anyActive = false;

    for (int i = 0; i < numAmps; ++i)
    {
        active[i] = isAmpOn (i) && hasAmpSource (i);
        anyActive |= active[i];

        const auto [l, r] = panGains (parameters.get (i == 0 ? aPan : bPan));
        ampGain[(size_t) i].setTargetValue (active[i] ? Decibels::decibelsToGain (parameters.get (i == 0 ? aLevel : bLevel)) : 0.0f);
        panLeft[(size_t) i].setTargetValue (l);
        panRight[(size_t) i].setTargetValue (r);
        inputTrim[(size_t) i].setTargetValue (Decibels::decibelsToGain (parameters.get (i == 0 ? aInput : bInput)));
        cabMix[(size_t) i].setTargetValue (isCabOn (i) && cabinets[(size_t) i].isLoaded() ? 1.0f : 0.0f);
    }

    dryGain.setTargetValue (anyActive ? 0.0f : 1.0f);
    sectionMix.setTargetValue (enabled.load() ? 1.0f : 0.0f);

    const auto fullyBypassed = ! enabled.load() && ! sectionMix.isSmoothing();

    if (fullyBypassed)
        return;   // amps are not processed at all while the section is off

    // A bad sample must not reach the amp models or the cabinets' convolution state.
    dspx::clearIfNotFinite (buffer, numSamples);

    auto* inL = buffer.getWritePointer (0);
    auto* inR = buffer.getWritePointer (1);

    for (int ch = 0; ch < 2; ++ch)
        dry.copyFrom (ch, 0, buffer, ch, 0, numSamples);

    // Preserve stereo effects before a panned amp pair. A lone amp or a pair at
    // the same pan takes the mid signal. Ramp the width when a lane is stomped.
    inputSpread.setTargetValue (active[0] && active[1] ? (parameters.get (bPan) - parameters.get (aPan)) * 0.005f : 0.0f);
    auto* side = dry.getWritePointer (2);
    for (int i = 0; i < numSamples; ++i)
        side[i] = 0.5f * (inL[i] - inR[i]) * inputSpread.getNextValue();

    for (int a = 0; a < numAmps; ++a)
    {
        auto& amp = ampBuffers[(size_t) a];

        if (! active[a] && ! ampGain[(size_t) a].isSmoothing() && ampGain[(size_t) a].getCurrentValue() == 0.0f)
            continue;   // silent and staying silent: skip the plug-in entirely

        auto* l = amp.getWritePointer (0);
        auto* r = amp.getWritePointer (1);
        auto& trim = inputTrim[(size_t) a];

        const float sign = a == 0 ? 1.0f : -1.0f;
        for (int i = 0; i < numSamples; ++i)
            l[i] = r[i] = (0.5f * (inL[i] + inR[i]) + sign * side[i]) * trim.getNextValue();

        // Amp source -> mono in channel 0
        if (nams[(size_t) a].isLoaded())
        {
            nams[(size_t) a].process (l, numSamples);
        }
        else
        {
            slots[(size_t) a].process (amp, numSamples);

            for (int i = 0; i < numSamples; ++i)
                l[i] = 0.5f * (l[i] + r[i]);
        }

        if (! dspx::allFinite (l, numSamples))
            FloatVectorOperations::clear (l, numSamples);

        // Cabinet IR, crossfaded against the uncabbed amp (channel 1 holds the dry copy)
        auto& mix = cabMix[(size_t) a];

        if (mix.isSmoothing() || mix.getTargetValue() > 0.0f)
        {
            FloatVectorOperations::copy (r, l, numSamples);
            cabinets[(size_t) a].process (l, numSamples);

            for (int i = 0; i < numSamples; ++i)
            {
                const auto m = mix.getNextValue();
                l[i] = r[i] + (l[i] - r[i]) * m;
            }
        }
    }

    for (int i = 0; i < numSamples; ++i)
    {
        float outL = 0.0f, outR = 0.0f;

        for (int a = 0; a < numAmps; ++a)
        {
            const auto g = ampGain[(size_t) a].getNextValue();
            const auto pl = panLeft[(size_t) a].getNextValue();
            const auto pr = panRight[(size_t) a].getNextValue();

            if (g == 0.0f)
                continue;

            const auto mono = ampBuffers[(size_t) a].getSample (0, i);
            outL += mono * g * pl;
            outR += mono * g * pr;
        }

        const auto d = dryGain.getNextValue();
        outL += dry.getSample (0, i) * d;
        outR += dry.getSample (1, i) * d;

        const auto m = sectionMix.getNextValue();
        inL[i] = outL * m + dry.getSample (0, i) * (1.0f - m);
        inR[i] = outR * m + dry.getSample (1, i) * (1.0f - m);
    }
}

ValueTree AmpSection::toValueTree() const
{
    ValueTree tree ("Amp");
    tree.setProperty ("on", isEnabled(), nullptr);

    for (int i = 0; i < numAmps; ++i)
    {
        const String prefix (i == 0 ? "a" : "b");

        if (nams[(size_t) i].isLoaded())
            tree.setProperty (prefix + "Nam", nams[(size_t) i].getFile().getFullPathName(), nullptr);

        if (cabinets[(size_t) i].isLoaded())
            tree.setProperty (prefix + "Ir", cabinets[(size_t) i].getFile().getFullPathName(), nullptr);
    }

    tree.appendChild (parameters.toValueTree(), nullptr);
    return tree;
}

void AmpSection::fromValueTree (const ValueTree& tree, StringArray* problems)
{
    setEnabled (tree.getProperty ("on", isEnabled()));

    if (const auto params = tree.getChildWithName ("Params"); params.isValid())
        parameters.fromValueTree (params);

    auto report = [problems] (const String& error)
    {
        if (error.isNotEmpty() && problems != nullptr)
            problems->add (error);
    };

    for (int i = 0; i < numAmps; ++i)
    {
        const String prefix (i == 0 ? "a" : "b");
        auto& nam = nams[(size_t) i];
        auto& cab = cabinets[(size_t) i];
        const auto namPath = tree.getProperty (prefix + "Nam").toString();
        const auto irPath = tree.getProperty (prefix + "Ir").toString();

        if (namPath.isEmpty())
        {
            nam.clear();
        }
        else if (! nam.isLoaded() || nam.getFile() != File (namPath))
        {
            if (const auto error = nam.load (File (namPath)); error.isNotEmpty())
            {
                nam.clear();
                report (error);
            }
        }

        if (irPath.isEmpty())
        {
            cab.clear();
        }
        else if (! cab.isLoaded() || cab.getFile() != File (irPath))
        {
            if (const auto error = cab.load (File (irPath)); error.isNotEmpty())
            {
                cab.clear();
                report (error);
            }
        }
    }
}

} // namespace eg
