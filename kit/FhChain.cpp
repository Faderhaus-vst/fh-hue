// FH Kette: Umsetzung (siehe FhChain.h). Maße und Farben aus mockups/quelle/VocalStrip.dc.html und Master.dc.html.

#include "FhChain.h"

using namespace juce;

namespace pb::chain
{
    using pro::Look;
    using pro::Weight;
    using pro::font;
    using pro::textWidth;

    namespace
    {
        void strokeRound (Graphics& g, const Path& p, float w)
        {
            g.strokePath (p, PathStrokeType (w, PathStrokeType::curved, PathStrokeType::rounded));
        }

        void drawText (Graphics& g, const String& s, Rectangle<float> r, const Font& f, Colour c,
                       Justification j = Justification::centredLeft)
        {
            pro::drawText (g, s, r, f, c, j);
        }

        /** Kreis-Punkt: an = gefüllt (mit Schein), aus = Ring 1,5 px. */
        void drawDot (Graphics& g, Point<float> c, float d, bool on, Colour col, Colour offRing, float glow = 0.0f)
        {
            const auto r = Rectangle<float> (d, d).withCentre (c);
            if (on)
            {
                if (glow > 0.0f)
                {
                    Path p;
                    p.addEllipse (r);
                    DropShadow (col.withAlpha (0.9f), roundToInt (glow), {}).drawForPath (g, p);
                }
                g.setColour (col);
                g.fillEllipse (r);
            }
            else
            {
                g.setColour (offRing);
                g.drawEllipse (r.reduced (0.75f), 1.5f);
            }
        }

        /** Hintergrund der Hülle an einer Fensterhöhe y (für Ecken über eingebetteten Fenstern). */
        Colour backgroundAt (bool dark, float windowY)
        {
            return backgroundTop (dark).interpolatedWith (backgroundBottom (dark), jlimit (0.0f, 1.0f, windowY / (float) designH));
        }

        String headName()
        {
            auto n = String (JucePlugin_Name).upToLastOccurrenceOf (" (test)", false, false);
            if (n.startsWith ("FH ") || n.startsWith ("PB "))
                n = n.substring (3);
            return n;
        }

        Look lookWithAccent (bool dark, Colour c)
        {
            return Look::make (dark, pro::Accent { c, c, c });
        }

        bool bypassedOf (pb::Processor& p)
        {
            if (auto* b = p.getBypassParameter())
                return b->getValue() > 0.5f;
            return false;
        }
    }

    Colour backgroundTop (bool dark)      { return Colour (dark ? 0xff16181b : 0xfffafafb); }
    Colour backgroundBottom (bool dark)   { return Colour (dark ? 0xff0d0e10 : 0xffedeef0); }
    Colour tileFill (bool dark)           { return dark ? Colour (0xff1b1d21) : Colours::white; }

    Look neutralLook (bool dark)
    {
        const auto& T = pro::Tokens::get (dark);
        return lookWithAccent (dark, T.text);
    }

    Colour moduleColour (const pro::Accent& a, bool dark) { return dark ? a.dark : a.light; }

    //==============================================================================
    // Segmented

    void Segmented::setItems (std::vector<Item> list)
    {
        items = std::move (list);
        repaint();
    }

    void Segmented::setSelected (int i)
    {
        if (i != selected)
        {
            selected = i;
            repaint();
        }
    }

    std::vector<Rectangle<float>> Segmented::boxes() const
    {
        std::vector<Rectangle<float>> out;
        float x = 4.0f;   // Kasten: Rand 1 + Innenabstand 3
        const auto f = font (13.0f, Weight::bold);
        for (auto& it : items)
        {
            float w = 28.0f + textWidth (f, it.text);
            if (! it.dot.isTransparent())
                w += 7.0f + 8.0f;
            out.push_back ({ x, (float) getHeight() * 0.5f - 14.0f, std::ceil (w), 28.0f });
            x += std::ceil (w);
        }
        return out;
    }

    int Segmented::preferredWidth() const
    {
        const auto b = boxes();
        return b.empty() ? 0 : (int) std::ceil (b.back().getRight() + 4.0f);
    }

    void Segmented::paint (Graphics& g)
    {
        const auto& look = pro::lookOf (*this);
        const auto& T = look.tokens();
        const auto box = getLocalBounds().toFloat().withSizeKeepingCentre ((float) getWidth(), 36.0f);
        g.setColour (look.dark ? Colours::black.withAlpha (0.3f) : Colours::black.withAlpha (0.05f));
        g.fillRoundedRectangle (box, 17.0f);
        g.setColour (T.line);
        g.drawRoundedRectangle (box.reduced (0.5f), 16.5f, 1.0f);

        const auto mouse = getMouseXYRelative().toFloat();
        const auto b = boxes();
        for (size_t i = 0; i < items.size(); ++i)
        {
            const bool on = (int) i == selected;
            const auto r = b[i];
            if (on)
            {
                Path p;
                p.addRoundedRectangle (r, 14.0f);
                DropShadow (Colours::black.withAlpha (0.2f), 3, { 0, 1 }).drawForPath (g, p);
                g.setColour (look.dark ? Colour (0xff2a2d32) : Colours::white);
                g.fillPath (p);
            }
            else if (isMouseOver() && r.contains (mouse))
            {
                g.setColour (T.ctrl);
                g.fillRoundedRectangle (r, 14.0f);
            }
            auto inner = r.reduced (14.0f, 0.0f);
            const auto& it = items[i];
            if (! it.dot.isTransparent())
            {
                drawDot (g, { inner.getX() + 3.5f, inner.getCentreY() }, 7.0f, on, it.dot, T.faint);
                inner.removeFromLeft (7.0f + 8.0f);
            }
            drawText (g, it.text, inner, font (13.0f, Weight::bold), on ? T.text : T.muted);
        }
    }

    void Segmented::mouseUp (const MouseEvent& e)
    {
        if (! e.mouseWasClicked())
            return;
        const auto b = boxes();
        for (size_t i = 0; i < b.size(); ++i)
            if (b[i].contains (e.position) && (int) i != selected)
            {
                selected = (int) i;
                repaint();
                if (onChange)
                    onChange (selected);
            }
    }

    //==============================================================================
    // Capsule

    void Capsule::setContent (const String& c, const String& v)
    {
        if (c != caption || v != value)
        {
            caption = c;
            value = v;
            repaint();
        }
    }

    int Capsule::preferredWidth() const
    {
        return (int) std::ceil (14.0f + textWidth (font (10.5f, Weight::bold, 0.13f), pro::upper (caption)) + 10.0f
                                + textWidth (font (14.0f, Weight::bold), value) + 10.0f + 10.0f + 12.0f + 2.0f);
    }

