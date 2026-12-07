#include "BlockComponents.h"
#include "PedalPicker.h"
#include "../core/NeoulSpatial.h"
#include "../core/DelayPresets.h"
#include "../core/ReverbPresets.h"
#include "../core/Scene.h"
#include "PluginParameters.h"

namespace eg
{

using namespace juce;

Colour Theme::accentFor (BlockId id)
{
    switch (id)
    {
        case BlockId::gate:       return Colour (0xff7d8b99);
        case BlockId::compressor: return Colour (0xff4aa3df);
        case BlockId::str:      return Colour (0xff5c8fd6);
        case BlockId::kst:  return Colour (0xff4fbf73);
        case BlockId::dbd:   return Colour (0xffc7c4b8);
        case BlockId::cpd:       return Colour (0xffd66a5c);
        case BlockId::klt:       return Colour (0xff6fb08a);
        case BlockId::modulation: return Colour (0xff5fd0c5);
        case BlockId::delay:      return Colour (0xffe0b54a);
        case BlockId::reverb:     return Colour (0xffc07ae0);
        case BlockId::jry:     return Colour (0xffc9a24a);
        case BlockId::kot: return Colour (0xffa0559a);
        case BlockId::oct: return Colour (0xffd8423c);
    }

    return Colours::grey;
}

Colour Theme::sceneAccent (int sceneIndex)
{
    static constexpr uint32_t palette[] {
        0xff64baff, 0xffffab59, 0xffbe9aff, 0xff78e596,
        0xffff83bf, 0xff46dfd2, 0xffff7978, 0xffe6da70,
        0xff7d8df9, 0xffefa982, 0xffe6a6f6, 0xffa9d96c,
        0xffee6ea1, 0xff8ddce9, 0xffd38d7c, 0xffe7bf8a
    };
    static_assert (std::size (palette) == numScenes);
    return Colour (palette[sceneIndex]);
}

namespace
{
    /** The controls on the pedal face; everything else is in Details. */
    StringArray primaryParameters (BlockId id)
    {
        switch (id)
        {
            case BlockId::gate:       return { "threshold", "release" };
            case BlockId::compressor: return { "mode", "amount", "level", "blend" };
            case BlockId::str:      return { "limit", "drive", "boost", "level" };
            case BlockId::kst:  return { "gain", "tone", "output", "boost" };
            case BlockId::dbd:   return { "gain", "volume", "boost", "input" };
            case BlockId::cpd:       return { "compand", "boost", "tone", "level" };
            case BlockId::klt:       return { "mode", "gain", "bias", "level" };
            case BlockId::modulation: return { "mode", "rate", "depth", "mix" };
            case BlockId::delay:      return { "time", "feedback", "mix", "tone" };
            case BlockId::reverb:     return { "mode", "decay", "mix", "predelay", "damping" };
            case BlockId::jry:     return { "volume", "gain", "treble", "bass" };
            case BlockId::kot: return { "redVolume", "redDrive", "redTone", "yellowVolume", "yellowDrive", "yellowTone" };
            case BlockId::oct: return { "sub", "up", "dry", "tone", "filter" };
        }

        return {};
    }

    /** The controls of the real pedal (shown over its photo); the rest stay in Details. */
    StringArray photoParameters (BlockId id)
    {
        switch (id)
        {
            case BlockId::compressor: return { "level", "blend", "amount" };                    // Volume, Blend, Sustain
            case BlockId::str:      return { "drive", "boost", "limit" };                     // Gain, Boost, Limiter
            case BlockId::kst:  return { "output", "gain", "tone", "boost" };             // Loud, Gain, Freq, Pre (+ Ord)
            case BlockId::dbd:   return { "volume", "gain", "input", "low", "high", "boost", "voice" };
            case BlockId::cpd:       return { "compand", "boost" };
            case BlockId::klt:       return { "level", "gain", "tone", "mode" };
            case BlockId::delay:      return { "time", "feedback", "mix", "tone", "modulation", "mode" };   // a delay pedal's usual Time, Repeats, Mix, Filter, Depth, Type
            case BlockId::reverb:     return { "decay", "predelay", "mix", "damping", "lowcut", "highcut", "width" };   // a reverb pedal's usual Decay, Pre-delay, Mix, Tone, Param 1/2, Mod
            default:                  return primaryParameters (id);
        }
    }


    void configureSlider (Slider& s, const ParameterSpec& spec, Slider::SliderStyle style)
    {
        s.setSliderStyle (style);
        s.setTextBoxStyle (Slider::TextBoxBelow, false, 64, 15);
        NormalisableRange<double> range (spec.minValue, spec.maxValue);

        if (spec.skewCentre > spec.minValue && spec.skewCentre < spec.maxValue)
            range.setSkewForCentre (spec.skewCentre);

        s.setNormalisableRange (range);
        s.setNumDecimalPlacesToDisplay (spec.maxValue - spec.minValue <= 20.0f ? 1 : 0);
        s.setTextValueSuffix (spec.unit.isEmpty() ? String() : " " + spec.unit);
        s.setDoubleClickReturnValue (true, spec.defaultValue);
        s.setWantsKeyboardFocus (false);
        s.setColour (Slider::textBoxOutlineColourId, Colours::transparentBlack);
    }

    Label* makeSmallLabel (Label& l, const String& text, Colour colour, Justification j = Justification::centred)
    {
        l.setText (text, dontSendNotification);
        l.setFont (FontOptions (12.0f));
        l.setJustificationType (j);
        l.setColour (Label::textColourId, colour);
        l.setInterceptsMouseClicks (false, false);
        return &l;
    }

    /** All parameters of a block, shown in a call-out. */
    class DetailsPanel final : public Component
    {
    public:
        DetailsPanel (BlockParameters& p, std::function<void (int)> onEditIn)
            : params (p), onEdit (std::move (onEditIn))
        {
            const auto selector = params.indexOf ("engineModel");
            for (int i = 0; i < params.size(); ++i)
            {
                if (selector >= 0 && (i == selector || (i > selector) != usesSpatialPedal (params))) continue;
                const auto& spec = params.spec (i);
                auto& row = rows.emplace_back();
                row.label = std::make_unique<Label> (String(), spec.name);
                addAndMakeVisible (*row.label);

                if (spec.isChoice())
                {
                    row.choice = std::make_unique<ComboBox>();
                    row.choice->addItemList (spec.choices, 1);
                    row.choice->setSelectedId ((int) params.get (i) + 1, dontSendNotification);
                    row.choice->onChange = [this, i, c = row.choice.get()] { params.set (i, (float) c->getSelectedId() - 1.0f); onEdit (i); };
                    addAndMakeVisible (*row.choice);
                }
                else
                {
                    row.slider = std::make_unique<Slider>();
                    configureSlider (*row.slider, spec, Slider::LinearHorizontal);
                    row.slider->setTextBoxStyle (Slider::TextBoxRight, false, 80, 20);
                    row.slider->setValue (params.get (i), dontSendNotification);
                    row.slider->onValueChange = [this, i, s = row.slider.get()] { params.set (i, (float) s->getValue()); onEdit (i); };
                    addAndMakeVisible (*row.slider);
                }
            }

            setSize (400, 12 + 30 * (int) rows.size());
        }

        void resized() override
        {
            auto area = getLocalBounds().reduced (8, 6);

            for (auto& row : rows)
            {
                auto r = area.removeFromTop (30);
                row.label->setBounds (r.removeFromLeft (100));

                if (row.slider != nullptr) row.slider->setBounds (r.reduced (0, 3));
                if (row.choice != nullptr) row.choice->setBounds (r.reduced (0, 4));
            }
        }

    private:
        struct Row
        {
            std::unique_ptr<Label> label;
            std::unique_ptr<Slider> slider;
            std::unique_ptr<ComboBox> choice;
        };

        BlockParameters& params;
        std::function<void (int)> onEdit;
        std::vector<Row> rows;
    };

