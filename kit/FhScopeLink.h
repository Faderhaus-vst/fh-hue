#pragma once

// FH Scope Link: FH Oscilloscope -> other Faderhaus plugins (FH Viewer), header only, lock-free.
// Canonical in "D:\Claude Projekte\PB Kit\kit", copied into the repos by sync.ps1. Owner: FH Oscilloscope.
//
// ============================================================================================================
//  WHAT
// ============================================================================================================
//  Every FH Oscilloscope instance publishes its *beam* (the path the electron beam takes on the CRT, already in
//  screen coordinates) plus its display settings. Any other plugin - in the same process or in another process
//  of the same Windows session (FL Studio bridges plugins into separate processes) - can list the running scopes
//  and draw the same picture, e.g. FH Viewer inside its Video mode and into its MP4.
//
// ============================================================================================================
//  TRANSPORT
// ============================================================================================================
//  One named shared-memory block (Windows file mapping in the paging file):  "Local\FaderhausScopeLink_v1"
//  (Local\ = this logon session). Created by whoever opens it first, zero-initialised by the OS; all-zero is a
//  valid state (all slots free), so there is no initialisation race. A different layout gets a new name (_v2).
//  Other platforms (not used yet): a process-global block with the same layout.
//
//  Layout (little endian, x64):
//      offset 0                 Directory  (4096 bytes)   magic 'FHSL', version 1, slot count, ring size, strides
//      offset 4096 + i * kSlotStride   Slot i, i = 0..kMaxSlots-1
//          +0                   SlotHeader (4096 bytes)   owner, heartbeat, write position, identity, params
//          +4096                BeamSample ring[kRingSize] (12 bytes each)
//
//  Slot ownership
//      owner (u64 atomic): 0 = free, otherwise the writer's token (random, never 0). A writer claims a free slot
//      with compare-exchange 0 -> token. A slot whose heartbeat is older than kStaleMs (crashed host) may be taken
//      over with compare-exchange oldToken -> token. On release the owner stores 0.
//      heartbeatMs (u64 atomic): GetTickCount64() of the owner, refreshed at least every 250 ms while the plugin
//      exists (even when the host stops calling processBlock). Alive = owner != 0 && now - heartbeatMs < kAliveMs.
//
//  Beam ring (single writer = the scope's audio thread, any number of readers)
//      writePos (u64 atomic) counts all samples ever written by this owner (starts at 0 on claim).
//      Sample n lives at ring[n & (kRingSize - 1)]. Writer: write the samples, then writePos.store (release).
//      Reader: wp = writePos.load (acquire); copy [max (cursor, wp - kRingSize), wp); then load writePos again:
//      samples older than (wp2 - kRingSize) may have been overwritten while copying - drop them. Reader::read()
//      does exactly that. Audio stopped = writePos does not move (heartbeat still alive).
//
//  Params and identity (seqlocks, one writer each)
//      params: written by the audio thread once per block; identity (name, colour): written by the message thread.
//      seq odd = being written. Reader retries until it gets the same even value before and after copying.
//
// ============================================================================================================
//  BEAM FORMAT  (BeamSample = 3 floats, one per audio sample at DisplayParams::sampleRate)
// ============================================================================================================
//      x  -1 .. +1 = left .. right edge of the graticule (10 divisions wide)
//      y  -1 .. +1 = bottom .. top edge of the graticule (8 divisions high)  -> graticule aspect 10:8 = 5:4
//      z  beam current 0..1: 0 = blanked (Y-T retrace/holdoff, nothing drawn), 1 = normal
//  Gain, position, X-Y / Y-T sweep / Mid-Side rotation and trigger are already applied: draw the samples as they
//  are. Values outside -1..1 are off-screen (the real CRT shows a little beyond the graticule: about +-1.08).
//
// ============================================================================================================
//  HOW TO DRAW IT LIKE THE SCOPE  (what FH Oscilloscope does on the GPU)
// ============================================================================================================
//  - Accumulate light in a float buffer. Each frame first multiply it by exp (-frameSeconds / persistenceSeconds)
//    (second channel "flash": exp (-frameSeconds / kFlashSeconds), shown in traceRgb).
//  - Draw a segment between consecutive samples a -> b where both z > 0. DisplayParams::smooth != 0: 4 sub-steps
//    by band-limited Lanczos-4 interpolation over 8 samples (what a DAC really outputs between samples; passes
//    through every sample, no averaging, corners stay sharp). Never lerp between frames. Every sample deposits the same energy (z * sampleEnergy (p, tau) per channel),
//    each segment spreads it over its length with a gaussian cross-section of sigma = beamSigma (in x units;
//    measure d, t, L in x units, y scaled by 0.8 so a division is square). The closed form per
//    pixel at distance d across and t along the segment of length L (after woscope), times 0.004 / s:
//        e = exp (-d^2 / (2 s^2)) * (erf ((L - t) / (s sqrt2)) + erf (t / (s sqrt2))) / (2 L)   (L -> max (L, s))
//    -> slow beam = bright, fast beam (jumps) = dim, automatically. sampleEnergy() / segmentLight() below.
//  - Cap both channels at 24 every frame (old light never piles up into a bright sheet).
//  - Show like a real tube (uneven glow: slow spots and crossings brighter, fast lines thin and dim - subtle):
//    soft knee tone (v) = 0.6 v / (1 + 0.6 v);  g = tone (slow), f = tone (flash) (f = the current frame),
//    L = min (1, 0.55 g + f),
//    colour = glowRgb * 0.55 g^1.3 (older afterglow dimmed) + mix (glowRgb, traceRgb, 0.35) * f^1.3 (now, full)
//             + glowRgb * glow * (0.8 N + 2.2 W) + 0.6 smoothstep (0.45, 1, L)^2 (only the brightest spots bleach white),
//    N = separable gaussian of L (sigma s = max (1.2, height / 480 * 1.6) px: ~1.4 px at 1x),
//    W = separable gaussian of L^3 (sigma 3.5 s): a slightly larger halo only around bright spots.
//    Background (0.0015 + 0.004 glowRgb), no grain. Graticule brightness = DisplayParams::graticule.
//    Reference implementation: FH Oscilloscope Source\Phosphor.h (ToneMap) and ScopeGl.cpp (blurFs, compositeFs).
//
// ============================================================================================================
//  USAGE
// ============================================================================================================
//      // FH Oscilloscope (writer)
//      fh::scopelink::Writer w;   w.open();                         // message thread; claims a slot
//      w.setIdentity ("Lead Synth", 0xff3dff8a);                    // message thread
//      w.setParams (params);  w.write (samples, n);                 // audio thread, lock-free, no allocation
//      w.heartbeat();                                               // timer, >= 4 Hz
//
//      // FH Viewer (reader)
//      fh::scopelink::Reader r;   r.open();                         // any thread; false = no scope ever ran
//      fh::scopelink::SlotInfo list[fh::scopelink::kMaxSlots];
//      int n = r.list (list, fh::scopelink::kMaxSlots);             // alive scopes only
//      fh::scopelink::Cursor c;                                     // one per followed scope
//      int got = r.read (list[0].slot, c, buffer, maxSamples);      // new samples since last call (oldest first)
//      fh::scopelink::DisplayParams p;  r.readParams (list[0].slot, p);
//
//  Threading: Writer::write/setParams are wait-free. Reader calls never block the writer.

