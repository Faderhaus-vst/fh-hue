#include "HueDsp.h"
#include <complex>
#include <cstring>

using namespace juce;

namespace
{
    constexpr float twoPi = MathConstants<float>::twoPi;
    // Bänder vierweise rechnen: MSVC vektorisiert die Schleifen (Summen, Aliasing) nicht von selbst
    using Vec = dsp::SIMDRegister<float>;
    constexpr int vecSize = (int) Vec::SIMDNumElements;
    static_assert (HueDsp::numBands % 4 == 0 && vecSize <= 4, "Bandzahl muss durch die Vektorbreite teilbar sein");
    inline Vec load (const float* p)            { return Vec::fromRawArray (p); }
    /** 2^(n/12) für n = -12..12 */
    const std::array<float, 25> semitoneRatio = []
    {
        std::array<float, 25> t {};
        for (int i = 0; i < 25; ++i) t[(size_t) i] = std::exp2 ((float) (i - 12) / 12.0f);
        return t;
    }();
    inline void store (Vec v, float* p)         { v.copyToRawArray (p); }

    constexpr int pc (int note)   { return ((note % 12) + 12) % 12; }
}

HueDsp::Meter::Meter()
{
    for (int b = 0; b < numBands; ++b)
    {
        level[(size_t) b].store (-120.0f);
        ring[(size_t) b].store (-120.0f);
        target[(size_t) b].store (b);
    }
}

