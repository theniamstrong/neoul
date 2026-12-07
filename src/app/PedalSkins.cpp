#include "PedalSkins.h"
#include <BinaryData.h>

namespace eg
{

using namespace juce;

namespace
{
    PedalSkin makeSkin (BlockId id)
    {
        PedalSkin s;
        s.faceEdge = Colours::black;
        s.knobCap = Colour (0xff141414);
        s.knobPointer = Colours::white;
        s.led = Colour (0xffff2a1a);

        switch (id)
        {
            case BlockId::gate:
                s.face = Colour (0xff2b2d30); s.text = Colour (0xffe8e8e8); s.accent = Colour (0xff9aa3ad);
                s.finish = PedalSkin::Finish::hammered; s.artwork = PedalSkin::Artwork::frame; s.artworkColour = s.accent;
                s.lettering = PedalSkin::Lettering::boldSans; s.title = "Noise Gate";
                break;

            case BlockId::compressor:
                s.face = Colour (0xffd5c2aa); s.text = Colour (0xff1a1a1a); s.accent = Colour (0xffb8892d);
                s.finish = PedalSkin::Finish::brushed; s.artwork = PedalSkin::Artwork::none;
                s.knobStyle = PedalSkin::KnobStyle::chrome;
                s.lettering = PedalSkin::Lettering::serif; s.title = "Compressor";
                s.led = Colour (0xffff7a1a);   // jewel lamp
                break;

            case BlockId::str:
                s.face = Colour (0xff162b42); s.text = Colour (0xfff0f0f0); s.accent = Colour (0xff3d8fe0);
                s.finish = PedalSkin::Finish::matte; s.artwork = PedalSkin::Artwork::none;
                s.knobStyle = PedalSkin::KnobStyle::skirted;
                s.lettering = PedalSkin::Lettering::boldSans; s.title = "STR";
                s.led = Colour (0xff3d8fe0);
                break;

            case BlockId::kst:
                s.face = Colour (0xfff2f0ea); s.text = Colour (0xff1a1a1a); s.accent = Colour (0xff1a1a1a);
                s.finish = PedalSkin::Finish::gloss; s.artwork = PedalSkin::Artwork::none;
                s.knobStyle = PedalSkin::KnobStyle::blackDavies; s.faceEdge = Colour (0xff8a8880);
                s.lettering = PedalSkin::Lettering::condensed; s.title = "KST";
                break;

            case BlockId::dbd:
                s.face = Colour (0xff143c41); s.text = Colour (0xfff0f0f0); s.accent = Colour (0xfff0f0f0);
                s.finish = PedalSkin::Finish::gloss; s.artwork = PedalSkin::Artwork::none;
                s.knobStyle = PedalSkin::KnobStyle::skirted; s.knobSkirt = Colour (0xffc9ccd0);
                s.faceEdge = Colour (0xff3a3a3a);
                s.lettering = PedalSkin::Lettering::script; s.title = "DBD";
                break;

            case BlockId::cpd:
                s.face = Colour (0xff3d4146); s.text = Colour (0xfff2f2f2); s.accent = Colour (0xfff2f2f2);
                s.finish = PedalSkin::Finish::matte; s.artwork = PedalSkin::Artwork::none;
                s.knobStyle = PedalSkin::KnobStyle::skirted;
                s.led = Colour (0xff3d8fe0);
                s.lettering = PedalSkin::Lettering::boldSans; s.title = "CPD";
                break;

            case BlockId::klt:
                s.face = Colour (0xffbfc3c7); s.text = Colour (0xff141414); s.accent = Colour (0xffc23b32);
                s.finish = PedalSkin::Finish::brushed; s.artwork = PedalSkin::Artwork::tartan; s.artworkColour = s.accent;
                s.lettering = PedalSkin::Lettering::boldSans; s.title = "KLT";
                break;

            case BlockId::modulation:
                s.face = Colour (0xff124995); s.text = Colour (0xfff4f8ff); s.accent = Colour (0xffb9d9ff);
                s.finish = PedalSkin::Finish::gloss; s.artwork = PedalSkin::Artwork::wave; s.artworkColour = Colour (0xffe9f6fc);
                s.knobStyle = PedalSkin::KnobStyle::skirted;
                s.lettering = PedalSkin::Lettering::boldSans; s.title = "Modulation";
                break;

            case BlockId::delay:
                s.face = Colour (0xff282b2f); s.text = Colour (0xfff4f5f5); s.accent = Colour (0xffb8c5c9);
                s.finish = PedalSkin::Finish::gloss; s.artwork = PedalSkin::Artwork::plate; s.artworkColour = Colour (0xff141414);
                s.knobStyle = PedalSkin::KnobStyle::skirted;
                s.lettering = PedalSkin::Lettering::condensed; s.title = "Digital Delay";
                break;

            case BlockId::reverb:
                s.face = Colour (0xff2197b7); s.text = Colour (0xff082534); s.accent = Colour (0xff072c40);
                s.finish = PedalSkin::Finish::sparkle; s.artwork = PedalSkin::Artwork::wave; s.artworkColour = s.accent;
                s.knobStyle = PedalSkin::KnobStyle::chrome;
                s.lettering = PedalSkin::Lettering::script; s.title = "Reverb";
                s.led = Colour (0xff6f8bff);
                break;

            case BlockId::jry:
                s.face = Colour (0xff6b3f12); s.text = Colour (0xfff3e6b5); s.accent = Colour (0xffd8b24a);
                s.finish = PedalSkin::Finish::gloss; s.artwork = PedalSkin::Artwork::frame; s.artworkColour = s.accent;
                s.faceEdge = Colour (0xffc9a23a);
                s.knobStyle = PedalSkin::KnobStyle::cream; s.knobCap = Colour (0xfff1ead2); s.knobPointer = Colour (0xff1a1a1a);
                s.lettering = PedalSkin::Lettering::serif; s.title = "JRY";
                s.led = Colour (0xff3d8fe0);
                break;

            case BlockId::kot:
                s.face = Colour (0xff5a2346); s.text = Colour (0xfff7dfad); s.accent = Colour (0xffd9b45a);
                s.finish = PedalSkin::Finish::hammered; s.artwork = PedalSkin::Artwork::none;
                s.knobStyle = PedalSkin::KnobStyle::chickenHead;
                s.lettering = PedalSkin::Lettering::serif; s.title = "KOT";
                break;

            case BlockId::oct:
                s.face = Colour (0xffb3261e); s.text = Colour (0xfff4efe6); s.accent = Colour (0xfff4efe6);
                s.finish = PedalSkin::Finish::gloss; s.artwork = PedalSkin::Artwork::wave; s.artworkColour = s.accent;
                s.knobStyle = PedalSkin::KnobStyle::chrome;
                s.lettering = PedalSkin::Lettering::boldSans; s.title = "OCT";
                break;
        }

        return s;
    }