#include <atomic>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <random>
#include <chrono>
#include <cstdlib>
#include <cstddef>

#if defined (_WIN32) && ! defined (_WINDOWS_)
// The few Win32 calls we need, declared exactly like windows.h does (so including windows.h before or after is fine).
extern "C"
{
    struct _SECURITY_ATTRIBUTES;
    __declspec (dllimport) void* __stdcall CreateFileMappingW (void*, struct _SECURITY_ATTRIBUTES*, unsigned long,
                                                               unsigned long, unsigned long, const wchar_t*);
    __declspec (dllimport) void* __stdcall MapViewOfFile (void*, unsigned long, unsigned long, unsigned long, unsigned long long);
    __declspec (dllimport) int __stdcall CloseHandle (void*);
    __declspec (dllimport) unsigned long __stdcall GetCurrentProcessId();
    __declspec (dllimport) unsigned long long __stdcall GetTickCount64();
}
#endif

namespace fh::scopelink
{
    constexpr uint32_t kMagic       = 0x4C534846u;     // 'FHSL'
    constexpr uint32_t kVersion     = 1;
    constexpr int      kMaxSlots    = 8;
    constexpr int      kRingSize    = 65536;           // samples per slot (1.36 s at 48 kHz), power of two
    constexpr int      kHeaderBytes = 4096;
    constexpr uint64_t kAliveMs     = 1000;            // heartbeat younger than this = scope alive
    constexpr uint64_t kStaleMs     = 3000;            // older than this = slot may be taken over
    constexpr float    kFlashSeconds = 0.012f;         // decay of the bright "fresh trace" channel