//==============================================================================
StringArray HueDsp::keyNames()   { return { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" }; }

StringArray HueDsp::scaleKeys()
{
    return { "choice.scale.chromatic", "choice.scale.major", "choice.scale.minor", "choice.scale.harmonicMinor",
             "choice.scale.majorPenta", "choice.scale.minorPenta", "choice.scale.blues", "choice.scale.dorian",
             "choice.scale.phrygian", "choice.scale.mixolydian",
             "choice.scale.lydian", "choice.scale.locrian", "choice.scale.melodicMinor", "choice.scale.phrygianDominant",
             "choice.scale.hirajoshi", "choice.scale.wholeTone",
             "choice.scale.majorTriad", "choice.scale.minorTriad", "choice.scale.minor7", "choice.scale.fifth",
             "choice.scale.custom" };
}

int HueDsp::scaleMask (int key, int scale, int customMask)
{
    static constexpr int rel[customScale] = {
        0xFFF, 0xAB5, 0x5AD, 0x9AD, 0x295, 0x4A9, 0x4E9, 0x6AD, 0x5AB, 0x6B5,   // wie fh::keylink::scaleMask
        0xAD5,   // lydisch           0 2 4 6 7 9 11
        0x56B,   // lokrisch          0 1 3 5 6 8 10
        0xAAD,   // melodisch Moll    0 2 3 5 7 9 11
        0x5B3,   // phrygisch dominant 0 1 4 5 7 8 10
        0x18D,   // Hirajoshi         0 2 3 7 8
        0x555,   // Ganzton
        0x091,   // Dur-Dreiklang     0 4 7
        0x089,   // Moll-Dreiklang    0 3 7
        0x489,   // Moll 7            0 3 7 10
        0x081 }; // Quinte            0 7
    if (scale >= customScale)
        return customMask & 0xFFF;
    const int r = rel[jlimit (0, customScale - 1, scale)], k = pc (key);
    return ((r << k) | (r >> (12 - k))) & 0xFFF;
}

int HueDsp::targetNote (int note, int mask, int direction)
{
    if ((mask & 0xFFF) == 0)
        return note;
    for (int d = 0; d < 12; ++d)
    {
        const bool down = (mask >> pc (note - d)) & 1, up = (mask >> pc (note + d)) & 1;
        if (down && direction != 1) return note - d;   // gleich weit: abwärts
        if (up && direction != 2)   return note + d;
    }
    return note;
}

int HueDsp::latencyFor (int quality, double sr)
{
    const double ms[] = { 0.0, 2048.0 / 48.0, 4096.0 / 48.0 };
    return roundToInt (ms[jlimit (0, 2, quality)] * 0.001 * sr);
}

//==============================================================================
void HueDsp::prepare (double sr, int, int numChannels, int quality)
{
    sampleRate = sr;
    numCh = jlimit (1, 2, numChannels);
    const int size = nextPowerOfTwo (latencyFor (2, sr) + 4 * chunk);
    lineMask = size - 1;
    for (auto& c : ch)
        c.line.assign ((size_t) size, 0.0f);
    for (auto* s : { &mixS, &outS, &colorS, &widthS })
        s->reset (sr / chunk, 0.02);   // ein Schritt je Teilblock
    activeTuning = 1.0e9f;
    activeDecay = -1.0f;
    activeQuality = -1;
    setTuning (0.0f);
    setQuality (quality);
}

void HueDsp::setTuning (float cents)
{
    if (std::abs (cents - activeTuning) < 0.01f)
        return;
    activeTuning = cents;
    activeDecay = -1.0f;
    for (int b = 0; b < numBands; ++b)
    {
        const auto i = (size_t) b;
        const float hz = noteHz ((float) (firstNote + b), cents);
        const bool usable = hz < 0.45f * (float) sampleRate;
        const float semi = hz * 0.05946f;
        // Breite: Nachbarhalbton etwa -24 dB; unten etwas breiter, sonst reagiert das Band zu träge
        const float a = twoPi * (semi + 3.0f) / 1.73f;
        omega[i] = twoPi * hz / (float) sampleRate;
        radius[i] = std::exp (-a / (float) sampleRate);
        poleRe[i] = radius[i] * std::cos (omega[i]);
        poleIm[i] = radius[i] * std::sin (omega[i]);
        gain[i] = usable ? 1.0f - radius[i] : 0.0f;
        corr[i] = 1.0f - std::exp (-0.7f * a * (float) chunk / (float) sampleRate);
        // Nachklang in der Breite verteilen: jeder Ton bekommt eine eigene feste Phasenlage
        const float phase = std::sin ((float) b * 2.399963f) * MathConstants<float>::halfPi;
        spread[i] = phase;
    }
    if (activeQuality >= 0)
        setQuality (-1);
}

void HueDsp::setQuality (int q)
{
    const bool change = q >= 0 && q != activeQuality;
    if (q >= 0)
        activeQuality = q;
    latency = latencyFor (activeQuality, sampleRate);
    for (int b = 0; b < numBands; ++b)
    {
        const float groupDelay = (float) poles * radius[(size_t) b] / jmax (1.0e-6f, 1.0f - radius[(size_t) b]);
        delay[(size_t) b] = jmax (0, latency - roundToInt (groupDelay));
    }
    if (change)
        reset();
}

void HueDsp::reset()
{
    for (auto& c : ch)
    {
        std::fill (c.line.begin(), c.line.end(), 0.0f);
        for (int p = 0; p < poles; ++p) { c.re[p].fill (0.0f); c.im[p].fill (0.0f); }
        c.ringRe.fill (0.0f);
        c.ringIm.fill (0.0f);
    }
    for (auto* v : { &corrRe, &corrIm, &compRe, &compIm, &compStepRe, &compStepIm, &oscIm, &shift,
                     &active, &activeStep, &ringGainNow, &ringStep, &energy, &ringEnergy })
        v->fill (0.0f);
    oscRe.fill (1.0f);
    rotRe.fill (1.0f);
    rotIm.fill (0.0f);
    writePos = 0;
    fastEnv = slowEnv = duck = gateFast = gateHold = wetEnergy = colEnergy = 0.0f;
    gateGain = matchGain = ringLimit = 1.0f;
    for (auto* s : { &mixS, &outS, &colorS, &widthS })
        s->setCurrentAndTargetValue (s->getTargetValue());
}

//==============================================================================
/** Einmal je Teilblock: Momentanfrequenz, Zuordnung, Ziel, Resonatoren. */
void HueDsp::updateControls (const Settings& s)
{
    const float dt = (float) chunk / (float) sampleRate;
    const float follow = 1.0f - std::exp (-dt / 0.004f);

    if (std::abs (activeDecay - s.decayMs) > 0.01f || std::abs (activeTone - s.tone) > 1.0e-4f)
    {
        activeDecay = s.decayMs;
        activeTone = s.tone;
        const float a = 6.9078f / (0.001f * jmax (5.0f, s.decayMs));
        const float r = std::exp (-a / (float) sampleRate);
        for (size_t b = 0; b < (size_t) numBands; ++b)
        {
            ringPoleRe[b] = r * std::cos (omega[b]);
            ringPoleIm[b] = r * std::sin (omega[b]);
            // Pegel zwischen "Sinus 1:1" und "Rauschen 1:1", dazu die Neigung (Klang)
            const float slot = std::sqrt (jmax (1.0f, 2.0f * omega[b] * 0.05946f * (float) sampleRate / a));
            const float oct = ((float) (firstNote + (int) b) - 72.0f) / 12.0f;
            ringGain[b] = (1.0f - r) * std::sqrt (slot) * std::exp2 (oct * (s.tone * 1.2f - 0.15f));
        }
    }
    const float loNote = 69.0f + 12.0f * std::log2 (jmax (20.0f, s.lowHz) / 440.0f);
    const float hiNote = 69.0f + 12.0f * std::log2 (jmax (20.0f, s.highHz) / 440.0f);

    for (int band = 0; band < numBands; ++band)
    {
        const auto b = (size_t) band;
        const int note = firstNote + band;
        const float inRange = jlimit (0.0f, 1.0f, (float) note - loNote + 1.0f) * jlimit (0.0f, 1.0f, hiNote - (float) note + 1.0f);

        // Momentanfrequenz gegen die Bandmitte, rad je Sample
        const float dw = std::atan2 (corrIm[b], corrRe[b]);
        const float semi = omega[b] * 0.05946f;
        const float detune = dw / semi;                                              // in Halbtönen
        const float own = gain[b] > 0.0f ? jlimit (0.0f, 1.0f, (0.6f - std::abs (detune)) * 5.0f) : 0.0f;

        // Filter herausrechnen: 1 / H(w) und Restverzögerung gegen das Original
        std::complex<float> comp { 0.0f, 0.0f };
        if (own > 0.0f)
        {
            const std::complex<float> h = (1.0f - std::polar (radius[b], -dw)) / (1.0f - radius[b]);
            const auto h2 = h * h;
            comp = own * h2 * h2 * std::polar (1.0f, -std::fmod ((omega[b] + dw) * (float) (latency - delay[b]), twoPi));
        }

        const int tn = targetNote (note, s.mask, s.direction);
        const int tb = tn - firstNote;
        target[b] = jlimit (0, numBands - 1, tb);
        const bool off = tn != note;
        const float want = inRange * (off ? 1.0f : (s.snap > 0.0f ? 1.0f : 0.0f)) * jlimit (0.0f, 1.0f, s.amount);
        // Verstimmung in Cent erhalten (skaliert mit dem Zielton), Einrasten nimmt sie weg
        const float ratio = semitoneRatio[(size_t) (tn - note + 12)];
        const float dev = jlimit (-semi, semi, dw);
        const float goal = omega[b] * (ratio - 1.0f) + dev * ((1.0f - s.snap) * ratio - 1.0f);
        shift[b] += (goal - shift[b]) * (active[b] < 1.0e-3f ? 1.0f : follow);

        // Oszillator: auf Einheitslänge halten
        const float len = 1.0f / std::sqrt (oscRe[b] * oscRe[b] + oscIm[b] * oscIm[b]);
        oscRe[b] *= len;
        oscIm[b] *= len;
        rotRe[b] = std::cos (shift[b]);
        rotIm[b] = std::sin (shift[b]);

        const float k = 1.0f / (float) chunk;
        compStepRe[b] = (comp.real() - compRe[b]) * follow * k;
        compStepIm[b] = (comp.imag() - compIm[b]) * follow * k;
        activeStep[b] = (want - active[b]) * follow * k;

        // Resonator nur auf Tönen der Tonart
        const bool allowed = ((s.mask >> pc (note)) & 1) != 0 && gain[b] > 0.0f;
        const float g = allowed ? inRange * ringGain[b] : 0.0f;
        ringStep[b] = (g - ringGainNow[b]) * follow * k;
    }
}

void HueDsp::process (AudioBuffer<float>& buffer, const Settings& s)
{
    ScopedNoDenormals noDenormals;
    if (lineMask == 0)
        return;
    if (s.quality != activeQuality)
        setQuality (jlimit (0, 2, s.quality));
    setTuning (jlimit (-100.0f, 100.0f, s.tuningCents));

    mixS.setTargetValue (jlimit (0.0f, 1.0f, s.mix));
    outS.setTargetValue (Decibels::decibelsToGain (s.outputDb));
    colorS.setTargetValue (jlimit (0.0f, 1.0f, s.color));
    widthS.setTargetValue (jlimit (0.0f, 1.0f, s.width));

    const int n = buffer.getNumSamples();
    if (n == 0 || buffer.getNumChannels() == 0)
        return;
    float* io[2] = { buffer.getWritePointer (0), buffer.getWritePointer (jmin (1, buffer.getNumChannels() - 1)) };
    numCh = jlimit (1, 2, buffer.getNumChannels());

    for (int start = 0; start < n; start += chunk)
    {
        float* part[2] = { io[0] + start, io[1] + start };
        processChunk (part, jmin (chunk, n - start), s);
    }
}

void HueDsp::processChunk (float* const* io, int n, const Settings& s)
{
    updateControls (s);

    const float mix0 = mixS.getCurrentValue(), mix1 = mixS.getNextValue();
    const float out0 = outS.getCurrentValue(), out1 = outS.getNextValue();
    const float col0 = colorS.getCurrentValue(), col1 = colorS.getNextValue();
    const float wid = widthS.getNextValue();
    const bool ringing = col0 > 0.0f || col1 > 0.0f;
    const float invSr = 1.0f / (float) sampleRate;
    const auto coef = [invSr] (float seconds) { return 1.0f - std::exp (-invSr / seconds); };
    const float fastA = coef (0.0005f), fastR = coef (0.012f), slowA = coef (0.025f), slowR = coef (0.06f), duckR = coef (0.025f);
    const float gateR = coef (0.03f), holdR = coef (2.5f), eA = coef (0.03f), eR = coef (1.5f), gateS = coef (0.008f), limR = coef (0.05f);
    const float gateDb = jmap (jlimit (0.0f, 1.0f, s.gate), -54.0f, -8.0f);
    const float gateLin = Decibels::decibelsToGain (gateDb);

    // Nachklang links/rechts gegensinnig in der Phase drehen (Breite)
    if (std::abs (wid - activeWidth) > 1.0e-5f)
    {
        activeWidth = wid;
        for (size_t b = 0; b < (size_t) numBands; ++b)
        {
            cosP[b] = std::cos (spread[b] * wid);
            sinP[b] = std::sin (spread[b] * wid);
        }
    }

    alignas (32) Bands inRe;
    for (int i = 0; i < n; ++i)
    {
        const float f = (float) (i + 1) / (float) n;
        float dry[2] {}, moved[2] {};

        for (int c = 0; c < numCh; ++c)
        {
            auto& C = ch[(size_t) c];
            C.line[(size_t) writePos] = io[c][i];
            dry[c] = C.line[(size_t) ((writePos - latency) & lineMask)];

            if (latency == 0)
                inRe.fill (io[c][i]);
            else
                for (size_t b = 0; b < (size_t) numBands; ++b)
                    inRe[b] = C.line[(size_t) ((writePos - delay[b]) & lineMask)];

            // vier gleiche komplexe Pole (Eingang reell), danach der zugeordnete Anteil u = 2 z c;
            // Änderung = Re (u (osc - 1)) x Anteil
            Vec sum = Vec::expand (0.0f);
            for (int b = 0; b < numBands; b += vecSize)
            {
                const Vec pr = load (poleRe.data() + b), pi = load (poleIm.data() + b), g = load (gain.data() + b);
                Vec xr = load (inRe.data() + b), xi = Vec::expand (0.0f);
                for (int p = 0; p < poles; ++p)
                {
                    float* sr = C.re[p].data() + b;
                    float* si = C.im[p].data() + b;
                    const Vec yr = load (sr), yi = load (si);
                    const Vec nr = yr * pr - yi * pi + g * xr, ni = yr * pi + yi * pr + g * xi;
                    store (nr, sr);
                    store (ni, si);
                    xr = nr;
                    xi = ni;
                }
                const Vec cr = load (compRe.data() + b), ci = load (compIm.data() + b);
                const Vec ur = xr * cr - xi * ci, ui = xr * ci + xi * cr;
                sum += load (active.data() + b) * (ur * (load (oscRe.data() + b) - Vec::expand (1.0f)) - ui * load (oscIm.data() + b));
            }
            moved[c] = 2.0f * sum.sum();
        }

        const auto advance = [] (Bands& v, const Bands& step, int b)   { store (load (v.data() + b) + load (step.data() + b), v.data() + b); };
        for (int b = 0; b < numBands; b += vecSize)
        {
            const Vec osr = load (oscRe.data() + b), oi = load (oscIm.data() + b), rr = load (rotRe.data() + b), ri = load (rotIm.data() + b);
            store (osr * rr - oi * ri, oscRe.data() + b);
            store (osr * ri + oi * rr, oscIm.data() + b);
            advance (compRe, compStepRe, b);
            advance (compIm, compStepIm, b);
            advance (active, activeStep, b);
            advance (ringGainNow, ringStep, b);
        }

        // Anschläge: schnelle gegen langsame Hüllkurve des (verzögerten) Originals
        const float level = jmax (std::abs (dry[0]), std::abs (dry[numCh - 1]));
        fastEnv += (level - fastEnv) * (level > fastEnv ? fastA : fastR);
        slowEnv += (fastEnv - slowEnv) * (fastEnv > slowEnv ? slowA : slowR);
        const float hit = jlimit (0.0f, 1.0f, (fastEnv - 1.6f * slowEnv) / (1.4f * slowEnv + 1.0e-5f));
        duck = hit > duck ? hit : duck + (hit - duck) * duckR;
        const float keep = 1.0f - jlimit (0.0f, 1.0f, s.punch) * duck;

        gateFast += (level - gateFast) * (level > gateFast ? 1.0f : gateR);
        gateHold += (gateFast - gateHold) * (gateFast > gateHold ? 1.0f : holdR);
        const float gateWant = s.gate <= 0.0f ? 1.0f : jlimit (0.0f, 1.0f, 2.0f * gateFast / (gateHold * gateLin + 1.0e-7f) - 1.0f);
        gateGain += (gateWant - gateGain) * gateS;

        float wet[2] {}, tuned[2] {}, ring[2] {};
        for (int c = 0; c < numCh; ++c)
        {
            tuned[c] = dry[c] + moved[c];
            wet[c] = dry[c] + moved[c] * keep;
        }

        if (ringing)
        {
            for (int c = 0; c < numCh; ++c)
            {
                auto& C = ch[(size_t) c];
                const Vec sign = Vec::expand (numCh == 1 ? 0.0f : (c == 0 ? 1.0f : -1.0f)), x = Vec::expand (tuned[c]);
                Vec sum = Vec::expand (0.0f);
                for (int b = 0; b < numBands; b += vecSize)
                {
                    float* sr = C.ringRe.data() + b;
                    float* si = C.ringIm.data() + b;
                    const Vec yr = load (sr), yi = load (si), pr = load (ringPoleRe.data() + b), pi = load (ringPoleIm.data() + b);
                    const Vec nr = yr * pr - yi * pi + load (ringGainNow.data() + b) * x, ni = yr * pi + yi * pr;
                    store (nr, sr);
                    store (ni, si);
                    sum += nr * load (cosP.data() + b) - sign * ni * load (sinP.data() + b);
                }
                ring[c] = 2.0f * sum.sum();
            }
            // Pegel angleichen: beide Energien mit gleicher, langer Rückstellung
            const float ew = tuned[0] * tuned[0] + tuned[1] * tuned[1], er = ring[0] * ring[0] + ring[1] * ring[1];
            wetEnergy += (ew - wetEnergy) * (ew > wetEnergy ? eA : eR);
            colEnergy += (er - colEnergy) * (er > colEnergy ? eA : eR);

            // Schutz bei Sprüngen (neue Tonart, Ausklang): Nachklang höchstens 8 dB über der Spitze des Originals
            const float peak = matchGain * jmax (std::abs (ring[0]), std::abs (ring[numCh - 1])), ceiling = 2.5f * gateHold;
            const float allowed = peak > ceiling ? ceiling / peak : 1.0f;
            ringLimit = allowed < ringLimit ? allowed : ringLimit + (allowed - ringLimit) * limR;
        }

        const float color = col0 + (col1 - col0) * f, m = mix0 + (mix1 - mix0) * f, o = out0 + (out1 - out0) * f;
        for (int c = 0; c < numCh; ++c)
        {
            const float processed = wet[c] * (1.0f - 0.8f * color * keep) + ring[c] * color * matchGain * ringLimit * gateGain;
            io[c][i] = dry[c] + m * (processed * o - dry[c]);
        }
        writePos = (writePos + 1) & lineMask;
    }

    if (ringing)
        matchGain += (jlimit (0.03f, 8.0f, std::sqrt ((wetEnergy + 1.0e-10f) / (colEnergy + 1.0e-10f))) - matchGain)
                     * (1.0f - std::exp (-(float) n * invSr / 0.03f));
    else if (colEnergy > 0.0f)
    {
        for (auto& c : ch) { c.ringRe.fill (0.0f); c.ringIm.fill (0.0f); }
        colEnergy = wetEnergy = 0.0f;
    }

    // Momentanfrequenz (Drehung je Sample, Bandmitte abgezogen, über beide Kanäle gemittelt) und Pegel je Band
    float total = 0.0f, shifted = 0.0f;
    const float smooth = 1.0f - std::exp (-(float) n * invSr / 0.025f);
    for (int band = 0; band < numBands; ++band)
    {
        const auto b = (size_t) band;
        const auto& C0 = ch[0];
        const auto& C1 = ch[(size_t) (numCh - 1)];
        const std::complex<float> z0 { C0.re[poles - 1][b], C0.im[poles - 1][b] }, z1 { C1.re[poles - 1][b], C1.im[poles - 1][b] };
        const std::complex<float> d0 { C0.re[poles - 2][b], C0.im[poles - 2][b] }, d1 { C1.re[poles - 2][b], C1.im[poles - 2][b] };
        // y = Pol 4, x = Pol 3: aus y' folgt die Frequenz ohne Merken alter Werte:
        // y[n-1] = (y[n] - g x[n]) / p, Drehung je Sample = y[n] conj (y[n-1])
        const std::complex<float> p { poleRe[b], poleIm[b] };
        const auto q0 = z0 * std::conj ((z0 - gain[b] * d0) / p), q1 = z1 * std::conj ((z1 - gain[b] * d1) / p);
        const auto q = (q0 + q1) * std::conj (p);   // Betrag egal, nur der Winkel zählt
        corrRe[b] += (q.real() - corrRe[b]) * corr[b];
        corrIm[b] += (q.imag() - corrIm[b]) * corr[b];

        const float e = 4.0f * 0.5f * (std::norm (z0) + std::norm (z1)) * (compRe[b] * compRe[b] + compIm[b] * compIm[b]);
        energy[b] += (e - energy[b]) * smooth;
        const float er = 4.0f * 0.5f * (C0.ringRe[b] * C0.ringRe[b] + C0.ringIm[b] * C0.ringIm[b]
                                        + C1.ringRe[b] * C1.ringRe[b] + C1.ringIm[b] * C1.ringIm[b]);
        ringEnergy[b] += (er * matchGain * matchGain * gateGain * gateGain * col1 * col1 - ringEnergy[b]) * smooth;
        total += energy[b];
        if (target[b] != band)
            shifted += energy[b] * active[b];
    }

    meterDt += (float) n * invSr;
    if (meterDt > 0.008f)
    {
        meterDt = 0.0f;
        for (size_t b = 0; b < (size_t) numBands; ++b)
        {
            meter.level[b].store (10.0f * std::log10 (energy[b] + 1.0e-12f), std::memory_order_relaxed);
            meter.ring[b].store (10.0f * std::log10 (ringEnergy[b] + 1.0e-12f), std::memory_order_relaxed);
            meter.target[b].store (active[b] > 0.02f ? target[b] : (int) b, std::memory_order_relaxed);
        }
        meter.moved.store (total > 1.0e-10f ? shifted / total : 0.0f, std::memory_order_relaxed);
        meter.frames.fetch_add (1, std::memory_order_release);
    }
}
