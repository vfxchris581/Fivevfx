#include "MixEngine.h"
#include <chrono>
#if defined(__APPLE__)
 #include <dispatch/dispatch.h>
 #include <pthread.h>
#elif defined(_WIN32)
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
#else
 #include <pthread.h>
 #include <sched.h>
 #include <semaphore.h>
#endif

namespace fcm
{
// ---------------------------------------------------------------- worker pool
static void raisePriority()
{
#if defined(__APPLE__)
    pthread_set_qos_class_self_np (QOS_CLASS_USER_INTERACTIVE, 0);
#elif defined(_WIN32)
    SetThreadPriority (GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
#else
    sched_param p {}; p.sched_priority = 10; pthread_setschedparam (pthread_self(), SCHED_RR, &p); // silently stays normal without the privilege
#endif
}
struct WorkerPool::Semaphore
{
#if defined(__APPLE__)
    dispatch_semaphore_t s = dispatch_semaphore_create (0); ~Semaphore() { dispatch_release (s); }
    void post() noexcept { dispatch_semaphore_signal (s); } void wait() noexcept { dispatch_semaphore_wait (s, DISPATCH_TIME_FOREVER); }
#elif defined(_WIN32)
    HANDLE s = CreateSemaphoreW (nullptr, 0, 1 << 20, nullptr); ~Semaphore() { CloseHandle (s); }
    void post() noexcept { ReleaseSemaphore (s, 1, nullptr); } void wait() noexcept { WaitForSingleObject (s, INFINITE); }
#else
    sem_t s; Semaphore() { sem_init (&s, 0, 0); } ~Semaphore() { sem_destroy (&s); }
    void post() noexcept { sem_post (&s); } void wait() noexcept { while (sem_wait (&s) != 0) {} }
#endif
};
WorkerPool::WorkerPool (int n) : wake (std::make_unique<Semaphore>()) { for (int i = 0; i < n; ++i) threads.emplace_back ([this] { raisePriority(); loop(); }); }
WorkerPool::~WorkerPool() { quit = true; for (size_t i = 0; i < threads.size(); ++i) wake->post(); for (auto& t : threads) t.join(); }

// ticket = generation << 32 | next index. A claim is a CAS on the whole word, so a helper that
// slept through a generation change can never run a job of the wrong batch.
void WorkerPool::run (void (*fn) (void*, int), void* ctx, int jobs) noexcept
{
    if (jobs <= 0) return;
    if (threads.empty()) { for (int i = 0; i < jobs; ++i) fn (ctx, i); return; }
    const uint64_t gen = (ticket.load() >> 32) + 1;
    total.store (0); func.store (fn); context.store (ctx); done.store (0);
    ticket.store (gen << 32); total.store (jobs);
    const int up = std::max (0, std::min (sleepers.load(), jobs - 1)); if (up > 0) sleepers.fetch_sub (up); for (int k = 0; k < up; ++k) wake->post(); // non-blocking; helpers not needed now stay counted
    for (;;)
    {
        uint64_t t = ticket.load(); const int i = (int) (t & 0xffffffffu);
        if (i >= jobs) break;
        if (ticket.compare_exchange_weak (t, t + 1)) { fn (ctx, i); done.fetch_add (1); }
    }
    while (done.load (std::memory_order_acquire) < jobs) { /* only jobs already in progress on a running helper */ }
    total.store (0);
}
void WorkerPool::loop()
{
    ScopedNoDenormals nd; int idle = 0;
    while (! quit.load (std::memory_order_relaxed))
    {
        uint64_t t = ticket.load(); const int i = (int) (t & 0xffffffffu), n = total.load(); auto* f = func.load(); auto* c = context.load();
        if (i < n && f != nullptr && ticket.load() == t)
        {
            if (ticket.compare_exchange_weak (t, t + 1)) { f (c, i); done.fetch_add (1, std::memory_order_release); }
            idle = 0;
        }
        else if (++idle < 400) std::this_thread::yield();          // the second pass follows within microseconds
        else
        {
            sleepers.fetch_add (1); const uint64_t t2 = ticket.load(); // re-check after announcing: a batch posted in between is not missed
            if ((int) (t2 & 0xffffffffu) < total.load() || quit.load()) { idle = 0; continue; }   // may leave one spare wake-up behind, which is harmless
            wake->wait(); idle = 0;
        }
    }
}

// ---------------------------------------------------------------- graph
MixGraph::MixGraph (const Session& s, double sampleRate, bool os, bool offline, bool masterInserts) : songLength (s.length()), fs (sampleRate), revP (&s.reverb), dlyP (&s.delay), limP (&s.limiter)
{
    auto init = [&] (Node& n, std::shared_ptr<Channel> c, int ch) { n.c = std::move (c); n.chans = ch; n.dsp.prepare (fs, ch, os); for (auto* v : { &n.l, &n.r }) v->assign (kBlock, 0.0); stripLat = n.dsp.latency();
        if (n.c != s.master || masterInserts) for (auto& i : n.c->inserts) if (auto q = offline && i.proc ? i.proc->offlineTwin() : i.proc) { if (std::abs (q->rate() - fs) > 0.5) q->prepare (fs, kBlock); if (offline) q->reset(); n.ins.push_back (q); n.insLat += q->latency(); }
        n.wide = ch == 1 && ! n.ins.empty(); };
    for (auto& t : s.tracks)
    {
        auto n = std::make_unique<TNode>(); n->t = t; init (*n, t, t->audio ? t->audio->channels : 1); n->bus = (int) t->bus; n->pl.assign (kBlock, 0.0); n->pr.assign (kBlock, 0.0); tracks.push_back (std::move (n));
    }
    auto isSource = [&] (int id) { for (auto& t : s.tracks) if (t->duckKey == id && t->id != id) return true; return false; };
    for (size_t i = 0; i < tracks.size(); ++i)
    {
        auto& t = *tracks[i]; const bool src = isSource (t.t->id);
        if (! src && t.t->duckKey) for (size_t k = 0; k < tracks.size(); ++k) if (tracks[k]->t->id == t.t->duckKey && k != i) t.key = (int) k; // key sources cannot be keyed themselves: no cycles
        order[t.key >= 0 ? 1 : 0].push_back ((int) i);
    }
    for (auto& b : s.buses) { auto n = std::make_unique<Node>(); init (*n, b, 2); n->pl.assign (kBlock, 0.0); n->pr.assign (kBlock, 0.0); buses.push_back (std::move (n)); busKey.push_back (b->duckKeyBus); }
    for (int p = 0; p < 2; ++p) for (int i = 0; i < (int) buses.size(); ++i)
    {
        bool src = false; for (size_t k = 0; k < busKey.size(); ++k) src |= busKey[k] == i && (int) k != i;
        if (src) busKey[(size_t) i] = -1;
        if ((busKey[(size_t) i] >= 0) == (p == 1)) busOrder.push_back (i);
    }
    rev = std::make_unique<Node>(); init (*rev, s.reverbReturn, 2); dly = std::make_unique<Node>(); init (*dly, s.delayReturn, 2); mst = std::make_unique<Node>(); init (*mst, s.master, 2);
    // third-party inserts may add delay: every stage waits for its slowest member, so all paths stay sample-aligned
    for (auto& t : tracks) { trackIns = std::max (trackIns, t->insLat); if (t->key >= 0) tracks[(size_t) t->key]->isKey = true; } for (auto& b : buses) busIns = std::max (busIns, b->insLat); for (int k : busKey) if (k >= 0 && k < (int) buses.size()) buses[(size_t) k]->isKey = true;
    for (auto* n : { rev.get(), dly.get() }) busIns = std::max (busIns, n->insLat);
    mstIns = mst->insLat; auto pad = [] (Node& n, int stage) { n.pad = stage - n.insLat; for (auto& a : n.align) { a.prepare (n.pad + 1); a.setDelay (n.pad); } if (n.isKey) { n.tapL.assign (kBlock, 0.0); n.tapR.assign (kBlock, 0.0); } }; for (auto& t : tracks) pad (*t, trackIns); for (auto& b : buses) pad (*b, busIns); pad (*rev, busIns); pad (*dly, busIns); pad (*mst, mstIns);
    reverb.prepare (fs); delay.prepare (fs); limiter.setCeilingDb (limP->get (lp::ceiling)); limiter.prepare (fs, 3.0); limLat = limiter.getLatency();
    loudness.prepare (fs); masterMeters.prepare (fs); reset();
}
void MixGraph::reset() { for (auto& t : tracks) t->dsp.reset(); for (auto& b : buses) b->dsp.reset(); for (auto* n : { rev.get(), dly.get(), mst.get() }) n->dsp.reset(); reverb.reset(); delay.reset(); limiter.reset(); snapAll(); }
void MixGraph::snapAll()
{
    for (auto& t : tracks) { t->dsp.snap (t->c->strip); t->first = true; } for (auto& b : buses) { b->dsp.snap (b->c->strip); b->first = true; }
    for (auto* n : { rev.get(), dly.get(), mst.get() }) { n->dsp.snap (n->c->strip); n->first = true; }
    limGain = dbToGain (limP->on (lp::on) ? limP->get (lp::gain) : 0);
}

void MixGraph::gains (Node& nd, bool audible, bool isTrack, double& gl, double& gr) const noexcept
{
    const auto& m = nd.c->mix; const double f = m.get (mp::fader), g = audible && f > -89.9 ? dbToGain (f) : 0.0, p = clampv (m.get (mp::pan) * 0.01, -1.0, 1.0);
    if (isTrack && nd.chans == 1) { const double a = (p + 1) * kPi * 0.25; gl = g * std::cos (a); gr = g * std::sin (a); }   // constant power, -3 dB centre
    else { gl = g * (p > 0 ? std::cos (p * kPi * 0.5) : 1.0); gr = g * (p < 0 ? std::cos (p * kPi * 0.5) : 1.0); }            // stereo balance, 0 dB centre
}
/** l/r -> pl/pr with ramped gains and post-fader meters. */
void MixGraph::applyOut (Node& nd, int n, double gl, double gr) noexcept
{
    if (nd.first) { nd.first = false; nd.gl = gl; nd.gr = gr; }
    const double a = nd.gl, b = nd.gr, da = (gl - a) / n, db_ = (gr - b) / n; const double* R = nd.chans == 1 && ! nd.wide ? nd.l.data() : nd.r.data(); double kl = 0, kr = 0, el = 0, er = 0;
    for (int i = 0; i < n; ++i)
    {
        const double x = nd.l[(size_t) i] * (a + da * (i + 1)), y = R[i] * (b + db_ * (i + 1)); nd.pl[(size_t) i] = x; nd.pr[(size_t) i] = y;
        kl = std::max (kl, std::abs (x)); kr = std::max (kr, std::abs (y)); el += x * x; er += y * y;
    }
    nd.gl = gl; nd.gr = gr; atomicMax (nd.c->postPeakL, (float) kl); atomicMax (nd.c->postPeakR, (float) kr);
    const float c = (float) std::exp (-n / (0.3 * fs)); auto sm = [c, n] (std::atomic<float>& m, double e) { m.store ((float) (e / n) + c * (m.load (std::memory_order_relaxed) - (float) (e / n)), std::memory_order_relaxed); };
    sm (nd.c->postMsL, el); sm (nd.c->postMsR, er);
}

/** Third-party inserts, then the delay that keeps this node level with its neighbours. Ducker keys are tapped before both. */
void MixGraph::inserts (Node& nd, int n) noexcept
{
    double* l = nd.l.data(); double* r = nd.r.data(); if (nd.isKey) { std::copy (l, l + n, nd.tapL.begin()); std::copy (r, r + n, nd.tapR.begin()); } if (nd.ins.empty() && nd.pad == 0) return;
    if (nd.wide) std::copy (l, l + n, r);
    for (auto& p : nd.ins) p->process (l, r, n, curPos, curPlay || curExt); if (nd.pad > 0) for (int i = 0; i < n; ++i) { l[i] = nd.align[0].process (l[i]); r[i] = nd.align[1].process (r[i]); }
}
void MixGraph::trackJob (int j) noexcept
{
    auto& t = *tracks[(size_t) order[pass][(size_t) j]]; const int n = curN; const auto* a = t.t->audio.get(); const int64_t p = curPos - t.t->offset;
    // a connected DAW track is heard live; its captured copy only plays for the plug-in's own preview and for exports
    const bool isLive = t.t->input > 0, filePlay = curPlay && ! (isLive && curExt), fileBefore = isLive ? t.prevFile : prevPlay; t.prevFile = filePlay;
    const bool jump = fileBefore != filePlay || (filePlay && prevEnd != curPos); const int64_t po = prevEnd - t.t->offset;
    for (int c = 0; c < t.chans; ++c)
    {
        double* d = c ? t.r.data() : t.l.data(); const float* s = a ? a->ch[c] : nullptr;
        auto at = [&] (int64_t q) { return q >= 0 && q < a->length ? (double) s[q] : 0.0; };
        if (! s || (! filePlay && ! jump) || (! jump && (p + n <= 0 || p >= a->length))) std::fill (d, d + n, 0.0);
        else if (! jump) for (int i = 0; i < n; ++i) d[i] = at (p + i);
        else for (int i = 0; i < n; ++i) { const double x = 0.5 - 0.5 * std::cos (kPi * (i + 0.5) / n); d[i] = (filePlay ? x * at (p + i) : 0.0) + (fileBefore ? (1 - x) * at (po + i) : 0.0); } // start, stop, seek and loop crossfade
    }
    if (isLive)
    {
        const double to = liveIn && ! filePlay ? 1.0 : 0.0, from = t.live; t.live = to;
        if (liveIn && (to > 0 || from > 0)) for (int c = 0; c < t.chans; ++c) if (const float* s = liveIn[t.t->input * 2 + c]) { double* d = c ? t.r.data() : t.l.data(); for (int i = 0; i < n; ++i) { const double x = s[liveOff + i]; if (std::isfinite (x)) d[i] += x * (from + (to - from) * (i + 1) / n); } }
    }
    const double *kl = nullptr, *kr = nullptr; if (t.key >= 0) { auto& k = *tracks[(size_t) t.key]; kl = k.tapL.data(); kr = k.chans == 2 ? k.tapR.data() : nullptr; }
    t.dsp.process (t.l.data(), t.r.data(), n, kl, kr, t.c->strip, &t.c->meters); inserts (t, n);
    double gl, gr; const auto& m = t.c->mix; gains (t, ! m.on (mp::mute) && (! anySolo || m.on (mp::solo)), true, gl, gr); applyOut (t, n, gl, gr);
}

void MixGraph::process (int64_t pos, bool playing, double* outL, double* outR, int n, WorkerPool* pool, bool limOn, MixTaps* taps) noexcept
{
    curN = n; curPos = pos; curPlay = playing; anySolo = false; bool busSolo = false;
    for (auto& t : tracks) anySolo |= t->c->mix.on (mp::solo);
    for (auto& b : buses) busSolo |= b->c->mix.on (mp::solo);
    for (pass = 0; pass < 2; ++pass)
    {
        auto fn = [] (void* c, int i) { static_cast<MixGraph*> (c)->trackJob (i); };
        if (pool) pool->run (fn, this, (int) order[pass].size()); else for (int i = 0; i < (int) order[pass].size(); ++i) trackJob (i);
    }
    prevPlay = playing; prevEnd = pos + n;
    auto clear = [n] (Node& b) { std::fill (b.l.begin(), b.l.begin() + n, 0.0); std::fill (b.r.begin(), b.r.begin() + n, 0.0); };
    for (auto& b : buses) clear (*b);
    clear (*rev); clear (*dly); clear (*mst);
    for (auto& tp : tracks)
    {
        auto& t = *tp; auto& b = *buses[(size_t) t.bus]; const auto& m = t.c->mix;
        const double a = m.get (mp::sendRev) > -59.9f ? dbToGain (m.get (mp::sendRev)) : 0, d = m.get (mp::sendDly) > -59.9f ? dbToGain (m.get (mp::sendDly)) : 0;
        const double sa = t.sr, sd = t.sd, ia = (a - sa) / n, id = (d - sd) / n; t.sr = a; t.sd = d; const bool ra = sa > 0 || a > 0, rd = sd > 0 || d > 0;
        for (int i = 0; i < n; ++i) { b.l[(size_t) i] += t.pl[(size_t) i]; b.r[(size_t) i] += t.pr[(size_t) i]; }
        if (ra) for (int i = 0; i < n; ++i) { const double g = sa + ia * (i + 1); rev->l[(size_t) i] += g * t.pl[(size_t) i]; rev->r[(size_t) i] += g * t.pr[(size_t) i]; }
        if (rd) for (int i = 0; i < n; ++i) { const double g = sd + id * (i + 1); dly->l[(size_t) i] += g * t.pl[(size_t) i]; dly->r[(size_t) i] += g * t.pr[(size_t) i]; }
    }
    for (int bi : busOrder)
    {
        auto& b = *buses[(size_t) bi]; const double *kl = nullptr, *kr = nullptr; const int k = busKey[(size_t) bi];
        if (k >= 0 && k < (int) buses.size()) { kl = buses[(size_t) k]->tapL.data(); kr = buses[(size_t) k]->tapR.data(); }
        b.dsp.process (b.l.data(), b.r.data(), n, kl, kr, b.c->strip, &b.c->meters); inserts (b, n);
        double gl, gr; gains (b, ! b.c->mix.on (mp::mute) && (! busSolo || b.c->mix.on (mp::solo)), false, gl, gr); applyOut (b, n, gl, gr);
        for (int i = 0; i < n; ++i) { mst->l[(size_t) i] += b.pl[(size_t) i]; mst->r[(size_t) i] += b.pr[(size_t) i]; }
        if (taps && taps->busOut) { auto& v = (*taps->busOut)[(size_t) bi]; for (int i = 0; i < n; ++i) { v.push_back ((float) b.pl[(size_t) i]); v.push_back ((float) b.pr[(size_t) i]); } }
    }
    reverb.process (rev->l.data(), rev->r.data(), n, *revP); delay.process (dly->l.data(), dly->r.data(), n, *dlyP);
    int fxIdx = (int) buses.size();
    for (auto* f : { rev.get(), dly.get() })
    {
        f->dsp.process (f->l.data(), f->r.data(), n, nullptr, nullptr, f->c->strip, &f->c->meters); inserts (*f, n);
        double gl, gr; gains (*f, ! f->c->mix.on (mp::mute) && ! busSolo, false, gl, gr);
        const double a = f->first ? gl : f->gl, b = f->first ? gr : f->gr; f->first = false; f->gl = gl; f->gr = gr; double kl = 0, kr = 0;
        auto* v = taps && taps->busOut ? &(*taps->busOut)[(size_t) fxIdx] : nullptr; ++fxIdx;
        for (int i = 0; i < n; ++i)
        {
            const double x = f->l[(size_t) i] * (a + (gl - a) * (i + 1) / n), y = f->r[(size_t) i] * (b + (gr - b) * (i + 1) / n); mst->l[(size_t) i] += x; mst->r[(size_t) i] += y; kl = std::max (kl, std::abs (x)); kr = std::max (kr, std::abs (y));
            if (v) { v->push_back ((float) x); v->push_back ((float) y); }
        }
        atomicMax (f->c->postPeakL, (float) kl); atomicMax (f->c->postPeakR, (float) kr);
    }
    mst->dsp.process (mst->l.data(), mst->r.data(), n, nullptr, nullptr, mst->c->strip, &mst->c->meters); inserts (*mst, n);
    double gl, gr; gains (*mst, ! mst->c->mix.on (mp::mute), false, gl, gr); if (mst->first) { mst->first = false; mst->gl = gl; mst->gr = gr; }
    const bool lon = limOn && limP->on (lp::on); const double tg = dbToGain (lon ? limP->get (lp::gain) : 0), g0 = limGain; limGain = tg;
    for (int i = 0; i < n; ++i) { const double t = (i + 1.0) / n, g = g0 + (tg - g0) * t; outL[i] = mst->l[(size_t) i] * (mst->gl + (gl - mst->gl) * t) * g; outR[i] = mst->r[(size_t) i] * (mst->gr + (gr - mst->gr) * t) * g; }
    mst->gl = gl; mst->gr = gr;
    LimiterConfig cfg; cfg.releaseSlowMs = limP->get (lp::release) * 2; cfg.releaseFastMs = limP->get (lp::release) * 0.25; cfg.attackMs = 3.0; limiter.setConfig (cfg);
    limiter.setTruePeak (limP->on (lp::truePeak)); limiter.setCeilingDb (lon ? limP->get (lp::ceiling) : 60.0); limiter.process (outL, outR, n);
    masterMeters.process (outL, outR, n); loudness.process (outL, outR, n);
}

// ---------------------------------------------------------------- engine
MixEngine::~MixEngine() { delete current; delete pending.load(); delete retired.load(); }
void MixEngine::prepare (double sampleRate, int helpers) { fs = sampleRate; pool = std::make_unique<WorkerPool> (helpers); delete current; current = nullptr; rebuild(); }
void MixEngine::rebuild() { auto* g = new MixGraph (*session, fs); g->keep = session; builtLatency = g->latency(); delete pending.exchange (g); }
void MixEngine::collect() { delete retired.exchange (nullptr); }

void MixEngine::run (float* L, float* R, int n, bool external, int64_t songPos, const float* const* live) noexcept
{
    ScopedNoDenormals nd; const auto t0 = std::chrono::steady_clock::now();
    if (retired.load() == nullptr) if (auto* g = pending.exchange (nullptr)) { retired.store (current); current = g; } // old graph is freed by collect()
    if (! current) { std::fill (L, L + n, 0.0f); std::fill (R, R + n, 0.0f); return; }
    if (resetMeters.exchange (false)) { current->loudness.requestReset(); current->masterMeters.requestHoldReset(); }
    const int64_t sk = seekTo.exchange (-1); if (sk >= 0) pos = sk; if (external) pos = songPos;
    // stopped and fully decayed (longer than the longest echo): nothing can sound, so use no CPU
    if (live) for (int c = 2; c < 64 && quiet > 0; ++c) if (const float* s = live[c]) for (int i = 0; i < n; ++i) if (std::abs (s[i]) > 1.0e-6f) { quiet = 0; break; }
    if (external || playing.load()) quiet = 0; else if (quiet > (int64_t) (4 * fs)) { std::fill (L, L + n, 0.0f); std::fill (R, R + n, 0.0f); position.store (pos); cpu.store (cpu.load() * 0.9f); return; }
    double l[MixGraph::kBlock], r[MixGraph::kBlock];
    for (int o = 0; o < n; )
    {
        const bool play = external || playing.load(); int k = std::min (MixGraph::kBlock, n - o); const int64_t le = loopEnd.load(), ls = loopStart.load();
        if (play && ! external && ls >= 0 && le > ls && pos < le) k = (int) std::min<int64_t> (k, le - pos);
        current->setLive (live, o, external); current->process (pos, play, l, r, k, pool.get()); current->setLive (nullptr, 0, false);
        for (int i = 0; i < k; ++i) { L[o + i] = (float) l[i]; R[o + i] = (float) r[i]; }
        for (int i = 0; i < k; ++i) quiet = play || std::abs (l[i]) > 1.0e-6 || std::abs (r[i]) > 1.0e-6 ? 0 : quiet + 1;
        if (play) pos += k;
        if (play && ! external) { if (ls >= 0 && le > ls && pos >= le) pos = ls; if (current->songLength > 0 && pos >= current->songLength + (int64_t) fs * 2) { playing = false; pos = 0; } }
        o += k;
    }
    position.store (pos); auto& lm = current->loudness; momentary = lm.getMomentary(); shortTerm = lm.getShortTerm(); integrated = lm.getIntegrated(); correlation = current->masterMeters.getCorrelation();
    truePeakHold = std::max (current->masterMeters.getHoldTruePeak (0), current->masterMeters.getHoldTruePeak (1)); atomicMax (limiterGr, current->takeLimiterGr()); atomicMax (masterL, current->masterMeters.takePeak (0)); atomicMax (masterR, current->masterMeters.takePeak (1));
    const double el = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count(); cpu.store ((float) (cpu.load() * 0.95 + 0.05 * el * fs / n));
}

// ---------------------------------------------------------------- offline
RenderResult renderMix (const Session& s, const RenderOptions& o)
{
    ScopedNoDenormals nd; RenderResult res; const double fs = s.sampleRate; MixGraph g (s, fs, true, true, o.masterInserts); g.primeAt (o.start); std::unique_ptr<WorkerPool> pool; if (o.helpers > 0) pool = std::make_unique<WorkerPool> (o.helpers);
    const int64_t len = (o.length < 0 ? s.length() - o.start : o.length) + (int64_t) (o.tailSeconds * fs), lat = g.latency(), total = len + lat;
    res.l.reserve ((size_t) len); res.r.reserve ((size_t) len); MixTaps taps; const size_t nst = s.buses.size() + 2; if (o.stems) { res.busStems.resize (nst); for (auto& v : res.busStems) v.reserve ((size_t) total * 2); taps.busOut = &res.busStems; }
    LoudnessMeter lm; lm.prepare (fs); TruePeakDetector tp[2]; tp[0].prepare (fs); tp[1].prepare (fs); double pk = 0, l[MixGraph::kBlock], r[MixGraph::kBlock];
    for (int64_t p = 0; p < total; p += MixGraph::kBlock)
    {
        const int n = (int) std::min<int64_t> (MixGraph::kBlock, total - p); g.process (o.start + p, true, l, r, n, pool.get(), o.limiter, o.stems ? &taps : nullptr);
        const int skip = (int) clampv<int64_t> (lat - p, 0, n); lm.process (l + skip, r + skip, n - skip);
        for (int i = skip; i < n; ++i) { res.l.push_back ((float) l[i]); res.r.push_back ((float) r[i]); }
        for (int i = 0; i < n; ++i) pk = std::max ({ pk, tp[0].process (l[i]), tp[1].process (r[i]) });
        if (o.progress && (p & 0x7fff) == 0 && ! o.progress ((double) p / (double) total)) { res.cancelled = true; return res; }
    }
    for (int i = 0; i < 64; ++i) pk = std::max ({ pk, tp[0].process (0), tp[1].process (0) });
    if (o.stems) for (auto& v : res.busStems) { const size_t d = (size_t) g.busTapLatency() * 2; v.erase (v.begin(), v.begin() + (std::ptrdiff_t) std::min (d, v.size())); v.resize ((size_t) len * 2, 0.0f); }
    res.lufs = lm.getIntegrated(); res.truePeakDb = gainToDb (pk); res.lra = lm.getLoudnessRange(); return res;
}
}
