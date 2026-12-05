#include "PracticeComponents.h"
#include "BlockComponents.h"

namespace eg
{

using namespace juce;

PracticeBar::PracticeBar (Rig& r, bool withLooper)
    : rig (r), showLooper (withLooper)
{
    for (auto* b : { &tunerButton, &metronomeButton, &minusButton, &plusButton, &tapButton,
                     &recordButton, &stopButton, &clearButton })
    {
        b->setWantsKeyboardFocus (false);
        addAndMakeVisible (b);
    }

    tunerButton.setClickingTogglesState (false);
    tunerButton.setColour (TextButton::buttonOnColourId, Theme::accent);
    metronomeButton.setColour (TextButton::buttonOnColourId, Theme::accent);
    recordButton.setColour (TextButton::buttonOnColourId, Theme::dangerFill);

    // Button text stays short; each shortcut key is in the tooltip instead of the label.
    tunerButton.setButtonText (String::fromUTF8 ("튜너"));
    tunerButton.setTooltip (String::fromUTF8 ("튜너 · U"));
    metronomeButton.setButtonText (String::fromUTF8 ("클릭"));
    metronomeButton.setTooltip (String::fromUTF8 ("클릭 켜기·끄기 · J"));
    tapButton.setButtonText (String::fromUTF8 ("탭"));
    tapButton.setTooltip (String::fromUTF8 ("탭 템포 · H"));
    stopButton.setButtonText (String::fromUTF8 ("정지"));
    stopButton.setTooltip (String::fromUTF8 ("루퍼 정지 · K"));
    clearButton.setTooltip (String::fromUTF8 ("루프 지우기"));
    recordButton.setTooltip (String::fromUTF8 ("녹음 · 재생 · 더빙 · L"));
    minusButton.setTooltip (String::fromUTF8 ("템포 1 내리기"));
    plusButton.setTooltip (String::fromUTF8 ("템포 1 올리기"));

    tunerButton.onClick     = [this] { rig.execute ({ Command::Type::toggleTuner, 0 }); };
    metronomeButton.onClick = [this] { rig.execute ({ Command::Type::toggleMetronome, 0 }); };
    tapButton.onClick       = [this] { rig.execute ({ Command::Type::tapTempo, 0 }); };
    minusButton.onClick     = [this] { rig.setTempo (std::round (rig.getTempo()) - 1.0f); };
    plusButton.onClick      = [this] { rig.setTempo (std::round (rig.getTempo()) + 1.0f); };
    recordButton.onClick    = [this] { rig.execute ({ Command::Type::looperRecordPlay, 0 }); };
    stopButton.onClick      = [this] { rig.execute ({ Command::Type::looperStop, 0 }); };
    clearButton.onClick     = [this] { rig.execute ({ Command::Type::looperClear, 0 }); };

    for (auto* l : { &tempoLabel, &clickLabel, &looperLabel, &loopLevelLabel, &looperInfo })
    {
        l->setFont (FontOptions (13.0f));
        l->setColour (Label::textColourId, Theme::dimText);
        l->setJustificationType (Justification::centredRight);
        l->setInterceptsMouseClicks (false, false);
        addAndMakeVisible (l);
    }

    // One small heading per group; the slider names live in their tooltips.
    tempoLabel.setText (String::fromUTF8 ("메트로놈"), dontSendNotification);
    looperLabel.setText (String::fromUTF8 ("루퍼"), dontSendNotification);
    tempoLabel.setJustificationType (Justification::centredLeft);
    looperLabel.setJustificationType (Justification::centredLeft);
    clickLabel.setVisible (false);
    loopLevelLabel.setVisible (false);
    looperInfo.setJustificationType (Justification::centredLeft);

    bpmValue.setFont (FontOptions (16.0f, Font::bold));
    bpmValue.setJustificationType (Justification::centred);
    bpmValue.setColour (Label::textColourId, Theme::text);
    bpmValue.setColour (Label::backgroundColourId, Theme::raised);
    bpmValue.setEditable (false, true, false);   // double-click to type a tempo
    bpmValue.setTooltip (String::fromUTF8 ("두 번 눌러 템포를 입력합니다"));
    bpmValue.onTextChange = [this]
    {
        if (const auto bpm = bpmValue.getText().getFloatValue(); bpm > 0.0f)
            rig.setTempo (bpm);

        refresh();
    };
    addAndMakeVisible (bpmValue);

    styleSmallSlider (clickLevel, -40.0, 0.0, rig.getEngine().getMetronome().getLevelDb());
    clickLevel.setTooltip (String::fromUTF8 ("클릭 소리 크기"));
    clickLevel.onValueChange = [this]
    {
        rig.getEngine().getMetronome().setLevelDb ((float) clickLevel.getValue());
        if (onSettingsChanged != nullptr) onSettingsChanged();
    };

    styleSmallSlider (loopLevel, -30.0, 6.0, rig.getEngine().getLooper().getLevelDb());
    loopLevel.setTooltip (String::fromUTF8 ("루프 소리 크기"));
    loopLevel.onValueChange = [this]
    {
        rig.getEngine().getLooper().setLevelDb ((float) loopLevel.getValue());
        if (onSettingsChanged != nullptr) onSettingsChanged();
    };

    // The home screen's strip has no room for the looper: tuner and metronome only.
    if (! showLooper)
        for (auto* c : std::initializer_list<Component*> { &looperLabel, &recordButton, &stopButton, &clearButton,
                                                           &looperInfo, &loopLevel })
            c->setVisible (false);

    refresh();
}

void PracticeBar::styleSmallSlider (Slider& s, double min, double max, double value)
{
    s.setSliderStyle (Slider::LinearHorizontal);
    s.setTextBoxStyle (Slider::TextBoxRight, false, 64, 20);
    s.setRange (min, max, 0.5);
    s.setTextValueSuffix (" dB");
    s.setValue (value, dontSendNotification);
    s.setWantsKeyboardFocus (false);
    addAndMakeVisible (s);
}

void PracticeBar::refresh()
{
    auto& engine = rig.getEngine();
    auto& looper = engine.getLooper();

    tunerButton.setToggleState (rig.isTunerActive(), dontSendNotification);
    metronomeButton.setToggleState (engine.getMetronome().isEnabled(), dontSendNotification);

    if (! bpmValue.isBeingEdited())
        bpmValue.setText (String (rig.getTempo(), 1), dontSendNotification);

    if (! clickLevel.isMouseButtonDown()) clickLevel.setValue (engine.getMetronome().getLevelDb(), dontSendNotification);
    if (! loopLevel.isMouseButtonDown())  loopLevel.setValue (looper.getLevelDb(), dontSendNotification);

    const auto state = looper.getState();
    recordButton.setButtonText (String::fromUTF8 (state == Looper::State::empty   ? "녹음"
                                                : state == Looper::State::playing ? "더빙"
                                                                                  : "재생"));
    recordButton.setToggleState (state == Looper::State::recording || state == Looper::State::overdubbing, dontSendNotification);

    auto formatTime = [] (double seconds) { return String (seconds, 1) + " s"; };
    String info = Looper::describe (state);

    if (state == Looper::State::recording)
        info << "  " << formatTime (looper.getPositionSeconds());
    else if (state != Looper::State::empty)
        info << "  " << formatTime (looper.getPositionSeconds()) << " / " << formatTime (looper.getLengthSeconds());

    looperInfo.setText (info, dontSendNotification);
    looperInfo.setColour (Label::textColourId, state == Looper::State::recording || state == Looper::State::overdubbing
                                                  ? Theme::danger : Theme::dimText);
    repaint (beatLightArea);
}

void PracticeBar::paint (Graphics& g)
{
    g.setColour (Theme::panel);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), Theme::cardRadius);
    g.setColour (Theme::panelBorder);
    g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), Theme::cardRadius, 1.0f);

    // Hairlines between the groups: tuner | metronome | looper.
    const auto divider = [&g, this] (int x) { g.fillRect (x, 9, 1, getHeight() - 18); };
    divider ((tunerButton.getRight() + tempoLabel.getX()) / 2);
    if (showLooper)
        divider ((clickLevel.getRight() + looperLabel.getX()) / 2);

    // Beat light: blinks with the click, brighter on beat 1.
    auto& metronome = rig.getEngine().getMetronome();
    const auto on = metronome.isEnabled();
    const auto first = metronome.getCurrentBeat() == 0;
    g.setColour (on ? (first ? Theme::accent : Theme::ok) : Theme::ledOff);
    g.fillEllipse (beatLightArea.toFloat().reduced (3.0f));
}

