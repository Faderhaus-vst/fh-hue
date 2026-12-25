#include "PbPlugin.h"
#include "FhKeyLink.h"
#include "HueDsp.h"
#include "HueEditor.h"

using namespace juce;

/** FH Hue: rückt tonartfremde Frequenzen auf Töne der Tonart (auch mehrstimmig) und lässt die Tonart nachklingen.
    Tonart von Hand, per Tastatur, aus gehaltenen MIDI-Noten oder von FH Key Finder. */
class HueProcessor : public pb::Processor
{
public:
    HueProcessor() : pb::Processor (createLayout())
    {
        for (int i = 0; i < 12; ++i)
            custom[(size_t) i] = params.getRawParameterValue ("n" + String (i));
        keyTimer.tick = [this] { pollKeyLink(); };
        keyTimer.startTimerHz (4);
    }

    ~HueProcessor() override   { keyTimer.stopTimer(); }

    // Reihenfolge und IDs nie ändern (gespeicherte Projekte); neue Parameter nur hinten anhängen.
    static pb::Layout createLayout()
    {
        pb::Layout layout;
        layout.add (pb::choiceParam ("key", "param.key", HueDsp::keyNames(), 0));
        layout.add (pb::choiceParam ("scale", "param.scale", HueDsp::scaleKeys(), 2));
        layout.add (pb::choiceParam ("direction", "param.direction", { "choice.nearest", "choice.up", "choice.down" }, 0));
        layout.add (pb::percentParam ("amount", "param.amount", 1.0f));
        layout.add (pb::percentParam ("snap", "param.snap", 0.0f));
        layout.add (pb::percentParam ("punch", "param.punch", 0.5f));
        layout.add (pb::floatParam ("tuning", "param.tuning", -50.0f, 50.0f, 0.0f, "ct", 0.0f, 0));
        layout.add (pb::hzParam ("low", "param.low", 60.0f, 2000.0f, 100.0f));
        layout.add (pb::hzParam ("high", "param.high", 500.0f, 9000.0f, 6000.0f));
        layout.add (pb::percentParam ("color", "param.color", 0.0f));
        layout.add (pb::msParam ("decay", "param.decay", 50.0f, 6000.0f, 600.0f));
        layout.add (pb::floatParam ("tone", "param.tone", -100.0f, 100.0f, 0.0f, "%", 0.0f, 0));
        layout.add (pb::percentParam ("width", "param.width", 0.5f));
        layout.add (pb::percentParam ("gate", "param.gate", 0.0f));
        layout.add (pb::percentParam ("mix", "param.mix", 1.0f));
        layout.add (pb::dbParam ("output", "param.output", -18.0f, 12.0f, 0.0f));
        layout.add (pb::choiceParam ("quality", "param.quality", { "choice.live", "choice.balanced", "choice.high" }, 1));
        layout.add (pb::boolParam ("midi", "param.midi", false));
        layout.add (pb::boolParam ("keySync", "param.keySync", false));
        const char* names[] = { "param.n0", "param.n1", "param.n2", "param.n3", "param.n4", "param.n5",
                                "param.n6", "param.n7", "param.n8", "param.n9", "param.n10", "param.n11" };
        for (int i = 0; i < 12; ++i)
            layout.add (pb::boolParam ("n" + String (i), names[i], ((0x5AD >> i) & 1) != 0));   // C-Moll
        return layout;
    }

    StringArray getEditorParameters() const override { return {}; }   // eigener Editor (createEditor)
    Colour getPluginColour() const override          { return hueui::hueAccent().dark; }
    double getTailLengthSeconds() const override     { return param ("color") > 0.0f ? 0.001 * param ("decay") : 0.0; }

    // Werks-Presets lassen Tonart und Skala stehen, damit ein Preset nie die Tonart des Songs verstellt.
    std::vector<pb::Preset> getFactoryPresets() const override
    {
        return {
            { "cat.tune",  "preset.gentle",     { { "amount", 60 }, { "punch", 80 } } },
            { "cat.tune",  "preset.pads",       { { "amount", 100 }, { "punch", 20 }, { "quality", 2 } } },
            { "cat.tune",  "preset.sampleFix",  { { "amount", 100 }, { "snap", 60 }, { "punch", 60 }, { "quality", 2 } } },
            { "cat.tune",  "preset.live",       { { "amount", 100 }, { "quality", 0 } } },
            { "cat.color", "preset.colorBass",  { { "snap", 100 }, { "color", 75 }, { "decay", 700 }, { "tone", 20 }, { "punch", 60 }, { "gate", 35 }, { "low", 150 } } },
            { "cat.color", "preset.growlChord", { { "snap", 100 }, { "color", 90 }, { "decay", 350 }, { "tone", 35 }, { "punch", 40 }, { "gate", 60 }, { "low", 200 } } },
            { "cat.color", "preset.shine",      { { "color", 35 }, { "decay", 1500 }, { "tone", 50 }, { "width", 90 }, { "low", 400 } } },
            { "cat.color", "preset.noiseChord", { { "snap", 100 }, { "color", 100 }, { "decay", 2500 }, { "width", 100 }, { "punch", 0 } } },
            { "cat.color", "preset.drumTone",   { { "color", 45 }, { "decay", 250 }, { "punch", 100 }, { "tone", -20 }, { "quality", 0 } } },
        };
    }

    AudioProcessorEditor* createEditor() override
    {
        if (SystemStats::getEnvironmentVariable ("PB_DEMO", {}) == "1")
            loadDemo();
        return new hueui::Editor (*this, dsp.meter, [this] { return allowedMask(); }, [this] { return keySyncNote(); });
    }

