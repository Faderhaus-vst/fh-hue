// Messprogramm für FH Hue - prüft den DSP direkt, Release nur wenn alles grün ist.
#include "HueDsp.h"
#include "PbTest.h"

namespace
{
    constexpr double sr = 48000.0;
    constexpr int cMinor = 0x5AD, cMajor = 0xAB5;

    void run (HueDsp& dsp, pbtest::Buffer& b, const HueDsp::Settings& s, int block = 512)
    {
        for (int start = 0; start < b.getNumSamples(); start += block)
        {
            juce::AudioBuffer<float> view (b.getArrayOfWritePointers(), b.getNumChannels(), start, juce::jmin (block, b.getNumSamples() - start));
            dsp.process (view, s);
        }
    }

    HueDsp::Settings settings (int mask, int quality)
    {
        HueDsp::Settings s;
        s.mask = mask;
        s.quality = quality;
        return s;
    }

    float toneDb (const pbtest::Buffer& b, double hz, double rate = sr, int ch = 0)
    {
        const int half = b.getNumSamples() / 2;
        return pbtest::toDb (pbtest::magnitudeAt (b, hz, rate, ch, half, half));
    }

    double note (double n)   { return 440.0 * std::pow (2.0, (n - 69.0) / 12.0); }

    pbtest::Buffer process (pbtest::Buffer x, const HueDsp::Settings& s, double rate = sr, int block = 512)
    {
        HueDsp dsp;
        dsp.prepare (rate, block, x.getNumChannels(), s.quality);
        run (dsp, x, s, block);
        return x;
    }

    void add (pbtest::Buffer& a, const pbtest::Buffer& b)
    {
        for (int c = 0; c < a.getNumChannels(); ++c) a.addFrom (c, 0, b, c, 0, a.getNumSamples());
    }

    float rmsDb (const pbtest::Buffer& b, double from, double to)
    {
        return pbtest::toDb (b.getRMSLevel (0, (int) (from * sr), (int) ((to - from) * sr)));
    }
}

