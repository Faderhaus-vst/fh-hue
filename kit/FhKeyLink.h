#pragma once

// FH Key Link: share the key / scale of the song between Faderhaus plugins. Header only, lock-free.
// Canonical in "D:\Claude Projekte\PB Kit\kit", copied into the repos by sync.ps1. Owner: FH Key Finder.
//
// ============================================================================================================
//  WHAT
// ============================================================================================================
//  One "current project key" that any Faderhaus plugin may publish and any other may follow:
//      FH Key Finder  -- "Sync" button / Auto-Sync -->  publish (key, scale, tuning)
//      FH Tune (and later others with a key/scale setting)  -- follow -->  set their own key + scale parameters
//  Last writer wins. Works inside one process and across processes of the same Windows logon session
//  (FL Studio may bridge plugins into separate processes).
//
//  Note: "same project" is not detectable from a plugin; the link is shared by everything running in this
//  Windows session. Two DAWs open at once share one key. Followers should therefore follow only while the user
//  has switched following on, and only react to *new* publications (sequence numbers), never to an old one
//  found at startup unless they want to (see Follower).
//
// ============================================================================================================
//  TRANSPORT
// ============================================================================================================
//  One named shared-memory block (Windows file mapping in the paging file):  "Local\FaderhausKeyLink_v1",
//  4096 bytes, zero-initialised by the OS. All-zero = nothing published yet (valid state, no init race).
//  A different layout gets a new name (_v2). Other platforms: a process-global block with the same layout.
//  Tests define FH_KEYLINK_MAPPING_NAME (e.g. L"Local\\FaderhausKeyLink_test") before including this header,
//  so a test run never changes the key a running DAW is following.
//
//  Layout (little endian, x64):
//      +0    u32 magic 'FHKL' (written on first open)      +4  u32 version (1)
//      +64   atomic u32 lock/seq   (seqlock: odd = a writer is copying; writers take it with compare-exchange
//                                   even -> odd, so several publishers can never interleave)
//      +72   atomic u64 sequence   (number of publications ever; 0 = none). Bumped inside the seqlock.
//      +128  KeyState              (copy of the last publication, see below)
//
//  Readers copy KeyState and retry until the seqlock value is the same even number before and after.
//  Writers never wait for readers; a writer waits only for another writer (a few hundred nanoseconds).
//  Call publish() from the message thread or a background thread, NOT from the audio thread.
//  read() / latestSequence() are wait-free and may be called anywhere (also the audio thread).
//
// ============================================================================================================
//  VALUES
// ============================================================================================================
//  key          0..11 = tonic pitch class C, C#, D, Eb, E, F, F#, G, Ab, A, Bb, B (C = 0, like FH Tune's "key")
//  scale        Scale enum below; the numbers are exactly FH Tune's "scale" parameter indices
//               (0 chromatic, 1 major, 2 natural minor, 3 harmonic minor, 4 major pentatonic, 5 minor pentatonic,
//                6 blues, 7 dorian, 8 phrygian, 9 mixolydian). Never renumber; append new scales at the end.
//               A follower that does not know a scale id uses scaleMask() (12-bit pitch-class set) or ignores it.
//  tuningCents  deviation of the song from A4 = 440 Hz, -50..+50 cents (A4 = 440 * 2^(cents/1200) Hz)
//  confidence   0..1 of the publisher (0 = unknown / set by hand)
//  sequence     1, 2, 3 ... (per shared block; increases with every publish from any plugin)
//  timestampMs  GetTickCount64() at publish time (same clock in all processes); ageMs() = now - timestampMs
//  flags        Flags enum below (automatic publication vs. button press)
//  source       UTF-8 name of the publisher, e.g. "FH Key Finder" (zero terminated, max 63 bytes)
//
// ============================================================================================================
//  USAGE
// ============================================================================================================
//      // FH Key Finder (publisher), message thread
//      fh::keylink::publish (9, fh::keylink::minor, +12.0f, 0.83f, "FH Key Finder");      // A minor, +12 ct
//
//      // FH Tune (follower), e.g. in a 10-30 Hz timer on the message thread
//      fh::keylink::Follower follow;              // member; starts after the current publication
//      fh::keylink::KeyState s;
//      if (followSwitchIsOn && follow.poll (s))   // true once per new publication
//          { setParam ("key", s.key);  if (s.scale <= fh::keylink::mixolydian) setParam ("scale", s.scale); }
//
//      // Or just look at the latest value (e.g. a "Get key" button):
//      if (fh::keylink::read (s)) ...             // false = nothing published yet in this session
//
//  Everything is in namespace fh::keylink; nothing allocates.

