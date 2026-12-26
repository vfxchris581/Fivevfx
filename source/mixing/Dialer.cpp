#include "Dialer.h"
#include "../analysis/Fft.h"
#include <algorithm>
#include <cstdarg>

namespace fcm
{
static std::string txt (const char* f, ...) { char b[400]; va_list a; va_start (a, f); std::vsnprintf (b, sizeof b, f, a); va_end (a); return b; }

double Control::toNorm (double v) const
{
    if (units.size() < 2) return 0.5; size_t k = 0; double best = 1e300; const bool lg = units.front() > 0 && units.back() > 0; auto d = [&] (double u) { return lg && v > 0 && u > 0 ? std::abs (std::log (u / v)) : std::abs (u - v); };
    for (size_t i = 0; i < units.size(); ++i) if (d (units[i]) < best) { best = d (units[i]); k = i; } const double s = 1.0 / (double) (units.size() - 1);
    size_t e = k; while (e + 1 < units.size() && std::abs (units[e + 1] - units[k]) < 1e-9) ++e; if (e > k + 1) return 0.5 * (double) (k + e) * s; // a stepped control: aim for the middle of the step
    for (int q : { -1, 1 }) { const int j = (int) k + q; if (j < 0 || j >= (int) units.size()) continue; const double a = units[k], b = units[(size_t) j]; if ((v - a) * (b - a) > 0 && std::abs (b - a) > 1e-12) return ((double) k + q * clampv ((v - a) / (b - a), 0.0, 1.0)) * s; } return (double) k * s;
}
double Control::at (double n) const { if (units.empty()) return 0; const double x = clampv (n, 0.0, 1.0) * (double) (units.size() - 1); const size_t i = (size_t) x, j = std::min (i + 1, units.size() - 1); return units[i] + (units[j] - units[i]) * (x - (double) i); }
static void put (InsertProcessor& p, const Control& c, double n) { if (c.index < 0) return; const float v = (float) clampv (n, 0.0, 1.0); p.setControl (c.index, v); for (int m : c.mirrors) p.setControl (m, v); }

// ---------------------------------------------------------------- EQ
namespace
{
constexpr int kN = 8192, kPts = 96;
struct Ruler { Fft fft { kN }; std::vector<std::complex<double>> x = std::vector<std::complex<double>> ((size_t) kN); };
std::vector<double> grid (double fs) { std::vector<double> f; const double hi = std::min (17000.0, 0.42 * fs); for (int i = 0; i < kPts; ++i) f.push_back (30 * std::pow (hi / 30, i / (kPts - 1.0))); return f; }
/** Left and right response in dB at the grid frequencies, from an impulse after the controls have settled. */
template <class F> std::vector<double> response (F&& process, int latency, double fs)
{
    static thread_local Ruler r; const auto f = grid (fs); const int settle = (int) (0.09 * fs), total = settle + latency + kN; std::vector<double> l ((size_t) total), q; l[(size_t) settle] = 0.25; q = l; for (int i = 0; i < total; i += 256) process (l.data() + i, q.data() + i, std::min (256, total - i)); std::vector<double> out;
    const int from = std::max (0, settle + latency - 512); for (auto* v : { &l, &q }) { for (int i = 0; i < kN; ++i) r.x[(size_t) i] = from + i < total ? (*v)[(size_t) (from + i)] : 0.0; r.fft.forward (r.x); for (double w : f) { const double b = w / fs * kN; const int k = (int) b; const double t = b - k; const double a = (1 - t) * std::abs (r.x[(size_t) k]) + t * std::abs (r.x[(size_t) k + 1]); out.push_back (20 * std::log10 (a / 0.25 + 1e-9)); } }
    return out;
}
double rmsAboutMean (const std::vector<double>& a, const std::vector<double>* b = nullptr, const std::vector<double>* c = nullptr) { double m = 0, e = 0; std::vector<double> d (a.size()); for (size_t i = 0; i < a.size(); ++i) m += d[i] = a[i] - (b ? (*b)[i] : 0) - (c ? (*c)[i] : 0); m /= (double) a.size(); for (double v : d) e += (v - m) * (v - m); return std::sqrt (e / (double) a.size()); }
}
static DialResult dialMovable (InsertProcessor& p, const ParamSet& strip, double fs, const std::vector<ControlMap::Band>& B)
{
    struct Want { double f, g, q; int type; }; std::vector<Want> want; ParamSet only (sp::layout()); only.set (sp::eqOn, 1); for (int b = 0; b < kEqBands; ++b) { auto g = [&] (sp::EqField e) { return strip.get (sp::eq (b, e)); }; if (std::abs (g (sp::eGain)) < 0.05f || strip.on (sp::eq (b, sp::eDynOn))) continue; want.push_back ({ g (sp::eFreq), g (sp::eGain), g (sp::eQ), (int) g (sp::eType) }); for (auto e : { sp::eType, sp::eFreq, sp::eGain, sp::eQ }) only.set (sp::eq (b, e), g (e)); }
    std::sort (want.begin(), want.end(), [] (auto& a, auto& b) { return std::abs (a.g) > std::abs (b.g); });
    auto flat = [&] { for (auto& b : B) { put (p, b.gain, b.gain.toNorm (0)); } }; flat(); p.enable (true); if (want.empty()) return { true, "flat, this channel needs no EQ" };
    ChannelStrip st; st.prepare (fs, 2); st.snap (only); const auto goal = response ([&] (double* l, double* r, int n) { st.process (l, r, n, nullptr, nullptr, only); }, st.latency(), fs);
    auto measure = [&] { return response ([&] (double* l, double* r, int n) { p.process (l, r, n, 0, false); }, p.latency(), fs); }; measure(); const auto rest = measure();
    auto aim = [&] (const ControlMap::Band& b, const auto& w) { if (b.type.index >= 0 && b.typeAt[w.type] >= 0) put (p, b.type, b.typeAt[w.type]); put (p, b.on, b.onAt); put (p, b.freq, b.freq.toNorm (w.f)); if (! b.q.units.empty()) put (p, b.q, b.q.toNorm (b.bandwidth ? 1.41 / w.q : w.q)); };
    std::vector<int> use; std::vector<bool> taken (B.size(), false);
    std::vector<Want> placed; for (auto& w : want) for (int tries = 0; tries < 6; ++tries)
    {
        int best = -1; double score = 1e9; for (size_t i = 0; i < B.size(); ++i) { if (taken[i]) continue; auto& b = B[i]; const double lo = std::max (10.0, std::min (b.freq.units.front(), b.freq.units.back())), hi = std::max (b.freq.units.front(), b.freq.units.back()); double s = std::abs (std::log2 (w.f / std::sqrt (lo * hi))); if (w.f < lo || w.f > hi) s += 10 * std::min (std::abs (std::log2 (w.f / lo)), std::abs (std::log2 (w.f / hi))); if (b.type.index >= 0 && b.typeAt[w.type] < 0) s += 4; if (s < score - 1e-6) { score = s; best = (int) i; } }
        if (best < 0) break; taken[(size_t) best] = true; auto& b = B[(size_t) best]; // does this band do anything? (a knob pair can merely look like one)
        const float was = b.on.index >= 0 ? p.getControl (b.on.index) : 0; aim (b, w); put (p, b.gain, b.gain.toNorm (w.g > 0 ? 6 : -6)); measure(); const auto now = measure(); double most = 0; for (size_t i = 0; i < now.size(); ++i) most = std::max (most, std::abs (now[i] - rest[i])); put (p, b.gain, b.gain.toNorm (0)); if (most > 1.0) { use.push_back (best); placed.push_back (w); break; } put (p, b.on, was);
    }
    want = placed; if (use.empty()) { flat(); p.enable (false); return { false, "moving its knobs did not change the sound" }; }
    measure(); const auto base = measure(); for (size_t k = 0; k < use.size(); ++k) { auto& b = B[(size_t) use[k]]; put (p, b.gain, b.gain.toNorm (want[k].g)); }
    double err = rmsAboutMean (measure(), &base, &goal); const double size = rmsAboutMean (goal), first = err; int evals = 0;
    struct Knob { const Control* c; double v; }; std::vector<Knob> knobs; for (int i : use) { auto& b = B[(size_t) i]; for (auto* c : { &b.gain, &b.q, &b.freq }) if (c->index >= 0) knobs.push_back ({ c, p.getControl (c->index) }); }
    for (double step = 0.06; step > 0.003 && err > 0.2 && evals < 260;) { bool better = false; for (auto& k : knobs) for (double s : { step, -step }) { const double v = clampv (k.v + s, 0.0, 1.0); if (std::abs (v - k.v) < 1e-6) continue; put (p, *k.c, v); ++evals; const double e = rmsAboutMean (measure(), &base, &goal); if (e < err - 0.005) { err = e; k.v = v; better = true; break; } put (p, *k.c, k.v); } if (! better) step *= 0.5; }
    measure(); err = rmsAboutMean (measure(), &base, &goal); (void) first; if (err > std::max (0.8, 0.35 * size)) { flat(); p.enable (false); return { false, txt ("it would not follow the planned curve (off by %.1f dB)", err) }; }
    std::string s; for (size_t k = 0; k < use.size(); ++k) { auto& b = B[(size_t) use[k]]; s += txt ("%s%+.1f dB at %.0f Hz", k ? ", " : "", b.gain.at (p.getControl (b.gain.index)), b.freq.at (p.getControl (b.freq.index))); } return { true, txt ("%s; its measured curve is within %.1f dB of the plan", s.c_str(), err), 0, rmsAboutMean (base) };
}

/** A graphic EQ: every gain knob belongs to one frequency, so all of them are fitted together. */
static DialResult dialGraphic (InsertProcessor& p, const ParamSet& strip, double fs, const std::vector<ControlMap::Band>& B)
{
    ParamSet only (sp::layout()); only.set (sp::eqOn, 1); bool any = false; for (int b = 0; b < kEqBands; ++b) if (std::abs (strip.get (sp::eq (b, sp::eGain))) >= 0.05f && ! strip.on (sp::eq (b, sp::eDynOn))) { any = true; for (auto e : { sp::eType, sp::eFreq, sp::eGain, sp::eQ }) only.set (sp::eq (b, e), strip.get (sp::eq (b, e))); }
    auto flat = [&] { for (auto& b : B) put (p, b.gain, b.gain.toNorm (0)); }; p.enable (true); flat(); if (! any) return { true, "flat, this channel needs no EQ" };
    ChannelStrip st; st.prepare (fs, 2); st.snap (only); const auto goal = response ([&] (double* l, double* r, int n) { st.process (l, r, n, nullptr, nullptr, only); }, st.latency(), fs); const auto f = grid (fs); auto want = [&] (double hz) { size_t k = 0; for (size_t i = 0; i < f.size(); ++i) if (std::abs (std::log (f[i] / hz)) < std::abs (std::log (f[k] / hz))) k = i; return goal[k]; };
    auto measure = [&] { return response ([&] (double* l, double* r, int n) { p.process (l, r, n, 0, false); }, p.latency(), fs); }; measure(); const auto base = measure(); struct Knob { const Control* c; double v; }; std::vector<Knob> K; for (auto& b : B) { const double v = b.gain.toNorm (want (b.fixedHz)); put (p, b.gain, v); K.push_back ({ &b.gain, v }); }
    measure(); double err = rmsAboutMean (measure(), &base, &goal); const double size = rmsAboutMean (goal); int evals = 0; for (double step = 0.08; step > 0.006 && err > 0.25 && evals < 500;) { bool better = false; for (auto& k : K) for (double d : { step, -step }) { const double v = clampv (k.v + d, 0.0, 1.0); if (std::abs (v - k.v) < 1e-6) continue; put (p, *k.c, v); ++evals; const double e = rmsAboutMean (measure(), &base, &goal); if (e < err - 0.004) { err = e; k.v = v; better = true; break; } put (p, *k.c, k.v); } if (! better) step *= 0.5; }
    measure(); err = rmsAboutMean (measure(), &base, &goal); if (err > std::max (0.9, 0.55 * size)) { flat(); p.enable (false); return { false, txt ("its fixed bands cannot follow the planned curve (off by %.1f dB)", err) }; }
    std::string s; for (auto& k : B) { const double g = k.gain.at (p.getControl (k.gain.index)); if (std::abs (g) >= 0.25) s += txt ("%s%+.1f dB at %.0f Hz", s.empty() ? "" : ", ", g, k.fixedHz); } return { true, txt ("%s; its measured curve is within %.1f dB of the plan", s.empty() ? "flat" : s.c_str(), err), 0, rmsAboutMean (base) };
}
/** Turns every unexplained knob in turn and watches the frequency response: the ones that lift or cut one region are an EQ's gain knobs. */
static std::vector<ControlMap::Band> discover (InsertProcessor& p, double fs)
{
    std::vector<ControlMap::Band> out; const auto knobs = p.unnamedKnobs(); if (knobs.empty()) return out; const auto f = grid (fs); auto measure = [&] { return response ([&] (double* l, double* r, int n) { p.process (l, r, n, 0, false); }, p.latency(), fs); }; measure(); const auto rest = measure(); struct Hit { ControlMap::Band b; double peak; }; std::vector<Hit> hits;
    for (int k : knobs)
    {
        const float was = p.getControl (k); size_t at = 0; double most = 0; bool local = false; for (float v : { 1.0f, 0.0f }) { p.setControl (k, v); const auto c = measure(); double m = 0; size_t w = 0; for (size_t i = 0; i < f.size(); ++i) if (const double d = std::abs (c[i] - rest[i]); d > m) { m = d; w = i; } int wide = 0; for (size_t i = 0; i < f.size(); ++i) wide += std::abs (c[i] - rest[i]) > 0.5 * m; if (m > most) { most = m; at = w; local = wide < (int) f.size() * 45 / 100; } }
        if (most > 1.5 && most < 30 && local) { ControlMap::Band b; b.fixedHz = f[at]; b.name = "found"; b.gain.index = k; constexpr int n = 8; int up = 0, down = 0; for (int i = 0; i <= n; ++i) { p.setControl (k, (float) i / n); const auto c = measure(); const double d = c[at] - rest[at]; if (i) { up += d > b.gain.units.back() + 0.02; down += d < b.gain.units.back() - 0.02; } b.gain.units.push_back (d); } if (std::min (up, down) == 0 && std::max (up, down) >= 3) hits.push_back ({ b, most }); }
        p.setControl (k, was); measure();
    }
    std::sort (hits.begin(), hits.end(), [] (auto& a, auto& b) { return a.b.fixedHz < b.b.fixedHz; }); for (auto& h : hits) { if (! out.empty() && std::log2 (h.b.fixedHz / out.back().fixedHz) < 0.12) continue; out.push_back (h.b); } if (out.size() < 2) out.clear(); return out;
}
DialResult dialEq (InsertProcessor& p, const ParamSet& strip, double fs)
{
    const auto* m = p.controls(); if (! m) return { false, "its knobs could not be read" }; if (m->master >= 0) p.setControl (m->master, 1.0f); p.enable (true); std::vector<ControlMap::Band> move, fixed; for (auto& b : m->bands) (b.fixedHz > 0 ? fixed : move).push_back (b);
    DialResult d { false, "" }; if (! move.empty()) d = dialMovable (p, strip, fs, move); if (! d.ok && fixed.size() >= 2) d = dialGraphic (p, strip, fs, fixed);
    if (! d.ok) { p.enable (true); auto found = p.learned(); if (found.empty()) { found = discover (p, fs); p.learn (found); } if (! found.empty()) d = dialGraphic (p, strip, fs, found); else { p.enable (false); if (d.text.empty()) d.text = "none of its knobs that other programs can see is an EQ knob. In plugins that hide their knobs, such as Helix, right-click each EQ knob, choose Automation, and press Build again"; } }
    return d;
}

// ---------------------------------------------------------------- compressor
DialResult dialComp (InsertProcessor& p, const std::vector<double>& L, const std::vector<double>& R, const CompGoal& g, double fs)
{
    const auto* m = p.controls(); if (! m || m->threshold.index < 0) return { false, "it has no threshold or amount control that could be read" }; p.enable (true); if (m->compOn >= 0) p.setControl (m->compOn, 1.0f); if (m->master >= 0) p.setControl (m->master, 1.0f);
    if (! m->ratio.units.empty()) put (p, m->ratio, m->ratio.toNorm (g.ratio)); if (! m->attack.units.empty()) put (p, m->attack, m->attack.toNorm (g.attackMs)); if (! m->release.units.empty()) put (p, m->release, m->release.toNorm (g.releaseMs));
    // the programme, a pause, then a very quiet tone: the gain on the tone is the plug-in's fixed gain, the rest is compression
    const int n0 = (int) L.size(), W = 256, quietAt = n0 + (int) (1.2 * fs), total = quietAt + (int) (0.4 * fs), lat = p.latency(), wins = n0 / W; std::vector<double> in ((size_t) wins); double top = 0; for (int w = 0; w < wins; ++w) { double e = 0; for (int i = 0; i < W; ++i) { const double a = L[(size_t) (w * W + i)], b = R[(size_t) (w * W + i)]; e += a * a + b * b; } in[(size_t) w] = 10 * std::log10 (e / (2 * W) + 1e-14); top = std::max (top, in[(size_t) w] + 200); } top -= 200; if (top < -80) return { false, "the track is silent" };
    struct Run { std::vector<double> gain; double fixed = 0, level = 0; }; auto run = [&]
    {
        Run r; std::vector<double> l ((size_t) (total + lat + W), 0.0), q; std::copy (L.begin(), L.end(), l.begin()); q = l; std::copy (R.begin(), R.end(), q.begin()); for (int i = quietAt; i < total; ++i) l[(size_t) i] = q[(size_t) i] = 0.0004 * std::sin (kTwoPi * 1000 * i / fs); const int len = (int) l.size(); for (int i = 0; i < len; i += W) p.process (l.data() + i, q.data() + i, std::min (W, len - i), i, true);
        double ea = 0, eb = 0; for (int w = 0; w < wins; ++w) { double e = 0; for (int i = 0; i < W; ++i) { const size_t k = (size_t) (w * W + i + lat); e += l[k] * l[k] + q[k] * q[k]; } r.gain.push_back (10 * std::log10 (e / (2 * W) + 1e-14) - in[(size_t) w]); if (in[(size_t) w] > top - 18) { ea += std::pow (10, 0.1 * in[(size_t) w]); eb += e / (2 * W); } }
        std::complex<double> z; const int a = quietAt + (int) (0.2 * fs), nn = (int) (0.15 * fs); for (int i = a; i < a + nn; ++i) z += l[(size_t) (i + lat)] * std::polar (1.0, -kTwoPi * 1000 * i / fs); r.fixed = 20 * std::log10 (2 * std::abs (z) / nn / 0.0004 + 1e-9); r.level = 10 * std::log10 (eb / std::max (ea, 1e-14) + 1e-14); return r;
    };
    auto reduction = [&] (const Run& a, const Run& ref) { std::vector<double> v; for (int w = 0; w < wins; ++w) if (in[(size_t) w] > top - 18) v.push_back ((ref.gain[(size_t) w] - ref.fixed) - (a.gain[(size_t) w] - a.fixed)); if (v.empty()) return 0.0; const size_t k = (size_t) (0.9 * (double) (v.size() - 1)); std::nth_element (v.begin(), v.begin() + (std::ptrdiff_t) k, v.end()); return v[k]; };
    put (p, m->threshold, 1); run(); const auto hi = run(); put (p, m->threshold, 0); run(); const auto lo = run(); const bool down = reduction (lo, hi) > 0; const auto& off = down ? hi : lo; const double most = std::abs (reduction (down ? lo : hi, off)); // which end of the knob is "no compression"?
    if (most < std::min (0.8, 0.5 * g.reductionDb)) { p.enable (false); return { false, txt ("turning its %s did not compress this track", m->thresholdName.c_str()) }; }
    double a = down ? 1 : 0, b = down ? 0 : 1, got = 0, v = 0.5; Run now; for (int tries = 0; tries < 2; ++tries) { for (int i = 0; i < 11; ++i) { v = 0.5 * (a + b); put (p, m->threshold, v); now = run(); got = reduction (now, off); if (std::abs (got - g.reductionDb) < 0.12) break; (got < g.reductionDb ? a : b) = v; } now = run(); got = reduction (now, off); if (std::abs (got - g.reductionDb) < 0.6) break; a = down ? 1 : 0; b = 1 - a; }
    if (std::abs (got - g.reductionDb) > std::max (1.0, 0.4 * g.reductionDb) && got < g.reductionDb && most > g.reductionDb) { p.enable (false); return { false, txt ("it gave %.1f dB of compression where %.1f dB was planned", got, g.reductionDb) }; }
    { std::vector<double> loud; for (int w = 0; w < wins; ++w) if (in[(size_t) w] > top - 18) loud.push_back (now.fixed - now.gain[(size_t) w]); const size_t k = (size_t) (0.9 * (double) (loud.size() - 1)); std::nth_element (loud.begin(), loud.begin() + (std::ptrdiff_t) k, loud.end()); if (loud[k] < 0.4 * g.reductionDb) { p.enable (false); return { false, "it does not turn loud passages down (a gate or an expander, perhaps)" }; } }
    if (! m->output.units.empty()) for (int i = 0; i < 3 && std::abs (now.level) > 0.3; ++i) { const double cur = m->output.at (p.getControl (m->output.index)); put (p, m->output, m->output.toNorm (cur - now.level)); run(); now = run(); } // same loudness in and out; the fader does the rest
    std::string s = txt ("compresses %.1f dB on loud passages (%.1f planned, measured through the plug-in)", got, g.reductionDb); if (! m->threshold.units.empty()) s += txt (", %s %.1f", m->thresholdName.c_str(), m->threshold.at (v)); if (! m->ratio.units.empty()) s += txt (", ratio %.1f", m->ratio.at (p.getControl (m->ratio.index))); if (! m->attack.units.empty()) s += txt (", attack %.1f ms", m->attack.at (p.getControl (m->attack.index))); if (! m->release.units.empty()) s += txt (", release %.0f ms", m->release.at (p.getControl (m->release.index))); return { true, s, got };
}

void dialChannel (Channel& c, const AudioData& a, const TrackAnalysis& t, bool eq, bool comp, const CompGoal* goal, const std::string& scope, MixReport& r)
{
    ScopedNoDenormals nd; const double fs = a.sampleRate; bool needed = c.strip.on (sp::compOn); std::vector<std::shared_ptr<InsertProcessor>> before; CompGoal g; int eqLeft = 0, compLeft = 0; for (auto& i : c.inserts) if (i.proc && i.automatic) { eqLeft += i.role == replacesEq; compLeft += i.role == replacesComp; } ParamSet todo (sp::layout()); todo.restore (c.strip.snapshot()); int eqDone = 0; double compDone = 0, total = -1; if (goal) { g = *goal; needed = g.reductionDb > 0.05; }
    for (auto& i : c.inserts)
    {
        if (! i.proc) continue; auto p = i.proc->offlineTwin(); if (! p) { if (i.automatic && (i.role == replacesEq || i.role == replacesComp)) i.ready = false; continue; } const std::string who = "your " + i.proc->displayName();
        if (i.automatic && i.role == replacesEq && eq)
        {
            // several EQs share the work: one cuts, the next boosts
            ParamSet part (sp::layout()); part.restore (todo.snapshot()); auto gain = [&] (const ParamSet& q, int b) { return q.on (sp::eq (b, sp::eDynOn)) ? 0.0f : q.get (sp::eq (b, sp::eGain)); }; bool cuts = false, boosts = false; for (int b = 0; b < kEqBands; ++b) { cuts |= gain (todo, b) < -0.05f; boosts |= gain (todo, b) > 0.05f; } if (eqLeft > 1 && cuts && boosts) for (int b = 0; b < kEqBands; ++b) if (gain (todo, b) > 0) part.set (sp::eq (b, sp::eGain), 0);
            const auto d = dialEq (*p, part, fs); p->reset(); --eqLeft; i.ready = d.ok; if (d.ok) { ++eqDone; for (int b = 0; b < kEqBands; ++b) if (gain (part, b) < 0 || gain (part, b) > 0) todo.set (sp::eq (b, sp::eGain), 0); } i.note = d.text; r.add (scope, who + (d.ok ? ": " + d.text : " left out, the built-in EQ does the job: " + d.text));
        }
        if (i.automatic && i.role == replacesComp && comp)
        {
            if (! needed) { p->enable (false); i.ready = true; --compLeft; i.note = "off, this channel needs no compression"; r.add (scope, who + ": switched off, this track needs no compression"); }
            else
            {
                if (! goal) { ParamSet q (sp::layout()); q.restore (c.strip.snapshot()); q.set (sp::compOn, 1); g = { q.get (sp::compRatio), q.get (sp::compAtt), q.get (sp::compRel), measureStrip (a, t, q).grP90 }; }
                // what this slot will hear: the strip without its own compressor, then the slots before it
                ParamSet q (sp::layout()); q.restore (c.strip.snapshot()); q.set (sp::compOn, 0); const int64_t s0 = t.bestStart; const int len = (int) std::min<int64_t> ({ t.bestLength > 0 ? t.bestLength : a.length, a.length - s0, (int64_t) (7 * fs) }); ChannelStrip st; st.prepare (fs, a.channels); st.snap (q); int lat = st.latency(); for (auto& b : before) lat += b->latency(); std::vector<double> l ((size_t) (len + lat)), w; for (int k = 0; k < len; ++k) l[(size_t) k] = a.ch[0][s0 + k]; w = l; if (a.channels > 1) for (int k = 0; k < len; ++k) w[(size_t) k] = a.ch[1][s0 + k];
                for (int k = 0; k < len + lat; k += 256) { const int n = std::min (256, len + lat - k); st.process (l.data() + k, w.data() + k, n, nullptr, nullptr, q); if (a.channels == 1) std::copy (l.data() + k, l.data() + k + n, w.data() + k); for (auto& b : before) b->process (l.data() + k, w.data() + k, n, k, true); } l.erase (l.begin(), l.begin() + lat); w.erase (w.begin(), w.begin() + lat); for (auto& b : before) b->reset();
                if (total < 0) total = g.reductionDb; g.reductionDb = (total - compDone) / std::max (1, compLeft); // several compressors share the reduction
                if (g.reductionDb < 0.3) { p->enable (false); i.ready = true; --compLeft; i.note = "off, this channel needs no compression"; r.add (scope, who + ": switched off, this track needs no compression"); }
                else { const auto d = dialComp (*p, l, w, g, fs); p->reset(); --compLeft; i.ready = d.ok; i.note = d.text; if (d.ok) compDone += d.achieved; r.add (scope, who + (d.ok ? ": " + d.text : " left out, the built-in compressor does the job: " + d.text)); }
            }
        }
        before.push_back (p);
    }
    if (eq && ! eqDone) for (int b = 0; b < kEqBands; ++b) c.strip.set (sp::eq (b, sp::eOn), 1);
    c.applyReplacements();
    if (eqDone) for (int b = 0; b < kEqBands; ++b) if (std::abs (todo.get (sp::eq (b, sp::eGain))) >= 0.05f && ! todo.on (sp::eq (b, sp::eDynOn))) c.strip.set (sp::eq (b, sp::eOn), 1); // a part no plug-in could take stays built in
}
}
