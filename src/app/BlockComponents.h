#pragma once

#include "PedalSkins.h"
#include "PluginSlotController.h"
#include "core/AmpSection.h"
#include "core/ChainBlock.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace eg
{
class PedalPicker;
struct PedalChoice;

/** Shared colours for the dark UI. assets/engine/engine.html mirrors these in its :root tokens. */
namespace Theme
{
    const juce::Colour background   { 0xff1b1d21 };
    const juce::Colour panel        { 0xff23262b };
    const juce::Colour raised       { 0xff2a2d33 };   // buttons, boxes, editable fields
    const juce::Colour panelBorder  { 0xff34373e };
    const juce::Colour text         { 0xffece7dc };
    const juce::Colour dimText      { 0xff9b968c };
    const juce::Colour ledOff       { 0xff48505e };

    // neoul palette, the same values as the HTML screen (assets/engine/engine.html) in its dark theme.
    // One accent for "selected / on" everywhere (cream, like an amp's chicken-head knobs).
    const juce::Colour accent       { 0xffeadfbf };
    const juce::Colour accentInk    { 0xff1b1d21 };   // text on an accent fill
    const juce::Colour accentSoft   { 0xff33312b };   // surface of a selected card

    // Status colours: never used for selection.
    const juce::Colour danger       { 0xffe5584d };   // clipping, errors, recording
    const juce::Colour dangerFill   { 0xffc8643a };   // panic, mute and record when engaged
    const juce::Colour warn         { 0xffe8b04b };
    const juce::Colour ok           { 0xff9cc3a0 };

    constexpr float controlRadius = 8.0f;
    constexpr float cardRadius = 10.0f;
    const juce::Colour external     { 0xff8e7cf0 };   // marks VST3-hosted blocks
    const juce::Colour substitute   { 0xffd9a441 };   // marks "not the real pedal"

    juce::Colour accentFor (BlockId);
    juce::Colour sceneAccent (int sceneIndex);
    const juce::Colour ampAccent    { 0xffd88a3a };
}

/** Footswitch-style ON/OFF button with an LED; optionally labelled (e.g. "Boost"). */
class FootSwitch final : public juce::Button
{
public:
    explicit FootSwitch (juce::String labelText = {}) : juce::Button ("footswitch"), label (std::move (labelText))
    {
        setWantsKeyboardFocus (false);
    }

    void setAccent (juce::Colour c) { accent = c; repaint(); }
    /** Drawn as a metal stomp switch with its bypass state (main pedal switch). */
    void setStomp (bool shouldLookLikeStomp) { stomp = shouldLookLikeStomp; repaint(); }
    /** Invisible over a pedal photo (only hover / press feedback); the card draws the LED. */
    void setHotspot (bool shouldBeHotspot) { hotspot = shouldBeHotspot; repaint(); }
    void paintButton (juce::Graphics&, bool highlighted, bool down) override;

private:
    bool stomp = false, hotspot = false;
    juce::Colour accent { juce::Colours::green };
    juce::String label;
};

/** Calls a function when the component it listens to is right-clicked (e.g. a knob's MIDI menu). */
class RightClickTrigger final : public juce::MouseListener
{
public:
    RightClickTrigger (juce::Component& c, std::function<void()> fn) : target (c), onRightClick (std::move (fn))
    {
        target.addMouseListener (this, false);
    }

    ~RightClickTrigger() override { target.removeMouseListener (this); }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu() && onRightClick != nullptr)
            onRightClick();
    }

private:
    juce::Component& target;
    std::function<void()> onRightClick;
};

/** Signature of the knob context menu the main screen provides (MIDI learn). */
using KnobMenuFunction = std::function<void (const juce::String& unit, const juce::String& paramId,
                                             const juce::String& name, juce::Component& knob)>;

/** Pops up a small editor with every parameter of `params` (sliders / choices). */
void showParameterCallout (BlockParameters&, juce::Rectangle<int> screenArea, std::function<void (int paramIndex)> onEdit);

/** Base for everything that sits in the chain: draws the panel and lets the header be
    dragged to re-order the chain. */
class ChainUnitComponent : public juce::Component
{
public:
    explicit ChainUnitComponent (int unitIndex) : unit (unitIndex) {}

    int getUnit() const noexcept { return unit; }
    virtual void refresh() = 0;

    /** Right-click on the header (chain menu: parallel split / lanes). */
    std::function<void (int unit, juce::Component& target)> onChainMenu;

    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;

    static constexpr int headerHeight = 30;

protected:
    void paintPanel (juce::Graphics&, juce::Colour accent, bool on);

private:
    const int unit;
};