    File defaultVst3Folder() { return File ("C:\\Program Files\\Common Files\\VST3"); }
}

void addPluginItems (PopupMenu& menu, PluginLibrary& library, int firstId)
{
    const auto types = library.getKnownPlugins().getTypes();

    for (int i = 0; i < types.size(); ++i)
    {
        const auto& d = types.getReference (i);

        if (! d.isInstrument)
            menu.addItem (firstId + i, d.name + "  (" + d.manufacturerName + ")");
    }

    if (types.isEmpty())
        menu.addItem (-1, "(no VST3 plug-ins scanned yet)", false);
}

//==============================================================================
void FootSwitch::paintButton (Graphics& g, bool highlighted, bool down)
{
    if (hotspot)
    {
        const auto area = getLocalBounds().toFloat().reduced (1.0f);

        if (down)
        {
            g.setColour (Colours::black.withAlpha (0.25f));
            g.fillEllipse (area);
        }

        if (highlighted || down)
        {
            g.setColour (Colours::white.withAlpha (0.6f));
            g.drawEllipse (area, 1.5f);
        }

        return;
    }

    if (stomp)
    {
        const auto on = getToggleState();
        const auto bounds = getLocalBounds().toFloat().reduced (1.0f);
        const auto plate = bounds.withSizeKeepingCentre (jmin (134.0f, bounds.getWidth()), jmin (34.0f, bounds.getHeight()));
        const auto radius = plate.getHeight() * 0.48f;
        const auto lamp = on ? Colour (0xffa7efb7) : Colour (0xff79838b);

        g.setColour (Colours::black.withAlpha (0.32f));
        g.fillRoundedRectangle (plate.translated (0, 1.5f), radius);
        g.setColour (Colour (on ? 0xff20382f : 0xff222629).brighter (highlighted ? 0.13f : 0.0f));
        g.fillRoundedRectangle (plate, radius);
        g.setColour (on ? lamp.withAlpha (0.8f) : Colours::white.withAlpha (highlighted ? 0.5f : 0.28f));
        g.drawRoundedRectangle (plate.reduced (0.6f), radius, 1.2f);

        const bool narrow = plate.getWidth() < 116.0f;
        const auto switchSpace = narrow ? 25.0f : radius * 2.0f + 4.0f;
        const float d = jmin (switchSpace - 4.0f, plate.getHeight() * (down ? 0.60f : 0.69f));
        const auto centre = Point<float> (plate.getX() + switchSpace * 0.5f, plate.getCentreY());
        const auto nut = Rectangle<float> (d, d).withCentre (centre);
        Path hex;
        hex.addPolygon (centre, 6, d * 0.5f, MathConstants<float>::pi / 6.0f);
        g.setGradientFill (ColourGradient (Colour (0xffe4e5df), nut.getX(), nut.getY(), Colour (0xff616b70),
                                           nut.getRight(), nut.getBottom(), false));
        g.fillPath (hex);
        auto cap = nut.reduced (d * 0.19f);
        g.setGradientFill (ColourGradient (Colours::white, cap.getX(), cap.getY(), Colour (0xff8c9597),
                                           cap.getRight(), cap.getBottom(), false));
        g.fillEllipse (cap);
        g.setColour (Colour (0xff4c5356));
        g.drawEllipse (cap, 1.0f);

        auto caption = plate.withTrimmedLeft (switchSpace).withTrimmedRight (narrow ? 3.0f : 8.0f);
        const auto dot = Rectangle<float> (6, 6).withCentre ({ caption.getX() + 4, caption.getCentreY() });
        g.setColour (lamp);
        if (on) g.fillEllipse (dot);
        else    g.drawEllipse (dot.reduced (0.6f), 1.2f);
        g.setColour (on ? Colour (0xffd9ffe4) : Colour (0xffe2e5e5));
        g.setFont (FontOptions (13.5f, Font::bold));
        g.drawFittedText (String::fromUTF8 (on ? "켜짐" : "꺼짐"), caption.withTrimmedLeft (12).toNearestInt(),
                          Justification::centred, 1);
        return;
    }

    auto area = getLocalBounds().toFloat().reduced (2.0f);
    const auto on = getToggleState();
    const auto compact = area.getHeight() < 44.0f;

    g.setColour (Theme::raised.brighter (highlighted ? 0.08f : 0.0f).darker (down ? 0.2f : 0.0f));
    g.fillRoundedRectangle (area, 7.0f);
    g.setColour (on ? accent.withAlpha (0.9f) : Theme::panelBorder);
    g.drawRoundedRectangle (area, 7.0f, on ? 2.0f : 1.0f);

    const auto ledSize = compact ? 8.0f : 10.0f;
    const auto led = compact ? Rectangle<float> (ledSize, ledSize).withCentre ({ area.getX() + 8.0f, area.getCentreY() })
                             : Rectangle<float> (ledSize, ledSize).withCentre ({ area.getCentreX(), area.getY() + 13.0f });

    if (on)
    {
        g.setColour (accent.withAlpha (0.35f));
        g.fillEllipse (led.expanded (4.0f));
    }

    g.setColour (on ? accent : Theme::ledOff);
    g.fillEllipse (led);

    g.setColour (on ? Theme::text : Theme::dimText);
    g.setFont (FontOptions (compact ? 12.0f : 14.0f, Font::bold));
    const auto caption = label.isNotEmpty() ? label : String::fromUTF8 (on ? "켜짐" : "꺼짐");

    if (compact)
        g.drawFittedText (caption, area.withTrimmedLeft (15.0f).toNearestInt(), Justification::centred, 1);
    else
        g.drawText (caption, area.withTrimmedTop (20.0f), Justification::centred);
}

//==============================================================================
void ChainUnitComponent::mouseDown (const MouseEvent& e)
{
    if (e.mods.isPopupMenu() && e.y <= headerHeight && onChainMenu != nullptr)
        onChainMenu (unit, *this);
}

void showParameterCallout (BlockParameters& params, Rectangle<int> screenArea, std::function<void (int)> onEdit)
{
    CallOutBox::launchAsynchronously (std::make_unique<DetailsPanel> (params, std::move (onEdit)), screenArea, nullptr);
}

void ChainUnitComponent::mouseDrag (const MouseEvent& e)
{
    // Drag the header to move this unit in the chain.
    if (e.mouseDownPosition.y > (float) headerHeight || e.getDistanceFromDragStart() < 8)
        return;

    if (auto* container = DragAndDropContainer::findParentDragContainerFor (this))
        if (! container->isDragAndDropActive())
            container->startDragging (var (unit), this);
}

void ChainUnitComponent::paintPanel (Graphics& g, Colour accent, bool on)
{
    auto area = getLocalBounds().toFloat().reduced (1.0f);

    g.setColour (Theme::panel);
    g.fillRoundedRectangle (area, 10.0f);
    g.setColour (on ? accent.withAlpha (0.8f) : Theme::panelBorder);
    g.drawRoundedRectangle (area, 10.0f, on ? 2.0f : 1.0f);

    g.setColour (accent.withAlpha (on ? 1.0f : 0.35f));
    g.fillRoundedRectangle (area.removeFromTop (5.0f).reduced (12.0f, 0.0f), 2.0f);

    // Drag grip in the header.
    g.setColour (Theme::dimText.withAlpha (0.5f));
    for (int i = 0; i < 3; ++i)
        g.fillRect (Rectangle<float> (6.0f, 12.0f + 4.0f * (float) i, 3.0f, 2.0f));
}

//==============================================================================
BlockComponent::BlockComponent (ChainBlock& b, std::array<PluginSlotController*, ChainBlock::maxPlugins> c,
                                PluginLibrary& lib, std::function<void()> onScanRequest, PropertySet& preferences)
    : ChainUnitComponent ((int) b.getId()), block (b), controllers (c), library (lib), requestScan (std::move (onScanRequest)),
      settings (preferences), photoPreference ("usePedalPhoto_" + b.getInfo().key),
      preferPhoto (preferences.getBoolValue (photoPreference, false)), faceplate (pedalFaceplate (b.getId()))
{
    setLookAndFeel (&pedalLook);
    setTitle (block.getInfo().name);
    nameLabel.setText (block.getInfo().name, dontSendNotification);
    nameLabel.setFont (FontOptions (15.0f, Font::bold));
    nameLabel.setColour (Label::textColourId, Theme::text);
    nameLabel.setInterceptsMouseClicks (false, false);
    addAndMakeVisible (nameLabel);

    sourceLabel.setFont (FontOptions (13.0f));
    sourceLabel.setJustificationType (Justification::centredLeft);
    sourceLabel.setInterceptsMouseClicks (false, false);
    addAndMakeVisible (sourceLabel);

    for (auto* button : { &menuButton, &detailsButton, &editorButton, &orderButton, &swapButton })
    {
        button->setWantsKeyboardFocus (false);
        addAndMakeVisible (button);
    }

    addChildComponent (makeSmallLabel (namTrimLabel, "LEVEL", pedalLook.skin.text));
    namTrim.setRange (ChainBlock::minNamTrimDb, ChainBlock::maxNamTrimDb, 0.1);
    namTrim.setDoubleClickReturnValue (true, 0.0);
    namTrim.setTextBoxStyle (Slider::TextBoxBelow, true, 90, 16);
    namTrim.setColour (Slider::rotarySliderFillColourId, Theme::external);
    namTrim.setColour (Slider::thumbColourId, Theme::external.brighter (0.3f));
    namTrim.setColour (Slider::textBoxOutlineColourId, Colours::transparentBlack);
    namTrim.setWantsKeyboardFocus (false);
    namTrim.setTooltip (String::fromUTF8 ("NAM 캡처의 출력 레벨 (두 번 누르면 0 dB)"));
    namTrim.textFromValueFunction = [] (double db) { return (db > 0.0 ? "+" : "") + String (db, 1) + " dB"; };
    namTrim.onValueChange = [this]
    {
        block.getNam().setTrimDb ((float) namTrim.getValue());
        edited();
    };
    addChildComponent (namTrim);
    for (size_t i = 0; i < namControls.size(); ++i)
    {
        auto& slider = namControls[i];
        addChildComponent (makeSmallLabel (namControlLabels[i], i == 0 ? "GAIN" : "TONE", pedalLook.skin.text));
        slider.setSliderStyle (Slider::RotaryHorizontalVerticalDrag);
        slider.setTextBoxStyle (Slider::TextBoxBelow, true, 60, 16);
        slider.setRange (0, 10, 0.01);
        slider.setDoubleClickReturnValue (true, 5.0);
        slider.onValueChange = [this, i] {
            const auto value = (float) namControls[i].getValue();
            if (i == 0) block.getNam().setDriveGain (value);
            else block.getNam().setDriveTone (value);
            edited();
        };
        addChildComponent (slider);
    }

    menuButton.setTooltip (String::fromUTF8 ("소리 원본(내장 / VST3 / NAM 캡처), 트레일, 초기화"));
    detailsButton.setTooltip (String::fromUTF8 ("모든 조절값 보기"));
    editorButton.setTooltip (String::fromUTF8 ("VST3 플러그인 화면 열기"));
    menuButton.onClick = [this] { showMenu(); };
    swapButton.setTooltip (String::fromUTF8 ("내장 모델, NAM 캡처 또는 VST3로 교체"));
    swapButton.onClick = [this] { showPedalPicker(); };
    detailsButton.onClick = [this] { showDetails(); };
    editorButton.onClick = [this] { openEditors(); };

    auto& params = block.getParameters();

    // Internal footswitches and the order switch of two-circuit pedals
    for (int i = 0; i < params.size(); ++i)
    {
        const auto& spec = params.spec (i);

        if (spec.isSwitch)
        {
            Section s;
            s.paramIndex = i;
            s.button = std::make_unique<FootSwitch> (spec.name);
            s.button->setAccent (Theme::accentFor (block.getId()));
            s.button->onClick = [this, i]
            {
                auto& p = block.getParameters();
                p.set (i, p.get (i) >= 0.5f ? 0.0f : 1.0f);
                parameterEdited (i);

                // Like the real pedal (no master switch): switching a circuit on turns the
                // block on, switching the last one off bypasses it.
                if (anySectionOn() != block.isEnabled())
                    toggleBlock();

                refresh();
            };
            addAndMakeVisible (*s.button);
            sections.push_back (std::move (s));
        }
        else if (spec.id == "order")
        {
            orderParam = i;
        }
    }

    orderButton.setVisible (orderParam >= 0);
    orderButton.setTooltip (String::fromUTF8 ("두 회로의 순서"));
    orderButton.onClick = [this]
    {
        auto& p = block.getParameters();
        p.set (orderParam, p.get (orderParam) >= 0.5f ? 0.0f : 1.0f);
        parameterEdited (orderParam);
        refresh();
    };

    auto controlIds = primaryParameters (block.getId());
    const auto modelIndex = params.indexOf ("engineModel");
    if (modelIndex >= 0)
        for (int i = modelIndex + 1; i < modelIndex + 5; ++i) controlIds.add (params.spec (i).id);
    controlIds.addArray (photoParameters (block.getId()));
    controlIds.removeDuplicates (false);

    for (const auto& id : controlIds)
    {
        const auto index = params.indexOf (id);

        if (index < 0)
            continue;

        const auto& spec = params.spec (index);
        Knob knob;
        knob.paramIndex = index;
        knob.onCard = primaryParameters (block.getId()).contains (id);
        knob.onPhoto = photoParameters (block.getId()).contains (id);
        knob.label = std::make_unique<Label>();
        const auto label = spec.name.replace ("Red ", "R ").replace ("Yellow ", "Y ").replace ("Volume", "Vol");
        addAndMakeVisible (makeSmallLabel (*knob.label, label, pedalLook.skin.text));
        knob.label->setFont (FontOptions (14.0f, Font::bold));
        knob.label->setBorderSize (BorderSize<int> (0));
        knob.label->setMinimumHorizontalScale (0.80f);

        if (spec.isChoice())
        {
            knob.choice = std::make_unique<ComboBox>();
            if (block.getId() == BlockId::compressor && spec.id == "mode")
                knob.choice->addItemList ({ "FET", "Parallel" }, 1);
            else
                knob.choice->addItemList (spec.choices, 1);
            knob.choice->setWantsKeyboardFocus (false);
            knob.choice->onChange = [this, index, box = knob.choice.get()]
            {
                block.getParameters().set (index, (float) box->getSelectedId() - 1.0f);
                parameterEdited (index);
            };
            addAndMakeVisible (*knob.choice);
        }
        else
        {
            knob.slider = std::make_unique<Slider>();
            configureSlider (*knob.slider, spec, Slider::RotaryHorizontalVerticalDrag);
            knob.slider->setColour (Slider::textBoxTextColourId, pedalLook.skin.text);
            knob.slider->setColour (Slider::rotarySliderFillColourId, Theme::accentFor (block.getId()));
            knob.slider->setColour (Slider::thumbColourId, Theme::accentFor (block.getId()).brighter (0.3f));
            knob.slider->onValueChange = [this, index, s = knob.slider.get()]
            {
                block.getParameters().set (index, (float) s->getValue());
                parameterEdited (index);
            };
            knob.menuTrigger = std::make_unique<RightClickTrigger> (*knob.slider, [this, index, s = knob.slider.get()]
            {
                if (onKnobMenu != nullptr)
                    onKnobMenu (block.getInfo().key, block.getParameters().spec (index).id,
                                block.getInfo().name + " " + block.getParameters().spec (index).name, *s);
            });
            addAndMakeVisible (*knob.slider);
        }

        knobs.push_back (std::move (knob));
    }

    footSwitch.setAccent (pedalLook.skin.led);
    footSwitch.setStomp (true);
    footSwitch.setTitle (block.getInfo().name + " bypass");
    footSwitch.onClick = [this]
    {
        // Turning a two-circuit pedal on with both circuits off would be silent: start the first.
        if (! block.isEnabled() && ! sections.empty() && ! anySectionOn())
        {
            block.getParameters().set (sections.front().paramIndex, 1.0f);
            parameterEdited (sections.front().paramIndex);
        }

        toggleBlock();
        refresh();
    };
    addAndMakeVisible (footSwitch);

    refresh();
}

bool BlockComponent::anySectionOn() const
{
    return std::any_of (sections.begin(), sections.end(), [this] (const Section& s) { return block.getParameters().get (s.paramIndex) >= 0.5f; });
}

void BlockComponent::toggleBlock()
{
    if (onToggle != nullptr) onToggle(); else block.toggle();
    edited();
}

BlockComponent::~BlockComponent()
{
    setLookAndFeel (nullptr);
}

bool BlockComponent::anyPluginLoaded() const
{
    for (auto* c : controllers)
        if (c->isLoaded())
            return true;

    return false;
}

String BlockComponent::describeSource() const
{
    if (block.getSource() == ChainBlock::Source::builtIn)
    {
        const auto& model = block.getInfo().modelOf;
        return model.isNotEmpty() ? "Substitute model ~ " + model : String ("Built-in");
    }

    if (block.getSource() == ChainBlock::Source::nam)
    {
        const auto& nam = block.getNam();

        if (! nam.isLoaded())
            return "NAM: (none - pass-through)";

        return "NAM: " + nam.getName() + "  [capture]" + (nam.hasSampleRateMismatch() ? "  WRONG SAMPLE RATE" : "");
    }

    StringArray names;

    for (auto* c : controllers)
        if (const auto n = c->getPluginName(); n.isNotEmpty())
            names.add (n);

    const auto chain = names.isEmpty() ? String ("(none - pass-through)") : names.joinIntoString (" > ");
    return "VST3: " + chain + (block.isMarkedAuthentic() ? "  [real capture]" : "  [substitute]");
}

BlockComponent::Appearance BlockComponent::getAppearance() const
{
    if (block.getSource() == ChainBlock::Source::nam)
    {
        const auto& nam = block.getNam();
        return { nam.isLoaded() ? String::fromUTF8 ("NAM · ") + nam.getName() : String ("NAM"),
                 modelTint (nam.getFile().getFullPathName(), true) };
    }

    if (block.getSource() == ChainBlock::Source::external)
    {
        StringArray names;
        String identity;
        for (size_t i = 0; i < controllers.size(); ++i)
            if (const auto* plugin = controllers[i]->getPlugin())
            {
                names.add (plugin->getName());
                identity << (int) i << ":" << plugin->getName() << "\n";
            }
        return { names.isEmpty() ? String ("VST3") : String::fromUTF8 ("VST3 · ") + names.joinIntoString (String::fromUTF8 (" › ")),
                 modelTint (identity, false) };
    }

    const auto& params = block.getParameters();
    if (usesSpatialPedal (params))
    {
        const auto id = block.getId();
        return { String ("neoul ") + String::fromUTF8 (spatialName (id)), Colour (id == BlockId::reverb ? 0xffacd1b8
            : id == BlockId::delay ? 0xffdb9d70 : 0xff91bde6) };
    }
    const auto choiceIndex = [&params] (const char* key) { return (int) params.get (params.indexOf (key)); };
    const auto choice = [&params, &choiceIndex] (const char* key)
    {
        return params.spec (params.indexOf (key)).choices[choiceIndex (key)];
    };
    static const std::array<Colour, 9> colours {
        Colour (0xff55a4e9), Colour (0xffec9e58), Colour (0xff62d2a5),
        Colour (0xffab90f5), Colour (0xffef759c), Colour (0xffdfcb65),
        Colour (0xff55c6d8), Colour (0xffd98ad0), Colour (0xffa7d67f)
    };

    switch (block.getId())
    {
        case BlockId::compressor:
            return choiceIndex ("mode") == 0 ? Appearance { "FET", colours[0] } : Appearance { "Parallel", colours[1] };
        case BlockId::modulation:
        case BlockId::klt:
            return { choice ("mode"), colours[(size_t) choiceIndex ("mode")] };
        case BlockId::dbd:
            return { choice ("voice"), colours[(size_t) choiceIndex ("voice")] };
        case BlockId::kot:
            return { "R: " + choice ("redMode") + String::fromUTF8 (" · Y: ") + choice ("yellowMode"),
                     colours[(size_t) (3 * choiceIndex ("redMode") + choiceIndex ("yellowMode"))] };
        case BlockId::reverb:
            for (const auto& preset : reverbPresets)
                if ((int) preset.mode == choiceIndex ("mode"))
                    return { String::fromUTF8 (preset.name), colours[(size_t) choiceIndex ("mode")] };
            return { choice ("mode"), colours[0] };
        case BlockId::delay:
        {
            const auto mode = choice ("mode");
            const auto sync = choice ("sync");
            const auto time = params.get (params.indexOf ("time"));
            // The presets have distinct stored times even when they use the same note division.
            for (size_t i = 0; i < std::size (delayPresets); ++i)
                if (const auto& preset = delayPresets[i];
                    time == preset.freeTimeMs && mode == preset.mode && sync == preset.sync)
                    return { String::fromUTF8 (preset.name), colours[i + 2] };
            return { choiceIndex ("sync") == 0 ? mode : mode + String::fromUTF8 (" · ") + sync,
                     colours[(size_t) choiceIndex ("mode")] };
        }
        default:
            return { block.getInfo().modelOf.isNotEmpty() ? block.getInfo().modelOf : String ("Built-in"), {} };
    }
}

void BlockComponent::refresh()
{
    const auto external = block.getSource() == ChainBlock::Source::external;
    const auto namSource = block.getSource() == ChainBlock::Source::nam;

    footSwitch.setToggleState (block.isEnabled(), dontSendNotification);
    footSwitch.setTooltip (block.isEnabled() ? "Bypass this pedal" : "Activate this pedal");

    auto source = describeSource();
    if (block.hasTrails())
        source << "  - trails";

    const auto nextAppearance = getAppearance();
    if (appearance.label != nextAppearance.label || appearance.tint != nextAppearance.tint)
    {
        appearance = nextAppearance;
        footSwitch.setAccent (appearance.tint.isTransparent() ? pedalLook.skin.led : appearance.tint);
        repaint();
    }
    sourceLabel.setText (appearance.label, dontSendNotification);
    sourceLabel.setTooltip (appearance.label + "\n" + source);
    const auto showKnobs = ! external && ! namSource;

    auto photoKey = block.getInfo().key;
    if (block.getId() == BlockId::compressor)
        photoKey = block.getParameters().get (block.getParameters().indexOf ("mode")) < 1.0f ? "compressor-fet" : "compressor-parallel";
    const auto photoChanged = photoKey != loadedPhotoKey;
    if (photoChanged)
    {
        photoEditor.reset();
        photo.load (photoKey);
        if (! photo.isLoaded() && photoKey != block.getInfo().key)
            photo.load (block.getInfo().key);
        loadedPhotoKey = photoKey;
        repaint();
    }
    const auto wantPhoto = usesPhoto();
    const auto photoModeChanged = wantPhoto != photoMode;

    if (photoModeChanged)
        applyPhotoMode (wantPhoto);

    nameLabel.setVisible (photoMode);
    sourceLabel.setColour (Label::textColourId, photoMode ? Theme::text : pedalLook.skin.text);
    const auto showLabels = showKnobs && ! photoMode;
    auto layoutChanged = detailsButton.isVisible() != showKnobs || namTrim.isVisible() != namSource;

    namTrim.setVisible (namSource);
    namTrimLabel.setVisible (namSource);
    namTrim.setEnabled (block.getNam().isLoaded());
    const bool withControls = namSource && block.getNam().hasDriveControls();
    layoutChanged |= namControls[0].isVisible() != withControls;
    for (size_t i = 0; i < namControls.size(); ++i)
    {
        const auto& names = block.getNam().getControlNames();
        const auto shown = withControls && (i == 0 || names.size() != 1);
        namControls[i].setVisible (shown);
        namControlLabels[i].setVisible (shown);
        if (shown && isPositiveAndBelow ((int) i, names.size()))
            namControlLabels[i].setText (names[(int) i].toUpperCase(), dontSendNotification);
        if (withControls && ! namControls[i].isMouseButtonDown())
            namControls[i].setValue (i == 0 ? block.getNam().getDriveGain() : block.getNam().getDriveTone(), dontSendNotification);
    }

    if (! namTrim.isMouseButtonDown())
        namTrim.setValue (block.getNam().getTrimDb(), dontSendNotification);

    detailsButton.setVisible (showKnobs);
    editorButton.setVisible (external);
    editorButton.setEnabled (anyPluginLoaded());

    auto& params = block.getParameters();

    for (auto& s : sections)
    {
        s.button->setToggleState (params.get (s.paramIndex) >= 0.5f, dontSendNotification);
        s.button->setVisible (showKnobs);
    }

    if (orderParam >= 0)
    {
        orderButton.setButtonText (params.get (orderParam) >= 0.5f ? "B > D" : "D > B");
        orderButton.setVisible (showKnobs);
    }

    for (auto& knob : knobs)
    {
        if (const auto model = params.indexOf ("engineModel"); model >= 0)
            knob.onCard = (knob.paramIndex > model) == usesSpatialPedal (params)
                          && (knob.paramIndex > model || primaryParameters (block.getId()).contains (params.spec (knob.paramIndex).id));
        const auto shown = showKnobs && (photoMode ? knob.onPhoto : knob.onCard);
        layoutChanged |= knob.label->isVisible() != (showLabels && shown);
        knob.label->setVisible (showLabels && shown);

        if (knob.slider != nullptr)
        {
            knob.slider->setVisible (shown);

            if (! knob.slider->isMouseButtonDown())
                knob.slider->setValue (params.get (knob.paramIndex), dontSendNotification);
        }

        if (knob.choice != nullptr)
        {
            knob.choice->setVisible (shown);
            knob.choice->setSelectedId ((int) params.get (knob.paramIndex) + 1, dontSendNotification);
        }
    }

    // Card knobs for the hosted plug-in(s)
    std::array<AudioPluginInstance*, ChainBlock::maxPlugins> plugins {};

    for (int s = 0; s < ChainBlock::maxPlugins; ++s)
        plugins[(size_t) s] = controllers[(size_t) s]->getPlugin();

    if (block.getPluginKnobs() != shownPluginKnobs || plugins != shownPlugins)
    {
        shownPlugins = plugins;
        rebuildPluginKnobs();
        layoutChanged = true;
    }

    for (auto& view : pluginKnobViews)
    {
        auto* p = parameterFor (view.knob);
        view.slider->setVisible (external);
        view.label->setVisible (external);
        view.slider->setEnabled (p != nullptr);

        if (p != nullptr && ! view.slider->isMouseButtonDown())
        {
            view.slider->setValue (p->getValue(), dontSendNotification);
            view.slider->updateText();
        }
    }

    if (layoutChanged || photoChanged || photoModeChanged)
        resized();

    repaint();
}

AudioProcessorParameter* BlockComponent::parameterFor (const ChainBlock::PluginKnob& knob) const
{
    return isPositiveAndBelow (knob.slot, ChainBlock::maxPlugins)
             ? PluginParameters::find (controllers[(size_t) knob.slot]->getPlugin(), knob.paramId)
             : nullptr;
}

void BlockComponent::rebuildPluginKnobs()
{
    pluginKnobViews.clear();
    shownPluginKnobs = block.getPluginKnobs();

    for (const auto& knob : shownPluginKnobs)
    {
        PluginKnobView view;
        view.knob = knob;
        view.label = std::make_unique<Label>();
        addAndMakeVisible (makeSmallLabel (*view.label, knob.label, pedalLook.skin.text));

        view.slider = std::make_unique<Slider> (Slider::RotaryHorizontalVerticalDrag, Slider::TextBoxBelow);
        auto& s = *view.slider;
        s.setRange (0.0, 1.0);
        s.setTextBoxStyle (Slider::TextBoxBelow, true, 90, 16);
        s.setColour (Slider::rotarySliderFillColourId, Theme::external);
        s.setColour (Slider::thumbColourId, Theme::external.brighter (0.3f));
        s.setColour (Slider::textBoxOutlineColourId, Colours::transparentBlack);
        s.setWantsKeyboardFocus (false);
        s.textFromValueFunction = [this, knob] (double value)
        {
            if (auto* p = parameterFor (knob))
                return (p->getText ((float) value, 24) + " " + p->getLabel()).trim();

            return String ("(not loaded)");
        };
        s.onDragStart = [this, knob] { if (auto* p = parameterFor (knob)) p->beginChangeGesture(); };
        s.onDragEnd   = [this, knob] { if (auto* p = parameterFor (knob)) p->endChangeGesture(); };
        s.onValueChange = [this, knob, &s]
        {
            if (auto* p = parameterFor (knob))
            {
                p->setValueNotifyingHost ((float) s.getValue());
                edited();
            }
        };
        view.menuTrigger = std::make_unique<RightClickTrigger> (s, [this, knob, &s]
        {
            if (onKnobMenu != nullptr)
                onKnobMenu (block.getInfo().key, PluginParameters::knobKey (knob.slot, knob.paramId),
                            block.getInfo().name + " " + knob.label, s);
        });
        addAndMakeVisible (s);
        pluginKnobViews.push_back (std::move (view));
    }
}

void BlockComponent::togglePluginKnob (int slot, int parameterIndex)
{
    auto* plugin = controllers[(size_t) slot]->getPlugin();

    if (plugin == nullptr || ! isPositiveAndBelow (parameterIndex, plugin->getParameters().size()))
        return;

    auto* p = plugin->getParameters()[parameterIndex];
    const auto id = PluginParameters::idOf (*p);
    const auto& knobs = block.getPluginKnobs();

    for (int i = 0; i < (int) knobs.size(); ++i)
        if (knobs[(size_t) i].slot == slot && knobs[(size_t) i].paramId == id)
        {
            block.removePluginKnob (i);
            refresh();
            edited();
            return;
        }

    if (! block.addPluginKnob ({ slot, id, p->getName (24) }))
        AlertWindow::showMessageBoxAsync (MessageBoxIconType::InfoIcon, "Card knobs",
                                          "A block card shows at most " + String (ChainBlock::maxPluginKnobs) + " plug-in knobs.");

    refresh();
    edited();
}

void BlockComponent::setSource (ChainBlock::Source source)
{
    ++sourceRevision;
    block.setSource (source);
    refresh();
    edited();
}

void BlockComponent::showPedalPicker (Component* webView)
{
    auto* board = getParentComponent();
    if (board == nullptr)
        return;

    closePedalPicker();
    PedalPicker::Request request { block.getId(), block.getInfo().name + String::fromUTF8 (" 자리"), {}, {} };
    for (int i = 0; i < ChainBlock::maxPlugins; ++i)
    {
        const auto name = controllers[(size_t) i]->getPluginName();
        request.slots.add ("VST3 " + String (i + 1) + "  ·  " + (name.isEmpty() ? String::fromUTF8 ("빈 슬롯") : name));
    }

    const auto folder = settings.getValue ("pedalCaptureFolder");
    if (File::isAbsolutePath (folder))
        for (const auto& file : File (folder).findChildFiles (File::findFiles, false, "*.nam"))
            request.captures.push_back (file);
    const auto& capture = block.getNam();
    if (capture.isLoaded() && std::find (request.captures.begin(), request.captures.end(), capture.getFile()) == request.captures.end())
        request.captures.push_back (capture.getFile());
    std::sort (request.captures.begin(), request.captures.end());

    picker = std::make_unique<PedalPicker> (std::move (request), library, settings);
    const SafePointer<BlockComponent> card (this);
    const SafePointer<PedalPicker> current (picker.get());
    picker->onPick = [card, current] (const PedalChoice& choice, int slot)
    {
        MessageManager::callAsync ([card, current, choice, slot]
        {
            if (card == nullptr || current == nullptr || card->picker.get() != current.getComponent())
                return;
            card->closePedalPicker();
            card->applyPedalChoice (choice, slot);
        });
    };
    picker->onCancel = [card, current]
    {
        MessageManager::callAsync ([card, current]
        {
            if (card != nullptr && current != nullptr && card->picker.get() == current.getComponent())
                card->closePedalPicker();
        });
    };

    if (webView != nullptr)
    {
        // WebView2 has its own native surface. Put the same picker above that surface.
        picker->setSize (jmin (920, board->getWidth()), jmin (650, board->getHeight()));
        DialogWindow::LaunchOptions options;
        options.dialogTitle = String::fromUTF8 ("페달 교체");
        options.dialogBackgroundColour = Theme::background;
        options.content.setNonOwned (picker.get());
        options.componentToCentreAround = webView;
        options.useNativeTitleBar = true;
        options.resizable = false;
        pickerWindow.reset (options.create());
        const auto cancel = picker->onCancel;
        pickerWindow->enterModalState (true, ModalCallbackFunction::create ([cancel] (int) { cancel(); }), false);
    }
    else
    {
        board->addAndMakeVisible (*picker);
        picker->setBounds (board->getLocalBounds());
        picker->setAlwaysOnTop (true);
        picker->enterModalState (true, nullptr, false);
    }
    picker->focusSearch();
}

void BlockComponent::closePedalPicker()
{
    pickerWindow.reset();
    picker.reset();
}

void BlockComponent::applyPedalChoice (const PedalChoice& choice, int slot)
{
    switch (choice.kind)
    {
        case PedalChoice::Kind::builtIn:
            if (auto& p = block.getParameters(); p.indexOf ("engineModel") >= 0)
            {
                const auto i = p.indexOf ("engineModel");
                p.set (i, choice.model == spatialPedal (block.getId()) ? 1.0f : 0.0f);
                parameterEdited (i);
            }
            setSource (ChainBlock::Source::builtIn);
            RecentPedals (settings).add (choice);
            break;
        case PedalChoice::Kind::nam: loadPedalCapture (choice.nam); break;
        case PedalChoice::Kind::openNamFile: chooseNamFile(); break;
        case PedalChoice::Kind::vst3:
            if (choice.plugin) loadPedalPlugin (*choice.plugin, slot);
            break;
        case PedalChoice::Kind::openVstFile: chooseVst3File (slot); break;
        case PedalChoice::Kind::scanPlugins:
            if (requestScan != nullptr) requestScan();
            break;
    }
}

void BlockComponent::loadPedalPlugin (const PluginDescription& plugin, int slot)
{
    if (! isPositiveAndBelow (slot, ChainBlock::maxPlugins))
        return;
    auto* target = controllers[(size_t) slot];
    const auto revision = ++sourceRevision;
    const SafePointer<BlockComponent> card (this);
    const auto stillSelected = [card, revision] { return card != nullptr && card->sourceRevision == revision; };
    const auto activate = [this, plugin]
    {
        setSource (ChainBlock::Source::external);
        RecentPedals (settings).add (PedalChoice::fromPlugin (plugin));
    };
    if (target->isLoaded() && ! target->isBusy() && target->hasSamePlugin (plugin))
        activate();
    else
        target->loadForSelection (plugin, stillSelected, activate);
}

void BlockComponent::chooseVst3File (int slot)
{
    fileChooser = std::make_unique<FileChooser> ("Choose a VST3 for " + block.getInfo().name + " (slot " + String (slot + 1) + ")",
                                                 defaultVst3Folder(), "*.vst3");
    fileChooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles
                                | FileBrowserComponent::canSelectDirectories,
                              [this, slot] (const FileChooser& fc)
                              {
                                  if (fc.getResult() == File())
                                      return;

                                  for (const auto& plugin : library.addPluginFile (fc.getResult()))
                                      if (! plugin.isInstrument)
                                      {
                                          loadPedalPlugin (plugin, slot);
                                          return;
                                      }
                                  status (String::fromUTF8 ("이 파일에서 VST3 이펙트를 찾지 못했습니다."));
                              });
}