    void Capsule::paint (Graphics& g)
    {
        const auto& look = pro::lookOf (*this);
        const auto& T = look.tokens();
        const auto r = getLocalBounds().toFloat().withSizeKeepingCentre ((float) getWidth(), 34.0f);
        g.setColour (isMouseOver() ? T.ctrlHi.withMultipliedAlpha (look.dark ? 0.6f : 1.0f) : T.ctrl);
        g.fillRoundedRectangle (r, 17.0f);
        g.setColour (T.line2);
        g.drawRoundedRectangle (r.reduced (0.5f), 16.5f, 1.0f);
        auto inner = r.withTrimmedLeft (14.0f).withTrimmedRight (12.0f);
        const auto capFont = font (10.5f, Weight::bold, 0.13f);
        const auto cap = pro::upper (caption);
        drawText (g, cap, inner.removeFromLeft (textWidth (capFont, cap) + 1.0f), capFont, T.muted);
        inner.removeFromLeft (10.0f);
        const auto chevron = inner.removeFromRight (10.0f).withSizeKeepingCentre (10.0f, 10.0f);
        inner.removeFromRight (10.0f);
        drawText (g, value, inner, font (14.0f, Weight::bold), T.text);
        const float k = 10.0f / 12.0f;
        Path p;
        p.startNewSubPath (chevron.getX() + 3.0f * k, chevron.getY() + 4.5f * k);
        p.lineTo (chevron.getX() + 6.0f * k, chevron.getY() + 7.5f * k);
        p.lineTo (chevron.getX() + 9.0f * k, chevron.getY() + 4.5f * k);
        g.setColour (T.text);
        strokeRound (g, p, 1.6f);
    }

    void Capsule::mouseUp (const MouseEvent& e)
    {
        if (e.mouseWasClicked() && onClick)
            onClick (*this);
    }

    //==============================================================================
    // Kopfzeile: wie Profi-Linie, Name/A-B/Bypass in text

    class Shell::Header : public Component, public SettableTooltipClient
    {
    public:
        explicit Header (Shell& s) : shell (s), presets (s.processor.presets(), s.sessionRef)
        {
            addAndMakeVisible (presets);
        }

        Rectangle<float> bypassBox() const     { return { (float) designW - 12.0f - 30.0f, 9.0f, 30.0f, 30.0f }; }
        Rectangle<float> latencyBox() const
        {
            // Feste Breite (Platz für "888.8 ms"), sonst verschiebt eine längere Latenz die ganze Kopfzeile
            const auto f = font (11.5f, Weight::semiBold, 0.0f, true);
            const float w = std::ceil (jmax (textWidth (f, "888.8 ms"), textWidth (f, latencyText)) + 18.0f);
            return { bypassBox().getX() - 10.0f - w, 13.0f, w, 22.0f };
        }
        Rectangle<float> redoBox() const       { return { latencyBox().getX() - 10.0f - 28.0f, 10.0f, 28.0f, 28.0f }; }
        Rectangle<float> undoBox() const       { return { redoBox().getX() - 10.0f - 28.0f, 10.0f, 28.0f, 28.0f }; }
        Rectangle<float> abBox() const
        {
            const float w = pro::Pills::itemWidth ("A", 8, 12.0f) + 2.0f + pro::Pills::itemWidth ("B", 8, 12.0f);
            return { undoBox().getX() - 10.0f - w, 13.0f, w, 22.0f };
        }
        float leftEnd() const
        {
            return 46.0f + textWidth (font (12.0f, Weight::bold, 0.2f), "FH") + 7.0f + textWidth (font (21.0f, Weight::bold, -0.01f), headName());
        }

        void resized() override
        {
            // Preset-Leiste mittig zwischen Name und A/B
            const float l = leftEnd() + 10.0f, r = abBox().getX() - 10.0f;
            const float w = (float) pro::PresetCapsule::width;
            presets.setBounds (Rectangle<float> (l + jmax (0.0f, (r - l - w) * 0.5f), 0.0f, w, (float) headH).toNearestInt());
        }

        void paint (Graphics& g) override
        {
            const auto& look = shell.look();
            const auto& T = look.tokens();
            const auto mouse = getMouseXYRelative().toFloat();
            const bool over = isMouseOver (true);

            static const Path mark = Drawable::parseSVGPath (
                "M2.5 8.35C2.5 7.88 2.83 7.3 3.23 7.06L9.38 3.37C9.72 3.17 10.28 3.17 10.62 3.37L16.77 7.06C17.17 7.3 17.5 7.88 17.5 8.35"
                "V14.35C17.5 15.26 16.76 16 15.85 16H4.15C3.24 16 2.5 15.26 2.5 14.35ZM7 10.5C6.45 10.5 6 10.95 6 11.5C6 12.05 6.45 12.5 7 12.5"
                "H13C13.55 12.5 14 12.05 14 11.5C14 10.95 13.55 10.5 13 10.5ZM11 17.25V18.5C11 19.05 10.55 19.5 10 19.5C9.45 19.5 9 19.05 9 18.5"
                "V17.25ZM10 0.5C10.55 0.5 11 0.95 11 1.5V2.02L10.81 1.9C10.37 1.61 9.63 1.61 9.19 1.9L9 2.02V1.5C9 0.95 9.45 0.5 10 0.5Z");
            g.setColour (T.text);
            g.fillPath (mark, AffineTransform::translation (16.0f, 14.0f));

            const auto fhFont = font (12.0f, Weight::bold, 0.2f);
            const auto nameFont = font (21.0f, Weight::bold, -0.01f);
            const float baseline = 24.0f + (nameFont.getAscent() - nameFont.getDescent()) * 0.5f;
            g.setFont (fhFont);
            g.setColour (T.muted);
            g.drawSingleLineText ("FH", 46, roundToInt (baseline));
            g.setFont (nameFont);
            g.setColour (T.text);
            g.drawSingleLineText (headName(), roundToInt (46.0f + textWidth (fhFont, "FH") + 7.0f), roundToInt (baseline));

            pro::Pills::draw (g, abBox(), { "A", "B" }, shell.sessionRef.activeSlot(), 22, 8, 12.0f, 2.0f, look);

            for (int i = 0; i < 2; ++i)
            {
                const auto box = i == 0 ? undoBox() : redoBox();
                const bool can = i == 0 ? shell.canUndo() : shell.canRedo();
                if (over && can && box.contains (mouse))
                {
                    g.setColour (T.ctrl);
                    g.fillRoundedRectangle (box, 6.0f);
                }
                const auto ic = box.withSizeKeepingCentre (14.0f, 14.0f);
                Path p = Drawable::parseSVGPath (i == 0 ? "M5 4L2.5 6.5 5 9M3 6.5h6.5a3.5 3.5 0 0 1 0 7H7"
                                                        : "M11 4l2.5 2.5L11 9M13 6.5H6.5a3.5 3.5 0 0 0 0 7H9");
                p.applyTransform (AffineTransform::scale (14.0f / 16.0f).translated (ic.getX(), ic.getY()));
                g.setColour (can ? T.muted : T.muted.withMultipliedAlpha (0.45f));
                strokeRound (g, p, 1.6f);
            }

            const auto lb = latencyBox();
            g.setColour (T.ctrl);
            g.fillRoundedRectangle (lb, 11.0f);
            drawText (g, latencyText, lb, font (11.5f, Weight::semiBold, 0.0f, true), T.muted, Justification::centred);

            // Bypass: Kreis 30, Rand 1,5 in text, ohne Füllung; bei Bypass line2 und Symbol faint
            const auto bb = bypassBox();
            Path circle;
            circle.addEllipse (bb.reduced (0.75f));
            g.setColour (bypassed ? T.line2 : T.text);
            g.strokePath (circle, PathStrokeType (1.5f));
            Path power = Drawable::parseSVGPath ("M8 2v5.5M4.4 4.6a5 5 0 1 0 7.2 0");
            const auto pi = bb.withSizeKeepingCentre (14.0f, 14.0f);
            power.applyTransform (AffineTransform::scale (14.0f / 16.0f).translated (pi.getX(), pi.getY()));
            g.setColour (bypassed ? T.faint : T.text);
            g.strokePath (power, PathStrokeType (1.8f, PathStrokeType::curved, PathStrokeType::rounded));
        }

