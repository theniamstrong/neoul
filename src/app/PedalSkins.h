#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "core/BuiltInEffects.h"
#include <set>

namespace eg
{

/** How a block card is drawn: as the face of the pedal it stands for (enclosure colour,
    finish, artwork, lettering, knob caps, LED). The bundled faceplate supplies the printed artwork. */
struct PedalSkin
{
    enum class KnobStyle { blackDavies, chickenHead, chrome, cream, skirted, mini };
    enum class Finish { gloss, matte, sparkle, brushed, hammered };
    enum class Artwork { none, stripes, tartan, wave, frame, vents, lightning, plate };
    enum class Lettering { boldSans, serif, script, stencil, condensed };

    juce::Colour face, faceEdge, text, accent, knobCap, knobPointer, led;
    juce::Colour knobSkirt { 0xff1a1a1a };   // skirted knobs
    KnobStyle knobStyle = KnobStyle::blackDavies;
    Finish finish = Finish::gloss;
    Artwork artwork = Artwork::none;
    juce::Colour artworkColour;
    Lettering lettering = Lettering::boldSans;
    juce::String title;
};

const PedalSkin& pedalSkinFor (BlockId);
const PedalSkin& ampSkin();
juce::Image pedalFaceplate (BlockId);

/** Enclosure, finish, artwork and screws over the whole card. */
void paintPedalEnclosure (juce::Graphics&, juce::Rectangle<float> bounds, const PedalSkin&, bool on,
                          const juce::Image& faceplate = {}, juce::Colour tint = {});
juce::Colour modelTint (const juce::String& identity, bool isNam);
/** Prints the model name in the card header. */
void paintPedalLogo (juce::Graphics&, juce::Rectangle<float> area, const PedalSkin&);

/** Knobs drawn as the pedal's knob caps (set per block card). */
class PedalLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    explicit PedalLookAndFeel (const PedalSkin&);

    void drawRotarySlider (juce::Graphics&, int x, int y, int width, int height, float sliderPos,
                           float startAngle, float endAngle, juce::Slider&) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool highlighted, bool down) override;
    juce::Label* createSliderTextBox (juce::Slider&) override;

    const PedalSkin& skin;
};

/** Draws one knob cap of the given style (shared with the stage view). */
void paintKnobCap (juce::Graphics&, juce::Rectangle<float> area, float angle, const PedalSkin&);

//==============================================================================
/** A photo of the real pedal used as the card face: <key>.png / .jpg in the skins folder,
    with the positions of the app's controls over it (<key>.layout.xml, normalised to the
    photo so they survive resizing). Nothing is written except that layout file. */
class PedalPhoto
{
public:
    static juce::File getFolder();

    /** Loads <key>.png/.jpg (or one of `alternativeNames`, e.g. the other pedal a block can
        stand for) and <key>.layout.xml. */
    void load (const juce::String& key, const juce::StringArray& alternativeNames = {});
    bool isLoaded() const noexcept                 { return image.isValid(); }
    const juce::Image& getImage() const noexcept   { return image; }
    juce::File getFile() const                     { return file; }
    float getAspect() const noexcept               { return isLoaded() ? (float) image.getWidth() / (float) image.getHeight() : 1.0f; }

    /** The photo fitted into `area`, centred, keeping its proportions. */
    juce::Rectangle<float> fitInto (juce::Rectangle<float> area) const;

    /** Normalised (0..1 of the shown photo) bounds of a control, or `fallback` if not aligned yet. */
    juce::Rectangle<float> getControl (const juce::String& name, juce::Rectangle<float> fallback) const;
    void setControl (const juce::String& name, juce::Rectangle<float> normalised);
    /** Where the knob points in the photo (0 = fully left .. 1 = fully right, 0.5 = noon). */
    float getPointer (const juce::String& name) const;
    void setPointer (const juce::String& name, float position)   { pointers[name] = position; }
    /** Knobs without a visible pointer in the photo get a painted index line. */
    bool needsIndexLine (const juce::String& name) const          { return indexLines.count (name) > 0; }
    void clearLayout()                             { controls.clear(); pointers.clear(); }
    bool saveLayout() const;

private:
    /** Product shots on a plain white background: makes the background transparent (flood
        fill from the edges) and crops to the pedal. Returns the kept part, normalised. */
    static juce::Rectangle<float> removeWhiteBackground (juce::Image&);

    juce::String key;
    juce::File file;
    juce::Image image;
    juce::Rectangle<float> crop { 0.0f, 0.0f, 1.0f, 1.0f };   // shown part of the file, normalised
    std::map<juce::String, juce::Rectangle<float>> controls;  // normalised to the whole file
    std::map<juce::String, float> pointers;
    std::set<juce::String> indexLines;
};

/** Overlay for dragging the app's controls onto the knobs / switches / LEDs in the photo.
    Drag a box to move it, drag its lower-right corner to resize it. */
class PhotoLayoutEditor final : public juce::Component
{
public:
    struct Item
    {
        juce::String name, label;
        juce::Rectangle<float> normalised;
        bool round = true;
        float pointer = -1.0f;   // knobs: where the photo's knob points (mouse wheel adjusts); -1 = none
    };

    static constexpr float knobSweep = juce::MathConstants<float>::pi * 1.6f;   // JUCE rotary default (300 degrees)

    PhotoLayoutEditor (juce::Rectangle<float> photoBounds, std::vector<Item>, std::function<std::vector<Item>()> defaults,
                       std::function<void (const std::vector<Item>*)> onFinished);

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    int itemAt (juce::Point<float>) const;
    juce::Rectangle<float> toLocal (juce::Rectangle<float> normalised) const;

    juce::Rectangle<float> photo;
    std::vector<Item> items;
    std::function<std::vector<Item>()> makeDefaults;
    std::function<void (const std::vector<Item>*)> finished;
    juce::TextButton saveButton { "Save" }, cancelButton { "Cancel" }, resetButton { "Reset" };
    int dragging = -1;
    bool resizing = false;
    juce::Rectangle<float> dragStart;
};

} // namespace eg
