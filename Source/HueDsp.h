#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <atomic>
#include <vector>

/** DSP von FH Hue: rückt tonartfremde Frequenzen auf Töne der Tonart und lässt die Tonart nachklingen. Ohne
    JUCE-Processor, damit der Test ihn direkt messen kann.

    Stimmen (eigene Umsetzung): eine Filterbank mit einem komplexen Bandpass je Halbton (vier gleiche Pole). Je Band
    wird die Momentanfrequenz gemessen; daraus folgt, ob der Ton wirklich zu diesem Halbton gehört (Zuordnung) und wie
    das Filter ihn in Pegel und Phase verändert hat (wird herausgerechnet). Gehört der Halbton nicht zur Tonart, wird
    genau dieser Anteil vom Original abgezogen und um den Abstand zum Zielton verschoben wieder addiert. Töne der
    Tonart laufen unverändert durch. Mit Einrasten 0 bleibt eine Verstimmung erhalten, mit 100 % sitzt jeder Ton exakt.

    Latenz: Live = 0 Samples. Ausgewogen und Hoch verzögern das Original, damit Bandfilter und Original zeitlich
    übereinander liegen: sauberere Anschläge, weniger Reste.

    Farbe: je Ton der Tonart ein Resonator (Abklingzeit = T60), angeregt vom gestimmten Signal, im Pegel angeglichen. */
class HueDsp
{
public:
    static constexpr int firstNote = 35, numBands = 92;             // B1 (62 Hz) .. D9 (9,4 kHz)
    static constexpr int poles = 4, chunk = 32;
    static constexpr int customScale = 20, numScales = 21;

    struct Settings
    {
        int mask = 0xFFF;              // erlaubte Tonklassen (Bit 0 = C)
        int direction = 0;             // 0 nächster, 1 aufwärts, 2 abwärts
        float amount = 1.0f;           // 0..1 Anteil der Verschiebung
        float snap = 0.0f;             // 0..1 Verstimmung wegnehmen
        float tuningCents = 0.0f;      // gegen A4 = 440 Hz
        float lowHz = 100.0f, highHz = 6000.0f;
        float color = 0.0f;            // 0..1
        float decayMs = 600.0f;        // T60
        float tone = 0.0f;             // -1 dunkel .. +1 hell
        float width = 0.5f;            // 0..1
        float gate = 0.0f;             // 0 = aus .. 1 = Nachklang endet mit dem Original
        float punch = 0.5f;            // 0..1 Anschläge schonen
        float mix = 1.0f;
        float outputDb = 0.0f;
        int quality = 1;               // 0 Live, 1 Ausgewogen, 2 Hoch
    };

    /** Werte für die Oberfläche (Audio-Thread schreibt, Message-Thread liest). */
    struct Meter
    {
        std::array<std::atomic<float>, numBands> level;     // dB, Ton vor dem Stimmen
        std::array<std::atomic<int>, numBands> target;      // Band, in das verschoben wird (= selbst: bleibt)
        std::array<std::atomic<float>, numBands> ring;      // dB, Nachklang
        std::atomic<float> moved { 0.0f };                  // 0..1 verschobener Anteil der Energie
        std::atomic<int> frames { 0 };
        Meter();
    };

    /** Skalen: 0-9 wie FH Key Link / FH Tune, danach weitere, zuletzt "Eigene". */
    static juce::StringArray scaleKeys();
    static juce::StringArray keyNames();
    static int scaleMask (int key, int scale, int customMask);
    /** Zielnote (MIDI) für eine Note. Leere Maske: Note bleibt. */
    static int targetNote (int note, int mask, int direction);
    static float noteHz (float note, float cents = 0.0f)    { return 440.0f * std::exp2 ((note - 69.0f + cents * 0.01f) / 12.0f); }

    static int latencyFor (int quality, double sampleRate);
    int getLatencySamples() const noexcept                  { return latency; }

    void prepare (double sampleRate, int maxBlockSize, int numChannels, int quality = 1);
    void reset();
    void process (juce::AudioBuffer<float>&, const Settings&);

    Meter meter;

private:
    using Bands = std::array<float, (size_t) numBands>;
    void setTuning (float cents);
    void setQuality (int);
    void updateControls (const Settings&);
    void processChunk (float* const* io, int n, const Settings&);

    struct Channel
    {
        alignas (32) Bands re[poles], im[poles];   // Zustände der Bandpässe
        alignas (32) Bands ringRe, ringIm;         // Resonatoren
        std::vector<float> line;                   // Eingangsring
    };

    double sampleRate = 48000.0;
    int numCh = 2, latency = 0, activeQuality = -1, writePos = 0, lineMask = 0;
    float activeTuning = 1.0e9f, activeDecay = -1.0f, activeTone = 9.0f, activeWidth = -1.0f, meterDt = 0.0f;
    std::array<Channel, 2> ch;
    std::array<int, (size_t) numBands> delay {}, target {};

    // je Band
    alignas (32) Bands omega {}, radius {}, poleRe {}, poleIm {}, gain {}, corr {};
    alignas (32) Bands corrRe {}, corrIm {};                                 // Momentanfrequenz (geglättete Korrelation)
    alignas (32) Bands compRe {}, compIm {}, compStepRe {}, compStepIm {};   // Zuordnung x Filterausgleich
    alignas (32) Bands oscRe {}, oscIm {}, rotRe {}, rotIm {}, shift {};     // Verschiebung
    alignas (32) Bands active {}, activeStep {};                             // Anteil der Verschiebung
    alignas (32) Bands ringPoleRe {}, ringPoleIm {}, ringGain {}, ringGainNow {}, ringStep {}, spread {}, cosP {}, sinP {};
    Bands energy {}, ringEnergy {};

    float fastEnv = 0.0f, slowEnv = 0.0f, duck = 0.0f, gateFast = 0.0f, gateHold = 0.0f, gateGain = 1.0f;
    float wetEnergy = 0.0f, colEnergy = 0.0f, matchGain = 1.0f, ringLimit = 1.0f;
    juce::SmoothedValue<float> mixS { 1.0f }, outS { 1.0f }, colorS { 0.0f }, widthS { 0.5f };
};
