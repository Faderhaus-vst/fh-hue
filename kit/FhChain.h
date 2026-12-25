#pragma once

// FH Kette: gemeinsame schlichte Hülle von FH Vocal Strip und FH Master (Bündel aus eingebetteten Plugins).
// Vorlage: Faderhaus-Komplett-Handoff, "3-vocal-strip/HANDOFF.md" und "2-themes/HANDOFF.md" Abschnitt 2
// (Maße aus mockups/quelle/VocalStrip.dc.html und Master.dc.html). Baut auf der Profi-Linie auf (FhPro.h).
//
// Freiwillig (opt-in): pb_add_plugin(... CHAIN ...) bindet FhPro.cpp und FhChain.cpp ein. Ein Bündel leitet seinen
// Editor von pb::chain::Shell ab und liefert Kacheln, Modulleiste und Plugin-Bereich über die virtuellen Haken:
//
//     class MyEditor : public pb::chain::Shell
//     {
//         std::vector<pb::chain::Tile> getTiles() override;   // Kette (Farbe, Name, Wert, an/aus, Aktivität 0..1)
//         int getSelectedTile() const override;
//         void tileClicked (int index) override;               // Modul wählen -> showPlugin (editor, farbe)
//         pb::chain::ModuleBar getModuleBar() override;        // Name, Kurztext, ON-Schild, große Anzeige rechts
//     };
//
// Fenster: Standard 1200 x 800, frei skalierbar mit festem Seitenverhältnis 3 : 2 (s = Breite / 1200).
// Aufbau: Leuchtschiene 3 px (Verlauf aus allen Modulfarben), Kopfzeile 48 wie Profi-Linie (Name, A/B, Bypass in text),
// Kette (Kacheln 98 x 64), Modulleiste, Plugin-Bereich (Plugin vollständig, mittig eingepasst, Rand Modulfarbe 30 % + Schein),
// Fußleiste 30. Die Hülle ist neutral; Farbe kommt nur von den Modulen.

#include "FhPro.h"

namespace pb::chain
{
    //==============================================================================
    // Maße (Design-Pixel, Fenster 1200 x 800; "Körper" = Fläche zwischen Kopf und Fuß, y 48 .. 770)

    constexpr int designW = 1200, designH = 800, headH = 48, footH = 30;
    constexpr int bodyY = headH, bodyH = designH - headH - footH;   // 48, 722
    constexpr int tileW = 98, tileH = 64, tileGap = 8, tileTop = 24;
    constexpr int barTop = 104, barH = 44;
    constexpr int pluginTop = 156, pluginW = 960, pluginH = 522;
    constexpr int minW = 900, maxW = 2400;

    /** Hintergrund der Hülle: dunkel #16181B -> #0D0E10, hell #FAFAFB -> #EDEEF0. */
    juce::Colour backgroundTop (bool dark);
    juce::Colour backgroundBottom (bool dark);
    /** Füllung der Kacheln: dunkel #1B1D21, hell weiß. */
    juce::Colour tileFill (bool dark);

    /** Neutraler Look der Hülle: Tokens der Profi-Linie, Akzent = text (Name, A/B, Bypass). */
    pro::Look neutralLook (bool dark);

    /** Modulfarbe für den aktuellen Modus (dunkel: dark, hell: light). */
    juce::Colour moduleColour (const pro::Accent&, bool dark);

    //==============================================================================
    /** Eine Kachel der Kette. */
    struct Tile
    {
        enum class Kind { module, neutral, add };   // neutral: Assistant (Farbe text), add: gestrichelte "+"-Kachel
        Kind kind = Kind::module;
        juce::String name, value;
        juce::Colour colour;          // Modulfarbe im aktuellen Modus (neutral: egal, gezeichnet in text)
        bool on = true;
        bool solo = false;
        float activity = 0.0f;        // 0..1, Ziel für den Aktivitätsbalken (die Hülle glättet: Anstieg ~10 ms, Abfall ~300 ms)
        juce::String id;              // frei (z.B. Modul-ID), für Kachel-Hinweise
    };