    String fontNameFor (PedalSkin::Lettering l)
    {
        switch (l)
        {
            case PedalSkin::Lettering::boldSans:  return "Bahnschrift";
            case PedalSkin::Lettering::serif:     return "Georgia";
            case PedalSkin::Lettering::script:    return "Georgia";
            case PedalSkin::Lettering::stencil:   return "Stencil";
            case PedalSkin::Lettering::condensed: return "Bahnschrift";
        }

        return "Arial";
    }

    void paintFinish (Graphics& g, const Path& shape, Rectangle<float> r, const PedalSkin& s)
    {
        const auto top = s.finish == PedalSkin::Finish::matte ? s.face.brighter (0.06f) : s.face.brighter (0.18f);
        const auto bottom = s.face.darker (s.finish == PedalSkin::Finish::matte ? 0.1f : 0.22f);
        g.setGradientFill (ColourGradient (top, r.getX(), r.getY(), bottom, r.getX(), r.getBottom(), false));
        g.fillPath (shape);

        Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (shape);
        Random random (0x5eed + (int) (s.face.getARGB() & 0xffff));

        switch (s.finish)
        {
            case PedalSkin::Finish::gloss:
            {
                // Soft reflection across the upper part of the box
                g.setGradientFill (ColourGradient (Colours::white.withAlpha (0.16f), r.getX(), r.getY(),
                                                   Colours::white.withAlpha (0.0f), r.getX() + r.getWidth() * 0.6f, r.getY() + r.getHeight() * 0.45f, false));
                g.fillRect (r);
                break;
            }

            case PedalSkin::Finish::sparkle:
                for (int i = 0; i < (int) (r.getWidth() * r.getHeight() / 40.0f); ++i)
                {
                    g.setColour (Colours::white.withAlpha (0.08f + 0.3f * random.nextFloat()));
                    g.fillRect (r.getX() + random.nextFloat() * r.getWidth(), r.getY() + random.nextFloat() * r.getHeight(), 1.2f, 1.2f);
                }
                break;

            case PedalSkin::Finish::brushed:
                for (auto y = r.getY(); y < r.getBottom(); y += 1.5f)
                {
                    g.setColour ((random.nextBool() ? Colours::white : Colours::black).withAlpha (0.03f + 0.04f * random.nextFloat()));
                    g.drawHorizontalLine ((int) y, r.getX(), r.getRight());
                }
                break;

            case PedalSkin::Finish::hammered:
                for (int i = 0; i < (int) (r.getWidth() * r.getHeight() / 160.0f); ++i)
                {
                    const auto d = 3.0f + 5.0f * random.nextFloat();
                    const auto c = Rectangle<float> (d, d).withCentre ({ r.getX() + random.nextFloat() * r.getWidth(),
                                                                         r.getY() + random.nextFloat() * r.getHeight() });
                    g.setGradientFill (ColourGradient (Colours::white.withAlpha (0.10f), c.getX(), c.getY(),
                                                       Colours::black.withAlpha (0.12f), c.getRight(), c.getBottom(), false));
                    g.fillEllipse (c);
                }
                break;

            case PedalSkin::Finish::matte:
                for (int i = 0; i < (int) (r.getWidth() * r.getHeight() / 25.0f); ++i)
                {
                    g.setColour (Colours::black.withAlpha (0.06f * random.nextFloat()));
                    g.fillRect (r.getX() + random.nextFloat() * r.getWidth(), r.getY() + random.nextFloat() * r.getHeight(), 1.0f, 1.0f);
                }
                break;
        }
    }