    struct BeamSample
    {
        float x, y, z;
    };
    static_assert (sizeof (BeamSample) == 12, "BeamSample layout");

    enum class Mode : uint32_t { xy = 0, yt = 1, midSide = 2 };
    enum class Phosphor : uint32_t { p1 = 0, p31 = 1, p7 = 2, p3 = 3, p11 = 4 };   // colours: DisplayParams traceRgb/glowRgb

    /** Display settings of one scope (all values ready to use). 128 bytes. */
    struct DisplayParams
    {
        uint32_t mode = 0;              // Mode
        uint32_t phosphor = 0;          // Phosphor
        float    sampleRate = 48000.0f; // beam samples per second
        float    intensity = 0.6f;      // 0..1 (knob), see sampleEnergy()
        float    focus = 0.6f;          // 0..1 (knob, 1 = sharpest)
        float    beamSigma = 0.004f;    // gaussian sigma of the beam in x units (beamSigmaForFocus (focus))
        float    persistence = 0.015f;  // afterglow time constant in seconds (FH Oscilloscope default 15 ms)
        float    graticule = 0.5f;      // graticule illumination 0..1
        float    traceRgb[3] { 0.75f, 1.0f, 0.8f };   // colour of the fresh trace (linear 0..1)
        float    glowRgb[3]  { 0.2f, 1.0f, 0.35f };   // colour of the afterglow (linear 0..1)
        uint32_t smooth = 1;            // 1 = sub-sample interpolation (band-limited, Lanczos 4 over 8 samples, 4 steps)
        uint32_t generatorOn = 0;       // 1 = the scope is drawing its own generator shape
        float    glow = 0.15f;          // 0..1: tight halo around the beam core (0 = none); 0 from older writers
        float    reserved[15] {};
    };
    static_assert (sizeof (DisplayParams) == 128, "DisplayParams layout");

    /** Light one beam sample deposits (multiply with z) into a channel that decays with time constant tauSeconds
        (persistence for the afterglow, kFlashSeconds for the fresh trace). Normalised so a steady picture has the
        same brightness at any persistence and sample rate; with segmentLight() a typical picture lands around 1
        (show it as 1 - exp (-v)). This is what FH Oscilloscope uses, so pictures match. */
    inline float sampleEnergy (const DisplayParams& p, float tauSeconds) noexcept
    {
        const float gain = 32.0f * std::pow (10.0f, 1.2f * (p.intensity - 0.5f));   // intensity: x0.25 ... x4
        return gain / (std::fmax (p.sampleRate, 1.0f) * std::fmax (tauSeconds, 1.0f / 60.0f));
    }