        void mouseMove (const MouseEvent&) override   { repaint(); }
        void mouseExit (const MouseEvent&) override   { repaint(); }

        void mouseUp (const MouseEvent& e) override
        {
            if (! e.mouseWasClicked())
                return;
            const auto p = e.position;
            if (bypassBox().expanded (2.0f).contains (p))
            {
                if (auto* b = shell.processor.getBypassParameter())
                {
                    b->beginChangeGesture();
                    b->setValueNotifyingHost (b->getValue() > 0.5f ? 0.0f : 1.0f);
                    b->endChangeGesture();
                }
            }
            else if (undoBox().contains (p))   shell.undo();
            else if (redoBox().contains (p))   shell.redo();
            else if (abBox().contains (p))
                shell.sessionRef.selectSlot (p.x < abBox().getX() + pro::Pills::itemWidth ("A", 8, 12.0f) + 1.0f ? 0 : 1);
            repaint();
        }

        String getTooltip() override
        {
            const auto p = getMouseXYRelative().toFloat();
            if (bypassBox().contains (p))   return tr ("kit.bypass.tip");
            if (latencyBox().contains (p))  return tr ("kit.latency.tip");
            if (undoBox().contains (p))     return tr ("pro.undo");
            if (redoBox().contains (p))     return tr ("pro.redo");
            if (abBox().contains (p))       return tr ("pro.ab.tip");
            return {};
        }

        Shell& shell;
        pro::PresetCapsule presets;
        String latencyText { "0 ms" };
        bool bypassed = false;
    };

    //==============================================================================
    // Kette: Linie, Kacheln, Verbindung zur Modulleiste (Körper y 0 .. 104)

    class Shell::ChainRow : public Component, public SettableTooltipClient
    {
    public:
        explicit ChainRow (Shell& s) : shell (s)
        {
            addChildComponent (anchor);
            anchor.setInterceptsMouseClicks (false, false);
        }

        struct Hint { String text; double start = 0.0; };

        void update (std::vector<Tile> newTiles)
        {
            const double now = Time::getMillisecondCounterHiRes() * 0.001;
            const float dt = lastUpdate > 0.0 ? (float) jlimit (0.0, 0.2, now - lastUpdate) : 1.0f / 30.0f;
            lastUpdate = now;
            // Aktivitätsbalken: Anstieg ~10 ms, Abfall ~300 ms (je Kachel-ID, damit Umsortieren nicht springt)
            const float rise = 1.0f - std::exp (-dt / 0.010f), fall = 1.0f - std::exp (-dt / 0.300f);
            for (auto& t : newTiles)
            {
                const auto key = t.id.isNotEmpty() ? t.id : t.name;
                auto& v = shown[key];
                const float target = t.on ? jlimit (0.0f, 1.0f, t.activity) : 0.0f;
                v += (target - v) * (target > v ? rise : fall);
                t.activity = v;
            }
            for (auto it = hints.begin(); it != hints.end();)
                it = now - it->second.start > 1.5 ? hints.erase (it) : std::next (it);
            tiles = std::move (newTiles);
            selected = shell.getSelectedTile();
            repaint();
        }

        float tileWidth() const
        {
            const int n = (int) tiles.size();
            const float room = (float) designW - 28.0f;
            const float full = (float) (n * tileW + (n - 1) * tileGap);
            return full <= room || n == 0 ? (float) tileW : (room - (float) ((n - 1) * tileGap)) / (float) n;
        }

        Rectangle<float> tileRect (int i) const
        {
            const int n = (int) tiles.size();
            const float w = tileWidth();
            const float total = (float) n * w + (float) (n - 1) * (float) tileGap;
            const float x0 = 14.0f + ((float) designW - 28.0f - total) * 0.5f;
            return { x0 + (float) i * (w + (float) tileGap), (float) tileTop, w, (float) tileH };
        }

        static Rectangle<float> dotArea (Rectangle<float> r)   { return { r.getX() + 4.0f, r.getY() + 4.0f, 24.0f, 24.0f }; }

        int tileAt (Point<float> p) const
        {
            for (int i = 0; i < (int) tiles.size(); ++i)
                if (tileRect (i).contains (p))
                    return i;
            return -1;
        }

        void paint (Graphics& g) override
        {
            const auto& look = shell.look();
            const auto& T = look.tokens();
            const float ly = shell.chainLineY;

            // Linie 2 px line2 über die volle Breite, Punkt links (faint) und rechts (text)
            g.setColour (T.line2);
            g.fillRect (14.0f, ly - 1.0f, (float) designW - 28.0f, 2.0f);
            g.setColour (T.faint);
            g.fillEllipse (Rectangle<float> (8.0f, 8.0f).withCentre ({ 14.0f, ly }));
            g.setColour (T.text);
            g.fillEllipse (Rectangle<float> (8.0f, 8.0f).withCentre ({ (float) designW - 14.0f, ly }));

            // Verbindung gewählte Kachel -> Modulleiste (2 px, y 90 .. 104)
            if (isPositiveAndBelow (selected, (int) tiles.size()) && dragIndex < 0)
            {
                const auto r = tileRect (selected);
                g.setColour (colourOf (tiles[(size_t) selected], T));
                g.fillRect (r.getCentreX() - 1.0f, 90.0f, 2.0f, 14.0f);
            }

            const double now = Time::getMillisecondCounterHiRes() * 0.001;
            for (int i = 0; i < (int) tiles.size(); ++i)
                if (i != dragIndex)
                    paintTile (g, tiles[(size_t) i], tileRect (i), i == selected, now, look);
            if (isPositiveAndBelow (dragIndex, (int) tiles.size()))
            {
                // Einfügemarke und gezogene Kachel
                const auto target = dropIndex();
                const auto tr = tileRect (jlimit (0, (int) tiles.size() - 1, target));
                g.setColour (T.text.withAlpha (0.6f));
                g.fillRoundedRectangle (Rectangle<float> (target > dragIndex ? tr.getRight() + 3.0f : tr.getX() - 5.0f, tr.getY(), 2.0f, tr.getHeight()), 1.0f);
                auto r = tileRect (dragIndex).withX (dragX - grabOffset);
                Graphics::ScopedSaveState s (g);
                paintTile (g, tiles[(size_t) dragIndex], r, true, now, look);
            }
        }