void BlockComponent::chooseNamFile()
{
    const auto saved = settings.getValue ("pedalCaptureFolder");
    const auto lastFolder = File::isAbsolutePath (saved) ? File (saved) : File::getSpecialLocation (File::userDocumentsDirectory);

    fileChooser = std::make_unique<FileChooser> ("Choose a NAM capture of the real " + block.getInfo().name, lastFolder, "*.nam");
    fileChooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
                              [this] (const FileChooser& fc)
                              {
                                  const auto file = fc.getResult();

                                  if (file == File())
                                      return;

                                  loadPedalCapture (file);
                              });
}

void BlockComponent::loadPedalCapture (const File& file)
{
    ++sourceRevision;
    auto& nam = block.getNam();
    if (const auto error = nam.load (file); error.isNotEmpty())
    {
        status ("ERROR: " + error);
        return;
    }
    settings.setValue ("pedalCaptureFolder", file.getParentDirectory().getFullPathName());
    RecentPedals (settings).add (PedalChoice::capture (file));
    status (block.getInfo().name + ": " + nam.getName() + " (" + nam.describe() + ")"
            + (nam.hasSampleRateMismatch() ? " - WARNING: trained at another sample rate" : ""));
    setSource (ChainBlock::Source::nam);
}

void BlockComponent::clearNam()
{
    block.getNam().clear();

    if (block.getSource() == ChainBlock::Source::nam)
        block.setSource (ChainBlock::Source::builtIn);

    refresh();
    edited();
}

