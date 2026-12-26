#include "TestKit.h"
#include <chrono>
#include "engine/MixEngine.h"
#include <cstdlib>
#include <new>
// counts heap use while "guarded" is set: the audio callback must never allocate or free
static thread_local bool guarded = false; static std::atomic<int> heapCalls { 0 };
void* operator new (std::size_t n) { if (guarded) ++heapCalls; if (void* p = std::malloc (n ? n : 1)) return p; throw std::bad_alloc(); }
void operator delete (void* p) noexcept { if (guarded) ++heapCalls; std::free (p); }
void operator delete (void* p, std::size_t) noexcept { if (guarded) ++heapCalls; std::free (p); }
using namespace fcm; using namespace tk;

static std::shared_ptr<AudioData> audio (const V& v, double fs = 48000) { std::vector<float> f (v.begin(), v.end()); return AudioData::fromBuffers (f, {}, fs); }
static V noise (int n, double a, uint64_t seed) { Rng r; r.s ^= seed * 7919; V v ((size_t) n); for (auto& x : v) x = a * r(); return v; }
static double maxDiff (const std::vector<float>& a, const std::vector<float>& b) { double e = std::abs ((double) a.size() - (double) b.size()); for (size_t i = 0; i < std::min (a.size(), b.size()); ++i) e = std::max (e, (double) std::abs (a[i] - b[i])); return e; }

TEST (routing_null)
{
    // a track through track, bus and master strips must come out sample-aligned at the pan-law gain
    Session s; s.limiter.set (lp::on, 0); const auto x = noise (48000, 0.2, 1); auto t = s.addTrack ("n", audio (x)); t->bus = BusKind::guitars; const auto r = renderMix (s, {});
    double e = 0; for (size_t i = 0; i < x.size(); ++i) e = std::max (e, std::abs (r.l[i] - x[i] * std::sqrt (0.5))); below ("export equals source at pan-law gain, latency compensated", db (e / 0.2), -130, "dB"); check (r.l.size() == x.size(), "export length equals song length", (double) r.l.size());
    t->mix.set (mp::pan, -100); const auto q = renderMix (s, {}); double a = 0, b = 0; for (size_t i = 0; i < x.size(); ++i) { a = std::max (a, std::abs (q.l[i] - x[i])); b = std::max (b, (double) std::abs (q.r[i])); } below ("hard left: left is unity", a, 1e-6); below ("hard left: right is silent", db (b), -140, "dB");
}

TEST (phase_coherent_paths)
{
    // the same signal on two tracks, one with saturation+multiband path active on another bus, polarity flipped: the clean pair must cancel
    Session s; s.limiter.set (lp::on, 0); const auto x = noise (48000, 0.2, 2); auto a = s.addTrack ("a", audio (x)), b = s.addTrack ("b", audio (x)); a->bus = BusKind::drums; b->bus = BusKind::vocals; b->strip.set (sp::phase, 1); b->strip.set (sp::clipOn, 1); b->strip.set (sp::clipCeil, 0); b->strip.set (sp::clipSoft, 0);
    const auto r = renderMix (s, {}); double e = 0; for (size_t i = 2000; i < r.l.size() - 2000; ++i) e = std::max (e, (double) std::abs (r.l[i])); below ("different buses + oversampled path cancel when inverted (band-limited noise edge excluded)", db (rms (V (r.l.begin(), r.l.end()), 2000, 46000) / 0.115), -12, "dB");
    Session q; q.limiter.set (lp::on, 0); const auto y = sine (48000, 3000, 0.2, 48000); auto c = q.addTrack ("a", audio (y)), d = q.addTrack ("b", audio (y)); c->bus = BusKind::drums; d->bus = BusKind::vocals; d->strip.set (sp::phase, 1); d->strip.set (sp::clipOn, 1); d->strip.set (sp::clipCeil, 0); d->strip.set (sp::clipSoft, 0);
    const auto u = renderMix (q, {}); below ("3 kHz cancels across paths (sample + phase aligned)", db (rms (V (u.l.begin(), u.l.end()), 4000, 44000) / 0.1), -100, "dB"); (void) e;
}