    void paintArtwork (Graphics& g, const Path& shape, Rectangle<float> r, const PedalSkin& s)
    {
        Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (shape);
        const auto c = s.artworkColour;

        switch (s.artwork)
        {
            case PedalSkin::Artwork::none:
            case PedalSkin::Artwork::plate:   // drawn behind the logo
                break;

            case PedalSkin::Artwork::frame:
                g.setColour (c.withAlpha (0.75f));
                g.drawRoundedRectangle (r.reduced (6.0f), 6.0f, 1.5f);
                g.setColour (c.withAlpha (0.35f));
                g.drawRoundedRectangle (r.reduced (9.0f), 4.0f, 0.8f);
                break;

            case PedalSkin::Artwork::stripes:
                // Racing stripes down the left side
                g.setColour (c.withAlpha (0.85f));
                g.fillRect (r.getX() + r.getWidth() * 0.07f, r.getY(), 7.0f, r.getHeight());
                g.fillRect (r.getX() + r.getWidth() * 0.07f + 11.0f, r.getY(), 3.0f, r.getHeight());
                break;

            case PedalSkin::Artwork::tartan:
            {
                const auto step = 26.0f;

                for (auto x = r.getX() - step; x < r.getRight(); x += step)
                {
                    g.setColour (c.withAlpha (0.22f));
                    g.fillRect (x, r.getY(), 9.0f, r.getHeight());
                    g.setColour (Colours::black.withAlpha (0.18f));
                    g.fillRect (x + 14.0f, r.getY(), 4.0f, r.getHeight());
                    g.setColour (Colours::white.withAlpha (0.08f));
                    g.fillRect (x + 21.0f, r.getY(), 1.0f, r.getHeight());
                }

                for (auto y = r.getY() - step; y < r.getBottom(); y += step)
                {
                    g.setColour (c.withAlpha (0.22f));
                    g.fillRect (r.getX(), y, r.getWidth(), 9.0f);
                    g.setColour (Colours::black.withAlpha (0.18f));
                    g.fillRect (r.getX(), y + 14.0f, r.getWidth(), 4.0f);
                    g.setColour (Colours::white.withAlpha (0.08f));
                    g.fillRect (r.getX(), y + 21.0f, r.getWidth(), 1.0f);
                }
                break;
            }

            case PedalSkin::Artwork::wave:
                for (int line = 0; line < 3; ++line)
                {
                    Path p;
                    const auto y0 = r.getBottom() - r.getHeight() * (0.42f - 0.035f * (float) line);

                    for (auto x = r.getX(); x <= r.getRight(); x += 2.0f)
                    {
                        const auto y = y0 + 6.0f * std::sin ((x - r.getX()) / r.getWidth() * MathConstants<float>::twoPi * 1.5f + (float) line * 0.7f);
                        if (x == r.getX()) p.startNewSubPath (x, y); else p.lineTo (x, y);
                    }

                    g.setColour (c.withAlpha (0.45f - 0.1f * (float) line));
                    g.strokePath (p, PathStrokeType (1.6f));
                }
                break;

            case PedalSkin::Artwork::lightning:
            {
                Path bolt;
                const auto x = r.getRight() - r.getWidth() * 0.22f, y = r.getY() + r.getHeight() * 0.18f, h = r.getHeight() * 0.5f;
                bolt.startNewSubPath (x + 10.0f, y);
                bolt.lineTo (x - 12.0f, y + h * 0.55f);
                bolt.lineTo (x + 2.0f, y + h * 0.52f);
                bolt.lineTo (x - 10.0f, y + h);
                bolt.lineTo (x + 18.0f, y + h * 0.38f);
                bolt.lineTo (x + 4.0f, y + h * 0.41f);
                bolt.lineTo (x + 20.0f, y);
                bolt.closeSubPath();
                g.setColour (c.withAlpha (0.28f));
                g.fillPath (bolt);
                break;
            }

            case PedalSkin::Artwork::vents:
                g.setColour (Colours::black.withAlpha (0.4f));
                for (int i = 0; i < 4; ++i)
                    g.fillRoundedRectangle (r.getCentreX() - r.getWidth() * 0.3f, r.getBottom() - 22.0f - 7.0f * (float) i, r.getWidth() * 0.6f, 3.0f, 1.5f);
                break;
        }
    }
}

const PedalSkin& pedalSkinFor (BlockId id)
{
    static const auto skins = []
    {
        std::array<PedalSkin, numBlocks> all;
        for (int i = 0; i < numBlocks; ++i)
            all[(size_t) i] = makeSkin ((BlockId) i);
        return all;
    }();

    return skins[(size_t) id];
}

const PedalSkin& ampSkin()
{
    static const auto skin = []
    {
        PedalSkin s;
        s.face = Colour (0xff17171a);        // black tolex
        s.faceEdge = Colour (0xffc9b37a);    // piping
        s.text = Colour (0xffe9dcb5);
        s.accent = Colour (0xffd9c48f);      // gold panel
        s.knobCap = Colour (0xff141414);
        s.knobPointer = Colours::white;
        s.led = Colour (0xffff3b1f);
        s.knobStyle = PedalSkin::KnobStyle::chickenHead;
        s.finish = PedalSkin::Finish::matte;
        s.lettering = PedalSkin::Lettering::script;
        s.title = "Dual Amp";
        return s;
    }();

    return skin;
}

Image pedalFaceplate (BlockId id)
{
    // The atlas follows the stable BlockId order in four columns.
    const auto atlas = ImageCache::getFromMemory (BinaryData::pedalfaces_png, BinaryData::pedalfaces_pngSize);
    const int col = (int) id % 4, row = (int) id / 4;
    const int x = atlas.getWidth() * col / 4, y = atlas.getHeight() * row / 3;
    const int right = atlas.getWidth() * (col + 1) / 4, bottom = atlas.getHeight() * (row + 1) / 3;
    return atlas.getClippedImage (Rectangle<int>::leftTopRightBottom (x, y, right, bottom).reduced (2));
}

Colour modelTint (const String& identity, bool isNam)
{
    const auto hash = static_cast<uint32> (identity.hashCode());
    const auto hue = (isNam ? 0.36f : 0.57f) + (float) (hash % 101) * 0.002f;
    return Colour::fromHSV (hue, 0.62f + (float) (hash % 23) * 0.01f, 0.92f, 1.0f);
}

void paintPedalEnclosure (Graphics& g, Rectangle<float> bounds, const PedalSkin& s, bool on,
                          const Image& faceplate, Colour tint)
{
    auto r = bounds.reduced (1.0f);
    Path shape;
    shape.addRoundedRectangle (r, 10.0f);

    // Drop shadow under the box
    g.setColour (Colours::black.withAlpha (0.45f));
    g.fillRoundedRectangle (r.translated (0.0f, 2.0f), 10.0f);

    if (faceplate.isValid())
    {
        Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (shape);
        g.setOpacity (1.0f);
        g.drawImage (faceplate, r, RectanglePlacement::stretchToFit);
    }
    else
    {
        paintFinish (g, shape, r, s);
        paintArtwork (g, shape, r, s);
    }

    if (! tint.isTransparent())
    {
        g.setGradientFill (ColourGradient (tint.withAlpha (0.62f), r.getX(), r.getY(),
                                          tint.withAlpha (0.28f), r.getRight(), r.getBottom(), false));
        g.fillPath (shape);
    }

    // Bevel: light top-left edge, dark outline
    g.setColour (Colours::white.withAlpha (0.18f));
    g.drawRoundedRectangle (r.reduced (1.5f), 9.0f, 1.0f);
    g.setColour (s.faceEdge.withAlpha (0.9f));
    g.drawRoundedRectangle (r, 10.0f, 1.5f);

    // Bypassed pedals sit a little darker so the board reads at a glance
    if (! on)
    {
        g.setColour (Colours::black.withAlpha (faceplate.isValid() ? 0.10f : 0.22f));
        g.fillPath (shape);
    }
}

void paintPedalLogo (Graphics& g, Rectangle<float> area, const PedalSkin& s)
{
    const auto italic = s.lettering == PedalSkin::Lettering::serif || s.lettering == PedalSkin::Lettering::script;
    const auto family = fontNameFor (s.lettering);
    g.setColour (s.text);
    Font titleFont (FontOptions (family, jmin (21.0f, area.getHeight()), italic ? Font::bold | Font::italic : Font::bold));
    const auto textWidth = GlyphArrangement::getStringWidth (titleFont, s.title);
    if (textWidth > area.getWidth())
        titleFont.setHeight (jmax (14.0f, titleFont.getHeight() * area.getWidth() / textWidth));
    g.setFont (titleFont);
    g.drawFittedText (s.title, area.toNearestInt(), Justification::centredLeft, 1, 0.70f);
}

void paintKnobCap (Graphics& g, Rectangle<float> area, float angle, const PedalSkin& s)
{
    const auto size = jmin (area.getWidth(), area.getHeight());
    auto knob = Rectangle<float> (size, size).withCentre (area.getCentre());
    const auto centre = knob.getCentre();
    const auto radius = size * 0.5f;
    const auto pointerEnd = [&] (float fraction)
    {
        return centre.getPointOnCircumference (radius * fraction, angle);
    };

    // Shadow on the face
    g.setColour (Colours::black.withAlpha (0.45f));
    g.fillEllipse (knob.translated (1.5f, 2.5f));

    switch (s.knobStyle)
    {
        case PedalSkin::KnobStyle::chrome:
        {
            g.setGradientFill (ColourGradient (Colour (0xfff4f5f7), knob.getX(), knob.getY(), Colour (0xff6d7177), knob.getRight(), knob.getBottom(), false));
            g.fillEllipse (knob);

            // Knurled rim
            g.setColour (Colours::black.withAlpha (0.25f));
            for (int i = 0; i < 36; ++i)
            {
                const auto a = (float) i * MathConstants<float>::twoPi / 36.0f;
                g.drawLine (Line<float> (centre.getPointOnCircumference (radius * 0.78f, a), centre.getPointOnCircumference (radius, a)), 0.8f);
            }

            g.setGradientFill (ColourGradient (Colour (0xffd9dce0), centre.x, knob.getY(), Colour (0xff9a9ea4), centre.x, knob.getBottom(), false));
            g.fillEllipse (knob.reduced (radius * 0.24f));
            g.setColour (Colour (0xff111111));
            g.drawLine (Line<float> (pointerEnd (0.15f), pointerEnd (0.72f)), jmax (1.5f, size * 0.06f));
            break;
        }

        case PedalSkin::KnobStyle::cream:
        {
            g.setGradientFill (ColourGradient (s.knobCap.brighter (0.2f), knob.getX(), knob.getY(), s.knobCap.darker (0.35f), knob.getRight(), knob.getBottom(), false));
            g.fillEllipse (knob);
            g.setColour (Colours::black.withAlpha (0.25f));
            g.drawEllipse (knob.reduced (radius * 0.18f), 1.0f);
            g.setColour (s.knobPointer);
            g.drawLine (Line<float> (pointerEnd (0.2f), pointerEnd (0.92f)), jmax (1.8f, size * 0.07f));
            break;
        }

        case PedalSkin::KnobStyle::chickenHead:
        {
            g.setColour (Colour (0xff0d0d0d));
            g.fillEllipse (knob.reduced (radius * 0.18f));

            Path head;
            head.addRoundedRectangle (-radius * 0.22f, -radius, radius * 0.44f, radius * 1.55f, radius * 0.2f);
            head.addEllipse (-radius * 0.42f, -radius * 0.25f, radius * 0.84f, radius * 0.84f);
            head.applyTransform (AffineTransform::rotation (angle).translated (centre));
            g.setGradientFill (ColourGradient (s.knobCap.brighter (0.35f), knob.getX(), knob.getY(), s.knobCap.darker (0.3f), knob.getRight(), knob.getBottom(), false));
            g.fillPath (head);
            g.setColour (s.knobPointer);
            g.drawLine (Line<float> (pointerEnd (0.25f), pointerEnd (0.9f)), jmax (1.5f, size * 0.05f));
            break;
        }

        case PedalSkin::KnobStyle::skirted:
        {
            g.setGradientFill (ColourGradient (s.knobSkirt.brighter (0.5f), knob.getX(), knob.getY(), s.knobSkirt.darker (0.8f), knob.getRight(), knob.getBottom(), false));
            g.fillEllipse (knob);

            const auto cap = knob.reduced (radius * 0.28f);
            g.setGradientFill (ColourGradient (s.knobCap.brighter (0.4f), cap.getX(), cap.getY(), s.knobCap.darker (0.2f), cap.getRight(), cap.getBottom(), false));
            g.fillEllipse (cap);

            // Index line running over the skirt
            g.setColour (s.knobSkirt.getPerceivedBrightness() > 0.5f ? Colour (0xff111111) : Colours::white);
            g.drawLine (Line<float> (pointerEnd (0.55f), pointerEnd (0.98f)), jmax (1.6f, size * 0.06f));
            break;
        }

        case PedalSkin::KnobStyle::blackDavies:
        case PedalSkin::KnobStyle::mini:
        {
            g.setColour (Colour (0xff0b0b0b));
            g.fillEllipse (knob);

            // Ribbed side
            g.setColour (Colours::white.withAlpha (0.10f));
            for (int i = 0; i < 24; ++i)
            {
                const auto a = (float) i * MathConstants<float>::twoPi / 24.0f;
                g.drawLine (Line<float> (centre.getPointOnCircumference (radius * 0.80f, a), centre.getPointOnCircumference (radius * 0.98f, a)), 1.0f);
            }

            const auto cap = knob.reduced (radius * 0.2f);
            g.setGradientFill (ColourGradient (s.knobCap.brighter (0.5f), cap.getX(), cap.getY(), s.knobCap.darker (0.2f), cap.getRight(), cap.getBottom(), false));
            g.fillEllipse (cap);
            g.setColour (s.knobPointer);
            g.drawLine (Line<float> (pointerEnd (0.12f), pointerEnd (0.78f)), jmax (1.6f, size * 0.06f));
            break;
        }
    }
}

PedalLookAndFeel::PedalLookAndFeel (const PedalSkin& s) : skin (s)
{
    setColour (Slider::textBoxTextColourId, skin.text);
    setColour (Slider::textBoxOutlineColourId, Colours::transparentBlack);
    setColour (Slider::textBoxBackgroundColourId, Colours::transparentBlack);
}

void PedalLookAndFeel::drawRotarySlider (Graphics& g, int x, int y, int width, int height, float sliderPos,
                                         float startAngle, float endAngle, Slider& slider)
{
    auto area = Rectangle<int> (x, y, width, height).toFloat();

    if (slider.getProperties().getWithDefault ("photo", false))
    {
        // Over a photo the knob is the picture: show only where it points (and a ring on hover).
        const auto size = jmin (area.getWidth(), area.getHeight());
        const auto dial = Rectangle<float> (size, size).withCentre (area.getCentre());
        const auto active = slider.isMouseOverOrDragging();

        if (active)
        {
            g.setColour (Colours::white.withAlpha (0.55f));
            g.drawEllipse (dial.reduced (1.0f), 1.5f);
        }

        ignoreUnused (sliderPos);   // the card turns the knob in the photo itself
        return;
    }

    const auto size = jlimit (1.0f, 51.0f, jmin (area.getWidth(), area.getHeight()) - 2.0f);
    const auto dial = Rectangle<float> (size, size).withCentre (area.getCentre());

    const auto angle = startAngle + sliderPos * (endAngle - startAngle);
    const auto centre = dial.getCentre();
    const auto radius = (size - 2.0f) * 0.5f;
    if (radius <= 1.0f)
        return;
    Path track;
    track.addCentredArc (centre.x, centre.y, radius, radius, 0.0f, startAngle, endAngle, true);
    const PathStrokeType stroke (size >= 32.0f ? 2.0f : 1.5f, PathStrokeType::curved, PathStrokeType::rounded);
    g.setColour (skin.text.withAlpha (0.23f));
    g.strokePath (track, stroke);

    Path value;
    value.addCentredArc (centre.x, centre.y, radius, radius, 0.0f, startAngle, angle, true);
    g.setColour (skin.text.withAlpha (slider.isMouseOverOrDragging() ? 1.0f : 0.82f));
    g.strokePath (value, stroke);
    paintKnobCap (g, dial.reduced (size * 0.11f), angle, skin);
}

void PedalLookAndFeel::drawButtonText (Graphics& g, TextButton& button, bool highlighted, bool down)
{
    if (button.getButtonText() != "...")
        return LookAndFeel_V4::drawButtonText (g, button, highlighted, down);

    const auto centre = button.getLocalBounds().toFloat().getCentre();
    g.setColour (button.findColour (TextButton::textColourOffId));
    for (int i = -1; i <= 1; ++i)
        g.fillEllipse (Rectangle<float> (2.7f, 2.7f).withCentre (centre.translated (5.0f * (float) i, 0)));
}

Label* PedalLookAndFeel::createSliderTextBox (Slider& slider)
{
    auto* l = LookAndFeel_V4::createSliderTextBox (slider);
    l->setColour (Label::textColourId, skin.text.withAlpha (0.9f));
    l->setColour (Label::backgroundColourId, Colours::transparentBlack);
    l->setColour (Label::outlineColourId, Colours::transparentBlack);
    l->setFont (FontOptions (13.0f, Font::bold));
    l->setBorderSize (BorderSize<int> (0));
    return l;
}

//==============================================================================
File PedalPhoto::getFolder()
{
    // In Documents (not AppData, which Explorer hides) so photos are easy to drop in.
    return File::getSpecialLocation (File::userDocumentsDirectory).getChildFile ("EGEngine Skins");
}

void PedalPhoto::load (const String& k, const StringArray& alternativeNames)
{
    key = k;
    image = {};
    file = {};
    controls.clear();

    StringArray names (key);
    names.addArray (alternativeNames);

    for (const auto& name : names)
        for (const auto* extension : { ".png", ".jpg", ".jpeg" })
            if (const auto candidate = getFolder().getChildFile (name + extension); ! image.isValid() && candidate.existsAsFile())
                if ((image = ImageFileFormat::loadFrom (candidate)).isValid())
                    file = candidate;

    crop = image.isValid() ? removeWhiteBackground (image) : Rectangle<float> (0.0f, 0.0f, 1.0f, 1.0f);

    pointers.clear();
    indexLines.clear();

    if (const auto xml = parseXML (getFolder().getChildFile (key + ".layout.xml")))
        for (auto* c : xml->getChildWithTagNameIterator ("Control"))
        {
            const auto name = c->getStringAttribute ("name");
            controls[name] = { (float) c->getDoubleAttribute ("x"), (float) c->getDoubleAttribute ("y"),
                               (float) c->getDoubleAttribute ("w"), (float) c->getDoubleAttribute ("h") };

            if (c->hasAttribute ("pointer"))
                pointers[name] = (float) c->getDoubleAttribute ("pointer");

            if (c->getBoolAttribute ("indexLine"))
                indexLines.insert (name);
        }
}

Rectangle<float> PedalPhoto::fitInto (Rectangle<float> area) const
{
    if (! isLoaded())
        return area;

    const auto aspect = getAspect();
    const auto w = jmin (area.getWidth(), area.getHeight() * aspect);
    return Rectangle<float> (w, w / aspect).withCentre (area.getCentre());
}

Rectangle<float> PedalPhoto::getControl (const String& name, Rectangle<float> fallback) const
{
    // Stored relative to the whole file, shown relative to the cropped pedal
    const auto it = controls.find (name);

    if (it == controls.end())
        return fallback;

    const auto& r = it->second;
    return { (r.getX() - crop.getX()) / crop.getWidth(), (r.getY() - crop.getY()) / crop.getHeight(),
             r.getWidth() / crop.getWidth(), r.getHeight() / crop.getHeight() };
}

float PedalPhoto::getPointer (const String& name) const
{
    const auto it = pointers.find (name);
    return it != pointers.end() ? it->second : 0.5f;
}

void PedalPhoto::setControl (const String& name, Rectangle<float> n)
{
    controls[name] = { crop.getX() + n.getX() * crop.getWidth(), crop.getY() + n.getY() * crop.getHeight(),
                       n.getWidth() * crop.getWidth(), n.getHeight() * crop.getHeight() };
}

Rectangle<float> PedalPhoto::removeWhiteBackground (Image& image)
{
    const auto w = image.getWidth(), h = image.getHeight();
    auto isBackground = [] (Colour c) { return jmin (c.getRed(), c.getGreen(), c.getBlue()) >= 238; };

    // Only for photos whose edges are (mostly) plain white
    int white = 0, edge = 0;

    for (int x = 0; x < w; ++x)
        for (const auto y : { 0, h - 1 })
            white += isBackground (image.getPixelAt (x, y)) ? 1 : 0, ++edge;

    for (int y = 0; y < h; ++y)
        for (const auto x : { 0, w - 1 })
            white += isBackground (image.getPixelAt (x, y)) ? 1 : 0, ++edge;

    if (white < edge * 3 / 4)
        return { 0.0f, 0.0f, 1.0f, 1.0f };

    // Flood fill the white that touches the edges (white inside the pedal stays)
    image = image.convertedToFormat (Image::ARGB);
    std::vector<uint8_t> background ((size_t) (w * h), 0);
    std::vector<Point<int>> stack;

    auto visit = [&] (int x, int y)
    {
        if (x < 0 || y < 0 || x >= w || y >= h || background[(size_t) (y * w + x)] != 0)
            return;

        if (! isBackground (image.getPixelAt (x, y)))
            return;

        background[(size_t) (y * w + x)] = 1;
        stack.push_back ({ x, y });
    };

    for (int x = 0; x < w; ++x) { visit (x, 0); visit (x, h - 1); }
    for (int y = 0; y < h; ++y) { visit (0, y); visit (w - 1, y); }

    while (! stack.empty())
    {
        const auto p = stack.back();
        stack.pop_back();
        visit (p.x + 1, p.y); visit (p.x - 1, p.y); visit (p.x, p.y + 1); visit (p.x, p.y - 1);
    }

    // Keep only the largest object (the pedal), not a logo or caption printed beside it
    {
        std::vector<int> label ((size_t) (w * h), -1);
        std::vector<int> sizes;

        for (int start = 0; start < w * h; ++start)
        {
            if (background[(size_t) start] != 0 || label[(size_t) start] >= 0)
                continue;

            const auto id = (int) sizes.size();
            int count = 0;
            std::vector<int> pending { start };
            label[(size_t) start] = id;

            while (! pending.empty())
            {
                const auto i = pending.back();
                pending.pop_back();
                ++count;
                const auto x = i % w, y = i / w;

                for (const auto [nx, ny] : { std::pair { x + 1, y }, { x - 1, y }, { x, y + 1 }, { x, y - 1 } })
                    if (nx >= 0 && ny >= 0 && nx < w && ny < h)
                        if (const auto j = ny * w + nx; background[(size_t) j] == 0 && label[(size_t) j] < 0)
                        {
                            label[(size_t) j] = id;
                            pending.push_back (j);
                        }
            }

            sizes.push_back (count);
        }

        if (sizes.size() > 1)
        {
            const auto biggest = (int) (std::max_element (sizes.begin(), sizes.end()) - sizes.begin());

            for (size_t i = 0; i < label.size(); ++i)
                if (label[i] >= 0 && label[i] != biggest)
                    background[i] = 1;
        }
    }

    int left = w, top = h, right = -1, bottom = -1;

    {
        Image::BitmapData pixels (image, Image::BitmapData::readWrite);

        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
            {
                if (background[(size_t) (y * w + x)] != 0)
                {
                    pixels.setPixelColour (x, y, Colours::transparentBlack);
                    continue;
                }

                left = jmin (left, x); right = jmax (right, x);
                top = jmin (top, y); bottom = jmax (bottom, y);
            }
    }

    if (right < left || bottom < top)
        return { 0.0f, 0.0f, 1.0f, 1.0f };

    const Rectangle<int> kept (left, top, right - left + 1, bottom - top + 1);
    image = image.getClippedImage (kept).createCopy();
    return { (float) kept.getX() / (float) w, (float) kept.getY() / (float) h,
             (float) kept.getWidth() / (float) w, (float) kept.getHeight() / (float) h };
}

bool PedalPhoto::saveLayout() const
{
    XmlElement xml ("PedalPhotoLayout");
    xml.setAttribute ("photo", file.getFileName());

    for (const auto& [name, r] : controls)
    {
        auto* c = xml.createNewChildElement ("Control");
        c->setAttribute ("name", name);
        c->setAttribute ("x", r.getX());
        c->setAttribute ("y", r.getY());
        c->setAttribute ("w", r.getWidth());
        c->setAttribute ("h", r.getHeight());

        if (const auto it = pointers.find (name); it != pointers.end())
            c->setAttribute ("pointer", it->second);

        if (indexLines.count (name) > 0)
            c->setAttribute ("indexLine", true);
    }

    getFolder().createDirectory();
    return xml.writeTo (getFolder().getChildFile (key + ".layout.xml"));
}

//==============================================================================
PhotoLayoutEditor::PhotoLayoutEditor (Rectangle<float> photoBounds, std::vector<Item> initial,
                                      std::function<std::vector<Item>()> defaults, std::function<void (const std::vector<Item>*)> onFinished)
    : photo (photoBounds), items (std::move (initial)), makeDefaults (std::move (defaults)), finished (std::move (onFinished))
{
    for (auto* b : { &saveButton, &cancelButton, &resetButton })
    {
        b->setWantsKeyboardFocus (false);
        addAndMakeVisible (*b);
    }

    // The owner deletes this editor from the callback, so copy what is needed first.
    saveButton.onClick = [this] { auto f = finished; const auto result = items; f (&result); };
    cancelButton.onClick = [this] { auto f = finished; f (nullptr); };
    resetButton.onClick = [this] { items = makeDefaults(); repaint(); };
}

Rectangle<float> PhotoLayoutEditor::toLocal (Rectangle<float> n) const
{
    return { photo.getX() + n.getX() * photo.getWidth(), photo.getY() + n.getY() * photo.getHeight(),
             n.getWidth() * photo.getWidth(), n.getHeight() * photo.getHeight() };
}

void PhotoLayoutEditor::paint (Graphics& g)
{
    g.setColour (Colours::black.withAlpha (0.25f));
    g.fillRect (getLocalBounds());

    for (size_t i = 0; i < items.size(); ++i)
    {
        const auto r = toLocal (items[i].normalised);
        const auto colour = items[i].name.endsWith ("led") ? Colour (0xffff5a4a) : Colour (0xff4ad8ff);

        g.setColour (colour.withAlpha ((int) i == dragging ? 0.35f : 0.18f));
        if (items[i].round) g.fillEllipse (r); else g.fillRect (r);

        Path outline, dashed;
        if (items[i].round) outline.addEllipse (r); else outline.addRectangle (r);
        const float dashes[] = { 4.0f, 3.0f };
        PathStrokeType (1.5f).createDashedStroke (dashed, outline, dashes, 2);
        g.setColour (colour);
        g.fillPath (dashed);

        // Resize handle
        g.fillRect (Rectangle<float> (6.0f, 6.0f).withCentre (r.getBottomRight()));

        // Knobs: line along the photo's pointer (match it with the mouse wheel)
        if (items[i].pointer >= 0.0f)
        {
            const auto angle = MathConstants<float>::pi * 1.2f + items[i].pointer * knobSweep;
            g.setColour (Colour (0xffffd84a));
            g.drawLine (Line<float> (r.getCentre(), r.getCentre().getPointOnCircumference (r.getWidth() * 0.5f, angle)), 2.0f);
        }

        g.setColour (Colours::white);
        g.setFont (FontOptions (10.0f, Font::bold));
        g.drawText (items[i].label, r.withSizeKeepingCentre (jmax (r.getWidth(), 70.0f), 12.0f).translated (0.0f, r.getHeight() * 0.5f + 7.0f),
                    Justification::centred, false);
    }
}

void PhotoLayoutEditor::resized()
{
    auto top = getLocalBounds().removeFromTop (26).reduced (4, 2);
    const auto w = top.getWidth() / 3;
    resetButton.setBounds (top.removeFromLeft (w).reduced (1, 0));
    cancelButton.setBounds (top.removeFromLeft (w).reduced (1, 0));
    saveButton.setBounds (top.reduced (1, 0));
}

int PhotoLayoutEditor::itemAt (Point<float> position) const
{
    for (int i = (int) items.size(); --i >= 0;)
    {
        const auto r = toLocal (items[(size_t) i].normalised);

        if (r.getBottomRight().getDistanceFrom (position) < 8.0f || r.contains (position))
            return i;
    }

    return -1;
}

void PhotoLayoutEditor::mouseDown (const MouseEvent& e)
{
    dragging = itemAt (e.position);

    if (dragging >= 0)
    {
        resizing = toLocal (items[(size_t) dragging].normalised).getBottomRight().getDistanceFrom (e.position) < 8.0f;
        dragStart = items[(size_t) dragging].normalised;
    }

    repaint();
}

void PhotoLayoutEditor::mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& wheel)
{
    if (const auto i = itemAt (e.position); i >= 0 && items[(size_t) i].pointer >= 0.0f)
    {
        auto& p = items[(size_t) i].pointer;
        p = jlimit (0.0f, 1.0f, p + (wheel.deltaY > 0.0f ? 0.01f : -0.01f) * (e.mods.isShiftDown() ? 5.0f : 1.0f));
        repaint();
    }
}

void PhotoLayoutEditor::mouseDrag (const MouseEvent& e)
{
    if (dragging < 0 || photo.isEmpty())
        return;

    const auto dx = (float) e.getDistanceFromDragStartX() / photo.getWidth();
    const auto dy = (float) e.getDistanceFromDragStartY() / photo.getHeight();
    auto& item = items[(size_t) dragging];

    if (resizing)
    {
        // Round controls stay round on screen
        const auto w = jlimit (0.02f, 1.0f, dragStart.getWidth() + dx);
        const auto h = item.round ? w * photo.getWidth() / photo.getHeight() : jlimit (0.02f, 1.0f, dragStart.getHeight() + dy);
        item.normalised = dragStart.withSize (w, h);
    }
    else
    {
        item.normalised = dragStart.translated (dx, dy);
    }

    repaint();
}

void PhotoLayoutEditor::mouseUp (const MouseEvent&)
{
    dragging = -1;
    repaint();
}

} // namespace eg