void BlockComponent::openEditors()
{
    for (auto* c : controllers)
        if (c->isLoaded())
            c->openEditor();
}

void BlockComponent::showMenu (Component* target)
{
    enum { builtIn = 1, scan, trails, authentic, resetParams, clearKnobs, photoAlign, photoReload, photoFolder, togglePhoto,
           namUse, namLoad, namRemove, delayPresetBase = 50, reverbPresetBase = 70,
           slotBase = 100, pluginBase = 1000, knobBase = 100000 };
    enum { loadFile = 1, openEditor, remove };   // per-slot actions: slotBase + slot * 10 + action

    PopupMenu menu;

    menu.addSectionHeader (block.getInfo().name + (block.getInfo().modelOf.isNotEmpty() ? "  (" + block.getInfo().modelOf + ")" : String()));
    if (block.getId() == BlockId::delay && block.getSource() == ChainBlock::Source::builtIn)
    {
        PopupMenu presets;
        for (int i = 0; i < (int) std::size (delayPresets); ++i)
            presets.addItem (delayPresetBase + i, String::fromUTF8 (delayPresets[i].name));
        menu.addSubMenu ("Delay presets", presets);
    }
    if (block.getId() == BlockId::reverb && block.getSource() == ChainBlock::Source::builtIn)
    {
        PopupMenu presets;
        for (int i = 0; i < (int) std::size (reverbPresets); ++i)
            presets.addItem (reverbPresetBase + i, reverbPresets[i].name);
        menu.addSubMenu ("Reverb presets", presets);
    }
    menu.addItem (builtIn, block.getInfo().modelOf.isNotEmpty() ? "Built-in substitute model" : "Built-in effect", true,
                  block.getSource() == ChainBlock::Source::builtIn);

    {
        const auto& nam = block.getNam();
        PopupMenu namMenu;
        namMenu.addItem (namUse, "Use the NAM capture", nam.isLoaded(), block.getSource() == ChainBlock::Source::nam);
        namMenu.addItem (namLoad, "Load .nam file...");
        namMenu.addItem (namRemove, "Remove", nam.isLoaded());
        menu.addSubMenu ("NAM capture" + (nam.isLoaded() ? ": " + nam.getName() : String (" (empty)")), namMenu);
    }

    for (int slot = 0; slot < ChainBlock::maxPlugins; ++slot)
    {
        auto* c = controllers[(size_t) slot];
        PopupMenu slotMenu, plugins;
        addPluginItems (plugins, library, pluginBase + slot * 1000);
        slotMenu.addSubMenu ("Load plug-in", plugins);
        slotMenu.addItem (slotBase + slot * 10 + loadFile, "Load VST3 file...");
        slotMenu.addItem (slotBase + slot * 10 + openEditor, "Open editor", c->isLoaded());
        slotMenu.addItem (slotBase + slot * 10 + remove, "Remove", c->isLoaded());

        const auto name = c->getPluginName();
        menu.addSubMenu ("VST3 slot " + String (slot + 1) + (name.isNotEmpty() ? ": " + name : String (" (empty)")), slotMenu);
    }

    menu.addItem (scan, "Scan for VST3 plug-ins...");

    // Card knobs: tick a hosted parameter to show it as a knob on this block.
    {
        PopupMenu knobMenu;
        auto any = false;

        for (int slot = 0; slot < ChainBlock::maxPlugins; ++slot)
        {
            auto* plugin = controllers[(size_t) slot]->getPlugin();

            if (plugin == nullptr)
                continue;

            PopupMenu params;
            const auto& all = plugin->getParameters();

            for (int i = 0; i < jmin (all.size(), 2000); ++i)
            {
                const auto id = PluginParameters::idOf (*all[i]);
                const auto shown = std::any_of (block.getPluginKnobs().begin(), block.getPluginKnobs().end(),
                                                [&] (const auto& k) { return k.slot == slot && k.paramId == id; });
                params.addItem (knobBase + slot * 10000 + i, all[i]->getName (40), true, shown);
            }

            knobMenu.addSubMenu ("Slot " + String (slot + 1) + ": " + controllers[(size_t) slot]->getPluginName(), params);
            any = true;
        }

        knobMenu.addSeparator();
        knobMenu.addItem (clearKnobs, "Remove all card knobs", ! block.getPluginKnobs().empty());
        menu.addSubMenu ("Card knobs (VST3 parameters, max " + String (ChainBlock::maxPluginKnobs) + ")", knobMenu, any);
    }

    menu.addSeparator();
    menu.addItem (authentic, "VST3 source is a real capture of this pedal", true, block.isMarkedAuthentic());
    menu.addItem (trails, "Trails (let echoes/tail ring out when switched off)", true, block.hasTrails());
    menu.addItem (resetParams, "Reset built-in parameters");

    PopupMenu photoMenu;
    photoMenu.addItem (togglePhoto, "Use custom photo", photo.isLoaded(), preferPhoto);
    photoMenu.addItem (photoAlign, "Align controls to the photo...", usesPhoto());
    photoMenu.addItem (photoReload, "Reload photo");
    photoMenu.addItem (photoFolder, "Open skins folder");
    menu.addSubMenu ("Pedal photo" + String (photo.isLoaded() ? " (" + photo.getFile().getFileName() + ")" : " (none: put " + block.getInfo().key + ".png in the skins folder)"),
                     photoMenu);

    auto options = PopupMenu::Options().withTargetComponent (target != nullptr ? target : &menuButton);
    if (target != nullptr)
        options = options.withTargetScreenArea ({ Desktop::getMousePosition(), { 1, 1 } });
    menu.showMenuAsync (options,
        [safeThis = SafePointer<BlockComponent> (this)] (int result)
        {
            if (safeThis == nullptr || result == 0)
                return;

            auto& self = *safeThis;

            if (isPositiveAndBelow (result - delayPresetBase, (int) std::size (delayPresets)))
            {
                const auto& preset = delayPresets[result - delayPresetBase];
                preset.applyTo (self.block.getParameters(), [&self] (int index)
                {
                    if (self.onParameterEdited != nullptr) self.onParameterEdited (index);
                });
                self.block.setTrails (true);
                self.edited();
                self.refresh();
                self.status (String::fromUTF8 (preset.name) + "  |  TAP: " + preset.sync);
                return;
            }

            if (isPositiveAndBelow (result - reverbPresetBase, (int) std::size (reverbPresets)))
            {
                const auto& preset = reverbPresets[result - reverbPresetBase];
                preset.applyTo (self.block.getParameters(), [&self] (int index)
                {
                    if (self.onParameterEdited != nullptr) self.onParameterEdited (index);
                });
                self.edited();
                self.refresh();
                self.status (preset.name);
                return;
            }

            if (result >= knobBase)
            {
                self.togglePluginKnob ((result - knobBase) / 10000, (result - knobBase) % 10000);
                return;
            }

            if (result == clearKnobs)
            {
                while (! self.block.getPluginKnobs().empty())
                    self.block.removePluginKnob (0);

                self.refresh();
                self.edited();
                return;
            }

            if (result >= pluginBase)
            {
                const auto slot = (result - pluginBase) / 1000;
                const auto types = self.library.getKnownPlugins().getTypes();
                const auto index = (result - pluginBase) % 1000;

                if (isPositiveAndBelow (slot, ChainBlock::maxPlugins) && isPositiveAndBelow (index, types.size()))
                {
                    self.loadPedalPlugin (types.getReference (index), slot);
                }

                return;
            }

            if (result >= slotBase)
            {
                const auto slot = (result - slotBase) / 10;
                auto* c = self.controllers[(size_t) slot];

                switch ((result - slotBase) % 10)
                {
                    case loadFile:   self.chooseVst3File (slot); break;
                    case openEditor: c->openEditor(); break;
                    case remove:
                        c->unload();
                        if (! self.anyPluginLoaded())
                            self.setSource (ChainBlock::Source::builtIn);
                        break;
                    default: break;
                }

                self.refresh();
                return;
            }

            switch (result)
            {
                case builtIn:     self.setSource (ChainBlock::Source::builtIn); break;
                case namUse:      self.setSource (ChainBlock::Source::nam); break;
                case namLoad:     self.chooseNamFile(); break;
                case namRemove:   self.clearNam(); break;
                case scan:        if (self.requestScan != nullptr) self.requestScan(); break;
                case authentic:   self.block.setMarkedAuthentic (! self.block.isMarkedAuthentic()); self.refresh(); self.edited(); break;
                case trails:      self.block.setTrails (! self.block.hasTrails()); self.refresh(); self.edited(); break;
                case resetParams:
                    self.block.getParameters().resetToDefaults ([&self] (int index) { self.parameterEdited (index); });
                    self.refresh();
                    self.edited();
                    break;
                case photoAlign:  self.showPhotoLayoutEditor(); break;
                case togglePhoto:
                    self.preferPhoto = ! self.preferPhoto;
                    self.settings.setValue (self.photoPreference, self.preferPhoto);
                    self.refresh();
                    break;
                case photoReload: self.reloadPhoto(); break;
                case photoFolder: PedalPhoto::getFolder().createDirectory(); PedalPhoto::getFolder().startAsProcess(); break;
                default: break;
            }
        });
}

