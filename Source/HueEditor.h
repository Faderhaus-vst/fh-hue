#pragma once

// FH Hue: eigener Look "Farbkreis". Flache Farbflächen auf Papier wie eine gedruckte Farblehre-Tafel, ohne Schatten,
// Verläufe und Metall. Kopf- und Fußzeile kommen aus kit/FhPro.h, der Inhalt ist 960 x 520 groß.
//
//   links   Farbkreis (Mitte 256/260): außen zwölf Töne (chromatisch, C oben), Klick nimmt einen Ton in die Skala auf
//           oder heraus (Skala wird "Eigene"). Innen das Spektrum als Spirale: ein Feld je Halbton, tief innen, hoch
//           außen, Oktaven liegen übereinander. Graue Felder = tonartfremd, die Pfeile am Rand zeigen, wohin sie
//           rücken; farbige Felder = was danach klingt, das helle Feld dahinter ist der Nachklang.
//           In der Mitte Ton und Skala.
//   rechts  Richtung, Key Sync, MIDI | große Scheiben In Tonart und Farbe mit ihren Nebenreglern | Bereich, Mix, Ausgang

#include "FhPro.h"
#include "HueDsp.h"
#include <array>

namespace hueui
{
    namespace pro = pb::pro;

    /** Plugin-Farbe für App und Übersichten. */
    inline pro::Accent hueAccent()
    {
        return { juce::Colour (0xffff8fb8), juce::Colour (0xffc93a78), juce::Colour (0xffb02a66) };
    }

    /** Papier und Tinte. */
    struct Paper
    {
        juce::Colour base, sheet, empty, ink, soft;
        static Paper of (const pro::Look& look)
        {
            using C = juce::Colour;
            return look.dark ? Paper { C (0xff18181a), C (0xff222224), C (0xff333335), C (0xfff4f2ec), C (0xffa9a7a2) }
                             : Paper { C (0xfff3f2ee), C (0xfffdfdfb), C (0xffdddbd4), C (0xff1c1b1a), C (0xff63615c) };
        }
    };

    /** Kopf- und Fußzeile bekommen nur Tinte als Akzent, die Farben gehören dem Kreis. */
    inline pro::Accent inkAccent()
    {
        return { juce::Colour (0xfff5f1e8), juce::Colour (0xff1d1b19), juce::Colour (0xff1d1b19) };
    }

    /** Die zwölf Farben des Kreises, C = Rot, im Uhrzeigersinn über Gelb, Grün und Blau. */
    inline juce::Colour noteColour (int note, bool bypassed = false)
    {
        static constexpr juce::uint32 wheel[12] = { 0xffe63b3f, 0xfff0642e, 0xfff58f2a, 0xfff8b62c, 0xfff4d935, 0xffa3cb3e,
                                                    0xff42ae5c, 0xff1fa59b, 0xff2c8bcb, 0xff4163c9, 0xff6f4bbb, 0xffb63d93 };
        const juce::Colour c (wheel[((note % 12) + 12) % 12]);
        return bypassed ? c.withMultipliedSaturation (0.2f) : c;
    }

    /** Stufenloser Farbkreis, t = 0..1. */
    inline juce::Colour wheelColour (float t, bool bypassed = false)
    {
        const float x = 12.0f * (t - std::floor (t));
        const int i = (int) x;
        return noteColour (i, bypassed).interpolatedWith (noteColour (i + 1, bypassed), x - (float) i);
    }

    /** Ringstück um c zwischen den Radien r1 < r2, Winkel in Grad (0 = oben, im Uhrzeigersinn). */
    inline juce::Path sector (juce::Point<float> c, float r1, float r2, float fromDeg, float toDeg)
    {
        juce::Path p;
        const float a = juce::degreesToRadians (fromDeg), b = juce::degreesToRadians (toDeg);
        p.addCentredArc (c.x, c.y, r2, r2, 0.0f, a, b, true);
        if (r1 > 0.0f) p.addCentredArc (c.x, c.y, r1, r1, 0.0f, b, a, false);
        else           p.lineTo (c);
        p.closeSubPath();
        return p;
    }