int main()
{
    pbtest::Report r ("FH Hue");
    using juce::String;
    const char* names[] = { "Live", "Ausgewogen", "Hoch" };

    //--- Zielnoten ---------------------------------------------------------------------
    r.check (HueDsp::targetNote (61, cMajor, 0) == 60 && HueDsp::targetNote (61, cMajor, 1) == 62 && HueDsp::targetNote (61, cMajor, 2) == 60
             && HueDsp::targetNote (64, cMajor, 1) == 64 && HueDsp::targetNote (61, 0, 0) == 61, "Zielnote: naechster, aufwaerts, abwaerts, leer");
    r.check (HueDsp::scaleMask (0, 1, 0) == cMajor && HueDsp::scaleMask (9, 2, 0) == cMajor && HueDsp::scaleMask (3, HueDsp::customScale, 0x123) == 0x123,
             "Skalen: C-Dur = A-Moll, eigene Maske");

    for (int q = 0; q < 3; ++q)
    {
        const auto s = settings (cMinor, q);
        const int lat = HueDsp::latencyFor (q, sr);
        const String n = String (names[q]) + ": ";

        //--- Tonarteigenes bleibt unverändert ----------------------------------------------
        {
            auto x = pbtest::sine (note (60), 2.0, sr, 0.3f);
            add (x, pbtest::sine (note (67), 2.0, sr, 0.2f));
            const auto y = process (x, s);
            double err = 0, ref = 0;
            for (int i = (int) sr; i < y.getNumSamples(); ++i)
            {
                const double e = y.getSample (0, i) - x.getSample (0, i - lat);
                err += e * e; ref += juce::square ((double) x.getSample (0, i - lat));
            }
            const float db = (float) (10.0 * std::log10 (err / ref + 1e-20));
            r.check (db < -45.0f, n + "Quinte C-G in C-Moll unveraendert (Rest " + String (db, 1) + " dB)");
        }

        //--- tonartfremder Ton landet auf dem Ziel --------------------------------------------
        for (int m : { 54, 66, 78, 90, 102 })    // Fis -> F
        {
            const auto y = process (pbtest::sine (note (m), 2.0, sr, 0.3f), s);
            const float to = toneDb (y, note (m - 1)) - pbtest::toDb (0.3f), rest = toneDb (y, note (m)) - pbtest::toDb (0.3f);
            r.check (std::abs (to) < 1.0f && rest < -30.0f, n + "Fis" + String (m / 12 - 1) + " -> F: Ziel " + String (to, 1) + " dB, Rest " + String (rest, 1) + " dB");
        }

        //--- verstimmter Ton: Verstimmung bleibt bzw. rastet ein ---------------------------------
        {
            const auto x = pbtest::sine (note (66.3), 2.0, sr, 0.3f);
            auto y = process (x, s);
            const float a = toneDb (y, note (65.3)) - pbtest::toDb (0.3f), rest = toneDb (y, note (66.3)) - pbtest::toDb (0.3f);
            r.check (std::abs (a) < 1.5f && rest < -20.0f, n + "Fis +30 ct -> F +30 ct: " + String (a, 1) + " dB, Rest " + String (rest, 1) + " dB");
            auto t = s; t.snap = 1.0f;
            y = process (x, t);
            const float b = toneDb (y, note (65)) - pbtest::toDb (0.3f), rest2 = toneDb (y, note (66.3)) - pbtest::toDb (0.3f);
            r.check (std::abs (b) < 1.5f && rest2 < -20.0f, n + "mit Einrasten genau auf F: " + String (b, 1) + " dB, Rest " + String (rest2, 1) + " dB");
        }

        //--- Akkord mit fremdem Ton -----------------------------------------------------------
        {
            auto x = pbtest::sine (note (60), 3.0, sr, 0.2f);
            add (x, pbtest::sine (note (64), 3.0, sr, 0.2f));   // E -> Es
            add (x, pbtest::sine (note (67), 3.0, sr, 0.2f));
            const auto y = process (x, s);
            const float ref = pbtest::toDb (0.2f);
            const float c = toneDb (y, note (60)) - ref, e = toneDb (y, note (64)) - ref, es = toneDb (y, note (63)) - ref, g = toneDb (y, note (67)) - ref;
            r.check (std::abs (c) < 1.0f && std::abs (g) < 1.0f && std::abs (es) < 1.5f && e < -24.0f,
                     n + "C-Dur wird C-Moll: C " + String (c, 1) + ", Es " + String (es, 1) + ", G " + String (g, 1) + ", E-Rest " + String (e, 1) + " dB");
        }

        //--- Säge-Akkord C-Dur in C-Moll: Energie auf fremden Tonklassen gegen vorher ------------------
        {
            auto x = pbtest::silence (3.0, sr);
            for (int m : { 48, 52, 55 })
                for (int h = 1; note (m) * h < 5500.0; ++h)
                    add (x, pbtest::sine (note (m) * h, 3.0, sr, 0.15f / (float) h));
            const auto y = process (x, s);
            const auto foreign = [&] (const pbtest::Buffer& b)
            {
                double in = 0, out = 0;
                for (int k = 48 * 8; k < 100 * 8; ++k)      // Achtelhalbtöne, nur die Mitte (+-25 ct) jedes Tons
                {
                    if (const int off = k % 8; off > 2 && off < 6) continue;
                    const double v = pbtest::magnitudeAt (b, note (k / 8.0), sr, 0, (int) sr, (int) sr);
                    (((cMinor >> (((k + 4) / 8) % 12)) & 1) ? in : out) += v * v;
                }
                return (float) (10.0 * std::log10 (out / in));
            };
            const float before = foreign (x), after = foreign (y);
            r.check (after < before - 15.0f, n + "Saege-Akkord: tonartfremde Energie " + String (before, 1) + " -> " + String (after, 1) + " dB");
        }

        //--- Rauschen: Pegel bleibt im Rahmen ---------------------------------------------------
        {
            const auto x = pbtest::noise (3.0, sr, 0.3f, 2, 5);
            const auto y = process (x, s);
            const float d = rmsDb (y, 1.0, 3.0) - rmsDb (x, 1.0, 3.0);
            r.check (std::abs (d) < 3.0f, n + "Rauschpegel " + String (d, 2) + " dB");
        }

        //--- Anteil 0 und Mix 0: bitgenau das verzögerte Original ----------------------------------
        for (int k = 0; k < 2; ++k)
        {
            auto t = s;
            if (k == 0) t.amount = 0.0f; else t.mix = 0.0f;
            const auto x = pbtest::noise (1.0, sr, 0.5f, 2, 9);
            HueDsp dsp; dsp.prepare (sr, 512, 2, q);
            auto warm = pbtest::silence (0.5, sr); run (dsp, warm, t);
            auto y = x; run (dsp, y, t);
            float worst = 0;
            for (int i = lat; i < y.getNumSamples(); ++i) worst = juce::jmax (worst, std::abs (y.getSample (1, i) - x.getSample (1, i - lat)));
            r.check (worst < 1.0e-5f, n + (k == 0 ? "Stimmen 0 %" : "Mix 0 %") + " = Original (Abweichung " + String (worst, 8) + ")");
        }

        //--- Farbe -----------------------------------------------------------------------
        {
            auto t = s; t.color = 1.0f; t.decayMs = 1000.0f; t.width = 0.0f;
            auto x = pbtest::noise (3.0, sr, 0.3f, 2, 11);
            for (int c = 0; c < 2; ++c) juce::FloatVectorOperations::clear (x.getWritePointer (c, (int) sr * 2), (int) sr);
            const auto y = process (x, t);
            float in = 0, out = 0;
            for (int m = 60; m < 72; ++m)
            {
                const float v = pbtest::magnitudeAt (y, note (m), sr, 0, (int) sr, (int) sr);
                ((cMinor >> (m % 12)) & 1 ? in : out) += v * v;
            }
            const float sep = 10.0f * std::log10 ((in / 7.0f) / (out / 5.0f));
            const float lvl = rmsDb (y, 1.0, 2.0) - rmsDb (x, 1.0, 2.0);
            const float start = 2.0f + (float) lat / (float) sr;
            const float dec = rmsDb (y, start + 0.1, start + 0.15) - rmsDb (y, start + 0.6, start + 0.65);
            r.check (sep > 9.0f, n + "Farbe: Toene der Tonart " + String (sep, 1) + " dB ueber den anderen");
            r.check (std::abs (lvl) < 5.0f, n + "Farbe: Pegel " + String (lvl, 1) + " dB gegen Eingang");
            r.check (std::abs (dec - 30.0f) < 8.0f, n + "Farbe: faellt in 0,5 s um " + String (dec, 1) + " dB (T60 1 s -> 30)");
            t.gate = 0.8f;
            const auto g = process (x, t);
            const float cut = rmsDb (y, start + 0.2, start + 0.3) - rmsDb (g, start + 0.2, start + 0.3);
            r.check (cut > 20.0f, n + "Gate kuerzt den Nachklang (" + String (cut, 1) + " dB leiser)");
        }

        //--- Anschlag: Klick kommt zur gemeldeten Latenz ------------------------------------------
        {
            auto x = pbtest::silence (1.0, sr);
            x.setSample (0, 24000, 0.9f); x.setSample (1, 24000, 0.9f);
            const auto y = process (x, s);
            int at = 0; float best = 0;
            for (int i = 0; i < y.getNumSamples(); ++i) if (std::abs (y.getSample (0, i)) > best) { best = std::abs (y.getSample (0, i)); at = i; }
            r.check (at - 24000 == lat, n + "Latenz " + String (at - 24000) + " Samples (gemeldet " + String (lat) + "), Spitze " + String (best, 2));
        }
    }

    //--- Abtastraten, Blockgrößen, Mono -----------------------------------------------------
    for (double rate : { 44100.0, 96000.0, 192000.0 })
    {
        const auto y = process (pbtest::sine (note (66), 2.0, rate, 0.3f), settings (cMinor, 1), rate);
        const float to = toneDb (y, note (65), rate) - pbtest::toDb (0.3f), rest = toneDb (y, note (66), rate) - pbtest::toDb (0.3f);
        r.check (std::abs (to) < 1.0f && rest < -30.0f, String (rate, 0) + " Hz: Ziel " + String (to, 1) + " dB, Rest " + String (rest, 1) + " dB");
    }
    for (int block : { 1, 37, 2048 })
    {
        const auto y = process (pbtest::sine (note (66), 1.0, sr, 0.3f, 1), settings (cMinor, 1), sr, block);
        const float to = toneDb (y, note (65)) - pbtest::toDb (0.3f);
        r.check (std::abs (to) < 1.0f, "Mono, Block " + String (block) + ": Ziel " + String (to, 1) + " dB");
    }

    //--- Extreme: nie NaN, nie ausreißend -----------------------------------------------------
    {
        juce::Random rng (4);
        HueDsp dsp; dsp.prepare (sr, 512, 2, 1);
        float worst = 0; bool ok = true;
        for (int i = 0; i < 400; ++i)
        {
            HueDsp::Settings s;
            s.mask = rng.nextInt (4096); s.direction = rng.nextInt (3); s.amount = rng.nextFloat(); s.snap = rng.nextFloat();
            s.color = rng.nextFloat(); s.decayMs = 50.0f + 5000.0f * rng.nextFloat(); s.tone = rng.nextFloat() * 2 - 1; s.width = rng.nextFloat();
            s.gate = rng.nextFloat(); s.punch = rng.nextFloat(); s.quality = i % 50 == 0 ? rng.nextInt (3) : dsp.getLatencySamples() / 2048;
            s.tuningCents = i % 20 == 0 ? rng.nextFloat() * 100 - 50 : 0.0f;
            auto b = pbtest::noise (1024.0 / sr, sr, i % 7 == 0 ? 0.0f : 0.5f, 2, i);
            dsp.process (b, s);
            const float p = b.getMagnitude (0, b.getNumSamples());
            ok = ok && std::isfinite (p); worst = juce::jmax (worst, p);
        }
        r.check (ok && worst < 4.0f, "Zufaellige Einstellungen stabil (Spitze " + String (worst, 2) + ")");
    }

    //--- Rechenlast ---------------------------------------------------------------------
    {
        auto s = settings (cMinor, 1); s.color = 0.7f;
        auto x = pbtest::noise (4.0, sr, 0.3f, 2, 1);
        HueDsp dsp; dsp.prepare (sr, 512, 2, 1);
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        run (dsp, x, s);
        const double load = (juce::Time::getMillisecondCounterHiRes() - t0) / 4000.0 * 100.0;
        r.check (load < 25.0, "Rechenlast " + String (load, 1) + " % eines Kerns (48 kHz Stereo)");
    }
    return r.finish();
}