    /** Beam sigma from the focus knob (0..1, 1 = sharp), in x units (x spans 2.0 across 10 divisions). */
    inline float beamSigmaForFocus (float focus) noexcept
    {
        const float f = 1.0f - std::fmin (std::fmax (focus, 0.0f), 1.0f);
        return 0.0023f + f * f * 0.011f;   // focus 1: hard line, sigma ~0.55 px on a 1x window; 0: slightly soft
    }
    /** Gaussian line segment, closed form (see top). d = distance across, t = along (0..L), s = sigma. */
    inline float segmentLight (float d, float t, float L, float s) noexcept
    {
        constexpr float r2 = 0.70710678f;
        L = std::fmax (L, 1.0e-6f);
        const float along = std::erf ((L - t) * r2 / s) + std::erf (t * r2 / s);
        // peak of the cross-section is 1 at the reference sigma; a defocused beam spreads the same light wider
        return std::exp (-d * d / (2.0f * s * s)) * along / (2.0f * std::fmax (L, s)) * (0.004f / s);
    }

    /** Who is publishing (for a list in the reader). */
    struct SlotInfo
    {
        int      slot = -1;
        uint64_t token = 0;             // changes when another instance takes the slot
        uint32_t pid = 0;
        uint32_t colourArgb = 0;
        char     name[64] {};           // UTF-8, zero terminated (track name or "FH Oscilloscope")
        uint64_t writePos = 0;
        uint64_t ageMs = 0;             // since the last heartbeat
    };

    struct Cursor
    {
        uint64_t token = 0, pos = 0;
        uint64_t dropped = 0;           // samples lost because the reader was too slow (statistics)
    };

    //==========================================================================================================
    namespace detail
    {
        struct Directory
        {
            uint32_t magic, version, slotCount, ringSize;
            uint32_t headerBytes, sampleBytes;
            uint64_t slotStride;
        };

        struct Identity
        {
            uint32_t colourArgb;
            char name[64];
        };

        struct SlotHeader                         // offsets fixed (each group on its own 64-byte line)
        {
            std::atomic<uint64_t> owner;          //   0: 0 = free, else token
            std::atomic<uint64_t> heartbeatMs;    //   8
            std::atomic<uint64_t> writePos;       //  16
            uint32_t pid;                         //  24
            uint8_t pad0[36];

            std::atomic<uint32_t> identitySeq;    //  64
            Identity identity;                    //  68
            uint8_t pad1[56];

            std::atomic<uint32_t> paramsSeq;      // 192
            uint32_t pad2;
            DisplayParams params;                 // 200
        };
        static_assert (sizeof (SlotHeader) <= kHeaderBytes, "header too big");
        static_assert (offsetof (SlotHeader, identitySeq) == 64 && offsetof (SlotHeader, paramsSeq) == 192
                       && offsetof (SlotHeader, params) == 200, "SlotHeader layout");
        static_assert (std::atomic<uint64_t>::is_always_lock_free, "needs lock-free 64-bit atomics");

        constexpr uint64_t kSlotStride = (uint64_t) kHeaderBytes + (uint64_t) kRingSize * sizeof (BeamSample);
        constexpr uint64_t kTotalBytes = 4096 + (uint64_t) kMaxSlots * kSlotStride;

        inline uint64_t nowMs() noexcept;
        inline uint32_t processId() noexcept;

       #if defined (_WIN32)

        inline uint64_t nowMs() noexcept      { return (uint64_t) ::GetTickCount64(); }
        inline uint32_t processId() noexcept  { return (uint32_t) ::GetCurrentProcessId(); }