    /** Inhalt der Modulleiste. */
    struct ModuleBar
    {
        juce::Colour colour;          // Linie oben, Punkt, ON-Schild
        juce::String title, meta;     // "Tune", "Module latency 20 ms"
        bool showOnTag = false, on = true;
        bool dotGlow = true;
        juce::String big, sub;        // rechts: "25.4 ms", "1221 samples"
    };

    /** Eintrag der Fußleiste: Parameter ("Input 0.0 dB ˅"), Punkt-Schalter ("○ Gain match", Bool-Parameter),
        Text-Knopf mit eigenem Wert und Klick (Reference 0/10) oder Trennstrich. */
    struct FooterEntry
    {
        enum class Kind { param, toggle, button, separator };
        Kind kind = Kind::param;
        juce::String parameterId, captionKey;
        std::function<juce::String()> valueText;                 // button
        std::function<void (juce::Component& anchor)> onClick;   // button

        static FooterEntry param (juce::String id, juce::String captionKey = {})  { FooterEntry e; e.parameterId = std::move (id); e.captionKey = std::move (captionKey); return e; }
        static FooterEntry toggle (juce::String id, juce::String captionKey)       { FooterEntry e; e.kind = Kind::toggle; e.parameterId = std::move (id); e.captionKey = std::move (captionKey); return e; }
        static FooterEntry button (juce::String captionKey, std::function<juce::String()> value, std::function<void (juce::Component&)> click)
        {
            FooterEntry e;
            e.kind = Kind::button;
            e.captionKey = std::move (captionKey);
            e.valueText = std::move (value);
            e.onClick = std::move (click);
            return e;
        }
        static FooterEntry separator()                                            { FooterEntry e; e.kind = Kind::separator; return e; }
    };