    inline juce::Point<float> polar (juce::Point<float> c, float r, float deg)
    {
        const float a = juce::degreesToRadians (deg);
        return { c.x + r * std::sin (a), c.y - r * std::cos (a) };
    }

    //==============================================================================
    class Wheel : public juce::Component, public juce::SettableTooltipClient
    {
    public:
        static constexpr int numBands = HueDsp::numBands;
        static constexpr float cx = 256.0f, cy = 260.0f;
        static constexpr float hole = 70.0f, spiralEnd = 192.0f, ringIn = 204.0f, ringOut = 240.0f;

        Wheel (juce::AudioProcessorValueTreeState& p, HueDsp::Meter& m, std::function<int()> maskNow, std::function<void (int)> toggle)
            : meter (m), low (p, "low"), high (p, "high"), root (p, "key"), mask (std::move (maskNow)), toggleNote (std::move (toggle))
        {
            source.fill (floorDb);
            sum.fill (floorDb);
            ring.fill (floorDb);
            for (int b = 0; b < numBands; ++b) target[(size_t) b] = b;
            setTooltip (pb::tr ("tip.display"));
        }

        /** Pegel holen (30 Hz): schnell an, langsam zurück. */
        void pull()
        {
            const int frames = meter.frames.load (std::memory_order_acquire);
            const bool fresh = frames != lastFrames;
            lastFrames = frames;
            std::array<float, (size_t) numBands> power {};
            for (int b = 0; b < numBands; ++b)
            {
                const auto i = (size_t) b;
                target[i] = juce::jlimit (0, numBands - 1, meter.target[i].load (std::memory_order_relaxed));
                const float db = fresh ? meter.level[i].load (std::memory_order_relaxed) : floorDb;
                // Höhen für das Auge anheben (3 dB je Oktave ab C4)
                const float eye = 3.0f * (float) (HueDsp::firstNote + b - 60) / 12.0f;
                follow (source[i], db + eye);
                follow (ring[i], (fresh ? meter.ring[i].load (std::memory_order_relaxed) : floorDb) + eye);
                power[(size_t) target[i]] += std::pow (10.0f, 0.1f * source[i]);
            }
            for (size_t i = 0; i < (size_t) numBands; ++i)
                sum[i] = 10.0f * std::log10 (power[i] + 1.0e-12f);
        }