void PracticeBar::resized()
{
    auto area = getLocalBounds().reduced (10, 6);
    const auto gap = 6, section = 29;   // inside a group / between groups (the divider sits in the middle)
    const auto take = [&area] (int width, int after)
    {
        auto r = area.removeFromLeft (width);
        area.removeFromLeft (after);
        return r;
    };

    tunerButton.setBounds (take (72, section));

    tempoLabel.setBounds (take (60, gap));
    minusButton.setBounds (take (30, 2));
    bpmValue.setBounds (take (62, 2).reduced (0, 2));
    plusButton.setBounds (take (30, gap));
    tapButton.setBounds (take (48, gap));
    metronomeButton.setBounds (take (56, 0));
    beatLightArea = take (22, gap).withSizeKeepingCentre (14, 14);
    clickLevel.setBounds (take (190, section));

    if (! showLooper)
        return;

    looperLabel.setBounds (take (36, gap));
    recordButton.setBounds (take (60, gap));
    stopButton.setBounds (take (52, gap));
    clearButton.setBounds (take (60, gap * 2));
    looperInfo.setBounds (take (150, gap));
    loopLevel.setBounds (take (190, 0));
}

//==============================================================================
TunerOverlay::TunerOverlay (Rig& r)
    : rig (r)
{
    setOpaque (true);
    closeButton.setWantsKeyboardFocus (false);
    closeButton.onClick = [this] { rig.setTunerActive (false); };
    addAndMakeVisible (closeButton);
}