//==============================================================================
/** One stomp block: name, source (built-in substitute / VST3 chain / NAM capture), knobs,
    internal footswitches (two-circuit pedals), details and the main footswitch. */
class BlockComponent final : public ChainUnitComponent
{
public:
    BlockComponent (ChainBlock&, std::array<PluginSlotController*, ChainBlock::maxPlugins>,
                    PluginLibrary&, std::function<void()> onScanRequest, juce::PropertySet&);
    ~BlockComponent() override;

    /** Pulls state from the engine (atomics) so UI, keyboard and scenes stay in sync. */
    void refresh() override;

    std::function<void()> onEdited;                    // any user change (for autosave)
    std::function<void()> onToggle;                    // main footswitch (default: toggles the block)
    std::function<void (int paramIndex)> onParameterEdited;
    std::function<void (const juce::String&)> onStatus; // load results and errors
    KnobMenuFunction onKnobMenu;                       // right-click on a knob

    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;

private:
    /** Repaints the card when the mouse enters / leaves / drags one of its photo controls
        (the knob image and the name bubble are drawn by the card). */
    struct HoverRepaint final : public juce::MouseListener
    {
        explicit HoverRepaint (juce::Component& c) : card (c) {}
        void mouseEnter (const juce::MouseEvent&) override { card.repaint(); }
        void mouseExit (const juce::MouseEvent&) override  { card.repaint(); }
        void mouseDrag (const juce::MouseEvent&) override  { card.repaint(); }
        void mouseUp (const juce::MouseEvent&) override    { card.repaint(); }
        juce::Component& card;
    };

    struct Knob
    {
        int paramIndex = -1;
        bool onCard = true, onPhoto = true;   // painted face / photo of the real pedal
        std::unique_ptr<juce::Slider> slider;
        std::unique_ptr<juce::ComboBox> choice;
        std::unique_ptr<juce::Label> label;
        std::unique_ptr<RightClickTrigger> menuTrigger;
    };

    struct Section
    {
        int paramIndex = -1;
        std::unique_ptr<FootSwitch> button;
    };

    /** A knob for one hosted plug-in parameter (shown while the VST3 source is active). */
    struct PluginKnobView
    {
        ChainBlock::PluginKnob knob;
        std::unique_ptr<juce::Slider> slider;
        std::unique_ptr<juce::Label> label;
        std::unique_ptr<RightClickTrigger> menuTrigger;
    };

    void rebuildPluginKnobs();
    juce::AudioProcessorParameter* parameterFor (const ChainBlock::PluginKnob&) const;
    void togglePluginKnob (int slot, int parameterIndex);

    friend class MainComponent;
    void showPedalPicker (juce::Component* webView = nullptr);
    void closePedalPicker();
    void applyPedalChoice (const PedalChoice&, int slot);
    void loadPedalPlugin (const juce::PluginDescription&, int slot);
    void loadPedalCapture (const juce::File&);
    void showMenu (juce::Component* target = nullptr);
    void showDetails();
    void openEditors();
    void setSource (ChainBlock::Source);
    void chooseVst3File (int slot);
    void chooseNamFile();
    void clearNam();
    void status (const juce::String& text) { if (onStatus != nullptr) onStatus (text); }
    void edited() { if (onEdited != nullptr) onEdited(); }
    void parameterEdited (int index) { if (onParameterEdited != nullptr) onParameterEdited (index); edited(); }
    struct Appearance
    {
        juce::String label;
        juce::Colour tint;
    };
    Appearance getAppearance() const;
    juce::String describeSource() const;
    bool anyPluginLoaded() const;
    bool anySectionOn() const;
    void toggleBlock();   // main on/off (through onToggle so scenes follow)

    // Pedal photo face (skins folder): controls sit over the knobs / switches in the photo.
    bool usesPhoto() const;
    void applyPhotoMode (bool);
    std::vector<PhotoLayoutEditor::Item> photoItems (bool defaults) const;
    juce::Component* componentForPhotoItem (const juce::String& name);
    juce::Rectangle<float> photoToLocal (juce::Rectangle<float> normalised) const;
    void showPhotoLayoutEditor();
    void reloadPhoto();

    ChainBlock& block;
    std::array<PluginSlotController*, ChainBlock::maxPlugins> controllers;
    PluginLibrary& library;
    std::function<void()> requestScan;
    juce::PropertySet& settings;
    const juce::String photoPreference;
    bool preferPhoto;
    const juce::Image faceplate;
    PedalLookAndFeel pedalLook { pedalSkinFor (block.getId()) };
    Appearance appearance;
    juce::Rectangle<float> controlArea, photoArea;
    PedalPhoto photo;
    juce::String loadedPhotoKey;
    bool photoMode = false;
    std::unique_ptr<PhotoLayoutEditor> photoEditor;
    HoverRepaint hoverRepaint { *this };

