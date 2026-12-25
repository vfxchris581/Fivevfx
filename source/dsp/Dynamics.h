// FIVE CLICK MIX — DSP core: compressor, gate, multiband compressor, de-esser, transient designer
#pragma once
#include "Eq.h"

namespace fcm
{
/** Block-rate linear gain ramp helper for on/off fades. */
struct Fade
{
    void prepare (double fs) noexcept { inc = 1.0 / std::max (1.0, 0.010 * fs); }
    void set (bool on) noexcept { t = on ? 1 : 0; if (first) { first = false; v = t; } }
    inline double next() noexcept { if (v < t) v = std::min (t, v + inc); else if (v > t) v = std::max (t, v - inc); return v; }
    bool idle() const noexcept { return v <= 0 && t <= 0; }
    void snap() noexcept { v = t; }
    double v = 0, t = 0, inc = 0.002; bool first = true;
};

inline double msCoef (double ms, double fs) noexcept { return std::exp (-1000.0 / (std::max (0.001, ms) * fs)); }

/** Static curve of a downward compressor: gain (dB, <= 0) for a given level. */
inline double compCurve (double lvl, double thr, double ratio, double knee) noexcept
{
    const double o = lvl - thr, s = 1.0 / ratio - 1.0;
    if (knee > 0 && 2 * std::abs (o) < knee) { const double t = o + 0.5 * knee; return s * t * t / (2 * knee); }
    return o > 0 ? s * o : 0.0;
}

/** Feed-forward, stereo-linked, log-domain compressor. Smoothing acts on gain reduction
    (decoupled peak-hold + attack), so attack/release times do not depend on level.
    Auto-release blends a fast and a slow recovery depending on how sustained the GR is. */
class Compressor
{
public:
    struct Params { bool on = false; double thr = -18, ratio = 3, knee = 6, attMs = 10, relMs = 120; bool autoRel = true, rms = false; double scHp = 20, makeup = 0, mix = 1; };
    void prepare (double sampleRate) noexcept
    {
        fs = sampleRate; fade.prepare (fs);
        for (auto* g : { &thr, &rat, &knee, &make, &mix }) g->prepare (fs, 0.015);
        rmsC = msCoef (10.0, fs); slowC = msCoef (900.0, fs); reset();
    }
    void reset() noexcept { y1 = yl = slow = ms = 0; for (auto& f : sc) f.reset(); gr = 0; }
    void set (const Params& p) noexcept
    {
        P = p; fade.set (p.on);
        thr.set (p.thr); rat.set (p.ratio); knee.set (p.knee); make.set (p.makeup); mix.set (p.mix);
        aC = msCoef (p.attMs, fs); rC = msCoef (p.relMs, fs);
        const auto c = BiquadCoefs::highPass (fs, p.scHp, 0.7071); sc[0].setCoefs (c); sc[1].setCoefs (c);
        if (first) { first = false; snap(); }
    }
    void snap() noexcept { for (auto* g : { &thr, &rat, &knee, &make, &mix }) g->snap (g->target()); fade.snap(); }
    double gainReductionDb() const noexcept { return gr; }
    void process (double* L, double* R, int n) noexcept
    {
        if (fade.idle()) { gr = 0; return; }
        const double T = thr.next(), Rr = rat.next(), K = knee.next(), m0 = make.get(), m1 = make.next(), x0 = mix.get(), x1 = mix.next();
        const bool useHp = P.scHp > 21.0; double mn = 0;
        for (int i = 0; i < n; ++i)
        {
            double a = useHp ? std::abs (sc[0].process (L[i])) : std::abs (L[i]);
            if (R) a = std::max (a, useHp ? std::abs (sc[1].process (R[i])) : std::abs (R[i]));
            double lvl;
            if (P.rms) { ms = a * a + rmsC * (ms - a * a); lvl = 0.5 * fastGainToDb (ms) + 3.0103; } // sine reads the same in both modes
            else lvl = fastGainToDb (a);
            const double want = -compCurve (lvl, T, Rr, K);            // >= 0
            double rel = rC;
            if (P.autoRel)
            {
                slow = want > slow ? want + slowC * (slow - want) : slow * slowC;
                const double sustained = yl > 0.1 ? clampv (slow / yl, 0.0, 1.0) : 0.0;
                rel = rC + (slowC - rC) * 0.85 * sustained;             // sustained GR recovers slowly, spikes fast
            }
            y1 = std::max (want, rel * y1 + (1 - rel) * want);
            yl = aC * yl + (1 - aC) * y1;
            const double t = (i + 1.0) / n, f = fade.next();
            mn = std::max (mn, yl);
            const double wet = fastDbToGain (m0 + (m1 - m0) * t - yl), mx = (x0 + (x1 - x0) * t) * f;
            const double g = 1.0 + mx * (wet - 1.0);
            L[i] *= g; if (R) R[i] *= g;
        }
        gr = mn * fade.v;
    }
private:
    double fs = 48000; Params P; Fade fade; Glide thr, rat, knee, make, mix; Biquad sc[2];
    double aC = 0, rC = 0, rmsC = 0, slowC = 0, y1 = 0, yl = 0, slow = 0, ms = 0, gr = 0; bool first = true;
};

/** Noise gate / downward expander with hysteresis, hold and range. */
class Gate
{
public:
    struct Params { bool on = false; double thr = -45, range = 24, attMs = 0.5, holdMs = 40, relMs = 120, scHp = 20; };
    void prepare (double sampleRate) noexcept { fs = sampleRate; fade.prepare (fs); envC = msCoef (8.0, fs); reset(); }
    void reset() noexcept { env = 0; g = 0; hold = 0; open = false; for (auto& f : sc) f.reset(); }
    void set (const Params& p) noexcept
    {
        P = p; fade.set (p.on); aC = msCoef (p.attMs, fs); rC = msCoef (p.relMs, fs);
        const auto c = BiquadCoefs::highPass (fs, p.scHp, 0.7071); sc[0].setCoefs (c); sc[1].setCoefs (c);
    }
    double attenuationDb() const noexcept { return meter; }
    bool isOpen() const noexcept { return open; }
    void snap() noexcept { fade.snap(); }
    void process (double* L, double* R, int n) noexcept
    {
        if (fade.idle()) { meter = 0; return; }
        const double openAt = fastDbToGain (P.thr), closeAt = fastDbToGain (P.thr - 4.0);
        const int holdN = (int) (P.holdMs * 0.001 * fs); const bool useHp = P.scHp > 21.0;
        for (int i = 0; i < n; ++i)
        {
            double a = useHp ? std::abs (sc[0].process (L[i])) : std::abs (L[i]);
            if (R) a = std::max (a, useHp ? std::abs (sc[1].process (R[i])) : std::abs (R[i]));
            env = a > env ? a : a + envC * (env - a);
            if (env >= openAt) { open = true; hold = holdN; }
            else if (open && env < closeAt) { if (hold > 0) --hold; else open = false; }
            const double want = open ? 0.0 : P.range;                  // attenuation in dB
            g = want + (want < g ? aC : rC) * (g - want);
            const double f = fade.next(), k = fastDbToGain (-g * f);
            L[i] *= k; if (R) R[i] *= k;
        }
        meter = g * fade.v;
    }
private:
    double fs = 48000; Params P; Fade fade; Biquad sc[2]; double envC = 0, aC = 0, rC = 0, env = 0, g = 0, meter = 0; int hold = 0; bool open = false;
};

/** Three-band compressor on 4th-order Linkwitz-Riley crossovers. The low band is passed
    through the upper crossover's all-pass, so the bands sum to a flat magnitude response. */
class MultibandComp
{
public:
    struct Params { bool on = false; double xlo = 180, xhi = 3500, attMs = 15, relMs = 120, thr[3] { -20, -20, -20 }, ratio[3] { 2, 2, 2 }, gain[3] { 0, 0, 0 }; };
    void prepare (double sampleRate) noexcept { fs = sampleRate; fade.prepare (fs); xlo.prepare (fs, 0.02); xhi.prepare (fs, 0.02); for (auto& g : gain) g.prepare (fs, 0.015); reset(); }
    void reset() noexcept { for (auto& c : ch) for (auto& b : c.f) b.reset(); for (int b = 0; b < 3; ++b) y1[b] = yl[b] = gr[b] = 0; }
    void set (const Params& p) noexcept
    {
        P = p; fade.set (p.on); xlo.set (std::log (p.xlo)); xhi.set (std::log (std::max (p.xhi, p.xlo * 2)));
        for (int b = 0; b < 3; ++b)
        {
            const double s = b == 0 ? 1.6 : b == 1 ? 1.0 : 0.6;        // lows need slower, highs faster ballistics
            aC[b] = msCoef (p.attMs * s, fs); rC[b] = msCoef (p.relMs * s, fs); gain[b].set (p.gain[b]);
        }
        if (first) { first = false; snap(); }
    }
    void snap() noexcept { fade.snap(); xlo.snap (xlo.target()); xhi.snap (xhi.target()); for (auto& g : gain) g.snap (g.target()); dirty = true; }
    double gainReductionDb (int b) const noexcept { return gr[b]; }
    void process (double* L, double* R, int n) noexcept
    {
        if (fade.idle()) { gr[0] = gr[1] = gr[2] = 0; return; }
        if (dirty || xlo.moving() || xhi.moving())
        {
            dirty = false;
            const double a = std::exp (xlo.next()), b = std::exp (xhi.next()), q = 0.70710678;
            const auto l1 = BiquadCoefs::lowPass (fs, a, q), h1 = BiquadCoefs::highPass (fs, a, q), l2 = BiquadCoefs::lowPass (fs, b, q), h2 = BiquadCoefs::highPass (fs, b, q);
            BiquadCoefs ap { l2.a2, l2.a1, 1.0, l2.a1, l2.a2 };        // LR4 sum of the upper crossover
            for (auto& c : ch) { c.f[0].setCoefs (l1); c.f[1].setCoefs (l1); c.f[2].setCoefs (h1); c.f[3].setCoefs (h1); c.f[4].setCoefs (l2); c.f[5].setCoefs (l2); c.f[6].setCoefs (h2); c.f[7].setCoefs (h2); c.f[8].setCoefs (ap); }
        }
        double g0[3], g1[3], mx[3] { 0, 0, 0 };
        for (int b = 0; b < 3; ++b) { g0[b] = gain[b].get(); g1[b] = gain[b].next(); }
        double* io[2] = { L, R }; const int nc = R ? 2 : 1;
        for (int i = 0; i < n; ++i)
        {
            double bd[2][3];
            for (int c = 0; c < nc; ++c)
            {
                auto& f = ch[c].f; const double x = io[c][i];
                bd[c][0] = f[8].process (f[1].process (f[0].process (x)));
                const double h = f[3].process (f[2].process (x));
                bd[c][1] = f[5].process (f[4].process (h));
                bd[c][2] = f[7].process (f[6].process (h));
            }
            double g[3]; const double t = (i + 1.0) / n, w = fade.next();
            for (int b = 0; b < 3; ++b)
            {
                double a = std::abs (bd[0][b]); if (R) a = std::max (a, std::abs (bd[1][b]));
                const double want = -compCurve (fastGainToDb (a), P.thr[b], P.ratio[b], 6.0);
                y1[b] = std::max (want, rC[b] * y1[b] + (1 - rC[b]) * want);
                yl[b] = aC[b] * yl[b] + (1 - aC[b]) * y1[b];
                mx[b] = std::max (mx[b], yl[b]);
                g[b] = fastDbToGain (g0[b] + (g1[b] - g0[b]) * t - yl[b]);
            }
            for (int c = 0; c < nc; ++c) { const double y = bd[c][0] * g[0] + bd[c][1] * g[1] + bd[c][2] * g[2]; io[c][i] += w * (y - io[c][i]); }
        }
        for (int b = 0; b < 3; ++b) gr[b] = mx[b] * fade.v;
    }
private:
    struct Chan { Biquad f[9]; };
    double fs = 48000; Params P; Fade fade; Glide xlo, xhi, gain[3]; Chan ch[2]; double aC[3] {}, rC[3] {}, y1[3] {}, yl[3] {}, gr[3] {}; bool first = true, dirty = true;
};

/** De-esser: compares sibilant-band level with the full-band level, so it reacts to "ess"
    sounds rather than to loudness, and pulls down a phase-coherent dynamic high shelf. */
class DeEsser
{
public:
    struct Params { bool on = false; double freq = 6000, thr = -8, range = 6; };
    void prepare (double sampleRate) noexcept
    {
        fs = sampleRate; fade.prepare (fs); for (auto& s : shelf) s.prepare (fs, DynamicShelf::Type::high, 6000, 0.7071);
        aC = msCoef (0.6, fs); rC = msCoef (45, fs); eC = msCoef (4, fs); gC = msCoef (1.0, fs); freq.prepare (fs, 0.02); reset();
    }
    void reset() noexcept { eb = ew = red = g = 0; for (auto& d : det) d.reset(); for (auto& s : shelf) s.reset(); meter = 0; }
    void set (const Params& p) noexcept { P = p; fade.set (p.on); freq.set (std::log (p.freq)); if (first) { first = false; freq.snap (freq.target()); setF(); } }
    void snap() noexcept { fade.snap(); freq.snap (freq.target()); setF(); }
    double reductionDb() const noexcept { return meter; }
    void process (double* L, double* R, int n) noexcept
    {
        if (fade.idle()) { meter = 0; return; }
        if (freq.moving()) { freq.next(); setF(); }
        double mx = 0;
        for (int i = 0; i < n; ++i)
        {
            double hb = std::abs (det[0].process (L[i])), w = std::abs (L[i]);
            if (R) { hb = std::max (hb, std::abs (det[1].process (R[i]))); w = std::max (w, std::abs (R[i])); }
            eb = hb > eb ? hb + aC * (eb - hb) : hb + eC * (eb - hb);
            ew = w > ew ? w + aC * (ew - w) : w + eC * (ew - w);
            const double lb = fastGainToDb (eb), rel = lb - fastGainToDb (ew) - P.thr;
            const double want = lb > -60.0 && rel > 0 ? std::min (P.range, rel * 1.2) : 0.0;
            red = want > red ? want : want + rC * (red - want);
            g = red + gC * (g - red);                                   // click-free onset
            const double k = fastDbToGain (-g * fade.next());
            mx = std::max (mx, g);
            L[i] = shelf[0].process (L[i], k); if (R) R[i] = shelf[1].process (R[i], k);
        }
        meter = mx * fade.v;
    }
private:
    void setF() noexcept { const double f = std::exp (freq.get()); const auto c = BiquadCoefs::highPass (fs, f, 0.9); det[0].setCoefs (c); det[1].setCoefs (c); for (auto& s : shelf) s.setFrequency (f * 0.8); }
    double fs = 48000; Params P; Fade fade; Glide freq; Biquad det[2]; DynamicShelf shelf[2]; double aC = 0, rC = 0, eC = 0, gC = 0, eb = 0, ew = 0, red = 0, g = 0, meter = 0; bool first = true;
};

/** Level-independent transient designer (difference of envelopes, in dB). */
class TransientDesigner
{
public:
    struct Params { bool on = false; double attack = 0, sustain = 0; };
    void prepare (double sampleRate) noexcept
    {
        fs = sampleRate; fade.prepare (fs); att.prepare (fs, 0.015); sus.prepare (fs, 0.015);
        fA = msCoef (0.4, fs); sA = msCoef (22, fs); rel = msCoef (70, fs); relFast = msCoef (25, fs); relSlow = msCoef (450, fs); gC = msCoef (0.7, fs); reset();
    }
    void reset() noexcept { e1 = e2 = e3 = e4 = g = 0; }
    void set (const Params& p) noexcept { fade.set (p.on); att.set (p.attack); sus.set (p.sustain); if (first) { first = false; snap(); } }
    void snap() noexcept { fade.snap(); att.snap (att.target()); sus.snap (sus.target()); }
    void process (double* L, double* R, int n) noexcept
    {
        if (fade.idle()) return;
        const double a = att.next() * 0.01, s = sus.next() * 0.01;
        for (int i = 0; i < n; ++i)
        {
            double x = std::abs (L[i]); if (R) x = std::max (x, std::abs (R[i]));
            e1 = x + (x > e1 ? fA : rel) * (e1 - x);     e2 = x + (x > e2 ? sA : rel) * (e2 - x);
            e3 = x + (x > e3 ? fA : relFast) * (e3 - x); e4 = x + (x > e4 ? fA : relSlow) * (e4 - x);
            const double lv = e4 > 3.0e-5 ? 1.0 : 0.0;                 // leave the noise floor alone
            const double dA = clampv (fastGainToDb (e1 + 1e-7) - fastGainToDb (e2 + 1e-7), 0.0, 15.0);
            const double dS = clampv (fastGainToDb (e4 + 1e-7) - fastGainToDb (e3 + 1e-7), 0.0, 15.0);
            const double want = lv * (a * dA + s * dS);
            g = want + gC * (g - want);
            const double k = fastDbToGain (g * fade.next());
            L[i] *= k; if (R) R[i] *= k;
        }
    }
private:
    double fs = 48000; Fade fade; Glide att, sus; double fA = 0, sA = 0, rel = 0, relFast = 0, relSlow = 0, gC = 0, e1 = 0, e2 = 0, e3 = 0, e4 = 0, g = 0; bool first = true;
};
}