void BlockComponent::showDetails()
{
    auto panel = std::make_unique<DetailsPanel> (block.getParameters(), [this] (int index) { parameterEdited (index); });
    CallOutBox::launchAsynchronously (std::move (panel), detailsButton.getScreenBounds(), nullptr);
}

void BlockComponent::paintOverChildren (Graphics& g)
{
    if (! photoMode || photoEditor != nullptr)
        return;

    // Name and value of the photo control under the mouse
    const auto& params = block.getParameters();
    Component* hovered = nullptr;
    String text;

    for (const auto& item : photoItems (false))
    {
        auto* c = componentForPhotoItem (item.name);

        if (c == nullptr || ! c->isVisible() || ! (c->isMouseOver (true) || c->isMouseButtonDown (true)))
            continue;

        hovered = c;

        if (item.name == "footswitch")
            text = block.getInfo().name + ": " + (block.isEnabled() ? "ON" : "OFF");
        else if (item.name == "order")
            text = "Order: " + orderButton.getButtonText();
        else if (const auto index = params.indexOf (item.name); index >= 0)
        {
            const auto& spec = params.spec (index);
            String value;

            if (auto* s = dynamic_cast<Slider*> (c))
                value = s->getTextFromValue (s->getValue());
            else if (auto* box = dynamic_cast<ComboBox*> (c))
                value = box->getText();
            else
                value = params.get (index) >= 0.5f ? "ON" : "OFF";

            text = spec.name + ": " + value;
        }
    }

    if (hovered == nullptr || text.isEmpty())
        return;

    const auto r = hovered->getBounds().toFloat();
    const auto font = FontOptions (12.0f, Font::bold);
    const auto width = jmin ((float) getWidth() - 8.0f, GlyphArrangement::getStringWidth (Font (font), text) + 14.0f);
    auto box = Rectangle<float> (width, 18.0f).withCentre ({ r.getCentreX(), r.getY() - 11.0f });

    if (box.getY() < (float) headerHeight + 22.0f)
        box.setY (r.getBottom() + 2.0f);

    box = box.constrainedWithin (getLocalBounds().toFloat().reduced (4.0f));
    g.setColour (Colours::black.withAlpha (0.85f));
    g.fillRoundedRectangle (box, 4.0f);
    g.setColour (Theme::accent);
    g.drawRoundedRectangle (box, 4.0f, 1.0f);
    g.setColour (Colours::white);
    g.setFont (font);
    g.drawFittedText (text, box.toNearestInt(), Justification::centred, 1, 0.8f);
}

bool BlockComponent::usesPhoto() const
{
    return preferPhoto && photo.isLoaded() && block.getSource() == ChainBlock::Source::builtIn
        && ! usesSpatialPedal (block.getParameters());
}

void BlockComponent::applyPhotoMode (bool on)
{
    photoMode = on;

    for (auto& knob : knobs)
    {
        if (knob.slider == nullptr)
            continue;

        knob.slider->getProperties().set ("photo", on);
        knob.slider->setTextBoxStyle (on ? Slider::NoTextBox : Slider::TextBoxBelow, false, 64, 15);
    }

    for (auto& s : sections)
    {
        s.button->setHotspot (on);
        s.button->setTooltip (on ? block.getParameters().spec (s.paramIndex).name : String());
    }

    footSwitch.setStomp (! on);
    footSwitch.setHotspot (on);

    for (const auto& item : photoItems (false))
        if (auto* c = componentForPhotoItem (item.name))
        {
            c->removeMouseListener (&hoverRepaint);

            if (on)
                c->addMouseListener (&hoverRepaint, true);
        }

    // Choices sit on the photo's toggle switches: the box is invisible but still clickable,
    // its value is printed next to it (see paint).
    for (auto& knob : knobs)
        if (knob.choice != nullptr)
            knob.choice->setAlpha (on ? 0.01f : 1.0f);

    orderButton.setAlpha (on ? 0.01f : 1.0f);

    if (! on)
        photoEditor.reset();
}

Rectangle<float> BlockComponent::photoToLocal (Rectangle<float> n) const
{
    return { photoArea.getX() + n.getX() * photoArea.getWidth(), photoArea.getY() + n.getY() * photoArea.getHeight(),
             n.getWidth() * photoArea.getWidth(), n.getHeight() * photoArea.getHeight() };
}

std::vector<PhotoLayoutEditor::Item> BlockComponent::photoItems (bool defaults) const
{
    // Default spots for a pedal not aligned yet: knobs in rows at the top, the switches at
    // the bottom with their LEDs above them. Sizes are relative to the photo's width.
    const auto aspect = photo.getAspect();
    auto square = [aspect] (float cx, float cy, float w) { return Rectangle<float> (w, w * aspect).withCentre ({ cx, cy }); };

    std::vector<PhotoLayoutEditor::Item> items;
    auto add = [&] (const String& name, const String& label, Rectangle<float> fallback, bool round)
    {
        items.push_back ({ name, label, defaults ? fallback : photo.getControl (name, fallback), round });
    };

    const auto& params = block.getParameters();
    int rotaries = 0;

    for (const auto& k : knobs)
        rotaries += k.onPhoto && k.slider != nullptr ? 1 : 0;

    const auto perRow = jmax (1, jmin (3, rotaries));
    int cell = 0, choice = 0;

    for (const auto& k : knobs)
    {
        if (! k.onPhoto)
            continue;

        const auto& spec = params.spec (k.paramIndex);

        if (k.slider != nullptr)
        {
            const auto row = cell / perRow, col = cell % perRow;
            add (spec.id, spec.name, square ((float) (col + 1) / (float) (perRow + 1), 0.14f + 0.16f * (float) row * aspect / 0.55f, 0.22f), true);
            items.back().pointer = defaults ? 0.5f : photo.getPointer (spec.id);
            ++cell;
        }
        else
        {
            add (spec.id, spec.name, Rectangle<float> (0.15f, 0.48f + 0.07f * (float) choice++, 0.7f, 0.06f), false);
        }
    }

    const auto switches = (int) sections.size() + 1;

    for (size_t i = 0; i < sections.size(); ++i)
    {
        const auto x = (float) (i + 1) / (float) (switches + 1);
        const auto& id = params.spec (sections[i].paramIndex).id;
        add (id, params.spec (sections[i].paramIndex).name, square (x, 0.86f, 0.18f), true);
        add (id + ".led", params.spec (sections[i].paramIndex).name + " LED", square (x, 0.74f, 0.05f), true);
    }

    const auto x = (float) switches / (float) (switches + 1);
    add ("footswitch", "On/Off", square (sections.empty() ? 0.5f : x, 0.86f, 0.2f), true);
    add ("led", "LED", square (sections.empty() ? 0.5f : x, 0.74f, 0.05f), true);

    if (orderParam >= 0)
        add ("order", "Order", Rectangle<float> (0.4f, 0.62f, 0.2f, 0.06f), false);

    return items;
}