        /** Maps the shared block (one mapping per process, shared by all users in it; never unmapped). */
        inline uint8_t* block() noexcept
        {
            static uint8_t* const base = []() -> uint8_t*
            {
                void* h = ::CreateFileMappingW ((void*) (intptr_t) -1, nullptr, 0x04 /* PAGE_READWRITE */,
                                                (unsigned long) (kTotalBytes >> 32), (unsigned long) (kTotalBytes & 0xffffffffu),
                                                L"Local\\FaderhausScopeLink_v1");
                if (h == nullptr)
                    return nullptr;
                auto* p = (uint8_t*) ::MapViewOfFile (h, 0x0002 | 0x0004 /* FILE_MAP_WRITE | READ */, 0, 0, 0);
                if (p == nullptr)
                {
                    ::CloseHandle (h);
                    return nullptr;
                }
                // handle stays open for the life of the process (the view keeps the mapping alive anyway)
                auto* dir = reinterpret_cast<Directory*> (p);
                if (dir->magic == 0)
                {
                    dir->version = kVersion; dir->slotCount = kMaxSlots; dir->ringSize = kRingSize;
                    dir->headerBytes = kHeaderBytes; dir->sampleBytes = sizeof (BeamSample); dir->slotStride = kSlotStride;
                    reinterpret_cast<std::atomic<uint32_t>*> (&dir->magic)->store (kMagic, std::memory_order_release);
                }
                return p;
            }();
            return base;
        }
       #else
        inline uint64_t nowMs() noexcept
        {
            return (uint64_t) std::chrono::duration_cast<std::chrono::milliseconds> (
                       std::chrono::steady_clock::now().time_since_epoch()).count();
        }
        inline uint32_t processId() noexcept  { return 1; }
        inline uint8_t* block() noexcept
        {
            static uint8_t* const base = static_cast<uint8_t*> (std::calloc (1, (size_t) kTotalBytes));
            return base;
        }
       #endif

        inline SlotHeader* header (int slot) noexcept
        {
            auto* b = block();
            return b == nullptr ? nullptr : reinterpret_cast<SlotHeader*> (b + 4096 + (uint64_t) slot * kSlotStride);
        }

        inline BeamSample* ring (int slot) noexcept
        {
            auto* b = block();
            return b == nullptr ? nullptr : reinterpret_cast<BeamSample*> (b + 4096 + (uint64_t) slot * kSlotStride + kHeaderBytes);
        }

        /** Seqlock copy (reader side). */
        template <typename T>
        inline bool readSeq (const std::atomic<uint32_t>& seq, const T& src, T& dst) noexcept
        {
            for (int attempt = 0; attempt < 64; ++attempt)
            {
                const uint32_t s1 = seq.load (std::memory_order_acquire);
                if ((s1 & 1u) != 0)
                    continue;
                std::memcpy (&dst, (const void*) &src, sizeof (T));
                std::atomic_thread_fence (std::memory_order_acquire);
                if (seq.load (std::memory_order_relaxed) == s1)
                    return true;
            }
            return false;
        }

        inline void beginWrite (std::atomic<uint32_t>& seq) noexcept
        {
            seq.store (seq.load (std::memory_order_relaxed) + 1u, std::memory_order_relaxed);
            std::atomic_thread_fence (std::memory_order_release);
        }

        inline void endWrite (std::atomic<uint32_t>& seq) noexcept
        {
            seq.store (seq.load (std::memory_order_relaxed) + 1u, std::memory_order_release);
        }
    }

    //==========================================================================================================
    /** Publishing side (FH Oscilloscope). One per plugin instance. */
    class Writer
    {
    public:
        Writer() = default;
        ~Writer()  { close(); }
        Writer (const Writer&) = delete;
        Writer& operator= (const Writer&) = delete;

