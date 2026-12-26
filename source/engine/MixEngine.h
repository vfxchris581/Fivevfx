// FIVE CLICK MIX — real-time mix graph.
//
//   tracks (strip > fader/pan) > group buses (strip > fader) > master strip > limiter
//        \_ post-fader sends > reverb / delay > return strip _/
//
// Every strip has the same constant latency, so all paths (including the effect returns,
// which join at the master after exactly two strips) stay sample-aligned: phase-coherent
// summing without a separate compensation pass.
#pragma once
#include "../dsp/Limiter.h"
#include "../dsp/LoudnessMeter.h"
#include "../dsp/Meters.h"
#include "../dsp/SpaceFx.h"
#include "Session.h"
#include <condition_variable>
#include <mutex>
#include <thread>

namespace fcm
{
/** Helper threads that share track processing with the audio thread. The audio thread never
    takes a lock and never waits for a sleeping helper: it posts a semaphore, claims jobs itself
    and only spins for jobs a helper has already started. */
class WorkerPool
{
public:
    explicit WorkerPool (int helpers); ~WorkerPool();
    void run (void (*fn) (void*, int), void* ctx, int jobs) noexcept;
    int helpers() const noexcept { return (int) threads.size(); }
private:
    void loop();
    std::vector<std::thread> threads; std::atomic<bool> quit { false };
    std::atomic<uint64_t> ticket { 0 };          // high 32 bits: generation, low 32: next job
    std::atomic<int> total { 0 }, done { 0 }, sleepers { 0 }; struct Semaphore; std::unique_ptr<Semaphore> wake; std::atomic<void (*) (void*, int)> func { nullptr }; std::atomic<void*> context { nullptr };
};

struct MixTaps { std::vector<std::vector<float>>* busOut = nullptr; }; // interleaved stereo per bus, offline only

class MixGraph
{
public:
    static constexpr int kBlock = 256;
    MixGraph (const Session& s, double sampleRate, bool oversample = true, bool offline = false, bool masterInserts = true);
    void reset(); void snapAll();
    /** Offline: start at pos without the click-free fade-in used when playback starts or jumps. */
    void primeAt (int64_t pos) noexcept { prevEnd = pos; prevPlay = true; for (auto& t : tracks) t->prevFile = true; }
    const int64_t songLength; std::shared_ptr<const Session> keep;
    int latency() const noexcept { return latencyPreLimiter() + limLat; }
    int latencyPreLimiter() const noexcept { return busTapLatency() + stripLat + mstIns; }
    int busTapLatency() const noexcept { return 2 * stripLat + trackIns + busIns; }
    /** Renders n (<= kBlock) samples starting at song position pos. playing=false feeds silence (tails ring out). */
    void process (int64_t pos, bool playing, double* outL, double* outR, int n, WorkerPool* pool, bool limiterOn = true, MixTaps* taps = nullptr) noexcept;
    /** Live DAW tracks for the next process call: channel pointers (pair*2, pair*2+1), read from offset. */
    void setLive (const float* const* ch, int off, bool ext) noexcept { liveIn = ch; liveOff = off; curExt = ext; }
    LoudnessMeter loudness; LevelMeters masterMeters;
    float takeLimiterGr() noexcept { return limiter.takeGr(); }
private:
    struct Node { std::shared_ptr<Channel> c; ChannelStrip dsp; int chans = 2; std::vector<double> l, r, pl, pr; double gl = 0, gr = 0, sr = 0, sd = 0; bool first = true; std::vector<std::shared_ptr<InsertProcessor>> ins; int insLat = 0, pad = 0; DelayLine align[2]; bool wide = false, isKey = false; std::vector<double> tapL, tapR; };
    struct TNode : Node { std::shared_ptr<Track> t; int key = -1; int bus = 0; bool prevFile = false; double live = 0; };
    void trackJob (int i) noexcept; void inserts (Node& n, int len) noexcept; int trackIns = 0, busIns = 0, mstIns = 0;
    void gains (Node& n, bool audible, bool isTrack, double& gl, double& gr) const noexcept;
    void applyOut (Node& nd, int n, double gl, double gr) noexcept;
    double fs; int stripLat = 0, limLat = 0, pass = 0, curN = 0; int64_t curPos = 0; const float* const* liveIn = nullptr; int liveOff = 0; bool curExt = false; bool curPlay = false, anySolo = false, prevPlay = false; int64_t prevEnd = 0;
    std::vector<std::unique_ptr<TNode>> tracks; std::vector<int> order[2]; std::vector<std::unique_ptr<Node>> buses; std::vector<int> busKey, busOrder;
    std::unique_ptr<Node> rev, dly, mst; Reverb reverb; StereoDelay delay; LookaheadLimiter limiter; double limGain = 1;
    const ParamSet *revP, *dlyP, *limP;
};

/** Owns the current graph and hands new ones to the audio callback without locking. */
class MixEngine
{
public:
    explicit MixEngine (std::shared_ptr<Session> s) : session (std::move (s)) {}
    ~MixEngine();
    void prepare (double sampleRate, int helpers);
    /** Message thread: rebuild after tracks/routing/roles changed. */
    void rebuild();
    /** Message thread, periodically: frees graphs the audio thread has finished with. */
    void collect();
    void process (float* L, float* R, int n, const float* const* live = nullptr) noexcept { run (L, R, n, false, 0, live); }
    /** Follows an external clock (a DAW): plays from exactly songPos, ignoring loop and song end. */
    void processAt (float* L, float* R, int n, int64_t songPos, const float* const* live = nullptr) noexcept { run (L, R, n, true, songPos, live); }
    /** Total delay of the graph built last (message thread). */
    int latency() const noexcept { return builtLatency; }
    static int latencyAt (double sampleRate) { Session s; return MixGraph (s, sampleRate).latency(); }

    std::atomic<bool> playing { false }; std::atomic<int64_t> position { 0 }; std::atomic<int64_t> loopStart { -1 }, loopEnd { -1 };
    void seek (int64_t p) noexcept { seekTo.store (p); }
    std::atomic<float> cpu { 0 }, momentary { -200 }, shortTerm { -200 }, integrated { -200 }, truePeakHold { 0 }, limiterGr { 0 }, correlation { 1 }, masterL { 0 }, masterR { 0 }; std::atomic<bool> resetMeters { false };
    std::shared_ptr<Session> session;
private:
    void run (float* L, float* R, int n, bool external, int64_t songPos, const float* const* live) noexcept; int64_t quiet = 0; int builtLatency = 0;
    std::atomic<MixGraph*> pending { nullptr }, retired { nullptr }; MixGraph* current = nullptr; std::unique_ptr<WorkerPool> pool;
    double fs = 48000; std::atomic<int64_t> seekTo { -1 }; int64_t pos = 0;
};

/** Faster-than-real-time rendering with the identical graph. Output is latency compensated. */
struct RenderResult { std::vector<float> l, r; double lufs = -200, truePeakDb = -200, lra = 0; std::vector<std::vector<float>> busStems; bool cancelled = false; };
struct RenderOptions { int64_t start = 0, length = -1; double tailSeconds = 0; bool limiter = true, stems = false, masterInserts = true; int helpers = 0; std::function<bool (double)> progress; }; // progress returns false to cancel
RenderResult renderMix (const Session& s, const RenderOptions& o);
}