        void paint (juce::Graphics& g) override
        {
            const auto& look = pro::lookOf (*this);
            const auto paper = Paper::of (look);
            const juce::Point<float> c (cx, cy);
            const int m = mask();
            const float lowNote = noteOf (low.plain()), highNote = noteOf (high.plain());

            g.setColour (paper.sheet);
            g.fillEllipse (juce::Rectangle<float> (2.0f * (spiralEnd + 6.0f), 2.0f * (spiralEnd + 6.0f)).withCentre (c));

            //--- Spirale --------------------------------------------------------------------------
            std::array<float, 12> moving {};
            std::array<int, 12> to {};
            for (int b = 0; b < numBands; ++b)
            {
                const auto i = (size_t) b;
                const int note = HueDsp::firstNote + b, pc = note % 12;
                const bool in = allowed (m, note), inside = (float) note >= lowNote - 0.5f && (float) note <= highNote + 0.5f;
                const float r1 = radius (b), r2 = radius (b + 12) - 1.5f, mid = 30.0f * (float) pc;
                const auto colour = noteColour (note, look.bypassed);

                // leeres Feld: Ton der Tonart leicht getönt, außerhalb des Bereichs nur ein Hauch
                g.setColour ((in ? colour.withAlpha (0.13f) : paper.empty.withAlpha (0.35f)).withMultipliedAlpha (inside ? 1.0f : 0.3f));
                g.fillPath (sector (c, r1, r2, mid - 14.4f, mid + 14.4f));

                if (const float glow = strength (ring[i]); glow > 0.0f)
                {
                    g.setColour (colour.withAlpha (0.15f + 0.40f * glow));
                    g.fillPath (sector (c, r1, r2, mid - 14.4f, mid + 14.4f));
                }
                const bool moves = target[i] != b;
                const float s = strength (moves ? source[i] : sum[i]);
                if (s <= 0.0f)
                    continue;
                const float half = 2.0f + 12.4f * s;   // laut = breites Feld
                g.setColour (moves || ! in ? paper.soft.withAlpha (0.35f + 0.45f * s) : colour);
                g.fillPath (sector (c, r1, r2, mid - half, mid + half));
                if (moves && s > moving[(size_t) pc])
                {
                    moving[(size_t) pc] = s;
                    to[(size_t) pc] = target[i] - b;
                }
            }

            //--- Töne -----------------------------------------------------------------------------
            const auto names = HueDsp::keyNames();
            const int key = juce::roundToInt (root.plain());
            for (int pc = 0; pc < 12; ++pc)
            {
                const float mid = 30.0f * (float) pc;
                const bool in = allowed (m, pc), hot = hoverPc == pc;
                g.setColour (in ? noteColour (pc, look.bypassed) : paper.empty);
                g.fillPath (sector (c, ringIn, ringOut + (hot ? 5.0f : 0.0f), mid - 14.4f, mid + 14.4f));
                // dunkle Schrift auf hellen, helle auf dunklen Farben
                const bool lightText = pc == 0 || pc >= 8;
                const auto at = polar (c, 0.5f * (ringIn + ringOut), mid);
                pro::drawText (g, names[pc], juce::Rectangle<float> (34.0f, 22.0f).withCentre (at), pro::font (16.0f, pro::Weight::bold),
                               in ? juce::Colour (lightText ? 0xfffffdf7 : 0xff1d1b19) : paper.soft);
                if (pc == key)   // Grundton
                {
                    g.setColour (paper.ink);
                    g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre (polar (c, ringOut + 10.0f, mid)));
                }
            }

            //--- Pfeile von fremden Tönen zum Ziel ------------------------------------------------------
            for (int pc = 0; pc < 12; ++pc)
            {
                const float s = moving[(size_t) pc];
                const int step = to[(size_t) pc];
                if (s <= 0.0f || step == 0)
                    continue;
                const float a = 30.0f * (float) pc, b = a + 30.0f * (float) step, dir = step > 0 ? 1.0f : -1.0f, r = spiralEnd + 6.0f;
                juce::Path p;
                p.addCentredArc (cx, cy, r, r, 0.0f, juce::degreesToRadians (a), juce::degreesToRadians (b - dir * 4.0f), true);
                g.setColour (noteColour (pc + step, look.bypassed).withAlpha (0.35f + 0.65f * s));
                g.strokePath (p, juce::PathStrokeType (2.0f + 2.5f * s));
                juce::Path tip;
                tip.startNewSubPath (polar (c, r, b));
                tip.lineTo (polar (c, r - 5.5f, b - dir * 4.5f));
                tip.lineTo (polar (c, r + 5.5f, b - dir * 4.5f));
                tip.closeSubPath();
                g.fillPath (tip);
            }

            //--- Mitte (Ton und Skala liegen als Felder darüber) ------------------------------------------
            g.setColour (paper.base);
            g.fillEllipse (juce::Rectangle<float> (2.0f * hole - 6.0f, 2.0f * hole - 6.0f).withCentre (c));
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const int pc = noteAt (e.position);
            if (pc != hoverPc) { hoverPc = pc; repaint(); }
            setMouseCursor (pc >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
        }
        void mouseExit (const juce::MouseEvent&) override   { hoverPc = -1; repaint(); }
        void mouseDown (const juce::MouseEvent& e) override
        {
            if (const int pc = noteAt (e.position); pc >= 0)
                toggleNote (pc);
            repaint();
        }