Component* BlockComponent::componentForPhotoItem (const String& name)
{
    if (name == "footswitch")
        return &footSwitch;

    if (name == "order")
        return &orderButton;

    const auto& params = block.getParameters();

    for (auto& k : knobs)
        if (params.spec (k.paramIndex).id == name)
            return k.slider != nullptr ? static_cast<Component*> (k.slider.get()) : static_cast<Component*> (k.choice.get());

    for (auto& s : sections)
        if (params.spec (s.paramIndex).id == name)
            return s.button.get();

    return nullptr;   // LEDs are painted
}

void BlockComponent::showPhotoLayoutEditor()
{
    if (! photoMode)
        return;

    photoEditor = std::make_unique<PhotoLayoutEditor> (photoArea, photoItems (false), [this] { return photoItems (true); },
        [safeThis = SafePointer<BlockComponent> (this)] (const std::vector<PhotoLayoutEditor::Item>* result)
        {
            if (safeThis == nullptr)
                return;

            if (result != nullptr)
            {
                for (const auto& item : *result)
                {
                    safeThis->photo.setControl (item.name, item.normalised);

                    if (item.pointer >= 0.0f)
                        safeThis->photo.setPointer (item.name, item.pointer);
                }

                safeThis->photo.saveLayout();
            }

            // Deleting the editor from inside its own button callback: defer it.
            MessageManager::callAsync ([safeThis]
            {
                if (safeThis == nullptr)
                    return;

                safeThis->photoEditor.reset();
                safeThis->resized();
                safeThis->repaint();
            });
        });

    addAndMakeVisible (*photoEditor);
    photoEditor->setBounds (getLocalBounds());
}

void BlockComponent::reloadPhoto()
{
    loadedPhotoKey.clear();
    refresh();
}

void BlockComponent::paint (Graphics& g)
{
    const auto& skin = pedalLook.skin;

    if (photoMode)
    {
        // The photo is the pedal: a plain card behind it
        g.setColour (Theme::panel);
        g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (1.0f), 10.0f);
        g.setColour (block.isEnabled() ? skin.led.withAlpha (0.7f) : Theme::panelBorder);
        g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1.0f), 10.0f, block.isEnabled() ? 2.0f : 1.0f);
    }
    else
    {
        paintPedalEnclosure (g, getLocalBounds().toFloat(), skin, block.isEnabled(),
                             block.getSource() == ChainBlock::Source::builtIn ? faceplate : Image(), appearance.tint);
    }

    auto header = getLocalBounds().toFloat().reduced (1).removeFromTop ((float) headerHeight + 20);
    if (photoMode)
    {
        g.setColour (Colour (0xff161a1e).interpolatedWith (appearance.tint, appearance.tint.isTransparent() ? 0.0f : 0.3f));
        g.fillRoundedRectangle (header, 8);
    }
    else
    {
        paintPedalLogo (g, nameLabel.getBounds().toFloat(), skin);
        g.setColour (skin.text.withAlpha (0.27f));
        g.drawHorizontalLine ((int) header.getBottom(), header.getX() + 12, header.getRight() - 12);
        if (! controlArea.isEmpty())
        {
            const auto lightFace = skin.text.getPerceivedBrightness() < 0.5f;
            const auto surface = lightFace ? skin.face.brighter (0.10f) : skin.face.darker (0.22f);
            g.setGradientFill (ColourGradient (surface.withAlpha (0.60f), controlArea.getTopLeft(),
                                               surface.withAlpha (0.90f), controlArea.getBottomLeft(), false));
            g.fillRoundedRectangle (controlArea, 6);
            g.setColour (skin.text.withAlpha (0.13f));
            g.drawRoundedRectangle (controlArea.reduced (0.5f), 6, 1);
        }
    }

    if (photoMode)
    {
        // Bypassed: the photo a little darker
        g.setOpacity (1.0f);
        g.drawImage (photo.getImage(), photoArea, RectanglePlacement::stretchToFit);

        if (! block.isEnabled())
        {
            g.setColour (Theme::panel.withAlpha (0.35f));
            g.drawImage (photo.getImage(), photoArea, RectanglePlacement::stretchToFit, true);
        }

        // Light the LEDs in the photo: the pedal's own and one per internal footswitch
        auto glow = [&] (const String& name, bool lit)
        {
            if (! lit)
                return;

            const auto led = photoToLocal (photo.getControl (name, {}));

            if (led.isEmpty())
                return;

            const auto c = led.getCentre();
            const auto r = jmax (led.getWidth(), 6.0f);
            g.setGradientFill (ColourGradient (skin.led.withAlpha (0.95f), c.x, c.y, skin.led.withAlpha (0.0f), c.x + r * 1.6f, c.y, true));
            g.fillEllipse (Rectangle<float> (r * 3.2f, r * 3.2f).withCentre (c));
            g.setColour (skin.led.brighter (0.6f));
            g.fillEllipse (Rectangle<float> (r * 0.7f, r * 0.7f).withCentre (c));
        };

        for (const auto& item : photoItems (false))
            if (item.name == "led")
                glow (item.name, block.isEnabled());
            else if (item.name.endsWith (".led"))
                glow (item.name, block.isEnabled() && block.getParameters().get (block.getParameters().indexOf (item.name.upToLastOccurrenceOf (".led", false, false))) >= 0.5f);

        // Turn the knobs: the knob's disc is cut from the photo and drawn rotated from where
        // it points in the photo to where the parameter is.
        const auto& image = photo.getImage();

        for (const auto& knob : knobs)
        {
            if (knob.slider == nullptr || ! knob.onPhoto || ! knob.slider->isVisible())
                continue;

            const auto& id = block.getParameters().spec (knob.paramIndex).id;
            const auto n = photo.getControl (id, {});
            const auto dest = knob.slider->getBounds().toFloat();

            if (n.isEmpty() || dest.isEmpty())
                continue;

            const auto proportion = (float) knob.slider->valueToProportionOfLength (knob.slider->getValue());
            const auto turn = (proportion - photo.getPointer (id)) * PhotoLayoutEditor::knobSweep;
            const auto src = Rectangle<float> (n.getX() * (float) image.getWidth(), n.getY() * (float) image.getHeight(),
                                               n.getWidth() * (float) image.getWidth(), n.getHeight() * (float) image.getHeight()).toNearestInt();

            Graphics::ScopedSaveState state (g);
            Path disc;
            disc.addEllipse (dest);
            g.reduceClipRegion (disc);
            g.addTransform (AffineTransform::rotation (turn, dest.getCentreX(), dest.getCentreY()));
            g.drawImage (image, dest.toNearestInt().getX(), dest.toNearestInt().getY(), dest.toNearestInt().getWidth(), dest.toNearestInt().getHeight(),
                         src.getX(), src.getY(), src.getWidth(), src.getHeight());

            if (photo.needsIndexLine (id))
            {
                // Drawn where the photo's knob points (angle 0 = noon); the rotation above turns it with the knob
                const auto c = dest.getCentre();
                const auto angle = (photo.getPointer (id) - 0.5f) * PhotoLayoutEditor::knobSweep;
                g.setColour (Colours::black.withAlpha (0.8f));
                g.drawLine (Line<float> (c.getPointOnCircumference (dest.getWidth() * 0.1f, angle),
                                         c.getPointOnCircumference (dest.getWidth() * 0.42f, angle)), jmax (2.0f, dest.getWidth() * 0.07f));
            }
        }
    }

    if (block.getSource() == ChainBlock::Source::nam && ! block.getNam().isLoaded())
    {
        g.setColour (skin.text);
        g.setFont (FontOptions (12.0f));
        g.drawFittedText ("No NAM capture:\n... > NAM capture > Load", getLocalBounds().reduced (14, 70), Justification::centred, 3);
    }

    if (block.getSource() == ChainBlock::Source::external && pluginKnobViews.empty() && anyPluginLoaded())
    {
        g.setColour (skin.text);
        g.setFont (FontOptions (12.0f));
        g.drawFittedText ("No card knobs yet:\n... > Card knobs", getLocalBounds().reduced (14, 70), Justification::centred, 3);
    }
}

void BlockComponent::resized()
{
    auto area = getLocalBounds().reduced (10, 8);
    area.removeFromTop (2);

    auto header = area.removeFromTop (25);
    menuButton.setBounds (header.removeFromRight (28).withHeight (24));
    swapButton.setBounds (header.removeFromRight (44).reduced (2, 0).withHeight (24));
    nameLabel.setBounds (header.reduced (2, 0));
    auto sourceRow = area.removeFromTop (16);
    if (photoMode)
    {
        const auto edit = sourceRow.removeFromRight (40);
        detailsButton.setBounds (edit);
        editorButton.setBounds (edit);
    }
    sourceLabel.setBounds (sourceRow);
    area.removeFromTop (8);
    controlArea = {};

    if (photoMode)
    {
        photoArea = photo.fitInto (getLocalBounds().toFloat().withTrimmedTop ((float) headerHeight + 22.0f).reduced (6.0f));

        for (const auto& item : photoItems (false))
            if (auto* c = componentForPhotoItem (item.name))
                c->setBounds (photoToLocal (item.normalised).toNearestInt());

        if (photoEditor != nullptr)
            photoEditor->setBounds (getLocalBounds());

        return;
    }

    auto footer = area.removeFromBottom (36);
    if (detailsButton.isVisible() || editorButton.isVisible())
    {
        const auto edit = footer.removeFromRight (jlimit (38, 50, footer.getWidth() / 3)).reduced (0, 3);
        detailsButton.setBounds (edit);
        editorButton.setBounds (edit);
        footer.removeFromRight (6);
    }
    footSwitch.setBounds (footer);
    area.removeFromBottom (4);

    // Internal footswitches (+ order) above the main one
    if (! sections.empty() && sections.front().button->isVisible())
    {
        auto row = area.removeFromBottom (24);
        const auto parts = (int) sections.size() + (orderParam >= 0 ? 1 : 0);
        const auto w = (row.getWidth() - 4 * (parts - 1)) / parts;

        for (auto& s : sections)
        {
            s.button->setBounds (row.removeFromLeft (w));
            row.removeFromLeft (4);
        }

        if (orderParam >= 0)
            orderButton.setBounds (row);

        area.removeFromBottom (4);
    }

    area.removeFromBottom (6);
    auto columns = area.getWidth() >= 190 ? 3 : 2;

    if (block.getSource() == ChainBlock::Source::nam)
    {
        if (block.getNam().hasDriveControls())
        {
            const auto width = area.getWidth() / 3;
            for (size_t i = 0; i < namControls.size(); ++i)
            {
                auto control = area.removeFromLeft (width);
                control = control.withSizeKeepingCentre (control.getWidth(), jmin (control.getHeight(), 110));
                namControlLabels[i].setBounds (control.removeFromTop (14));
                namControls[i].setBounds (control);
            }
        }
        auto r = area.withSizeKeepingCentre (jmin (area.getWidth(), 110), jmin (area.getHeight(), 110));
        namTrimLabel.setBounds (r.removeFromTop (14));
        namTrim.setBounds (r);
        return;
    }

    if (block.getSource() == ChainBlock::Source::external)
    {
        // VST3 card knobs instead of the built-in ones
        const auto n = (int) pluginKnobViews.size();
        const auto rows = jmax (1, (n + columns - 1) / columns);
        const auto h = jmin (110, area.getHeight() / rows);
        const auto w = area.getWidth() / columns;

        for (int i = 0; i < n; ++i)
        {
            auto r = Rectangle<int> (area.getX() + (i % columns) * w, area.getY() + (i / columns) * h, w, h).reduced (1);
            pluginKnobViews[(size_t) i].label->setBounds (r.removeFromTop (14));
            pluginKnobViews[(size_t) i].slider->setBounds (r);
        }

        return;
    }

    // Knobs: choices take a full row, rotaries share rows (3 per row if there is room).
    int choiceRows = 0, rotaries = 0;

    for (const auto& k : knobs)
        if (k.onCard)
            (k.choice != nullptr ? choiceRows : rotaries) += 1;

    columns = (rotaries == 3 || rotaries >= 5) ? 3 : 2;
    const auto rotaryRows = (rotaries + columns - 1) / columns;
    const auto choiceH = 32;
    const auto rotaryH = rotaryRows > 0 ? jlimit (0, 77, (area.getHeight() - choiceRows * choiceH) / rotaryRows) : 0;
    controlArea = area.withHeight (choiceRows * choiceH + rotaryRows * rotaryH).toFloat().expanded (2, 2);
    const auto cellW = area.getWidth() / columns;
    int cell = 0;

    for (auto& knob : knobs)
    {
        if (! knob.onCard)
            continue;

        if (knob.choice != nullptr)
        {
            auto r = area.removeFromTop (choiceH);
            knob.label->setBounds (r.removeFromLeft (jmin (44, r.getWidth() / 3)));
            knob.choice->setBounds (r.reduced (2, 3));
            continue;
        }

        const auto row = cell / columns, col = cell % columns;
        auto r = Rectangle<int> (area.getX() + col * cellW, area.getY() + row * rotaryH, cellW, rotaryH).reduced (1);
        knob.label->setBounds (r.removeFromTop (16));
        knob.slider->setBounds (r);
        ++cell;
    }
}