        static Colour colourOf (const Tile& t, const pro::Tokens& T)
        {
            return t.kind == Tile::Kind::neutral ? T.text : t.kind == Tile::Kind::add ? T.muted : t.colour;
        }

        void paintTile (Graphics& g, const Tile& t, Rectangle<float> r, bool sel, double now, const Look& look)
        {
            const auto& T = look.tokens();
            const auto col = colourOf (t, T);
            if (t.kind == Tile::Kind::add)
            {
                Path outline;
                outline.addRoundedRectangle (r.reduced (0.5f), 10.0f);
                Path dashed;
                const float dashes[] = { 4.0f, 3.0f };
                PathStrokeType (1.0f).createDashedStroke (dashed, outline, dashes, 2);
                g.setColour (isMouseOver() && r.contains (getMouseXYRelative().toFloat()) ? T.muted : T.line2);
                g.fillPath (dashed);
                drawText (g, "+", r, font (20.0f, Weight::regular), T.muted, Justification::centred);
                return;
            }

            const auto key = t.id.isNotEmpty() ? t.id : t.name;
            const auto hint = hints.find (key);
            const float hintAge = hint != hints.end() ? (float) (now - hint->second.start) : 99.0f;
            const float pulse = hintAge < 0.7f ? std::sin (MathConstants<float>::pi * hintAge / 0.7f) : 0.0f;

            Graphics::ScopedSaveState state (g);
            g.beginTransparencyLayer (t.on || sel ? 1.0f : 0.55f);
            Path box;
            box.addRoundedRectangle (r, 10.0f);
            g.setColour (tileFill (look.dark));
            g.fillPath (box);
            {
                Graphics::ScopedSaveState clip (g);
                g.reduceClipRegion (box);
                g.setColour (t.on ? col : T.line2);
                g.fillRect (r.withWidth (3.0f));   // Farbstreifen links
            }
            // Rand: gewählt 1 px + Schein 1 px in Modulfarbe; Hinweis: einmal pulsieren
            if (sel || pulse > 0.0f)
            {
                g.setColour (sel ? col : col.withAlpha (pulse));
                g.drawRoundedRectangle (r.reduced (0.5f), 9.5f, 1.0f);
                g.drawRoundedRectangle (r.expanded (0.5f), 10.5f, 1.0f + pulse * (sel ? 1.0f : 1.5f));
            }
            else
            {
                g.setColour (T.line2);
                g.drawRoundedRectangle (r.reduced (0.5f), 9.5f, 1.0f);
            }

            // Punkt 6 px + Name 12/700
            auto line1 = Rectangle<float> (r.getX() + 12.0f, r.getY() + 10.0f, r.getWidth() - 22.0f, 15.0f);
            drawDot (g, { line1.getX() + 3.0f, line1.getCentreY() }, 6.0f, t.on, col, T.faint);
            line1.removeFromLeft (6.0f + 5.0f);
            drawText (g, t.name, line1, font (12.0f, Weight::bold), T.text);

            // Wert 11,5/600 muted, oder der Hinweis in Modulfarbe
            const auto line2 = Rectangle<float> (r.getX() + 12.0f, r.getY() + 28.0f, r.getWidth() - 22.0f, 15.0f);
            if (hint != hints.end())
                drawText (g, hint->second.text, line2, font (11.5f, Weight::bold, 0.0f, true),
                          look.dark ? col : col.darker (0.15f));
            else
                drawText (g, t.value, line2, font (11.5f, Weight::semiBold, 0.0f, true), T.muted);

            // Aktivitätsbalken 2 px: track + Füllung in Modulfarbe
            const auto track = Rectangle<float> (r.getX() + 12.0f, r.getBottom() - 10.0f, r.getWidth() - 22.0f, 2.0f);
            g.setColour (T.track);
            g.fillRoundedRectangle (track, 1.0f);
            if (t.on && t.activity > 0.002f)
            {
                g.setColour (col);
                g.fillRoundedRectangle (track.withWidth (track.getWidth() * jlimit (0.0f, 1.0f, t.activity)), 1.0f);
            }
            g.endTransparencyLayer();
        }

        int dropIndex() const
        {
            const float cx = dragX - grabOffset + tileWidth() * 0.5f;
            int best = dragIndex;
            float bestD = 1.0e9f;
            for (int i = 0; i < (int) tiles.size(); ++i)
                if (shell.canDragTile (i) || i == dragIndex)
                {
                    const float d = std::abs (tileRect (i).getCentreX() - cx);
                    if (d < bestD) { bestD = d; best = i; }
                }
            return best;
        }

        void mouseMove (const MouseEvent&) override  { repaint(); }
        void mouseExit (const MouseEvent&) override  { repaint(); }

        void mouseDown (const MouseEvent& e) override
        {
            pressIndex = tileAt (e.position);
            dragIndex = -1;
            if (pressIndex >= 0 && e.mods.isPopupMenu())
            {
                const auto& t = tiles[(size_t) pressIndex];
                if (t.kind == Tile::Kind::module)
                {
                    anchor.setBounds (tileRect (pressIndex).toNearestInt());
                    shell.tileMenu (pressIndex, anchor);
                }
                pressIndex = -1;
            }
            if (pressIndex >= 0)
                grabOffset = e.position.x - tileRect (pressIndex).getX();
        }

        void mouseDrag (const MouseEvent& e) override
        {
            if (pressIndex < 0)
                return;
            if (dragIndex < 0 && e.getDistanceFromDragStart() > 4 && shell.canDragTile (pressIndex))
                dragIndex = pressIndex;
            if (dragIndex >= 0)
            {
                dragX = e.position.x;
                repaint();
            }
        }

        void mouseUp (const MouseEvent& e) override
        {
            if (dragIndex >= 0)
            {
                const int from = dragIndex, to = dropIndex();
                dragIndex = -1;
                pressIndex = -1;
                if (to != from)
                    shell.tileMoved (from, to);
                repaint();
                return;
            }
            const int i = pressIndex;
            pressIndex = -1;
            if (i < 0 || ! e.mouseWasClicked() || tileAt (e.position) != i)
                return;
            const auto& t = tiles[(size_t) i];
            if (t.kind == Tile::Kind::add)
            {
                anchor.setBounds (tileRect (i).toNearestInt());
                shell.addTileClicked (anchor);
            }
            else if (t.kind == Tile::Kind::module && dotArea (tileRect (i)).contains (e.position))
                shell.tileDotClicked (i);
            else
                shell.tileClicked (i);
        }