    private:
        static constexpr float floorDb = -78.0f;
        static bool allowed (int m, int note)                 { return ((m >> (note % 12)) & 1) != 0; }
        static float strength (float db)                      { return juce::jlimit (0.0f, 1.0f, (db - floorDb - 6.0f) / 48.0f); }
        static float noteOf (float hz)                        { return 69.0f + 12.0f * std::log2 (juce::jmax (10.0f, hz) / 440.0f); }
        /** Innenradius eines Bandes; eine Oktave weiter liegt genau darüber. */
        static float radius (int band)                        { return hole + (spiralEnd - hole) * (float) band / (float) (numBands + 11); }
        static void follow (float& v, float to)
        {
            to = juce::jmax (floorDb, to);
            v += (to - v) * (to > v ? 0.7f : 0.18f);
        }
        static int noteAt (juce::Point<float> p)
        {
            const auto d = p - juce::Point<float> (cx, cy);
            const float r = d.getDistanceFromOrigin();
            if (r < ringIn || r > ringOut + 5.0f)
                return -1;
            const float deg = juce::radiansToDegrees (std::atan2 (d.x, -d.y));
            return (juce::roundToInt (deg / 30.0f) + 12) % 12;
        }

        HueDsp::Meter& meter;
        pro::ParamRef low, high, root;
        std::function<int()> mask;
        std::function<void (int)> toggleNote;
        std::array<float, (size_t) numBands> source {}, sum {}, ring {};
        std::array<int, (size_t) numBands> target {};
        int lastFrames = -1, hoverPc = -1;
    };

    //==============================================================================
    /** Regler als Farbscheibe: der gefüllte Teil ist der Wert, bipolar ab oben nach links und rechts.
        Groß: Wert in der Mitte. Klein: Name und Wert darunter. */
    class Disc : public pro::Control
    {
    public:
        enum class Fill { ink, wheel, colour };

        Disc (juce::AudioProcessorValueTreeState& s, const juce::String& id, int diameter, Fill f, int note = 0)
            : Control (s, id), size (diameter), fill (f), colourNote (note) {}

        juce::Point<int> preferredSize() const override   { return { juce::jmax (size + 12, 74), size + 12 + (big() ? 24 : 36) }; }

        void paint (juce::Graphics& g) override
        {
            const auto& look = pro::lookOf (*this);
            const auto paper = Paper::of (look);
            const juce::Point<float> c (0.5f * (float) getWidth(), 6.0f + 0.5f * (float) size);
            const float r = 0.5f * (float) size + (isHovered() || isDragging() ? 2.0f : 0.0f), hole = big() ? 0.56f * r : 0.0f;
            const bool bip = ref().isBipolar();
            const float v = ref().value01(), from = bip ? juce::jmin (0.0f, 360.0f * (v - 0.5f)) : 0.0f, to = bip ? juce::jmax (0.0f, 360.0f * (v - 0.5f)) : 360.0f * v;

            g.setColour (paper.empty);
            g.fillPath (sector (c, hole, r, 0.0f, 360.0f));
            if (fill == Fill::wheel)
            {
                constexpr float step = 4.0f;
                for (float a = from; a < to; a += step)
                {
                    g.setColour (wheelColour (a / 360.0f, look.bypassed));
                    g.fillPath (sector (c, hole, r, a, juce::jmin (to, a + step + 0.6f)));
                }
            }
            else if (to - from > 0.2f)
            {
                g.setColour (fill == Fill::ink ? paper.ink : noteColour (colourNote, look.bypassed));
                g.fillPath (sector (c, hole, r, from, to));
            }
            // Zeiger: Kante des Werts
            const float edge = bip ? 360.0f * (v - 0.5f) : to;
            g.setColour (paper.ink);
            g.drawLine (juce::Line<float> (polar (c, hole, edge), polar (c, r + 3.0f, edge)), 2.0f);

            const auto below = getLocalBounds().toFloat().withTop ((float) size + 14.0f);
            if (big())
            {
                pro::drawText (g, valueText(), juce::Rectangle<float> (2.0f * hole, 30.0f).withCentre (c), pro::font (22.0f, pro::Weight::bold, 0.0f, true), paper.ink);
                pro::drawText (g, caption(), below.withHeight (22.0f), pro::font (16.0f, pro::Weight::bold), paper.ink);
            }
            else
            {
                pro::drawText (g, caption(), below.withHeight (16.0f), pro::font (12.5f, pro::Weight::semiBold), paper.soft);
                pro::drawText (g, valueText(), below.withTrimmedTop (16.0f).withHeight (17.0f), pro::font (13.0f, pro::Weight::bold, 0.0f, true), paper.ink);
            }
        }