void TunerOverlay::setReading (float frequency)
{
    if (frequency <= 0.0f)
    {
        // Hold the last note briefly so the display does not flicker between plucks.
        if (++framesWithoutPitch > 15)
            shownFrequency = 0.0f;

        repaint();
        return;
    }

    framesWithoutPitch = 0;
    const auto reading = PitchDetector::noteFor (frequency);

    if (reading.midi != note.midi)
        smoothedCents = reading.cents;   // new note: jump
    else
        smoothedCents += 0.35f * (reading.cents - smoothedCents);

    note = reading;
    shownFrequency = frequency;
    repaint();
}

void TunerOverlay::paint (Graphics& g)
{
    g.setColour (Theme::background);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 12.0f);
    g.setColour (Theme::panelBorder);
    g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1.0f), 12.0f, 1.0f);

    auto area = getLocalBounds().reduced (30);
    auto title = area.removeFromTop (30);
    g.setColour (Theme::dimText);
    g.setFont (FontOptions (16.0f));
    g.drawText (String::fromUTF8 ("튜너 · 출력 음소거 · 개방현 하나를 치세요"), title, Justification::centredLeft);

    const auto hasPitch = shownFrequency > 0.0f;
    const auto inTune = hasPitch && std::abs (smoothedCents) < 3.0f;
    const auto noteColour = ! hasPitch ? Theme::dimText : inTune ? Colour (0xff3fb37f) : Colour (0xffe8b04b);

    auto noteArea = area.removeFromTop (area.getHeight() / 2);
    g.setColour (noteColour);
    g.setFont (FontOptions (jmin (140.0f, (float) noteArea.getHeight() * 0.8f), Font::bold));
    g.drawText (hasPitch ? note.name : String ("-"), noteArea, Justification::centred);

    // Cents scale -50 .. +50 with a needle
    auto scale = area.removeFromTop (60).reduced (area.getWidth() / 8, 10).toFloat();
    g.setColour (Theme::panel);
    g.fillRoundedRectangle (scale, 6.0f);
    g.setColour (Colour (0xff3fb37f).withAlpha (0.25f));
    g.fillRect (scale.withSizeKeepingCentre (scale.getWidth() * 0.06f, scale.getHeight()));
    g.setColour (Theme::dimText);

    for (int c = -50; c <= 50; c += 10)
    {
        const auto x = scale.getX() + scale.getWidth() * (float) (c + 50) / 100.0f;
        g.drawLine (x, scale.getBottom() - (c == 0 ? 20.0f : 10.0f), x, scale.getBottom(), c == 0 ? 2.0f : 1.0f);
    }

    if (hasPitch)
    {
        const auto x = scale.getX() + scale.getWidth() * (jlimit (-50.0f, 50.0f, smoothedCents) + 50.0f) / 100.0f;
        g.setColour (noteColour);
        g.fillRoundedRectangle (Rectangle<float> (x - 3.0f, scale.getY() - 6.0f, 6.0f, scale.getHeight() + 12.0f), 3.0f);
    }

    g.setColour (Theme::dimText);
    g.setFont (FontOptions (16.0f));
    const auto detail = hasPitch ? String (shownFrequency, 2) + " Hz   " + (smoothedCents >= 0 ? "+" : "") + String (smoothedCents, 1) + " cents"
                                 : String::fromUTF8 ("음을 기다리는 중…");
    g.drawText (detail, area.removeFromTop (40), Justification::centred);
}

void TunerOverlay::resized()
{
    closeButton.setBounds (getLocalBounds().reduced (24).removeFromTop (34).removeFromRight (150));
}

} // namespace eg