        String getTooltip() override
        {
            const int i = tileAt (getMouseXYRelative().toFloat());
            if (i < 0)
                return {};
            const auto& t = tiles[(size_t) i];
            if (t.kind == Tile::Kind::add)
                return tr ("chain.add.tip");
            if (t.kind == Tile::Kind::module && dotArea (tileRect (i)).contains (getMouseXYRelative().toFloat()))
                return tr ("chain.dot.tip");
            return tr (shell.canDragTile (i) ? "chain.tile.drag.tip" : "chain.tile.tip");
        }

        Shell& shell;
        std::vector<Tile> tiles;
        std::map<String, float> shown;
        std::map<String, Hint> hints;
        int selected = -1, pressIndex = -1, dragIndex = -1;
        float dragX = 0.0f, grabOffset = 0.0f;
        double lastUpdate = 0.0;
        Component anchor;
    };

    //==============================================================================
    // Modulleiste (x 16 .. 1184, Körper y 104 .. 148)

    class Shell::Bar : public Component, public SettableTooltipClient
    {
    public:
        explicit Bar (Shell& s) : shell (s)
        {
            addAndMakeVisible (slot);
            slot.setInterceptsMouseClicks (false, true);
        }

        static constexpr float cy = 24.0f;   // Mitte unter der 2-px-Linie

        Rectangle<float> onTag() const
        {
            if (! info.showOnTag)
                return {};
            const auto tf = font (10.0f, Weight::bold, 0.14f);
            const float w = 11.0f + 6.0f + 6.0f + textWidth (tf, pro::upper (tr ("chain.on"))) + 11.0f;
            return { tagX, cy - 12.0f, std::ceil (w), 24.0f };
        }

        void setInfo (const ModuleBar& b)
        {
            const bool changed = b.title != info.title || b.meta != info.meta || b.big != info.big || b.sub != info.sub
                              || b.colour != info.colour || b.on != info.on || b.showOnTag != info.showOnTag;
            info = b;
            if (changed)
            {
                resized();
                repaint();
            }
        }

        void resized() override
        {
            const auto bigF = font (18.0f, Weight::bold, 0.0f, true);
            const auto subF = font (11.5f, Weight::semiBold);
            float x = (float) getWidth() - 6.0f;
            x -= textWidth (subF, info.sub);
            subX = x;
            x -= 10.0f + textWidth (bigF, info.big);
            bigX = x;
            x -= 8.0f + 10.0f;
            slot.setBounds (Rectangle<float> (x - (float) slotW, 2.0f, (float) slotW, (float) barH).toNearestInt());
        }

        void paint (Graphics& g) override
        {
            const auto& look = shell.look();
            const auto& T = look.tokens();
            g.setColour (info.colour);
            g.fillRect (0.0f, 0.0f, (float) getWidth(), 2.0f);

            float x = 12.0f;
            const auto dotR = Rectangle<float> (9.0f, 9.0f).withCentre ({ x + 4.5f, cy });
            if (info.dotGlow)
            {
                Path p;
                p.addEllipse (dotR);
                DropShadow (info.colour, 8, {}).drawForPath (g, p);
            }
            g.setColour (info.colour);
            g.fillEllipse (dotR);
            x += 9.0f + 10.0f;
            const auto tf = font (15.0f, Weight::bold);
            drawText (g, info.title, { x, 0.0f, textWidth (tf, info.title) + 2.0f, cy * 2.0f }, tf, T.text);
            x += textWidth (tf, info.title) + 10.0f;
            const auto mf = font (12.0f, Weight::semiBold);
            if (info.meta.isNotEmpty())
            {
                drawText (g, info.meta, { x, 0.0f, textWidth (mf, info.meta) + 2.0f, cy * 2.0f }, mf, T.muted);
                x += textWidth (mf, info.meta) + 10.0f;
            }
            tagX = x + 6.0f;

            if (info.showOnTag)
            {
                // Schild ON: 24 hoch, Rand Modulfarbe, Füllung 16 % / 12 %, Punkt 6 mit Schein; aus: wie Leucht-Schild aus
                const auto r = onTag();
                if (info.on)
                {
                    g.setColour (info.colour.withAlpha (look.dark ? 0.16f : 0.12f));
                    g.fillRoundedRectangle (r, 12.0f);
                }
                g.setColour (info.on ? info.colour : T.line2);
                g.drawRoundedRectangle (r.reduced (0.5f), 11.5f, 1.0f);
                drawDot (g, { r.getX() + 11.0f + 3.0f, cy }, 6.0f, info.on, info.colour, T.faint, info.on ? 6.0f : 0.0f);
                drawText (g, pro::upper (tr ("chain.on")), r.withTrimmedLeft (11.0f + 6.0f + 6.0f), font (10.0f, Weight::bold, 0.14f),
                          info.on ? T.text : T.muted);
            }

            drawText (g, info.big, { bigX, 0.0f, (float) getWidth(), cy * 2.0f }, font (18.0f, Weight::bold, 0.0f, true), T.text);
            drawText (g, info.sub, { subX, 0.0f, (float) getWidth() - subX, cy * 2.0f }, font (11.5f, Weight::semiBold), T.muted);
        }

        void mouseUp (const MouseEvent& e) override
        {
            if (e.mouseWasClicked() && info.showOnTag && onTag().contains (e.position))
                shell.moduleBarOnClicked();
        }

        String getTooltip() override
        {
            if (info.showOnTag && onTag().contains (getMouseXYRelative().toFloat()))
                return tr ("chain.on.tip");
            return {};
        }

        Shell& shell;
        ModuleBar info;
        Component slot;
        int slotW = 0;
        float bigX = 0.0f, subX = 0.0f, tagX = 0.0f;
    };

    //==============================================================================
    // Plugin-Bereich: eingebetteter Editor mittig eingepasst, Rand in Modulfarbe (30 %) mit leichtem Schein