    //==============================================================================
    /** Segment-Umschalter der Modulleiste (Live | Recording, Intensity): Kasten (Radius 17, Füllung schwarz 30 % /
        5 %, Rand line), Tasten 28 hoch, 13/700, gewählt: Fläche #2A2D32 / weiß mit Schatten. Optional Punkt je Taste. */
    class Segmented : public juce::Component,
                      public juce::SettableTooltipClient
    {
    public:
        struct Item
        {
            juce::String text;
            juce::Colour dot = juce::Colours::transparentBlack;   // transparent = kein Punkt
        };

        void setItems (std::vector<Item>);
        void setSelected (int);
        int getSelected() const                              { return selected; }
        int preferredWidth() const;
        std::function<void (int)> onChange;

        void paint (juce::Graphics&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override    { repaint(); }
        void mouseExit (const juce::MouseEvent&) override    { repaint(); }

    private:
        std::vector<juce::Rectangle<float>> boxes() const;
        std::vector<Item> items;
        int selected = 0;
    };

    /** Dropdown-Kapsel ohne Parameter (Target im Assistant): Beschriftung + Wert + Chevron, Höhe 34, Radius 17.
        Klick ruft onClick (das Bündel öffnet seine Liste). */
    class Capsule : public juce::Component,
                    public juce::SettableTooltipClient
    {
    public:
        void setContent (const juce::String& caption, const juce::String& value);
        int preferredWidth() const;
        std::function<void (Capsule&)> onClick;

        void paint (juce::Graphics&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseEnter (const juce::MouseEvent&) override   { repaint(); }
        void mouseExit (const juce::MouseEvent&) override    { repaint(); }

    private:
        juce::String caption, value;
    };

    //==============================================================================
    /** Editor der FH Kette. Ableiten und die Haken liefern; alles in Design-Pixeln (1200 x 800). */
    class Shell : public juce::AudioProcessorEditor,
                  private juce::Timer,
                  private juce::ChangeListener,
                  private i18n::Listener
    {
    public:
        explicit Shell (pb::Processor&);
        ~Shell() override;

        //--- Haken -------------------------------------------------------------------------------
        virtual std::vector<Tile> getTiles() = 0;
        virtual int getSelectedTile() const = 0;
        virtual void tileClicked (int index) = 0;
        /** Klick auf den An/Aus-Punkt einer Kachel. */
        virtual void tileDotClicked (int) {}
        /** Rechtsklick auf eine Kachel (Menü An/Aus, Solo, Entfernen). */
        virtual void tileMenu (int, juce::Component& anchor) { juce::ignoreUnused (anchor); }
        /** Ziehen zum Umsortieren: darf die Kachel bewegt werden, wohin darf sie (Index in der Kachelliste). */
        virtual bool canDragTile (int) const                  { return false; }
        virtual void tileMoved (int from, int to)             { juce::ignoreUnused (from, to); }
        /** Klick auf die "+"-Kachel. */
        virtual void addTileClicked (juce::Component& anchor) { juce::ignoreUnused (anchor); }

        virtual ModuleBar getModuleBar() = 0;
        virtual void moduleBarOnClicked() {}

        /** Undo/Redo und A/B (Standard: pro::Session des Prozessors). */
        virtual bool canUndo();
        virtual bool canRedo();
        virtual void undo();
        virtual void redo();

        /** Vom 30-Hz-Timer (Message-Thread). */
        virtual void tick() {}
        /** Nach Hell/Dunkel- oder Sprachwechsel (Texte und Farben neu setzen). */
        virtual void refreshTexts() {}

        //--- Bausteine ---------------------------------------------------------------------------
        /** Rechter Teil der Modulleiste vor der großen Anzeige (Segment-Umschalter). Breite über setBarSlotWidth. */
        juce::Component& barSlot();
        void setBarSlotWidth (int);

        /** Fläche unter der Modulleiste (Design-Pixel 1200 x 566 ab y 156 im Körper) für eigene Inhalte (Assistant).
            Liegt unter dem Plugin-Bereich. */
        juce::Component& stage();

        /** Plugin im Plugin-Bereich zeigen (Besitz geht über; nullptr = leer). Sichtbarer Teil (Profi-Plugins 960 x 522
            ohne Kopf und Fuß, ältere Editoren ohne ihren Kopf = hiddenTop) wird vollständig in die freie Fläche unter der
            Modulleiste eingepasst (proportional, höchstens Originalgröße) und waagrecht wie senkrecht mittig gesetzt; folgt
            Größenänderungen des Editors. Rahmen 1 px in colour (30 %) mit leichtem Schein, Radius 12 (Profi) / 5 (alt). */
        void showPlugin (std::unique_ptr<juce::AudioProcessorEditor>, juce::Colour colour, int hiddenTopForOldEditors = 0);
        juce::AudioProcessorEditor* currentPlugin() const;
        /** Randfarbe des Plugin-Bereichs (nach Hell/Dunkel-Wechsel). */
        void setPluginColour (juce::Colour);

        void setFooterEntries (std::vector<FooterEntry>);
        void setHintKey (const juce::String& key);
        /** Preset-Kapsel: eigener Text (FH Vocal Strip: "Richtung · Preset"). */
        void setPresetFormatter (std::function<juce::String()>);

        /** Hinweis auf einer Kachel (1,5 s, in Modulfarbe, z.B. "20 → 40 ms"); der Rand pulsiert einmal. */
        void showTileHint (const juce::String& tileId, const juce::String& text);

        /** Linie der Kette (y im Körper): Strip 48, Master 56 (Kachelmitte). */
        void setChainLineY (float y)                            { chainLineY = y; }

        const pro::Look& look() const;
        pb::Processor& getProcessor()                           { return processor; }
        float getScale() const                                  { return (float) getWidth() / (float) designW; }
        pro::LookAndFeel& proLookAndFeel()                      { return lookAndFeel; }

        void resized() override;
        void paint (juce::Graphics&) override;

    private:
        class Root;
        class Header;
        class ChainRow;
        class Bar;
        class PluginHost;
        class Footer;
        friend class ChainRow;
        friend class Bar;
        friend class Footer;
        friend class Header;
        friend class Root;

        void timerCallback() override;
        void changeListenerCallback (juce::ChangeBroadcaster*) override;
        void languageChanged() override;
        void updateLook();

        pb::Processor& processor;
        pro::Session& sessionRef;
        pro::LookAndFeel lookAndFeel;
        std::unique_ptr<Root> root;
        float chainLineY = 56.0f;
        bool primed = false;
        juce::TooltipWindow tooltips { this, 600 };
    };
}
