// FIVE CLICK MIX — how FIVE CLICK MIX Send plug-ins hand their tracks to the full plug-in, in any DAW.
//
// All instances live in the same DAW process, but in different binaries. The first one allocates the hub and leaves its
// address in a process-wide environment variable. The block is never freed: another binary may still be using it.
// Each lane is a ring written by one Send's audio thread and read by the full plug-in's audio thread; nothing locks.
//
// Timing. A track's sound reaches the full plug-in some time after its Send saw it, because the DAW delays tracks to line
// them up, and every DAW reports song positions its own way. So the delay is measured, not assumed: during a pass the Send
// puts a short coded burst on its (otherwise silent) output, and the full plug-in finds it again in its input.
#pragma once
#include <juce_core/juce_core.h>
#include <atomic>

namespace fcm::plug::hub
{
constexpr int kLanes = 31, kRing = 1 << 17, kBurst = 1023; constexpr float kBurstLevel = 0.05f;
struct Lane
{
    std::atomic<uint64_t> owner; std::atomic<int> active; char id[48], name[96]; // id, name: message thread
    std::atomic<int64_t> written;                                                // samples written since the lane was taken
    std::atomic<uint32_t> segSeq; std::atomic<int64_t> segCount, segPos; std::atomic<int> segPlaying; // sample segCount of the ring is song position segPos
    std::atomic<uint32_t> burstDone; std::atomic<int64_t> burstPos;
    std::atomic<float> ring[2][kRing];
};
struct Hub { std::atomic<uint64_t> mix; std::atomic<int> mixActive, connected, burstLane; std::atomic<uint32_t> burstSerial, beat; /* counts the full plug-in's blocks */ Lane lanes[kLanes]; };
/** Message thread. The one hub of this process. */
Hub& get();
/** Coded burst: +1/-1, sounds like a click of noise, unmistakable to a correlator. */
const std::vector<float>& burst();
uint64_t newOwner();

/** Send side. */
class Writer
{
public:
    ~Writer() { release(); }
    bool claim(); void release(); Lane* lane() const { return at.load(); } int index() const { return at.load() ? (int) (at.load() - get().lanes) : -1; }
    /** Audio thread: stores the block; replaces it by near-silence (and a burst when asked) if the full plug-in is taking over. */
    void process (float* L, float* R, int n, int64_t pos, bool playing, bool handOver, double fs) noexcept;
    bool handedOver() const { return taken.load(); }
private:
    std::atomic<Lane*> at { nullptr }; Hub* hub = nullptr; uint64_t me = 0; uint32_t serial = 0, rnd = 1, beat = 0; int64_t idle = 0; int burstAt = -1; double pass = 1; std::atomic<bool> taken { false };
};
/** Full plug-in side, one per lane. */
class Reader
{
public:
    void reset() { has = false; } std::atomic<int64_t> delay { 0 }; std::atomic<int> misses { 0 };
    void read (const Lane& l, float* L, float* R, int n, int64_t pos, bool playing) noexcept;
private:
    bool has = false; int64_t rp = 0;
};
}