    class Shell::PluginHost : public Component,
                              private ComponentListener
    {
    public:
        explicit PluginHost (Shell& s) : shell (s) {}

        ~PluginHost() override { detach(); }

        void show (std::unique_ptr<AudioProcessorEditor> e, Colour c, int hiddenTop)
        {
            detach();
            editor = std::move (e);
            colour = c;
            if (editor == nullptr)
            {
                setVisible (false);
                if (auto* p = getParentComponent()) p->repaint();
                return;
            }
            isPro = dynamic_cast<pro::Editor*> (editor.get()) != nullptr;
            hidden = isPro ? 0 : jmax (0, hiddenTop);
            if (isPro)
                editor->setSize (pro::Editor::designW, pro::Editor::designH);   // Standardgröße 960 x 600
            addAndMakeVisible (*editor);
            editor->addComponentListener (this);
            setVisible (true);
            layout();
        }

        /** Sichtbaren Teil des Editors in die freie Fläche unter der Modulleiste einpassen: vollständig, proportional
            (höchstens Originalgröße), waagrecht und senkrecht mittig. Profi-Plugins: Kopflinie bis Fußlinie (960 x 522),
            ältere Editoren ohne ihren Alu-Kopf. Folgt Größenänderungen des Editors. */
        void layout()
        {
            if (editor == nullptr)
                return;
            const float top = isPro ? (float) pro::Editor::headH : (float) hidden;
            const float w = (float) jmax (1, editor->getWidth());
            const float h = isPro ? (float) (pro::Editor::designH - pro::Editor::headH - pro::Editor::footH)
                                  : (float) jmax (1, editor->getHeight() - hidden);
            const auto area = Rectangle<float> (16.0f, (float) pluginTop, (float) designW - 32.0f, (float) (bodyH - pluginTop) - 16.0f);
            const float s = jmin (1.0f, area.getWidth() / w, area.getHeight() / h);
            frame = Rectangle<float> (w * s, h * s).withCentre (area.getCentre());
            // auf ganze Pixel legen, damit der Rand scharf bleibt
            frame = frame.withPosition (std::round (frame.getX()), std::round (frame.getY()));
            const bool was = inLayout;
            inLayout = true;
            editor->setTopLeftPosition (0, 0);
            editor->setTransform (AffineTransform::translation (0.0f, -top).scaled (s));
            inLayout = was;
            setBounds (frame.getSmallestIntegerContainer());
            if (auto* p = getParentComponent()) p->repaint();
            repaint();
        }

        /** Radius passend zum Fenster: Profi-Plugins 12, ältere Rahmen-Editoren 5 (Backen der Alu/Gold-Rahmen). */
        float radius() const    { return isPro ? 12.0f : 5.0f; }

        void paintOverChildren (Graphics& g) override
        {
            // Ecken in Hintergrundfarbe abrunden, dann feiner Rand 1 px in Modulfarbe (30 %)
            const auto& look = shell.look();
            const auto r = getLocalBounds().toFloat();
            const float rad = radius();
            Path corners;
            corners.addRectangle (r.expanded (1.0f));
            Path round;
            round.addRoundedRectangle (r, rad);
            corners.addPath (round);
            corners.setUsingNonZeroWinding (false);
            const float wy = (float) (bodyY + getY());
            g.setGradientFill (ColourGradient::vertical (backgroundAt (look.dark, wy), 0.0f,
                                                         backgroundAt (look.dark, wy + r.getHeight()), r.getHeight()));
            g.fillPath (corners);
            g.setColour (colour.withAlpha (0.30f));
            g.drawRoundedRectangle (r.reduced (0.5f), rad - 0.5f, 1.0f);
        }

        Shell& shell;
        std::unique_ptr<AudioProcessorEditor> editor;
        Colour colour;
        Rectangle<float> frame;

    private:
        void detach()
        {
            if (editor != nullptr)
                editor->removeComponentListener (this);
            editor.reset();
        }

        void componentMovedOrResized (Component&, bool, bool wasResized) override
        {
            if (wasResized && ! inLayout)
                layout();
        }

        bool isPro = false, inLayout = false;
        int hidden = 0;
    };

    //==============================================================================
    // Fußleiste

    class Shell::Footer : public Component, public SettableTooltipClient
    {
    public:
        explicit Footer (Shell& s) : shell (s)
        {
            addChildComponent (anchor);
            anchor.setInterceptsMouseClicks (false, false);
        }

        struct Item
        {
            FooterEntry def;
            std::unique_ptr<pro::ParamRef> param;
            Rectangle<float> box;
        };

        void setEntries (std::vector<FooterEntry> list)
        {
            items.clear();
            for (auto& d : list)
            {
                Item it;
                it.def = std::move (d);
                if (it.def.parameterId.isNotEmpty())
                    it.param = std::make_unique<pro::ParamRef> (shell.processor.params, it.def.parameterId);
                items.push_back (std::move (it));
            }
            repaint();
        }

        String caption (const Item& it) const
        {
            if (it.def.captionKey.isNotEmpty())
                return tr (it.def.captionKey);
            return it.param != nullptr ? it.param->name() : String();
        }

        String value (const Item& it) const
        {
            if (it.def.kind == FooterEntry::Kind::button)
                return it.def.valueText ? it.def.valueText() : String();
            return it.param != nullptr && *it.param ? it.param->text() : String();
        }

        bool toggleOn (const Item& it) const   { return it.param != nullptr && *it.param && it.param->value01() > 0.5f; }

        void layout()
        {
            float x = 10.0f;
            const auto f = font (12.0f, Weight::semiBold);
            const auto vf = font (12.0f, Weight::bold, 0.0f, true);
            for (auto& it : items)
            {
                float w = 0.0f;
                switch (it.def.kind)
                {
                    case FooterEntry::Kind::separator: it.box = { x + 4.0f, 8.0f, 1.0f, 14.0f }; x += 9.0f + 4.0f; continue;
                    case FooterEntry::Kind::toggle:    w = 7.0f + 6.0f + 6.0f + textWidth (f, caption (it)) + 7.0f; break;
                    case FooterEntry::Kind::param:
                    case FooterEntry::Kind::button:    w = 7.0f + textWidth (f, caption (it)) + 6.0f + textWidth (vf, value (it)) + 7.0f; break;
                }
                it.box = { x, 4.0f, std::ceil (w), 22.0f };
                x += it.box.getWidth() + 4.0f;
            }
            hintX = x + 2.0f;
        }

        void paint (Graphics& g) override
        {
            const auto& look = shell.look();
            const auto& T = look.tokens();
            layout();
            const auto f = font (12.0f, Weight::semiBold);
            const auto vf = font (12.0f, Weight::bold, 0.0f, true);
            const auto mouse = getMouseXYRelative().toFloat();
            for (auto& it : items)
            {
                auto b = it.box;
                if (it.def.kind == FooterEntry::Kind::separator)
                {
                    g.setColour (T.line2);
                    g.fillRect (b);
                    continue;
                }
                if (isMouseOver() && b.contains (mouse))
                {
                    g.setColour (T.ctrl);
                    g.fillRoundedRectangle (b, 5.0f);
                }
                b.removeFromLeft (7.0f);
                const auto cap = caption (it);
                if (it.def.kind == FooterEntry::Kind::toggle)
                {
                    drawDot (g, { b.getX() + 3.0f, b.getCentreY() }, 6.0f, toggleOn (it), T.text, T.faint);
                    b.removeFromLeft (12.0f);
                    drawText (g, cap, b, f, T.muted);
                    continue;
                }
                drawText (g, cap, b.removeFromLeft (textWidth (f, cap) + 1.0f), f, T.muted);
                b.removeFromLeft (5.0f);
                drawText (g, value (it), b, vf, T.text);
            }

            if (hintKey.isNotEmpty())
                drawText (g, tr (hintKey), { hintX, 0.0f, meterX() - hintX - 12.0f, (float) getHeight() }, font (12.0f), T.muted);

            // Pegel In/Out: zwei Balken 44 x 3 mit 3 px Abstand, In = faint, Out = Farbe des gewählten Moduls
            for (int i = 0; i < 2; ++i)
            {
                const auto track = Rectangle<float> (meterX(), (float) getHeight() * 0.5f - 4.5f + (float) i * 6.0f, 44.0f, 3.0f);
                g.setColour (T.track);
                g.fillRoundedRectangle (track, 1.5f);
                const float level = jlimit (0.0f, 1.0f, ((i == 0 ? inDb : outDb) + 60.0f) / 60.0f);
                if (level > 0.0f)
                {
                    g.setColour (i == 0 ? T.faint : outColour);
                    g.fillRoundedRectangle (track.withWidth (jmax (2.0f, 44.0f * level)), 1.5f);
                }
            }
        }

