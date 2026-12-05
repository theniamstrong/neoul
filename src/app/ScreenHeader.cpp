#include "ScreenHeader.h"
#include "BlockComponents.h"

namespace eg
{
using namespace juce;

namespace
{
String label (const char* text) { return String::fromUTF8 (text); }

const FontOptions buttonFont { 16.0f };   // what EngineLook draws on a 36 px button
}

ScreenHeader::Tab::Tab (const String& name) : Button (name)
{
    setWantsKeyboardFocus (false);
}

void ScreenHeader::Tab::paintButton (Graphics& g, bool highlighted, bool down)
{
    // A lit pill inside the shared frame (painted by the header) marks the screen that is showing.
    const auto on = getToggleState();
    if (on || highlighted)
    {
        g.setColour (on ? Theme::accent : Theme::panelBorder.withAlpha (down ? 0.9f : 0.6f));
        g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (3.0f), Theme::controlRadius - 3.0f);
    }
    g.setColour (on ? Theme::accentInk : Theme::text);
    g.setFont (FontOptions (16.0f, on ? Font::bold : Font::plain));
    g.drawText (getButtonText(), getLocalBounds(), Justification::centred);
}

ScreenHeader::ScreenHeader()
    : banksTab (label ("뱅크")), pedalboardTab (label ("페달보드")), stageTab (label ("연주"))
{
    setInterceptsMouseClicks (false, true);   // the empty middle belongs to the screen underneath

    struct Entry { Tab* tab; Screen target; const char* tooltip; };
    for (const auto& entry : { Entry { &banksTab, Screen::banks, "프리셋 카드와 곡 목록" },
                               Entry { &pedalboardTab, Screen::pedalboard, "페달과 앰프 조절" },
                               Entry { &stageTab, Screen::stage, "공연용 큰 화면: 씬과 스톰프" } })
    {
        entry.tab->setTooltip (label (entry.tooltip));
        entry.tab->onClick = [this, target = entry.target]
        {
            if (onShowScreen != nullptr)
                onShowScreen (target);
        };
        addAndMakeVisible (*entry.tab);
    }

    toolsButton.setButtonText (label ("도구"));
    muteButton.setButtonText (label ("뮤트"));
    panicButton.setButtonText (label ("패닉"));
    trainerButton.setTooltip (label ("기타 연습실 마디 열기"));
    toolsButton.setTooltip (label ("셋리스트 · 녹음 · 오디오 · 키와 MIDI 설정"));
    muteButton.setTooltip (label ("출력 소리 끄기 · 켜기"));
    panicButton.setTooltip (label ("모든 소리를 바로 끊기 · Esc"));
    panicButton.setColour (TextButton::buttonColourId, Theme::dangerFill);
    muteButton.setColour (TextButton::buttonOnColourId, Theme::dangerFill);
    muteButton.setColour (TextButton::textColourOnId, Theme::text);

    trainerButton.onClick = [this] { if (onTrainer != nullptr) onTrainer(); };
    toolsButton.onClick = [this] { if (onTools != nullptr) onTools (toolsButton); };
    muteButton.onClick = [this] { if (onMute != nullptr) onMute(); };
    panicButton.onClick = [this] { if (onPanic != nullptr) onPanic(); };
    for (auto* button : { &trainerButton, &toolsButton, &muteButton, &panicButton })
    {
        button->setWantsKeyboardFocus (false);
        addAndMakeVisible (button);
    }
    trainerButton.setVisible (false);   // until a trainer is attached (see update)
}

void ScreenHeader::update (Screen current, bool muted)
{
    screen = current;
    banksTab.setToggleState (current == Screen::banks, dontSendNotification);
    pedalboardTab.setToggleState (current == Screen::pedalboard, dontSendNotification);
    stageTab.setToggleState (current == Screen::stage, dontSendNotification);
    muteButton.setToggleState (muted, dontSendNotification);
    muteButton.setButtonText (muted ? label ("뮤트 해제") : label ("뮤트"));

    if (trainerButton.isVisible() != (onTrainer != nullptr))
    {
        trainerButton.setVisible (onTrainer != nullptr);
        resized();
    }
}

Rectangle<int> ScreenHeader::getMiddleArea() const
{
    return middle + getPosition();
}

int ScreenHeader::widthFor (Button& button, const StringArray& otherLabels)
{
    auto widest = GlyphArrangement::getStringWidth (Font (buttonFont), button.getButtonText());
    for (const auto& text : otherLabels)
        widest = jmax (widest, GlyphArrangement::getStringWidth (Font (buttonFont), text));
    return jmax (64, roundToInt (widest) + 32);
}

void ScreenHeader::paint (Graphics& g)
{
    const auto frame = tabs.toFloat().reduced (0.5f);
    g.setColour (Theme::raised);
    g.fillRoundedRectangle (frame, Theme::controlRadius);
    g.setColour (Theme::panelBorder);
    g.drawRoundedRectangle (frame, Theme::controlRadius, 1.0f);
}

void ScreenHeader::resized()
{
    auto row = getLocalBounds();

    const auto tabWidth = jmax (widthFor (banksTab), widthFor (pedalboardTab), widthFor (stageTab));
    tabs = row.removeFromLeft (tabWidth * 3 + 6);
    auto inside = tabs.reduced (3, 0);
    for (auto* tab : { &banksTab, &pedalboardTab, &stageTab })
        tab->setBounds (inside.removeFromLeft (tabWidth));

    const auto place = [&row] (Button& button, int width)
    {
        button.setBounds (row.removeFromRight (width));
        row.removeFromRight (gap);
    };
    place (panicButton, widthFor (panicButton));
    place (muteButton, widthFor (muteButton, { label ("뮤트 해제") }));
    place (toolsButton, widthFor (toolsButton));
    if (trainerButton.isVisible())
        place (trainerButton, widthFor (trainerButton));

    row.removeFromRight (groupGap - gap);
    row.removeFromLeft (groupGap);
    middle = row;
}

} // namespace eg
