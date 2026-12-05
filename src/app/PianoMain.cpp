#include "TrainerWindow.h"

namespace eg
{
class PianoApplication final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override { return "EG Piano"; }
    const juce::String getApplicationVersion() override { return "0.1.0"; }
    bool moreThanOneInstanceAllowed() override { return false; }

    void initialise (const juce::String&) override
    {
        if (! TrainerWindow::isAvailable())
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                "EG Piano", juce::String::fromUTF8 ("Trainer 폴더와 Microsoft Edge WebView2 Runtime을 확인하세요."), {},
                nullptr, juce::ModalCallbackFunction::create ([this] (int) { quit(); }));
            return;
        }
        juce::LookAndFeel::getDefaultLookAndFeel().setDefaultSansSerifTypefaceName ("Segoe UI");
        const auto profile = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                                 .getChildFile ("EGPiano").getChildFile ("WebView");
        window = std::make_unique<TrainerWindow> (unusedGuitarInput, [] {}, profile, true);
        window->open();
    }

    void shutdown() override { window.reset(); }

private:
    TrainerAudio unusedGuitarInput;
    std::unique_ptr<TrainerWindow> window;
};
}

START_JUCE_APPLICATION (eg::PianoApplication)