        float meterX() const   { return (float) getWidth() - 10.0f - 44.0f; }

        Item* itemAt (Point<float> p)
        {
            for (auto& it : items)
                if (it.def.kind != FooterEntry::Kind::separator && it.box.contains (p))
                    return &it;
            return nullptr;
        }

        void mouseMove (const MouseEvent&) override  { repaint(); }
        void mouseExit (const MouseEvent&) override  { repaint(); }

        void mouseDown (const MouseEvent& e) override
        {
            dragItem = itemAt (e.position);
            if (dragItem != nullptr && dragItem->def.kind == FooterEntry::Kind::param && dragItem->param != nullptr
                && *dragItem->param && dragItem->param->numChoices() == 0)
            {
                dragStart = dragItem->param->value01();
                dragItem->param->begin();
            }
        }

        void mouseDrag (const MouseEvent& e) override
        {
            if (dragItem != nullptr && dragItem->def.kind == FooterEntry::Kind::param && dragItem->param != nullptr
                && *dragItem->param && dragItem->param->numChoices() == 0)
                dragItem->param->set01 (dragStart + pro::interact::dragDelta ((float) -e.getDistanceFromDragStartY(),
                                                                              1.0f / pro::interact::dragPerPixel, e.mods.isShiftDown()));
        }

        void mouseUp (const MouseEvent& e) override
        {
            auto* it = dragItem;
            dragItem = nullptr;
            if (it == nullptr)
                return;
            anchor.setBounds (it->box.toNearestInt());
            if (it->def.kind == FooterEntry::Kind::button)
            {
                if (e.mouseWasClicked() && it->def.onClick)
                    it->def.onClick (anchor);
            }
            else if (it->param != nullptr && *it->param)
            {
                auto& p = *it->param;
                if (it->def.kind == FooterEntry::Kind::toggle)
                {
                    if (e.mouseWasClicked())
                        p.setOnce01 (p.value01() > 0.5f ? 0.0f : 1.0f);
                }
                else if (p.numChoices() == 0)
                    p.end();
                else if (e.mouseWasClicked())
                    showChoices (p);
            }
            repaint();
        }

        void showChoices (pro::ParamRef& param)
        {
            const auto list = param.choices();
            const int current = roundToInt (param.plain());
            PopupMenu menu;
            for (int i = 0; i < list.size(); ++i)
                menu.addItem (i + 1, list[i], true, i == current);
            auto& lnf = shell.lookAndFeel;
            menu.setLookAndFeel (&lnf);
            auto* state = param.get();
            menu.showMenuAsync (lnf.menuOptions (anchor), [state] (int result)
            {
                if (result <= 0 || state == nullptr)
                    return;
                state->beginChangeGesture();
                state->setValueNotifyingHost (state->convertTo0to1 ((float) (result - 1)));
                state->endChangeGesture();
            });
        }

        void mouseDoubleClick (const MouseEvent& e) override
        {
            if (auto* it = itemAt (e.position); it != nullptr && it->def.kind == FooterEntry::Kind::param
                                                && it->param != nullptr && *it->param && it->param->numChoices() == 0)
                it->param->reset();
        }

        String getTooltip() override
        {
            if (auto* it = itemAt (getMouseXYRelative().toFloat()))
                return it->param != nullptr && *it->param ? it->param->name() : caption (*it);
            return {};
        }

        Shell& shell;
        std::vector<Item> items;
        Item* dragItem = nullptr;
        float dragStart = 0.0f, hintX = 10.0f;
        String hintKey;
        float inDb = -100.0f, outDb = -100.0f;
        Colour outColour { Colours::grey };
        Component anchor;
    };

    //==============================================================================
    // Root (1200 x 800, skaliert): Hintergrund, Leuchtschiene, Kopf, Körper, Fuß

    class Shell::Root : public Component, public pro::LookHolder
    {
    public:
        struct Body : Component, pro::LookHolder
        {
            explicit Body (Shell& s) : shell (s) { setInterceptsMouseClicks (false, true); }

            void paint (Graphics& g) override
            {
                // Schatten unter dem eingebetteten Fenster (0 24 50, schwarz 50 % / 18 %), dann ganz leichter Schein
                // in Modulfarbe rund um den Rahmen
                if (host != nullptr && host->isVisible())
                {
                    Path p;
                    p.addRoundedRectangle (host->getBounds().toFloat(), host->radius());
                    DropShadow (Colour (0xff0a0e14).withAlpha (look.dark ? 0.5f : 0.18f), 50, { 0, 24 }).drawForPath (g, p);
                    DropShadow (host->colour.withAlpha (look.dark ? 0.22f : 0.16f), 12, {}).drawForPath (g, p);
                }
            }

            Shell& shell;
            PluginHost* host = nullptr;
        };

        explicit Root (Shell& s) : shell (s), header (s), body (s), chain (s), bar (s), host (s), footer (s)
        {
            setSize (designW, designH);
            addAndMakeVisible (body);
            addAndMakeVisible (header);
            addAndMakeVisible (footer);
            body.addAndMakeVisible (stage);
            body.addAndMakeVisible (chain);
            body.addAndMakeVisible (bar);
            body.addChildComponent (host);
            body.host = &host;
            stage.setInterceptsMouseClicks (false, true);
            header.setBounds (0, 0, designW, headH);
            body.setBounds (0, bodyY, designW, bodyH);
            footer.setBounds (0, designH - footH, designW, footH);
            chain.setBounds (0, 0, designW, barTop);
            bar.setBounds (16, barTop, designW - 32, barH + 2);
            stage.setBounds (0, pluginTop, designW, bodyH - pluginTop);
        }

        void paint (Graphics& g) override
        {
            const auto& T = look.tokens();
            const auto b = getLocalBounds().toFloat();
            g.setGradientFill (ColourGradient::vertical (backgroundTop (look.dark), 0.0f, backgroundBottom (look.dark), b.getHeight()));
            g.fillRect (b);

            // Leuchtschiene 3 px: Verlauf aus allen Modulfarben in Kettenreihenfolge
            if (railColours.size() >= 2)
            {
                ColourGradient rail (railColours.front(), 0.0f, 0.0f, railColours.back(), b.getWidth(), 0.0f, false);
                for (size_t i = 1; i + 1 < railColours.size(); ++i)
                    rail.addColour ((double) i / (double) (railColours.size() - 1), railColours[i]);
                g.setGradientFill (rail);
            }
            else
                g.setColour (railColours.empty() ? T.line2 : railColours.front());
            g.fillRect (0.0f, 0.0f, b.getWidth(), 3.0f);

            g.setColour (T.line);
            g.fillRect (0.0f, (float) headH, b.getWidth(), 1.0f);
            g.setColour (T.footBg);
            g.fillRect (0.0f, (float) (designH - footH), b.getWidth(), (float) footH);
            g.setColour (T.line);
            g.fillRect (0.0f, (float) (designH - footH - 1), b.getWidth(), 1.0f);
        }