    juce::Label nameLabel, sourceLabel;
    juce::TextButton menuButton { "..." }, detailsButton { juce::String::fromUTF8 ("세부") },
                     editorButton { juce::String::fromUTF8 ("화면") }, orderButton;
    int orderParam = -1;
    std::vector<Knob> knobs;
    std::vector<Section> sections;
    std::vector<PluginKnobView> pluginKnobViews;
    std::vector<ChainBlock::PluginKnob> shownPluginKnobs;
    std::array<juce::AudioPluginInstance*, ChainBlock::maxPlugins> shownPlugins {};
    FootSwitch footSwitch;
    std::unique_ptr<juce::FileChooser> fileChooser;

    // Tagged drive captures expose Gain and Tone alongside the ordinary NAM output trim.
    std::array<juce::Slider, 2> namControls;
    std::array<juce::Label, 2> namControlLabels;
    juce::Slider namTrim { juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow };
    juce::Label namTrimLabel;

    juce::TextButton swapButton { juce::String::fromUTF8 ("교체") };
    std::unique_ptr<PedalPicker> picker;
    std::unique_ptr<juce::DialogWindow> pickerWindow;
    unsigned sourceRevision = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BlockComponent)
};

//==============================================================================
/** The dual amp: Amp A and Amp B (each an embedded NAM model or a hosted plug-in such as
    an amp plug-in, optionally followed by a cabinet IR) with input, level, pan and their own on/off,
    plus the section footswitch. */
class DualAmpComponent final : public ChainUnitComponent
{
public:
    DualAmpComponent (AmpSection&, std::array<PluginSlotController*, AmpSection::numAmps>,
                      PluginLibrary&, std::function<void()> onScanRequest);
    ~DualAmpComponent() override;

    std::function<void()> onStoreState, onRecallState, onEdited;
    std::function<void()> onToggle;                    // section footswitch
    std::function<void (int paramIndex)> onParameterEdited;
    std::function<bool()> getReloadOnPresetChange;
    std::function<void (bool)> setReloadOnPresetChange;
    std::function<void (int amp, const juce::File&)> onLoadModel, onLoadCabinet;
    std::function<void (int amp)> onClearModel, onClearCabinet, onPluginChosen;
    KnobMenuFunction onKnobMenu;

    void refresh() override;
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    struct Channel
    {
        juce::Label title, pluginName, cabName;
        juce::TextButton editorButton { juce::String::fromUTF8 ("화면") };
        juce::Slider input, level, pan;
        juce::Label inputLabel, levelLabel, panLabel;
        std::unique_ptr<FootSwitch> onSwitch, cabSwitch;
        std::vector<std::unique_ptr<RightClickTrigger>> menuTriggers;
    };

    friend class MainComponent;
    void showMenu (juce::Component* target = nullptr);
    void chooseAmpNam (int index);
    void chooseCabinetIr (int index);
    void chooseAmpVst3 (int index);
    void chooseFile (const juce::String& title, const juce::String& patterns,
                     std::function<void (const juce::File&)> onChosen);
    void edited() { if (onEdited != nullptr) onEdited(); }

    AmpSection& amp;
    std::array<PluginSlotController*, AmpSection::numAmps> controllers;
    PluginLibrary& library;
    std::function<void()> requestScan;
    PedalLookAndFeel pedalLook { ampSkin() };
    std::array<PedalPhoto, AmpSection::numAmps> ampPhotos;          // ampA / ampB (or amp) in the skins folder
    std::array<juce::Rectangle<float>, AmpSection::numAmps> channelAreas, channelHeads, controlAreas;
    std::array<juce::Colour, AmpSection::numAmps> channelTints;   // model colour, shown as a lamp beside its name
    void loadAmpPhotos();
    bool hasAmpPhoto() const;

    juce::Label titleLabel, infoLabel;
    juce::TextButton menuButton { "..." };
    std::array<Channel, AmpSection::numAmps> channels;
    FootSwitch footSwitch;
    std::unique_ptr<juce::FileChooser> fileChooser;
    juce::File lastCaptureFolder;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DualAmpComponent)
};

/** Adds the known VST3 effect plug-ins to a menu as items firstId.. in KnownPluginList order. */
void addPluginItems (juce::PopupMenu&, PluginLibrary&, int firstId);

} // namespace eg