        /** Claims a slot (message thread). false = no shared memory or all slots taken by live scopes. */
        bool open()
        {
            if (slot >= 0)
                return true;
            if (detail::block() == nullptr)
                return false;

            std::random_device rd;
            token = ((uint64_t) rd() << 32) ^ (uint64_t) rd() ^ ((uint64_t) detail::processId() << 16);
            if (token == 0)
                token = 1;

            for (int pass = 0; pass < 2 && slot < 0; ++pass)
                for (int i = 0; i < kMaxSlots && slot < 0; ++i)
                {
                    auto* h = detail::header (i);
                    uint64_t expected = h->owner.load (std::memory_order_acquire);
                    const bool free = expected == 0;
                    const bool stale = ! free && pass == 1
                                       && detail::nowMs() - h->heartbeatMs.load (std::memory_order_acquire) > kStaleMs;
                    if ((free || stale) && h->owner.compare_exchange_strong (expected, token, std::memory_order_acq_rel))
                    {
                        h->heartbeatMs.store (detail::nowMs(), std::memory_order_release);
                        h->writePos.store (0, std::memory_order_release);
                        h->pid = detail::processId();
                        slot = i;
                    }
                }

            if (slot >= 0)
                setIdentity ("FH Oscilloscope", 0xff3dff8au);
            return slot >= 0;
        }

        /** Gives the slot back (message thread). */
        void close()
        {
            if (slot < 0)
                return;
            auto* h = detail::header (slot);
            uint64_t expected = token;
            h->owner.compare_exchange_strong (expected, 0, std::memory_order_acq_rel);
            slot = -1;
        }

        bool isOpen() const noexcept   { return slot >= 0; }
        int getSlot() const noexcept   { return slot; }
        uint64_t getToken() const noexcept { return token; }

        /** Still ours? (another process may have taken it over after a long freeze) */
        bool stillOwned() const noexcept
        {
            return slot >= 0 && detail::header (slot)->owner.load (std::memory_order_acquire) == token;
        }

        /** Name (UTF-8, cut at 63 bytes) and colour (0xAARRGGBB). Message thread. */
        void setIdentity (const char* utf8Name, uint32_t colourArgb) noexcept
        {
            if (! stillOwned())
                return;
            auto* h = detail::header (slot);
            detail::beginWrite (h->identitySeq);
            auto& id = h->identity;
            std::memset (id.name, 0, sizeof (id.name));
            if (utf8Name != nullptr)
            {
                size_t n = std::strlen (utf8Name);
                if (n > sizeof (id.name) - 1)
                {
                    n = sizeof (id.name) - 1;
                    while (n > 0 && (((unsigned char) utf8Name[n]) & 0xC0) == 0x80)   // do not cut a UTF-8 character
                        --n;
                }
                std::memcpy (id.name, utf8Name, n);
            }
            id.colourArgb = colourArgb;
            detail::endWrite (h->identitySeq);
        }

        /** Audio thread (one writer). */
        void setParams (const DisplayParams& p) noexcept
        {
            if (slot < 0)
                return;
            auto* h = detail::header (slot);
            detail::beginWrite (h->paramsSeq);
            std::memcpy ((void*) &h->params, &p, sizeof (DisplayParams));
            detail::endWrite (h->paramsSeq);
        }

        /** Audio thread: appends n beam samples. Wait-free. */
        void write (const BeamSample* samples, int n) noexcept
        {
            if (slot < 0 || n <= 0)
                return;
            auto* h = detail::header (slot);
            auto* r = detail::ring (slot);
            uint64_t pos = h->writePos.load (std::memory_order_relaxed);
            if (n > kRingSize)
            {
                samples += n - kRingSize;
                pos += (uint64_t) (n - kRingSize);
                n = kRingSize;
            }
            const int first = (int) (pos & (kRingSize - 1));
            const int a = n < kRingSize - first ? n : kRingSize - first;
            std::memcpy (r + first, samples, (size_t) a * sizeof (BeamSample));
            if (n > a)
                std::memcpy (r, samples + a, (size_t) (n - a) * sizeof (BeamSample));
            h->writePos.store (pos + (uint64_t) n, std::memory_order_release);
        }