TEST (solo_mute_key)
{
    Session s; s.limiter.set (lp::on, 0); V kv = sine (48000, 60, 0.5, 96000); { const auto hv = sine (48000, 1700, 0.2, 96000); for (size_t i = 0; i < kv.size(); ++i) kv[i] += hv[i]; }
    auto k = s.addTrack ("kick", audio (kv)), b = s.addTrack ("bass", audio (sine (48000, 62, 0.3, 96000))); k->bus = BusKind::drums; b->bus = BusKind::bass; b->duckKey = k->id;
    b->strip.set (sp::duckOn, 1); b->strip.set (sp::duckFreq, 60); b->strip.set (sp::duckRange, -10); b->strip.set (sp::duckThr, -40); b->mix.set (mp::solo, 1); auto r = renderMix (s, {}); const double on = tone (V (r.l.begin(), r.l.end()), 48000, 62, 24000, 96000), kk = tone (V (r.l.begin(), r.l.end()), 48000, 1700, 24000, 96000);
    b->duckKey = 0; auto q = renderMix (s, {}); const double off = tone (V (q.l.begin(), q.l.end()), 48000, 62, 24000, 96000); below ("kick keys the bass ducker even while the kick is not audible", db (on / off), -7, "dB"); below ("solo removes the other track", db (kk), -80, "dB");
    b->mix.set (mp::solo, 0); b->mix.set (mp::mute, 1); k->mix.set (mp::mute, 1); auto z = renderMix (s, {}); below ("all muted is silent", db (rms (V (z.l.begin(), z.l.end()), 0, 90000)), -200, "dB");
}

TEST (threads_and_realtime_match)
{
    auto s = std::make_shared<Session>(); for (int i = 0; i < 24; ++i) { auto t = s->addTrack ("t", audio (noise (96000, 0.05, (uint64_t) i + 3))); t->bus = (BusKind) (i % 6); t->strip.set (sp::compOn, 1); t->strip.set (sp::satOn, (float) (i % 2)); t->mix.set (mp::pan, (float) (i * 8 - 90)); t->mix.set (mp::sendRev, -12); t->duckKey = i > 4 && i % 5 == 0 ? s->tracks[0]->id : 0; if (t->duckKey) t->strip.set (sp::duckOn, 1); }
    RenderOptions o; const auto a = renderMix (*s, o); o.helpers = 3; const auto b = renderMix (*s, o); check (maxDiff (a.l, b.l) == 0 && maxDiff (a.r, b.r) == 0, "1 vs 4 threads render bit-identically", maxDiff (a.l, b.l));
    MixEngine e (s); e.prepare (48000, 1); MixGraph g (*s, 48000); const int lat = g.latency(); e.playing = true; std::vector<float> L (96000), R (96000); const int bs[] = { 64, 441, 512, 1024, 33 }; for (int p = 0, k = 0; p < 96000; ++k) { const int n = std::min (bs[k % 5], 96000 - p); e.process (L.data() + p, R.data() + p, n); p += n; }
    double d = 0; for (int i = 20000; i < 90000 - lat; ++i) d = std::max (d, (double) std::abs (L[(size_t) (i + lat)] - a.l[(size_t) i])); below ("real-time playback (odd buffer sizes) vs export", db (d), -60, "dB"); e.collect();
}

TEST (transport_clicks)
{
    auto s = std::make_shared<Session>(); s->addTrack ("t", audio (sine (48000, 220, 0.4, 480000))); MixEngine e (s); e.prepare (48000, 0); std::vector<float> L (256), R (256); V out;
    for (int b = 0; b < 1200; ++b) { if (b == 40) e.playing = true; if (b == 300) e.seek (99999); if (b == 500) e.playing = false; if (b == 600) e.playing = true; if (b == 700) { e.loopStart = 120000; e.loopEnd = 150001; e.seek (120000); } if (b == 1000) { e.rebuild(); e.collect(); } e.process (L.data(), R.data(), 256); e.collect(); out.insert (out.end(), L.begin(), L.end()); }
    Biquad h[4]; double pk = 0; for (int k = 0; k < 4; ++k) h[k].setCoefs (BiquadCoefs::highPass (48000, 9000, 0.7)); for (size_t i = 0; i < 1000u * 256; ++i) { double v = out[i]; for (auto& q : h) v = q.process (v); pk = std::max (pk, std::abs (v)); } below ("play, stop, seek and loop: HF splash", db (pk), -60, "dBFS");
}

