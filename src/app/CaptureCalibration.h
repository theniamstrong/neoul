#pragma once

#include "core/ReampCapture.h"

namespace eg
{

/** One measured send/return path. A manual level override survives reopening the window. */
class CaptureCalibration
{
public:
    explicit CaptureCalibration (juce::PropertySet& s) : settings (s) {}

    void selectRoute (const juce::String& route)
    {
        guitarPeak.reset();
        sendGain.reset();
        manual = false;
        if (route.isEmpty())
            return;

        if (route != settings.getValue ("captureCalibrationRoute"))
        {
            settings.removeValue ("captureGuitarPeakDb");
            settings.removeValue ("captureSendGainDb");
            settings.removeValue ("captureManualLevel");
            settings.setValue ("captureCalibrationRoute", route);
            return;
        }

        if (settings.containsKey ("captureGuitarPeakDb"))
            guitarPeak = (float) settings.getDoubleValue ("captureGuitarPeakDb");
        if (settings.containsKey ("captureSendGainDb"))
            sendGain = (float) settings.getDoubleValue ("captureSendGainDb");
        manual = settings.getBoolValue ("captureManualLevel", false);
    }

    void setManual (bool value)
    {
        manual = value;
        settings.setValue ("captureManualLevel", value);
    }

    void setGuitarPeak (float value)
    {
        guitarPeak = value;
        settings.setValue ("captureGuitarPeakDb", value);
        setManual (false);
    }

    void setSendGain (float value)
    {
        sendGain = value;
        settings.setValue ("captureSendGainDb", value);
        setManual (false);
    }

    std::optional<float> targetLevel (std::optional<float> inputPeak) const
    {
        if (guitarPeak && sendGain && inputPeak)
            return ReampCapture::testLevelFor (*guitarPeak, *inputPeak, *sendGain);
        return {};
    }

    std::optional<float> sliderLevel (std::optional<float> inputPeak) const
    {
        const auto target = targetLevel (inputPeak);
        if (! manual && target && *target >= minLevelDb && *target <= 0.0f)
            return std::round (*target * 2.0f) / 2.0f;
        return {};
    }

    static constexpr float minLevelDb = -40.0f;
    std::optional<float> guitarPeak, sendGain;
    bool manual = false;

private:
    juce::PropertySet& settings;
};

} // namespace eg