#include <atomic>
#include <cstdint>
#include <cstring>
#include <cstddef>
#include <cstdlib>
#include <chrono>

#if defined (__linux__)
 #include <cstdio>
 #include <fcntl.h>
 #include <sys/mman.h>
 #include <unistd.h>
#endif

#ifndef FH_KEYLINK_MAPPING_NAME
 #define FH_KEYLINK_MAPPING_NAME L"Local\\FaderhausKeyLink_v1"
#endif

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

namespace fh::keylink
{
    constexpr uint32_t kMagic   = 0x4C4B4846u;   // 'FHKL'
    constexpr uint32_t kVersion = 1;
    constexpr uint64_t kBytes   = 4096;

    /** Scale ids = FH Tune's "scale" parameter indices. Never renumber. */
    enum Scale : uint32_t
    {
        chromatic = 0, major = 1, minor = 2, harmonicMinor = 3, majorPentatonic = 4, minorPentatonic = 5,
        blues = 6, dorian = 7, phrygian = 8, mixolydian = 9,
        numScales = 10
    };

    enum Flags : uint32_t
    {
        automatic = 1u << 0     // published by Auto-Sync (not a button press)
    };

    /** One publication. 128 bytes. */
    struct KeyState
    {
        uint64_t sequence = 0;          // 0 = nothing published
        uint64_t timestampMs = 0;       // GetTickCount64()
        uint32_t key = 0;               // 0..11, C = 0
        uint32_t scale = major;         // Scale
        float    tuningCents = 0.0f;    // vs. A4 = 440 Hz
        float    confidence = 0.0f;     // 0..1
        uint32_t flags = 0;             // Flags
        uint32_t pid = 0;               // process of the publisher
        char     source[64] {};         // UTF-8, zero terminated
        uint8_t  reserved[24] {};
    };
    static_assert (sizeof (KeyState) == 128, "KeyState layout");