//==============================================================================
DualAmpComponent::DualAmpComponent (AmpSection& a, std::array<PluginSlotController*, AmpSection::numAmps> c,
                                    PluginLibrary& lib, std::function<void()> onScanRequest)
    : ChainUnitComponent (numBlocks), amp (a), controllers (c), library (lib), requestScan (std::move (onScanRequest))
{
    setLookAndFeel (&pedalLook);
    titleLabel.setText ("DUAL AMP", dontSendNotification);
    titleLabel.setVisible (false);   // the painted faceplate carries the name
    titleLabel.setFont (FontOptions (15.0f, Font::bold));
    titleLabel.setColour (Label::textColourId, Theme::text);
    titleLabel.setInterceptsMouseClicks (false, false);
    addChildComponent (titleLabel);

    addAndMakeVisible (makeSmallLabel (infoLabel, {}, ampSkin().text.withAlpha (0.65f), Justification::centredLeft));

    menuButton.setWantsKeyboardFocus (false);
    menuButton.onClick = [this] { showMenu(); };
    addAndMakeVisible (menuButton);

    for (int i = 0; i < AmpSection::numAmps; ++i)
    {
        auto& ch = channels[(size_t) i];
        const auto onParam = i == 0 ? AmpSection::aOn : AmpSection::bOn;
        const auto levelParam = i == 0 ? AmpSection::aLevel : AmpSection::bLevel;
        const auto panParam = i == 0 ? AmpSection::aPan : AmpSection::bPan;
        const auto inputParam = i == 0 ? AmpSection::aInput : AmpSection::bInput;
        const auto cabParam = i == 0 ? AmpSection::aCab : AmpSection::bCab;

        addAndMakeVisible (makeSmallLabel (ch.title, i == 0 ? "AMP A" : "AMP B", ampSkin().text.withAlpha (0.7f)));
        ch.title.setFont (FontOptions (12.0f, Font::bold));

        ch.pluginName.setFont (FontOptions (15.0f, Font::bold));
        ch.pluginName.setJustificationType (Justification::centred);
        ch.pluginName.setColour (Label::textColourId, Theme::text);
        ch.pluginName.setInterceptsMouseClicks (false, false);
        addAndMakeVisible (ch.pluginName);

        ch.editorButton.setWantsKeyboardFocus (false);
        ch.editorButton.onClick = [this, i] { controllers[(size_t) i]->openEditor(); };
        addAndMakeVisible (ch.editorButton);

        auto setupKnob = [this, &ch] (Slider& s, Label& label, int param)
        {
            ch.menuTriggers.push_back (std::make_unique<RightClickTrigger> (s, [this, &s, param]
            {
                if (onKnobMenu != nullptr)
                    onKnobMenu (AmpSection::key, amp.getParameters().spec (param).id, amp.getParameters().spec (param).name, s);
            }));

            configureSlider (s, amp.getParameters().spec (param), Slider::RotaryHorizontalVerticalDrag);
            s.setColour (Slider::rotarySliderFillColourId, ampSkin().accent);
            s.setColour (Slider::thumbColourId, ampSkin().accent.brighter (0.3f));
            s.onValueChange = [this, &s, param]
            {
                amp.getParameters().set (param, (float) s.getValue());
                if (onParameterEdited != nullptr) onParameterEdited (param);
                edited();
            };
            addAndMakeVisible (s);
            addAndMakeVisible (makeSmallLabel (label, amp.getParameters().spec (param).name.fromFirstOccurrenceOf (" ", false, false),
                                               ampSkin().text.withAlpha (0.75f)));
        };

        setupKnob (ch.input, ch.inputLabel, inputParam);
        setupKnob (ch.level, ch.levelLabel, levelParam);
        setupKnob (ch.pan, ch.panLabel, panParam);

        ch.cabName.setFont (FontOptions (12.0f));
        ch.cabName.setJustificationType (Justification::centredLeft);
        ch.cabName.setInterceptsMouseClicks (false, false);
        addAndMakeVisible (ch.cabName);

        ch.cabSwitch = std::make_unique<FootSwitch> (String::fromUTF8 ("캐비닛"));
        ch.cabSwitch->setAccent (ampSkin().accent);
        ch.cabSwitch->setTooltip (String::fromUTF8 ("캐비닛 IR 켜기·끄기 (씬마다 기억)"));
        ch.editorButton.setTooltip (String::fromUTF8 ("플러그인 화면 열기"));
        ch.cabSwitch->onClick = [this, cabParam]
        {
            auto& p = amp.getParameters();
            p.set (cabParam, p.get (cabParam) >= 0.5f ? 0.0f : 1.0f);
            if (onParameterEdited != nullptr) onParameterEdited (cabParam);
            edited();
            refresh();
        };
        addAndMakeVisible (*ch.cabSwitch);

        ch.onSwitch = std::make_unique<FootSwitch> (i == 0 ? "A" : "B");
        ch.onSwitch->setAccent (ampSkin().accent);
        ch.onSwitch->onClick = [this, onParam]
        {
            auto& p = amp.getParameters();
            p.set (onParam, p.get (onParam) >= 0.5f ? 0.0f : 1.0f);
            if (onParameterEdited != nullptr) onParameterEdited (onParam);
            edited();
            refresh();
        };
        addAndMakeVisible (*ch.onSwitch);
    }

    footSwitch.setAccent (pedalLook.skin.led);
    footSwitch.setStomp (true);
    footSwitch.setTitle ("Dual Amp bypass");
    footSwitch.onClick = [this]
    {
        if (onToggle != nullptr) onToggle(); else amp.setEnabled (! amp.isEnabled());
        refresh();
        edited();
    };
    addAndMakeVisible (footSwitch);
    loadAmpPhotos();

    refresh();
}

void DualAmpComponent::refresh()
{
    for (int i = 0; i < AmpSection::numAmps; ++i)
    {
        auto& ch = channels[(size_t) i];
        const auto& nam = amp.getNam (i);
        const auto name = nam.isLoaded() ? "NAM: " + nam.getName() : controllers[(size_t) i]->getPluginName();
        const auto* plugin = controllers[(size_t) i]->getPlugin();
        channelTints[(size_t) i] = nam.isLoaded() ? modelTint (nam.getFile().getFullPathName(), true)
                                  : plugin != nullptr ? modelTint (plugin->getName(), false) : Colour();
        ch.pluginName.setText (name.isNotEmpty() ? name : String ("(empty)"), dontSendNotification);
        ch.pluginName.setColour (Label::textColourId, nam.hasSampleRateMismatch() ? Theme::danger
                                                      : name.isNotEmpty() ? ampSkin().text : ampSkin().text.withAlpha (0.5f));
        ch.pluginName.setTooltip (nam.isLoaded() ? nam.getFile().getFullPathName() + "\n" + nam.describe() : String());
        ch.editorButton.setEnabled (! nam.isLoaded() && controllers[(size_t) i]->isLoaded() && ! controllers[(size_t) i]->isBusy());
        ch.onSwitch->setToggleState (amp.isAmpOn (i), dontSendNotification);

        const auto& cab = amp.getCabinet (i);
        ch.cabName.setText (cab.isLoaded() ? "IR: " + cab.getName() : String ("No cab IR"), dontSendNotification);
        ch.cabName.setColour (Label::textColourId, ampSkin().text.withAlpha (cab.isLoaded() && amp.isCabOn (i) ? 0.9f : 0.5f));
        ch.cabName.setTooltip (cab.isLoaded() ? cab.getFile().getFullPathName() : String());
        ch.cabSwitch->setToggleState (cab.isLoaded() && amp.isCabOn (i), dontSendNotification);

        auto& p = amp.getParameters();
        if (! ch.input.isMouseButtonDown()) ch.input.setValue (p.get (i == 0 ? AmpSection::aInput : AmpSection::bInput), dontSendNotification);
        if (! ch.level.isMouseButtonDown()) ch.level.setValue (p.get (i == 0 ? AmpSection::aLevel : AmpSection::bLevel), dontSendNotification);
        if (! ch.pan.isMouseButtonDown())   ch.pan.setValue (p.get (i == 0 ? AmpSection::aPan : AmpSection::bPan), dontSendNotification);
    }

    String info = "A / B in parallel";

    if (amp.getNam (0).hasSampleRateMismatch() || amp.getNam (1).hasSampleRateMismatch())
        info = "WARNING: a NAM model was trained at another sample rate";

    if (const auto latency = amp.getLatencySamples(); latency > 0)
        info << " · latency " << latency << " smp";

    if (amp.isAnyOutputHeld())
        info << " - restoring state (muted)";

    infoLabel.setText (info, dontSendNotification);
    footSwitch.setToggleState (amp.isEnabled(), dontSendNotification);
    repaint();
}

void DualAmpComponent::chooseAmpNam (int index)
{
    chooseFile ("Choose a NAM model", "*.nam", [safe = SafePointer<DualAmpComponent> (this), index] (const File& file)
    {
        if (safe != nullptr && safe->onLoadModel != nullptr)
            safe->onLoadModel (index, file);
    });
}

void DualAmpComponent::chooseCabinetIr (int index)
{
    chooseFile ("Choose a cabinet impulse response", "*.wav;*.aif;*.aiff",
                [safe = SafePointer<DualAmpComponent> (this), index] (const File& file)
    {
        if (safe != nullptr && safe->onLoadCabinet != nullptr)
            safe->onLoadCabinet (index, file);
    });
}

void DualAmpComponent::chooseAmpVst3 (int index)
{
    fileChooser = std::make_unique<FileChooser> ("Choose the amp VST3", defaultVst3Folder(), "*.vst3");
    fileChooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles
                              | FileBrowserComponent::canSelectDirectories,
                              [safe = SafePointer<DualAmpComponent> (this), index] (const FileChooser& chooser)
    {
        if (safe != nullptr && chooser.getResult() != File())
        {
            if (safe->onPluginChosen != nullptr) safe->onPluginChosen (index);
            safe->controllers[(size_t) index]->loadFile (chooser.getResult());
        }
    });
}