    private:
        bool big() const                                  { return size >= 100; }
        int size;
        Fill fill;
        int colourNote;
    };

    //==============================================================================
    /** Arbeitsbereich in Hz: Farbband mit zwei Griffen (Low, High). */
    class RangeBar : public juce::Component, public juce::SettableTooltipClient
    {
    public:
        explicit RangeBar (juce::AudioProcessorValueTreeState& p) : low (p, "low"), high (p, "high")   { setTooltip (pb::tr ("tip.range")); }

        void paint (juce::Graphics& g) override
        {
            const auto& look = pro::lookOf (*this);
            const auto paper = Paper::of (look);
            const auto valueFont = pro::font (13.0f, pro::Weight::bold, 0.0f, true);
            const float w = (float) getWidth(), a = x (low.plain()), b = x (high.plain());
            pro::drawText (g, pb::tr ("label.range"), { pad, 0.0f, 120.0f, 18.0f }, pro::font (12.5f, pro::Weight::semiBold), paper.soft, juce::Justification::centredLeft);
            pro::drawText (g, pro::fmt::hz (low.plain()) + juce::String::fromUTF8 (" \xe2\x80\x93 ") + pro::fmt::hz (high.plain()), { 100.0f, 0.0f, w - 100.0f - pad, 18.0f },
                           valueFont, paper.ink, juce::Justification::centredRight);
            g.setColour (paper.empty);
            g.fillRect (pad, barY, w - 2.0f * pad, barH);
            for (int band = 0; band < HueDsp::numBands; ++band)
            {
                const float x1 = juce::jmax (a, xOf ((float) band)), x2 = juce::jmin (b, xOf ((float) band + 1.0f));
                if (x2 <= x1) continue;
                g.setColour (noteColour (HueDsp::firstNote + band, look.bypassed));
                g.fillRect (x1, barY, x2 - x1 + 0.3f, barH);
            }
            for (int h = 0; h < 2; ++h)
            {
                const float at = h == 0 ? a : b, grow = hover == h || drag == h ? 2.0f : 0.0f;
                g.setColour (paper.ink);
                g.fillRect (juce::Rectangle<float> (5.0f + grow, barH + 12.0f + grow).withCentre ({ at, barY + 0.5f * barH }));
            }
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const int h = hit (e.position);
            if (h != hover) { hover = h; repaint(); }
            setMouseCursor (h >= 0 ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
        }
        void mouseExit (const juce::MouseEvent&) override         { hover = -1; repaint(); }
        void mouseDown (const juce::MouseEvent& e) override       { drag = hit (e.position); if (drag >= 0) handle (drag).begin(); repaint(); }
        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (drag < 0) return;
            const float band = (e.position.x - pad) / ((float) getWidth() - 2.0f * pad) * (float) HueDsp::numBands;
            handle (drag).setPlain (HueDsp::noteHz ((float) HueDsp::firstNote - 0.5f + band));
            repaint();
        }
        void mouseUp (const juce::MouseEvent&) override           { if (drag >= 0) handle (drag).end(); drag = -1; repaint(); }
        void mouseDoubleClick (const juce::MouseEvent& e) override { if (const int h = hit (e.position); h >= 0) handle (h).reset(); }