    /** 12-bit pitch-class set of a key + scale (bit n = pitch class n, C = bit 0). Same as FH Tune's scaleMask. */
    inline int scaleMask (int key, int scale) noexcept
    {
        static constexpr int intervals[numScales] = {
            0xFFF,
            (1 << 0) | (1 << 2) | (1 << 4) | (1 << 5) | (1 << 7) | (1 << 9) | (1 << 11),   // major
            (1 << 0) | (1 << 2) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 8) | (1 << 10),   // natural minor
            (1 << 0) | (1 << 2) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 8) | (1 << 11),   // harmonic minor
            (1 << 0) | (1 << 2) | (1 << 4) | (1 << 7) | (1 << 9),                          // major pentatonic
            (1 << 0) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 10),                         // minor pentatonic
            (1 << 0) | (1 << 3) | (1 << 5) | (1 << 6) | (1 << 7) | (1 << 10),              // blues
            (1 << 0) | (1 << 2) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 9) | (1 << 10),   // dorian
            (1 << 0) | (1 << 1) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 8) | (1 << 10),   // phrygian
            (1 << 0) | (1 << 2) | (1 << 4) | (1 << 5) | (1 << 7) | (1 << 9) | (1 << 10),   // mixolydian
        };
        if (scale < 0 || scale >= (int) numScales)
            return 0xFFF;
        const int rel = intervals[scale];
        key = ((key % 12) + 12) % 12;
        return ((rel << key) | (rel >> (12 - key))) & 0xFFF;
    }

    //==========================================================================================================
    namespace detail
    {
        struct Block
        {
            uint32_t magic;                       //   0
            uint32_t version;                     //   4
            uint8_t  pad0[56];
            std::atomic<uint32_t> seq;            //  64  seqlock / writer lock
            uint32_t pad1;
            std::atomic<uint64_t> sequence;       //  72
            uint8_t  pad2[48];
            KeyState state;                       // 128
        };
        static_assert (offsetof (Block, seq) == 64 && offsetof (Block, sequence) == 72
                       && offsetof (Block, state) == 128 && sizeof (Block) <= kBytes, "Block layout");
        static_assert (std::atomic<uint64_t>::is_always_lock_free, "needs lock-free 64-bit atomics");

       #if defined (_WIN32)
        inline uint64_t nowMs() noexcept      { return (uint64_t) ::GetTickCount64(); }
        inline uint32_t processId() noexcept  { return (uint32_t) ::GetCurrentProcessId(); }

        /** Maps the shared block (one mapping per process, never unmapped). nullptr = not available. */
        inline Block* block() noexcept
        {
            static Block* const base = []() -> Block*
            {
                void* h = ::CreateFileMappingW ((void*) (intptr_t) -1, nullptr, 0x04 /* PAGE_READWRITE */,
                                                0, (unsigned long) kBytes, FH_KEYLINK_MAPPING_NAME);
                if (h == nullptr)
                    return nullptr;
                auto* p = ::MapViewOfFile (h, 0x0002 | 0x0004 /* FILE_MAP_WRITE | READ */, 0, 0, 0);
                if (p == nullptr)
                {
                    ::CloseHandle (h);
                    return nullptr;
                }
                auto* b = static_cast<Block*> (p);
                if (b->magic == 0)
                {
                    b->version = kVersion;
                    reinterpret_cast<std::atomic<uint32_t>*> (&b->magic)->store (kMagic, std::memory_order_release);
                }
                return b;
            }();
            return base;
        }
       #else
        inline uint64_t nowMs() noexcept
        {
            return (uint64_t) std::chrono::duration_cast<std::chrono::milliseconds> (
                       std::chrono::steady_clock::now().time_since_epoch()).count();
        }
       #if defined (__linux__)
        inline uint32_t processId() noexcept  { return (uint32_t) ::getpid(); }

        /** Linux: POSIX shared memory of this user (/dev/shm), new memory is zero-filled. nullptr = not available. */
        inline void* mapShared (const char* name, size_t bytes) noexcept
        {
            char path[96];
            std::snprintf (path, sizeof (path), "/%s-%u", name, (unsigned) ::getuid());
            const int fd = ::shm_open (path, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
            if (fd < 0)
                return nullptr;
            void* p = MAP_FAILED;
            if (::ftruncate (fd, (off_t) bytes) == 0)
                p = ::mmap (nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
            ::close (fd);
            return p == MAP_FAILED ? nullptr : p;
        }
       #else
        inline uint32_t processId() noexcept  { return 1; }
       #endif
        inline Block* block() noexcept
        {
            static Block* const base = []() -> Block*
            {
               #if defined (__linux__) && ! defined (FH_KEYLINK_PRIVATE)
                if (auto* b = static_cast<Block*> (mapShared ("FaderhausKeyLink_v1", (size_t) kBytes)))
                {
                    if (b->magic == 0)
                    {
                        b->version = kVersion;
                        reinterpret_cast<std::atomic<uint32_t>*> (&b->magic)->store (kMagic, std::memory_order_release);
                    }
                    return b;
                }
               #endif
                return static_cast<Block*> (std::calloc (1, (size_t) kBytes));
            }();
            return base;
        }
       #endif
    }

    /** Number of publications so far (0 = none). Wait-free; cheap enough to poll from any thread. */
    inline uint64_t latestSequence() noexcept
    {
        auto* b = detail::block();
        return b == nullptr ? 0 : b->sequence.load (std::memory_order_acquire);
    }

    /** Publishes a key (message/background thread, not the audio thread). Returns the new sequence number,
        0 if the shared memory is not available. key 0..11, scale = Scale, cents -50..50, confidence 0..1. */
    inline uint64_t publish (int key, int scale, float tuningCents, float confidence,
                             const char* sourceUtf8, uint32_t flags = 0) noexcept
    {
        auto* b = detail::block();
        if (b == nullptr)
            return 0;

        // writer lock: take the seqlock from even to odd
        uint32_t s = b->seq.load (std::memory_order_relaxed);
        for (;;)
        {
            if ((s & 1u) == 0 && b->seq.compare_exchange_weak (s, s + 1u, std::memory_order_acquire))
                break;
            s = b->seq.load (std::memory_order_relaxed);
        }
        std::atomic_thread_fence (std::memory_order_release);

        KeyState st;
        st.sequence = b->sequence.load (std::memory_order_relaxed) + 1;
        st.timestampMs = detail::nowMs();
        st.key = (uint32_t) (((key % 12) + 12) % 12);
        st.scale = (uint32_t) (scale < 0 ? 0 : scale);
        st.tuningCents = tuningCents == tuningCents ? (tuningCents < -50.0f ? -50.0f : (tuningCents > 50.0f ? 50.0f : tuningCents)) : 0.0f;
        st.confidence = confidence == confidence ? (confidence < 0.0f ? 0.0f : (confidence > 1.0f ? 1.0f : confidence)) : 0.0f;
        st.flags = flags;
        st.pid = detail::processId();
        if (sourceUtf8 != nullptr)
        {
            size_t n = std::strlen (sourceUtf8);
            if (n > sizeof (st.source) - 1)
            {
                n = sizeof (st.source) - 1;
                while (n > 0 && (((unsigned char) sourceUtf8[n]) & 0xC0) == 0x80)   // do not cut a UTF-8 character
                    --n;
            }
            std::memcpy (st.source, sourceUtf8, n);
        }
        std::memcpy ((void*) &b->state, &st, sizeof (KeyState));
        b->sequence.store (st.sequence, std::memory_order_relaxed);

        b->seq.store (s + 2u, std::memory_order_release);     // even again = unlocked, data visible
        return st.sequence;
    }

    /** Copies the latest publication. false = nothing published yet (or shared memory not available). Wait-free
        apart from a bounded retry while a writer is copying. */
    inline bool read (KeyState& out) noexcept
    {
        auto* b = detail::block();
        if (b == nullptr)
            return false;
        for (int attempt = 0; attempt < 256; ++attempt)
        {
            const uint32_t s1 = b->seq.load (std::memory_order_acquire);
            if ((s1 & 1u) != 0)
                continue;
            KeyState tmp;
            std::memcpy (&tmp, (const void*) &b->state, sizeof (KeyState));
            std::atomic_thread_fence (std::memory_order_acquire);
            if (b->seq.load (std::memory_order_relaxed) == s1)
            {
                if (tmp.sequence == 0)
                    return false;
                tmp.source[sizeof (tmp.source) - 1] = 0;
                out = tmp;
                return true;
            }
        }
        return false;
    }

    /** Milliseconds since a state was published. */
    inline uint64_t ageMs (const KeyState& s) noexcept
    {
        const uint64_t now = detail::nowMs();
        return now > s.timestampMs ? now - s.timestampMs : 0;
    }

    /** Follower helper: poll() returns true once for every publication newer than the last one it returned.
        By default it starts *after* whatever is already published (a project opening does not jump to an old
        key); call catchUp() if you want the current publication delivered on the next poll(). */
    class Follower
    {
    public:
        Follower() noexcept : seen (latestSequence()) {}

        /** true = s holds a publication this follower has not delivered yet. Any thread; wait-free. */
        bool poll (KeyState& s) noexcept
        {
            const uint64_t latest = latestSequence();
            if (latest == seen)
                return false;
            if (! read (s))
                return false;
            seen = s.sequence;
            return true;
        }

        /** Deliver the current publication (if any) on the next poll(). */
        void catchUp() noexcept   { seen = 0; }
        /** Ignore everything published so far. */
        void skip() noexcept      { seen = latestSequence(); }

    private:
        uint64_t seen = 0;
    };
}