TEST (undo_history)
{
    Session s; for (int i = 0; i < 5; ++i) s.addTrack ("t", audio (noise (100, 0.1, 5))); UndoHistory u; const auto a = MixSnapshot::take (s, ""); u.push (s, "edit"); Rng r; for (auto& t : s.tracks) { for (int i = 0; i < t->strip.size(); ++i) t->strip.set (i, t->strip.layout()[(size_t) i].fromNorm ((float) (0.5 + 0.5 * r()))); t->role = Role::kick; t->bus = BusKind::drums; t->mix.set (mp::fader, -7); }
    s.master->strip.set (sp::compOn, 1); s.reverb.set (rp::decay, 5); const auto b = MixSnapshot::take (s, ""); check (! (a == b), "edit changed the mix"); u.undo (s); check (MixSnapshot::take (s, "") == a, "undo restores every parameter exactly"); u.redo (s); check (MixSnapshot::take (s, "") == b, "redo restores the edit exactly");
}

TEST (stems)
{
    Session s; s.limiter.set (lp::on, 0); for (int i = 0; i < 6; ++i) { auto t = s.addTrack ("t", audio (noise (48000, 0.1, (uint64_t) i + 11))); t->bus = (BusKind) i; t->mix.set (mp::sendRev, -10); } RenderOptions o; o.stems = true; const auto r = renderMix (s, o); double e = 0; for (size_t i = 0; i < r.l.size(); ++i) { double x = 0; for (auto& v : r.busStems) x += v[i * 2]; e = std::max (e, std::abs (x - r.l[i])); } below ("bus + effect stems sum to the mix (clean master)", db (e), -110, "dB");
}