        /** Keeps the slot alive (timer >= 4 Hz, and/or audio thread once per block). */
        void heartbeat() noexcept
        {
            if (slot >= 0)
                detail::header (slot)->heartbeatMs.store (detail::nowMs(), std::memory_order_release);
        }

    private:
        int slot = -1;
        uint64_t token = 0;
    };

    //==========================================================================================================
    /** Reading side (FH Viewer and tests). Cheap to create; all calls are non-blocking. */
    class Reader
    {
    public:
        /** false = shared memory not available. */
        bool open() noexcept   { return detail::block() != nullptr; }

        /** Alive scopes, ordered by slot. */
        int list (SlotInfo* out, int maxCount) const noexcept
        {
            if (detail::block() == nullptr)
                return 0;
            int n = 0;
            const uint64_t now = detail::nowMs();
            for (int i = 0; i < kMaxSlots && n < maxCount; ++i)
            {
                auto* h = detail::header (i);
                const uint64_t token = h->owner.load (std::memory_order_acquire);
                const uint64_t beat = h->heartbeatMs.load (std::memory_order_acquire);
                if (token == 0 || now - beat >= kAliveMs)
                    continue;
                SlotInfo& s = out[n++];
                s = SlotInfo {};
                s.slot = i;
                s.token = token;
                s.pid = h->pid;
                s.writePos = h->writePos.load (std::memory_order_acquire);
                s.ageMs = now - beat;
                detail::Identity id {};
                if (detail::readSeq (h->identitySeq, h->identity, id))
                {
                    s.colourArgb = id.colourArgb;
                    std::memcpy (s.name, id.name, sizeof (s.name));
                    s.name[sizeof (s.name) - 1] = 0;
                }
            }
            return n;
        }

        /** Current display settings of a slot. false = torn read retried too often or slot invalid. */
        bool readParams (int slot, DisplayParams& out) const noexcept
        {
            if (slot < 0 || slot >= kMaxSlots || detail::block() == nullptr)
                return false;
            auto* h = detail::header (slot);
            return detail::readSeq (h->paramsSeq, h->params, out);
        }

        /** New beam samples since the cursor (oldest first), at most maxCount (the newest ones if there are more).
            A fresh cursor (or a new owner of the slot) starts at the current position: nothing old is returned. */
        int read (int slot, Cursor& cursor, BeamSample* dst, int maxCount) const noexcept
        {
            if (slot < 0 || slot >= kMaxSlots || maxCount <= 0 || detail::block() == nullptr)
                return 0;
            auto* h = detail::header (slot);
            auto* r = detail::ring (slot);
            const uint64_t token = h->owner.load (std::memory_order_acquire);
            const uint64_t wp = h->writePos.load (std::memory_order_acquire);
            if (token == 0)
                return 0;
            if (token != cursor.token || cursor.pos > wp)
            {
                cursor.token = token;
                cursor.pos = wp;
                return 0;
            }

            uint64_t start = cursor.pos;
            const uint64_t limit = (uint64_t) (maxCount < kRingSize ? maxCount : kRingSize);
            if (wp - start > limit)
            {
                cursor.dropped += wp - start - limit;
                start = wp - limit;
            }
            const int n = (int) (wp - start);
            for (int i = 0; i < n; ++i)
                dst[i] = r[(start + (uint64_t) i) & (kRingSize - 1)];

            // anything the writer overwrote while we copied is invalid: drop it from the front
            const uint64_t wp2 = h->writePos.load (std::memory_order_acquire);
            int skip = 0;
            if (wp2 > (uint64_t) kRingSize && wp2 - kRingSize > start)
                skip = (int) ((wp2 - kRingSize - start) < (uint64_t) n ? (wp2 - kRingSize - start) : (uint64_t) n);
            if (skip > 0)
            {
                std::memmove (dst, dst + skip, (size_t) (n - skip) * sizeof (BeamSample));
                cursor.dropped += (uint64_t) skip;
            }
            cursor.pos = wp;
            return n - skip;
        }
    };
}