        Shell& shell;
        Header header;
        Body body;
        Component stage;
        ChainRow chain;
        Bar bar;
        PluginHost host;
        Footer footer;
        std::vector<Colour> railColours;
    };

    //==============================================================================
    Shell::Shell (pb::Processor& p)
        : AudioProcessorEditor (p), processor (p), sessionRef (pro::Session::of (p))
    {
        root = std::make_unique<Root> (*this);
        addAndMakeVisible (*root);
        setLookAndFeel (&lookAndFeel);
        updateLook();
        ds::Theme::get().addChangeListener (this);

        int saved = (int) p.params.state.getProperty ("chainEditorWidth", designW);
        // Vorschaubilder: Fensterbreite über PB_CHAIN_WIDTH vorgeben (z.B. 900 = kleinstes Fenster)
        if (const int envW = SystemStats::getEnvironmentVariable ("PB_CHAIN_WIDTH", {}).getIntValue(); envW > 0)
            saved = envW;
        setResizable (true, true);
        setResizeLimits (minW, minW * designH / designW, maxW, maxW * designH / designW);
        if (auto* c = getConstrainer())
            c->setFixedAspectRatio ((double) designW / (double) designH);
        const int w = jlimit (minW, maxW, saved);
        setSize (w, w * designH / designW);
        startTimerHz (30);
    }

    Shell::~Shell()
    {
        stopTimer();
        ds::Theme::get().removeChangeListener (this);
        root = nullptr;
        setLookAndFeel (nullptr);
    }

    bool Shell::canUndo()   { return sessionRef.canUndo(); }
    bool Shell::canRedo()   { return sessionRef.canRedo(); }
    void Shell::undo()      { sessionRef.undo(); }
    void Shell::redo()      { sessionRef.redo(); }

    Component& Shell::barSlot()                  { return root->bar.slot; }
    Component& Shell::stage()                    { return root->stage; }
    const pro::Look& Shell::look() const         { return root->look; }

    void Shell::setBarSlotWidth (int w)
    {
        root->bar.slotW = w;
        root->bar.resized();
    }

    void Shell::showPlugin (std::unique_ptr<AudioProcessorEditor> e, Colour c, int hiddenTop)
    {
        root->host.show (std::move (e), c, hiddenTop);
        root->body.repaint();
    }

    AudioProcessorEditor* Shell::currentPlugin() const   { return root->host.editor.get(); }

    void Shell::setPluginColour (Colour c)
    {
        if (c != root->host.colour)
        {
            root->host.colour = c;
            root->host.repaint();
            root->body.repaint();   // Schein
        }
    }

    void Shell::setFooterEntries (std::vector<FooterEntry> e) { root->footer.setEntries (std::move (e)); }

    void Shell::setHintKey (const String& key)
    {
        root->footer.hintKey = key;
        root->footer.repaint();
    }

    void Shell::setPresetFormatter (std::function<String()> f)   { root->header.presets.setDisplayFormatter (std::move (f)); }

    void Shell::showTileHint (const String& tileId, const String& text)
    {
        root->chain.hints[tileId] = { text, Time::getMillisecondCounterHiRes() * 0.001 };
        root->chain.repaint();
    }

    void Shell::resized()
    {
        const float s = getScale();
        root->setTransform (AffineTransform::scale (s));
        root->setBounds (0, 0, designW, designH);
        lookAndFeel.setLook (root->look, s);
        if (getWidth() >= minW)
            processor.params.state.setProperty ("chainEditorWidth", getWidth(), nullptr);
    }

    void Shell::paint (Graphics& g)
    {
        // Erstes Bild (auch Vorschaubilder ohne Timer): Kette, Leiste und Latenz sofort füllen
        if (! primed)
        {
            primed = true;
            timerCallback();
        }
        g.fillAll (backgroundBottom (root->look.dark));
    }

    void Shell::updateLook()
    {
        const bool dark = ds::isDark();
        const bool bypassed = bypassedOf (processor);
        root->look = neutralLook (dark);
        root->body.look = Look::make (dark, root->look.accent, bypassed);
        root->body.setAlpha (bypassed ? 0.4f : 1.0f);
        root->header.bypassed = bypassed;
        lookAndFeel.setLook (root->look, getScale());
    }

    void Shell::changeListenerCallback (ChangeBroadcaster*)
    {
        updateLook();
        refreshTexts();
        root->repaint();
    }

    void Shell::languageChanged()
    {
        applyLanguage (*root);
        refreshTexts();
        root->header.resized();
        root->repaint();
    }

    void Shell::timerCallback()
    {
        if (bypassedOf (processor) != root->header.bypassed || ds::isDark() != root->look.dark)
        {
            const bool themeChanged = ds::isDark() != root->look.dark;
            updateLook();
            if (themeChanged)
                refreshTexts();
            root->repaint();
        }

        // Latenz der Kette
        const auto sr = processor.getProcessingSampleRate();
        const double ms = processor.getLatencySamples() > 0 && sr > 0.0 ? processor.getLatencySamples() * 1000.0 / sr : 0.0;
        const auto text = pro::fmt::latency (ms);
        if (text != root->header.latencyText)
        {
            root->header.latencyText = text;
            root->header.resized();
            root->header.repaint();
        }

        tick();

        // Kette, Leuchtschiene, Modulleiste
        auto tiles = getTiles();
        std::vector<Colour> rail;
        for (auto& t : tiles)
            if (t.kind == Tile::Kind::module)
                rail.push_back (t.colour);
        if (rail != root->railColours)
        {
            root->railColours = rail;
            root->repaint (0, 0, designW, 4);
        }
        root->chain.update (std::move (tiles));
        const auto bar = getModuleBar();
        root->bar.setInfo (bar);
        root->footer.outColour = bar.colour;

        // Pegel In/Out: schneller Anstieg, Abfall ~300 ms
        const auto follow = [] (float& shown, float peak)
        {
            const float db = Decibels::gainToDecibels (peak, -100.0f);
            shown = db >= shown ? db : jmax (db, shown - 60.0f / 9.0f);
        };
        follow (root->footer.inDb, processor.getAndResetInputPeak());
        follow (root->footer.outDb, processor.getAndResetOutputPeak());
        root->footer.repaint();

        root->header.repaint (root->header.abBox().getUnion (root->header.redoBox()).toNearestInt().expanded (2));
    }
}