    private:
        static constexpr float pad = 6.0f, barY = 34.0f, barH = 12.0f;
        pro::ParamRef& handle (int h)                             { return h == 0 ? low : high; }
        float xOf (float band) const                              { return pad + ((float) getWidth() - 2.0f * pad) * band / (float) HueDsp::numBands; }
        float x (float hz) const
        {
            const float note = 69.0f + 12.0f * std::log2 (juce::jmax (10.0f, hz) / 440.0f);
            return xOf (juce::jlimit (0.0f, (float) HueDsp::numBands, note - (float) HueDsp::firstNote + 0.5f));
        }
        int hit (juce::Point<float> p) const
        {
            const float a = std::abs (p.x - x (low.plain())), b = std::abs (p.x - x (high.plain()));
            return p.y < barY - 10.0f || juce::jmin (a, b) > 12.0f ? -1 : (a < b ? 0 : 1);
        }
        pro::ParamRef low, high;
        int hover = -1, drag = -1;
    };

    //==============================================================================
    /** Auswahl aus wenigen Wörtern, das gewählte ist unterstrichen. */
    class Words : public pro::Control
    {
    public:
        using Control::Control;

        juce::Point<int> preferredSize() const override
        {
            float w = 0.0f;
            for (auto& i : ref().choices()) w += itemWidth (i);
            return { juce::roundToInt (w), 28 };
        }
        void paint (juce::Graphics& g) override
        {
            const auto paper = Paper::of (pro::lookOf (*this));
            float x = 0.0f;
            const auto items = ref().choices();
            const int now = juce::roundToInt (ref().plain());
            for (int i = 0; i < items.size(); ++i)
            {
                const float w = itemWidth (items[i]);
                pro::drawText (g, items[i], { x, 2.0f, w, 20.0f }, textFont(), i == now ? paper.ink : paper.soft);
                if (i == now)
                {
                    g.setColour (paper.ink);
                    g.fillRect (x + 0.5f * gap, 23.0f, w - gap, 3.0f);
                }
                x += w;
            }
        }
        void mouseDown (const juce::MouseEvent&) override        {}
        void mouseDrag (const juce::MouseEvent&) override        {}
        void mouseDoubleClick (const juce::MouseEvent&) override {}
        void mouseUp (const juce::MouseEvent& e) override
        {
            float x = 0.0f;
            const auto items = ref().choices();
            for (int i = 0; i < items.size() && getLocalBounds().contains (e.getPosition()); ++i)
            {
                x += itemWidth (items[i]);
                if (e.position.x < x || i == items.size() - 1)
                    return ref().setOncePlain ((float) i);
            }
        }

    private:
        static constexpr float gap = 16.0f;
        static juce::Font textFont()                      { return pro::font (14.0f, pro::Weight::bold); }
        static float itemWidth (const juce::String& s)    { return std::ceil (pro::textWidth (textFont(), s)) + gap; }
    };

    //==============================================================================
    /** Ein/Aus: Punkt und Wort, an = Punkt in Farbe. */
    class DotSwitch : public pro::Control
    {
    public:
        DotSwitch (juce::AudioProcessorValueTreeState& s, const juce::String& id, const juce::String& key, int note)
            : Control (s, id), colourNote (note)          { setCaptionKey (key); }

        juce::Point<int> preferredSize() const override   { return { juce::roundToInt (std::ceil (pro::textWidth (textFont(), caption()))) + 26, 28 }; }
        void paint (juce::Graphics& g) override
        {
            const auto& look = pro::lookOf (*this);
            const auto paper = Paper::of (look);
            const bool on = ref().plain() > 0.5f;
            const auto dot = juce::Rectangle<float> (14.0f, 14.0f).withCentre ({ 9.0f, 12.0f });
            g.setColour (on ? noteColour (colourNote, look.bypassed) : (isHovered() ? paper.soft : paper.empty));
            g.fillEllipse (dot);
            pro::drawText (g, caption(), { 21.0f, 2.0f, (float) getWidth() - 21.0f, 20.0f }, textFont(), on ? paper.ink : paper.soft, juce::Justification::centredLeft);
        }
        void mouseDown (const juce::MouseEvent&) override        {}
        void mouseDrag (const juce::MouseEvent&) override        {}
        void mouseDoubleClick (const juce::MouseEvent&) override {}
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override {}
        void mouseUp (const juce::MouseEvent& e) override
        {
            if (getLocalBounds().contains (e.getPosition()))
                ref().setOncePlain (ref().plain() > 0.5f ? 0.0f : 1.0f);
        }