    //--- MIDI: gehaltene Noten geben die Töne vor (Oktave egal), der letzte Akkord bleibt bis zum nächsten -----------
    bool acceptsMidi() const override { return true; }

    using pb::Processor::processBlock;
    void processBlock (AudioBuffer<float>& buffer, MidiBuffer& midi) override
    {
        bool played = false;
        for (const auto meta : midi)
        {
            const auto m = meta.getMessage();
            if (m.isNoteOn())            { held[(size_t) m.getNoteNumber()] = true; played = true; }
            else if (m.isNoteOff())      held[(size_t) m.getNoteNumber()] = false;
            else if (m.isAllNotesOff() || m.isAllSoundOff()) held.fill (false);
        }
        if (played)
        {
            int mask = 0;
            for (int n = 0; n < 128; ++n)
                if (held[(size_t) n])
                    mask |= 1 << (n % 12);
            if (mask != 0)
                midiMask = mask;
        }
        pb::Processor::processBlock (buffer, midi);
    }

    //--- DSP --------------------------------------------------------------------------
    void prepareDsp (double newSampleRate, int maxBlockSize, int numChannels) override
    {
        dsp.prepare (newSampleRate, maxBlockSize, numChannels, roundToInt (param ("quality")));
        setDspLatency (dsp.getLatencySamples());
    }

    void resetDsp() override { dsp.reset(); }

    void processDsp (AudioBuffer<float>& buffer) override
    {
        dsp.process (buffer, settings());
        setDspLatency (dsp.getLatencySamples());
    }

private:
    int allowedMask() const
    {
        if (param ("midi") > 0.5f && midiMask.load() != 0)
            return midiMask.load();
        int own = 0;
        for (int i = 0; i < 12; ++i)
            if (custom[(size_t) i]->load() > 0.5f)
                own |= 1 << i;
        return HueDsp::scaleMask (roundToInt (param ("key")), roundToInt (param ("scale")), own);
    }

    HueDsp::Settings settings() const
    {
        HueDsp::Settings s;
        s.mask = allowedMask();
        s.direction = roundToInt (param ("direction"));
        s.amount = param ("amount");
        s.snap = param ("snap");
        s.tuningCents = param ("tuning");
        s.lowHz = param ("low");
        s.highHz = param ("high");
        s.color = param ("color");
        s.decayMs = param ("decay");
        s.tone = 0.01f * param ("tone");
        s.width = param ("width");
        s.gate = param ("gate");
        s.punch = param ("punch");
        s.mix = param ("mix");
        s.outputDb = param ("output");
        s.quality = roundToInt (param ("quality"));
        return s;
    }

    //--- Tonart von FH Key Finder (kit/FhKeyLink.h) -----------------------------------------
    /** Message-Thread, 4 Hz. Beim Einschalten gilt die zuletzt gesendete Tonart sofort. */
    void pollKeyLink()
    {
        const bool on = param ("keySync") > 0.5f;
        if (on && ! keySyncWasOn)
            keyFollower.catchUp();
        keySyncWasOn = on;
        fh::keylink::KeyState s;
        if (! keyFollower.poll (s) || ! on || s.key > 11u || s.scale >= (uint32_t) fh::keylink::numScales)
            return;
        const auto set = [this] (const char* id, float value)
        {
            if (auto* p = params.getParameter (id))
            {
                p->beginChangeGesture();
                p->setValueNotifyingHost (p->convertTo0to1 (value));
                p->endChangeGesture();
            }
        };
        set ("key", (float) s.key);
        set ("scale", (float) s.scale);
        set ("tuning", s.tuningCents);
        synced = s;
        hasSynced = true;
    }

    String keySyncNote() const
    {
        if (! hasSynced || param ("keySync") < 0.5f)
            return {};
        return pb::tr ("label.fromKeyFinder") + " " + HueDsp::keyNames()[(int) synced.key] + " " + pb::tr (HueDsp::scaleKeys()[(int) synced.scale]);
    }

    /** Editor-Bild ohne Host: C-Dur-Akkord mit Sägezahn-Obertönen in C-Moll, etwas Farbe. */
    void loadDemo()
    {
        if (auto* p = params.getParameter ("color"))
            p->setValueNotifyingHost (0.45f);
        const double sr = 48000.0;
        dsp.prepare (sr, 1024, 2, 1);
        AudioBuffer<float> buffer (2, 1024);
        for (int round = 0; round < 60; ++round)
        {
            for (int i = 0; i < buffer.getNumSamples(); ++i)
            {
                const double t = (round * buffer.getNumSamples() + i) / sr;
                float v = 0.0f;
                for (int note : { 48, 52, 55, 59 })
                    for (int h = 1; h <= 24; ++h)
                        v += 0.09f / (float) h * (float) std::sin (MathConstants<double>::twoPi * HueDsp::noteHz ((float) note) * h * t);
                buffer.setSample (0, i, v);
                buffer.setSample (1, i, v);
            }
            dsp.process (buffer, settings());
        }
    }

    struct KeyTimer : Timer
    {
        std::function<void()> tick;
        void timerCallback() override { tick(); }
    };

    HueDsp dsp;
    std::array<std::atomic<float>*, 12> custom {};
    std::array<bool, 128> held {};
    std::atomic<int> midiMask { 0 };
    fh::keylink::Follower keyFollower;
    fh::keylink::KeyState synced;
    bool keySyncWasOn = false, hasSynced = false;
    KeyTimer keyTimer;
};

AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new HueProcessor(); }