TEST (hundred_tracks_cpu)
{
    auto s = std::make_shared<Session>(); for (int i = 0; i < 100; ++i) { auto t = s->addTrack ("t", audio (noise (48000 * 3, 0.03, (uint64_t) i + 3))); t->bus = (BusKind) (i % 6); auto& p = t->strip; p.set (sp::hpOn, 1); p.set (sp::compOn, 1); for (int b = 0; b < 4; ++b) p.set (sp::eq (b, sp::eGain), 2); p.set (sp::satOn, (float) (i % 3 == 0)); t->mix.set (mp::sendRev, -20); }
    for (auto& b : s->buses) { b->strip.set (sp::compOn, 1); b->strip.set (sp::satOn, 1); }
    for (int h : { 0, 1 }) { MixEngine e (s); e.prepare (48000, h); e.playing = true; std::vector<float> L (512), R (512); double worst = 0, tot = 0; const int N = 280; for (int b = 0; b < N; ++b) { const auto t = std::chrono::steady_clock::now(); e.process (L.data(), R.data(), 512); const double d = std::chrono::duration<double> (std::chrono::steady_clock::now() - t).count() / (512 / 48000.0) * 100; tot += d; if (b > 5) worst = std::max (worst, d); } std::printf ("  100 tracks, 512 buffer, %d helper thread(s): average %.0f %%, worst block %.0f %% of real time\n", h, tot / N, worst); check (tot / N < 200, "100-track session measured", tot / N, "%"); }
}
TEST (helpers_wake_up)
{
    // one-job batches must not strand sleeping helpers: later big batches still get help
    WorkerPool p (3); struct C { std::atomic<int> n { 0 }, other { 0 }; std::thread::id me; } c; c.me = std::this_thread::get_id(); auto fn = [] (void* x, int) { auto& q = *static_cast<C*> (x); ++q.n; if (std::this_thread::get_id() != q.me) ++q.other; const auto e = std::chrono::steady_clock::now() + std::chrono::microseconds (300); while (std::chrono::steady_clock::now() < e) {} };
    std::this_thread::sleep_for (std::chrono::milliseconds (50)); for (int i = 0; i < 20; ++i) { p.run (fn, &c, 1); std::this_thread::sleep_for (std::chrono::milliseconds (2)); } c.n = 0; c.other = 0; for (int i = 0; i < 40; ++i) { p.run (fn, &c, 24); std::this_thread::sleep_for (std::chrono::milliseconds (2)); } check (c.n == 960, "every job runs exactly once", c.n); check (c.other > 100, "sleeping helpers take part after one-job batches", c.other);
}
TEST (audio_thread_never_allocates)
{
    auto s = std::make_shared<Session>(); for (int i = 0; i < 12; ++i) { auto t = s->addTrack ("t", audio (noise (96000, 0.1, (uint64_t) i + 1))); t->bus = (BusKind) (i % 6); if (i) t->duckKey = s->tracks[0]->id; t->mix.set (mp::sendRev, -10); t->mix.set (mp::sendDly, -10); } MixEngine e (s); e.prepare (48000, 1); e.playing = true; std::vector<float> L (1024), R (1024); Rng r; for (int b = 0; b < 5; ++b) e.process (L.data(), R.data(), 512); int bad = 0;
    for (int b = 0; b < 400; ++b)
    {
        auto& t = *s->tracks[(size_t) b % 12]; for (int k = 0; k < 12; ++k) { const int id = (int) ((0.5 + 0.5 * r()) * (sp::count - 1)); t.strip.set (id, t.strip.layout()[(size_t) id].fromNorm ((float) (0.5 + 0.5 * r()))); } s->reverb.set (rp::decay, (float) (2 + r())); s->delay.set (dp::timeMs, (float) (400 + 200 * r())); if (b % 50 == 20) e.rebuild(); if (b % 70 == 5) e.seek (b * 100);
        guarded = true; e.process (L.data(), R.data(), 64 + (b % 7) * 100); guarded = false; e.collect(); for (float x : L) bad += ! std::isfinite (x);
    }
    check (heapCalls == 0, "400 callbacks with live edits, seeks and graph swaps: heap calls on the audio thread", heapCalls); check (bad == 0, "... and all output finite", bad);
}
struct DelayInsert : InsertProcessor { DelayInsert (int n, double gain = 1) : d (n), g (gain) { reset(); } void prepare (double r, int) override { fs = r; reset(); } double rate() const noexcept override { return fs; } int latency() const noexcept override { return d; } void reset() override { for (auto& q : l) { q.prepare (d + 1); q.setDelay (d); q.clear(); } } void process (double* L, double* R, int n, int64_t, bool) noexcept override { for (int i = 0; i < n; ++i) { L[i] = g * l[0].process (L[i]); R[i] = g * l[1].process (R[i]); } } std::shared_ptr<InsertProcessor> offlineTwin() override { return std::make_shared<DelayInsert> (d, g); } std::string save() override { return {}; } std::string displayName() const override { return "delay"; } int d; double g, fs = 0; DelayLine l[2]; };
/** Slots with delay in every kind of channel, on a mix with keyed ducking, compression and both echoes. */
TEST (inserts_stay_aligned)
{
    for (int lat : { 256, 100, 0 })
    {
        Session s; s.limiter.set (lp::on, 0); for (int q = 0; q < 6; ++q) { auto x = noise (48000 * 4, 0.05, (uint64_t) q + 1); for (size_t i = 0; i < x.size(); ++i) x[i] *= std::exp (-(double) (i % 24000) / (3000.0 + 2000 * q)); auto t = s.addTrack ("t" + std::to_string (q), audio (x)); t->bus = q < 3 ? BusKind::drums : BusKind::guitars; t->mix.set (mp::pan, 30); }
        s.updateBusUse(); const auto a = renderMix (s, {}).l; check (rms (V (a.begin(), a.end()), 0, (int) a.size()) > 0.005, "test song sounds"); int k = 0; for (auto& t : s.tracks) if (k++ % 2 == 0) t->inserts[0].proc = std::make_shared<DelayInsert> (lat); s.buses[0]->inserts[1].proc = std::make_shared<DelayInsert> (lat); s.reverbReturn->inserts[0].proc = std::make_shared<DelayInsert> (lat); s.master->inserts[5].proc = std::make_shared<DelayInsert> (lat);
        const auto b = renderMix (s, {}).l; double e = 0; for (size_t i = 5000; i < a.size(); ++i) e = std::max (e, (double) std::abs (a[i] - b[i])); below ("static mix, slots with " + std::to_string (lat) + " samples of delay: identical", db (e), -120, "dB");
        s.tracks[1]->strip.set (sp::compOn, 1); s.tracks[1]->strip.set (sp::compThr, -30); s.buses[0]->strip.set (sp::compOn, 1); s.buses[0]->strip.set (sp::compThr, -30); const auto d = renderMix (s, {}).l; for (auto& t : s.tracks) t->inserts[0].proc = nullptr; s.buses[0]->inserts[1].proc = s.reverbReturn->inserts[0].proc = s.master->inserts[5].proc = nullptr; const auto c = renderMix (s, {}).l; e = 0; for (size_t i = 5000; i < c.size(); ++i) e = std::max (e, (double) std::abs (c[i] - d[i])); below ("... with compressors working", db (e), -80, "dB");
    }
}
int main (int c, char** v) { return tk::run (c, v); }
