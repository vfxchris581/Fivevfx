#include "Hub.h"
#include <cstdlib>
#include <mutex>
#if JUCE_WINDOWS
 #include <process.h>
 extern "C" __declspec (dllimport) unsigned long __stdcall GetEnvironmentVariableA (const char*, char*, unsigned long);
 extern "C" __declspec (dllimport) int __stdcall SetEnvironmentVariableA (const char*, const char*);
#else
 #include <unistd.h>
#endif

namespace fcm::plug::hub
{
static_assert (std::atomic<uint64_t>::is_always_lock_free && std::atomic<float>::is_always_lock_free);
Hub& get()
{
    static std::mutex m; static Hub* h = nullptr; const std::lock_guard<std::mutex> l (m); if (h) return *h; static const char* key = "FCM_HUB_1"; char b[96] {};
   #if JUCE_WINDOWS
    const int pid = _getpid(); GetEnvironmentVariableA (key, b, sizeof b - 1); // each binary has its own C runtime, but the process environment is shared
   #else
    const int pid = (int) getpid(); if (const char* e = std::getenv (key)) juce::String (e).copyToUTF8 (b, sizeof b);
   #endif
    int owner = 0; unsigned long long at = 0; if (std::sscanf (b, "%d:%llx", &owner, &at) == 2 && owner == pid && at != 0) return *(h = reinterpret_cast<Hub*> ((uintptr_t) at)); // the pid guards against a value inherited from a parent process
    h = static_cast<Hub*> (std::calloc (1, sizeof (Hub))); std::snprintf (b, sizeof b, "%d:%llx", pid, (unsigned long long) (uintptr_t) h);
   #if JUCE_WINDOWS
    SetEnvironmentVariableA (key, b);
   #else
    setenv (key, b, 1);
   #endif
    return *h;
}
const std::vector<float>& burst() { static const auto v = [] { std::vector<float> s; unsigned r = 1; for (int i = 0; i < kBurst; ++i) { s.push_back (r & 1 ? 1.0f : -1.0f); r = (r >> 1) | (((r ^ (r >> 3)) & 1) << 9); } return s; }(); return v; }
uint64_t newOwner() { return (uint64_t) juce::Random::getSystemRandom().nextInt64() | 1; }

bool Writer::claim()
{
    if (at.load()) return true; auto& h = get(); burst(); me = newOwner(); for (auto& l : h.lanes) { uint64_t none = 0; if (! l.owner.compare_exchange_strong (none, me)) continue; l.active = 0; l.written = 0; l.segPlaying = 0; l.id[0] = l.name[0] = 0; serial = h.burstSerial.load(); hub = &h; at = &l; return true; } return false;
}
void Writer::release() { if (auto* l = at.exchange (nullptr)) { l->active = 0; l->segPlaying = 0; l->owner = 0; } }
void Writer::process (float* L, float* R, int n, int64_t pos, bool playing, bool handOver, double fs) noexcept
{
    auto* l = at.load(); if (l) { if (const auto b = hub->beat.load(); b != beat) { beat = b; idle = 0; } else idle += n; } // switched off, bypassed or put to sleep by the DAW: a second later the track plays by itself
    const bool give = l && idle < (int64_t) fs && handOver && hub->mix.load() != 0 && hub->mixActive.load() != 0 && hub->connected.load() != 0; taken = give; if (! l) return; const int64_t w = l->written.load (std::memory_order_relaxed);
    const bool was = l->segPlaying.load (std::memory_order_relaxed) != 0; if (playing != was || (playing && l->segPos.load (std::memory_order_relaxed) + (w - l->segCount.load (std::memory_order_relaxed)) != pos)) { l->segSeq.fetch_add (1); l->segCount = w; l->segPos = pos; l->segPlaying = playing ? 1 : 0; l->segSeq.fetch_add (1); burstAt = -1; }
    for (int i = 0; i < n; ++i) { const auto k = (size_t) ((w + i) & (kRing - 1)); l->ring[0][k].store (L[i], std::memory_order_relaxed); l->ring[1][k].store (R ? R[i] : L[i], std::memory_order_relaxed); }
    l->written.store (w + n, std::memory_order_release);
    if (const auto s = hub->burstSerial.load (std::memory_order_acquire); s != serial) { if (hub->burstLane.load() != (int) (l - hub->lanes)) serial = s; else if (playing && give && pass <= 0) { serial = s; burstAt = 0; l->burstPos = pos; l->burstDone.store (s, std::memory_order_release); } }
    const double to = give ? 0 : 1, step = 1 / (0.01 * fs); const auto& code = burst();
    for (int i = 0; i < n; ++i)
    {
        pass += juce::jlimit (-step, step, to - pass); if (pass >= 1) continue; rnd = rnd * 1664525u + 1013904223u; float x = (float) (1.0 - pass) * 1.0e-5f * ((float) (rnd >> 8) / 8388608.0f - 1.0f); // about -105 dB: some DAWs put a plug-in to sleep on perfect silence
        if (burstAt >= 0) { x += kBurstLevel * code[(size_t) burstAt]; if (++burstAt >= kBurst) burstAt = -1; } L[i] = (float) pass * L[i] + x; if (R) R[i] = (float) pass * R[i] + x;
    }
}
void Reader::read (const Lane& l, float* L, float* R, int n, int64_t pos, bool playing) noexcept
{
    const int64_t w = l.written.load (std::memory_order_acquire); int64_t c = 0, p = 0; bool seg = false; const auto s0 = l.segSeq.load(); if ((s0 & 1) == 0) { c = l.segCount.load(); p = l.segPos.load(); seg = l.segPlaying.load() != 0; if (l.segSeq.load() != s0) seg = false; }
    if (playing && seg) { const int64_t q = pos - delay.load (std::memory_order_relaxed); if (q >= p && q + n <= p + (w - c)) { rp = c + (q - p); has = true; } } // just after a loop or jump the old alignment simply runs on: that is what the DAW's own delay line does
    if (! has || rp > w) { rp = w - n; has = true; } if (! playing && (rp + n > w || rp < w - kRing / 2)) rp = w - n;
    const bool ok = rp >= 0 && rp >= w - kRing + 8192 && rp + n <= w; if (! ok && playing) ++misses;
    for (int i = 0; i < n; ++i) { const auto k = (size_t) ((rp + i) & (kRing - 1)); L[i] = ok ? l.ring[0][k].load (std::memory_order_relaxed) : 0.0f; R[i] = ok ? l.ring[1][k].load (std::memory_order_relaxed) : 0.0f; } rp += n;
}
}