    private:
        static juce::Font textFont()                      { return pro::font (14.0f, pro::Weight::bold); }
        int colourNote;
    };

    //==============================================================================
    /** Ton und Skala in der Mitte des Kreises: nur Schrift, Klick öffnet die Liste. */
    class CentreField : public pro::Dropdown
    {
    public:
        CentreField (juce::AudioProcessorValueTreeState& s, const juce::String& id, float px) : Dropdown (s, id), param (s, id), size (px) {}

        void paint (juce::Graphics& g) override
        {
            const auto paper = Paper::of (pro::lookOf (*this));
            const auto r = getLocalBounds().toFloat();
            const auto f = pro::font (size, pro::Weight::bold);
            const float w = juce::jmin (r.getWidth() - 18.0f, pro::textWidth (f, param.text()));
            const auto text = r.withSizeKeepingCentre (w + 1.0f, r.getHeight());
            pro::drawText (g, param.text(), text, f, paper.ink);
            const float x = text.getRight() + 6.0f, y = r.getCentreY() + 0.08f * size;
            juce::Path arrow;
            arrow.addTriangle (x - 3.5f, y - 2.0f, x + 3.5f, y - 2.0f, x, y + 3.0f);
            g.setColour (isMouseOver() ? paper.ink : paper.soft);
            g.fillPath (arrow);
        }

    private:
        pro::ParamRef param;
        float size;
    };

    //==============================================================================
    class Backdrop : public juce::Component
    {
    public:
        Backdrop()                                        { setInterceptsMouseClicks (false, false); }
        void paint (juce::Graphics& g) override
        {
            const auto paper = Paper::of (pro::lookOf (*this));
            g.fillAll (paper.base);
            g.setColour (paper.empty);
            g.fillRect (536.0f, 404.0f, 400.0f, 1.0f);
        }
    };

    //==============================================================================
    class Editor : public pro::Editor
    {
    public:
        Editor (pb::Processor& p, HueDsp::Meter& m, std::function<int()> maskNow, std::function<juce::String()> keySyncNote)
            : pro::Editor (p, inkAccent()), meter (m), currentMask (std::move (maskNow)), syncNote (std::move (keySyncNote)),
              display (p.params, m, currentMask, [this] (int pc) { toggleNote (pc); }),
              key (p.params, "key", 44.0f), scale (p.params, "scale", 15.0f), direction (p.params, "direction"),
              sync (p.params, "keySync", "label.sync", 6), midi (p.params, "midi", "label.midi", 9), range (p.params),
              amount (p.params, "amount", 136, Disc::Fill::ink), color (p.params, "color", 136, Disc::Fill::wheel),
              snap (p.params, "snap", 40, Disc::Fill::colour, 0), punch (p.params, "punch", 40, Disc::Fill::colour, 2), tuning (p.params, "tuning", 40, Disc::Fill::colour, 4),
              decay (p.params, "decay", 40, Disc::Fill::colour, 6), tone (p.params, "tone", 40, Disc::Fill::colour, 8),
              width (p.params, "width", 40, Disc::Fill::colour, 9), gate (p.params, "gate", 40, Disc::Fill::colour, 11),
              mix (p.params, "mix", 40, Disc::Fill::ink), output (p.params, "output", 40, Disc::Fill::ink)
        {
            auto& c = content();
            c.addAndMakeVisible (backdrop);
            c.addAndMakeVisible (display);
            for (juce::Component* comp : std::initializer_list<juce::Component*> { &key, &scale, &direction, &range, &sync, &midi, &amount, &snap, &punch,
                                                                                   &tuning, &color, &decay, &tone, &width, &gate, &mix, &output })
                c.addAndMakeVisible (comp);
            key.setTooltipKey ("tip.key");
            scale.setTooltipKey ("tip.scale");
            direction.setTooltipKey ("tip.direction");
            sync.setTooltipKey ("tip.keySync");
            midi.setTooltipKey ("tip.midi");
            amount.setTooltipKey ("tip.amount");
            snap.setTooltipKey ("tip.snap");
            punch.setTooltipKey ("tip.punch");
            tuning.setTooltipKey ("tip.tuning");
            color.setTooltipKey ("tip.color");
            decay.setTooltipKey ("tip.decay");
            tone.setTooltipKey ("tip.tone");
            width.setTooltipKey ("tip.width");
            gate.setTooltipKey ("tip.gate");
            mix.setTooltipKey ("tip.mix");
            output.setTooltipKey ("tip.output");
            setFooterItems ({ { "quality", {}, false } });
            setHintKey ("hint.keys");
            layoutContent();
            tick();
        }