void DualAmpComponent::showMenu (Component* target)
{
    enum { scan = 1, store, recall, reloadOnPreset, reloadPhotos, openSkins, slotBase = 100, pluginBase = 1000 };
    enum { loadFile = 1, remove, loadNam, removeNam, loadIr, removeIr };

    PopupMenu menu;
    menu.addSectionHeader ("Dual amp");

    for (int i = 0; i < AmpSection::numAmps; ++i)
    {
        auto* c = controllers[(size_t) i];
        PopupMenu ampMenu, plugins;
        addPluginItems (plugins, library, pluginBase + i * 1000);
        ampMenu.addItem (slotBase + i * 10 + loadNam, "Load NAM model (.nam)...");
        ampMenu.addItem (slotBase + i * 10 + removeNam, "Remove NAM model", amp.getNam (i).isLoaded());
        ampMenu.addSeparator();
        ampMenu.addSubMenu ("Load VST3 plug-in", plugins);
        ampMenu.addItem (slotBase + i * 10 + loadFile, "Load VST3 file...");
        ampMenu.addItem (slotBase + i * 10 + remove, "Remove VST3", c->isLoaded());
        ampMenu.addSeparator();
        ampMenu.addItem (slotBase + i * 10 + loadIr, "Load cabinet IR (.wav)...");
        ampMenu.addItem (slotBase + i * 10 + removeIr, "Remove cabinet IR", amp.getCabinet (i).isLoaded());
        menu.addSubMenu (i == 0 ? "Amp A" : "Amp B", ampMenu);
    }

    menu.addItem (scan, "Scan for VST3 plug-ins...");
    menu.addItem (reloadPhotos, "Reload amp photos (ampA / ampB / amp in the skins folder)");
    menu.addItem (openSkins, "Open skins folder");
    menu.addSeparator();
    menu.addItem (store, "Store Amp A state (test)", controllers[0]->isLoaded() && ! controllers[0]->isBusy());
    menu.addItem (recall, "Recall stored Amp A state (test)", controllers[0]->isLoaded() && ! controllers[0]->isBusy());
    menu.addSeparator();
    menu.addItem (reloadOnPreset, "Reload amps on preset change (use if Tone Models do not switch)",
                  setReloadOnPresetChange != nullptr,
                  getReloadOnPresetChange != nullptr && getReloadOnPresetChange());

    auto options = PopupMenu::Options().withTargetComponent (target != nullptr ? target : &menuButton);
    if (target != nullptr)
        options = options.withTargetScreenArea ({ Desktop::getMousePosition(), { 1, 1 } });
    menu.showMenuAsync (options,
        [safeThis = SafePointer<DualAmpComponent> (this)] (int result)
        {
            if (safeThis == nullptr || result == 0)
                return;

            auto& self = *safeThis;

            if (result == reloadPhotos) { self.loadAmpPhotos(); return; }
            if (result == openSkins)    { PedalPhoto::getFolder().createDirectory(); PedalPhoto::getFolder().startAsProcess(); return; }

            if (result >= pluginBase)
            {
                const auto ampIndex = (result - pluginBase) / 1000;
                const auto index = (result - pluginBase) % 1000;
                const auto types = self.library.getKnownPlugins().getTypes();

                if (isPositiveAndBelow (ampIndex, AmpSection::numAmps) && isPositiveAndBelow (index, types.size()))
                {
                    if (self.onPluginChosen != nullptr) self.onPluginChosen (ampIndex);
                    self.controllers[(size_t) ampIndex]->load (types.getReference (index));
                }

                return;
            }

            if (result >= slotBase)
            {
                const auto ampIndex = (result - slotBase) / 10;
                auto* c = self.controllers[(size_t) ampIndex];

                const auto action = (result - slotBase) % 10;

                if (action == loadNam) self.chooseAmpNam (ampIndex);
                else if (action == loadIr) self.chooseCabinetIr (ampIndex);
                else if (action == removeNam)
                {
                    if (self.onClearModel != nullptr) self.onClearModel (ampIndex);
                }
                else if (action == removeIr)
                {
                    if (self.onClearCabinet != nullptr) self.onClearCabinet (ampIndex);
                }
                else if (action == loadFile) self.chooseAmpVst3 (ampIndex);
                else
                {
                    c->unload();
                }

                return;
            }

            switch (result)
            {
                case scan:   if (self.requestScan != nullptr) self.requestScan(); break;
                case store:  if (self.onStoreState != nullptr) self.onStoreState(); break;
                case recall: if (self.onRecallState != nullptr) self.onRecallState(); break;
                case reloadOnPreset:
                    if (self.setReloadOnPresetChange != nullptr && self.getReloadOnPresetChange != nullptr)
                        self.setReloadOnPresetChange (! self.getReloadOnPresetChange());
                    break;
                default: break;
            }
        });
}

void DualAmpComponent::chooseFile (const String& title, const String& patterns, std::function<void (const File&)> onChosen)
{
    if (! lastCaptureFolder.isDirectory())
        lastCaptureFolder = File::getSpecialLocation (File::userDocumentsDirectory);

    fileChooser = std::make_unique<FileChooser> (title, lastCaptureFolder, patterns);
    fileChooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
                              [safeThis = SafePointer<DualAmpComponent> (this), onChosen] (const FileChooser& fc)
                              {
                                  if (safeThis == nullptr || fc.getResult() == File())
                                      return;

                                  safeThis->lastCaptureFolder = fc.getResult().getParentDirectory();
                                  onChosen (fc.getResult());
                                  safeThis->refresh();
                              });
}

DualAmpComponent::~DualAmpComponent()
{
    setLookAndFeel (nullptr);
}

void DualAmpComponent::loadAmpPhotos()
{
    ampPhotos[0].load ("ampA", { "amp" });
    ampPhotos[1].load ("ampB", { "amp" });
    repaint();
}

bool DualAmpComponent::hasAmpPhoto() const
{
    return std::any_of (ampPhotos.begin(), ampPhotos.end(), [] (const PedalPhoto& p) { return p.isLoaded(); });
}

void DualAmpComponent::paint (Graphics& g)
{
    // Drawn as an amp head like the pedals around it: tolex enclosure, gold faceplate with the
    // script logo, one recessed control panel per amp. A photo, if any, is that amp's nameplate.
    const auto& skin = pedalLook.skin;
    const auto bounds = getLocalBounds().toFloat();
    paintPedalEnclosure (g, bounds, skin, amp.isEnabled());

    g.setColour (skin.faceEdge.withAlpha (0.55f));
    g.drawRoundedRectangle (bounds.reduced (5.0f), 7.0f, 1.2f);

    auto plate = bounds.reduced (8.0f, 7.0f).removeFromTop ((float) headerHeight - 4.0f);
    plate.removeFromRight (36.0f);   // the menu button sits beside the plate
    g.setGradientFill (ColourGradient (skin.accent.brighter (0.25f), plate.getX(), plate.getY(), skin.accent.darker (0.35f), plate.getX(), plate.getBottom(), false));
    g.fillRoundedRectangle (plate, 3.0f);
    g.setColour (Colours::black.withAlpha (0.5f));
    g.drawRoundedRectangle (plate, 3.0f, 1.0f);

    g.setColour (Colour (0xff2a1f12));
    g.setFont (FontOptions ("Segoe Script", plate.getHeight() * 0.78f, Font::bold | Font::italic));
    g.drawText (skin.title, plate.withTrimmedLeft (14.0f), Justification::centredLeft, false);

    for (int i = 0; i < 3; ++i)
        g.fillRect (Rectangle<float> (plate.getX() + 3.0f, plate.getY() + 5.0f + 4.0f * (float) i, 3.0f, 2.0f));

    const auto surface = skin.face.darker (0.22f);

    for (int i = 0; i < AmpSection::numAmps; ++i)
    {
        const auto head = channelHeads[(size_t) i];
        const auto& photo = ampPhotos[(size_t) i];

        if (photo.isLoaded() && ! head.isEmpty())
        {
            Graphics::ScopedSaveState state (g);
            Path clip;
            clip.addRoundedRectangle (head, 6.0f);
            g.reduceClipRegion (clip);
            g.drawImage (photo.getImage(), head, RectanglePlacement::centred | RectanglePlacement::fillDestination);
            g.setGradientFill (ColourGradient (Colours::black.withAlpha (0.25f), head.getX(), head.getY(),
                                               Colours::black.withAlpha (0.72f), head.getX(), head.getBottom(), false));
            g.fillRect (head);
        }

        if (! head.isEmpty())
        {
            g.setColour (skin.text.withAlpha (0.18f));
            g.drawRoundedRectangle (head.reduced (0.5f), 6.0f, 1.0f);
        }

        const auto controls = controlAreas[(size_t) i];
        if (! controls.isEmpty())
        {
            g.setGradientFill (ColourGradient (surface.withAlpha (0.60f), controls.getTopLeft(),
                                               surface.withAlpha (0.90f), controls.getBottomLeft(), false));
            g.fillRoundedRectangle (controls, 6.0f);
            g.setColour (skin.text.withAlpha (0.13f));
            g.drawRoundedRectangle (controls.reduced (0.5f), 6.0f, 1.0f);
        }

        // The loaded model's colour as a small lamp left of its name
        const auto tint = channelTints[(size_t) i];
        const auto name = channels[(size_t) i].pluginName.getBounds().toFloat();
        if (! tint.isTransparent() && ! name.isEmpty())
        {
            const auto textWidth = GlyphArrangement::getStringWidth (channels[(size_t) i].pluginName.getFont(),
                                                                     channels[(size_t) i].pluginName.getText());
            const auto x = name.getCentreX() - jmin (name.getWidth(), textWidth) * 0.5f - 11.0f;
            const auto lamp = Rectangle<float> (7.0f, 7.0f).withCentre ({ jmax (name.getX() + 4.0f, x), name.getCentreY() });
            g.setColour (tint);
            g.fillEllipse (lamp);
            g.setColour (Colours::black.withAlpha (0.5f));
            g.drawEllipse (lamp, 1.0f);
        }
    }
}

void DualAmpComponent::resized()
{
    auto area = getLocalBounds().reduced (10, 8);
    area.removeFromTop (2);

    auto header = area.removeFromTop (headerHeight - 8);
    menuButton.setBounds (header.removeFromRight (30).reduced (0, 1));
    header.removeFromLeft (6);
    titleLabel.setBounds (header);
    infoLabel.setBounds (area.removeFromTop (16));
    area.removeFromTop (4);

    footSwitch.setBounds (area.removeFromBottom (36));
    area.removeFromBottom (6);

    const auto half = area.getWidth() / 2;
    channelAreas[0] = area.withWidth (half).toFloat().reduced (1.0f, 0.0f);
    channelAreas[1] = area.withTrimmedLeft (half).toFloat().reduced (1.0f, 0.0f);

    for (int i = 0; i < AmpSection::numAmps; ++i)
    {
        auto& ch = channels[(size_t) i];
        auto col = (i == 0 ? area.removeFromLeft (half) : area).reduced (3, 0);

        auto head = col.removeFromTop (44);
        channelHeads[(size_t) i] = head.toFloat();
        head.reduce (6, 4);
        ch.title.setBounds (head.removeFromTop (15));
        ch.pluginName.setBounds (head.reduced (12, 0));
        col.removeFromTop (6);

        auto buttons = col.removeFromTop (26);
        ch.cabSwitch->setBounds (buttons.removeFromRight (58));
        buttons.removeFromRight (4);
        ch.editorButton.setBounds (buttons);
        ch.cabName.setBounds (col.removeFromTop (18).withTrimmedLeft (2));
        col.removeFromTop (2);

        ch.onSwitch->setBounds (col.removeFromBottom (26).withSizeKeepingCentre (jmin (col.getWidth(), 96), 26));
        col.removeFromBottom (6);

        controlAreas[(size_t) i] = col.toFloat();
        auto knobs = col.reduced (4, 4);
        const auto w = knobs.getWidth() / 3;

        for (auto [slider, label] : { std::pair { &ch.input, &ch.inputLabel },
                                      std::pair { &ch.level, &ch.levelLabel },
                                      std::pair { &ch.pan, &ch.panLabel } })
        {
            auto cell = slider == &ch.pan ? knobs : knobs.removeFromLeft (w);
            label->setBounds (cell.removeFromTop (14));
            slider->setBounds (cell.withSizeKeepingCentre (cell.getWidth(), jmin (cell.getHeight(), 80)));
        }
    }
}

} // namespace eg