    protected:
        void layoutContent() override
        {
            backdrop.setBounds (0, 0, 960, contentH);
            display.setBounds (0, 0, 512, contentH);
            key.setBounds ((int) Wheel::cx - 52, (int) Wheel::cy - 40, 104, 48);
            scale.setBounds ((int) Wheel::cx - 58, (int) Wheel::cy + 10, 116, 24);

            // Leiste oben rechts; die Breiten hängen von der Sprache ab
            const auto d = direction.preferredSize(), s = sync.preferredSize(), m = midi.preferredSize();
            direction.setBounds (528, 18, d.x, d.y);
            midi.setBounds (936 - m.x, 18, m.x, m.y);
            sync.setBounds (936 - m.x - 14 - s.x, 18, s.x, s.y);

            const auto place = [] (Disc& disc, int cx, int y)   { const auto p = disc.preferredSize(); disc.setBounds (cx - p.x / 2, y, p.x, p.y); };
            place (amount, 616, 76);
            place (color, 830, 76);
            place (snap, 556, 280);
            place (punch, 616, 280);
            place (tuning, 676, 280);
            place (decay, 750, 280);
            place (tone, 803, 280);
            place (width, 857, 280);
            place (gate, 911, 280);
            range.setBounds (530, 428, 260, 60);
            place (mix, 838, 416);
            place (output, 902, 416);
        }

        void tick() override
        {
            display.pull();
            display.repaint();
            // Nachklang-Regler nur bedienbar, wenn Farbe an ist
            const bool ringing = color.ref().plain() > 0.0f;
            for (auto* k : { &decay, &tone, &width, &gate })
                k->setActive (ringing);
            const auto note = syncNote();
            if (note != shownNote)
            {
                shownNote = note;
                sync.setTooltip (note.isNotEmpty() ? note : pb::tr ("tip.keySync"));
            }
            // Key Sync an, aber FH Key Finder hat noch keine Tonart gesendet
            const bool wait = note.isEmpty() && sync.ref().plain() > 0.5f;
            if (wait != waiting)
            {
                waiting = wait;
                setHintKey (wait ? "hint.waitKeyFinder" : "hint.keys");
            }
        }

    private:
        /** Ton in die Skala aufnehmen oder herausnehmen; aus jeder Skala wird dabei "Eigene". Ein Undo-Schritt. */
        void toggleNote (int pc)
        {
            const int next = currentMask() ^ (1 << pc);
            if (next == 0)
                return;   // mindestens ein Ton bleibt
            session().perform ([this, next]
            {
                auto& params = getProcessor().params;
                for (int i = 0; i < 12; ++i)
                    pro::ParamRef (params, "n" + juce::String (i)).setOncePlain (((next >> i) & 1) != 0 ? 1.0f : 0.0f);
                pro::ParamRef (params, "scale").setOncePlain ((float) HueDsp::customScale);
            });
        }

        HueDsp::Meter& meter;
        std::function<int()> currentMask;
        std::function<juce::String()> syncNote;
        juce::String shownNote;
        bool waiting = false;
        Backdrop backdrop;
        Wheel display;
        CentreField key, scale;
        Words direction;
        DotSwitch sync, midi;
        RangeBar range;
        Disc amount, color, snap, punch, tuning, decay, tone, width, gate, mix, output;
    };
}
