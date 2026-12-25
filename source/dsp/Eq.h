// FIVE CLICK MIX — DSP core: parametric / dynamic EQ band and the filter section
#pragma once
#include "FastMath.h"
#include "MatchedFilter.h"

namespace fcm
{
constexpr int kCtl = 32; // control-rate block: parameters are smoothed and gains updated every 32 samples

/** One-pole parameter glide evaluated at control rate. */
class Glide
{
public:
    void prepare (double fs, double seconds) noexcept { a = 1.0 - std::exp (-kCtl / (seconds * fs)); }
    void snap (double x) noexcept { v = t = x; }
    void set (double x) noexcept { t = x; }
    double next() noexcept { v += a * (t - v); if (std::abs (t - v) < 1.0e-5 * (1.0 + std::abs (t))) v = t; return v; }
    double get() const noexcept { return v; }
    double target() const noexcept { return t; }
    bool moving() const noexcept { return v < t || v > t; }
private:
    double a = 1, v = 0, t = 0;
};

/** Constant-peak-gain band-pass used by all frequency-selective detectors. */
inline BiquadCoefs detectorBandPass (double fs, double f, double q) noexcept
{
    const double w = kTwoPi * clampv (f, 10.0, fs * 0.45) / fs, al = std::sin (w) / (2 * q), a0 = 1 + al;
    return { al / a0, 0, -al / a0, -2 * std::cos (w) / a0, (1 - al) / a0 };
}

struct EqBandParams
{
    bool on = false; EqType type = EqType::bell; double freq = 1000, gain = 0, q = 1; int route = 0;
    bool dyn = false; double thr = -30, range = -6, attMs = 10, relMs = 120;
};

/** Static or dynamic EQ band; the detector listens to the band itself or to an external key
    (which turns the band into a frequency-selective ducker). */
class EqBand
{
public:
    void prepare (double sampleRate) noexcept
    {
        fs = sampleRate;
        freq.prepare (fs, 0.015); gain.prepare (fs, 0.012); q.prepare (fs, 0.015); depth.prepare (fs, 0.012);
        freq.snap (std::log (1000.0)); gain.snap (0); q.snap (0); depth.snap (0);
        reset();
    }
    void reset() noexcept { for (auto& f : flt) f.reset(); for (auto& f : det) f.reset(); env = 0; dynDb = 0; active = false; }

    void set (const EqBandParams& p) noexcept { want = p; if (first) { first = false; type = p.type; route = p.route; snapAll(); } }
    void snapAll() noexcept
    {
        type = want.type; route = want.route;
        freq.snap (std::log (want.freq)); q.snap (std::log (want.q)); gain.snap (want.on ? want.gain : 0.0); depth.snap (want.on && want.dyn ? 1 : 0);
    }
    double dynamicGainDb() const noexcept { return dynDb; }

    /** n <= kCtl. R may be null (mono). key pointers may be null (self-keyed). */
    void process (double* L, double* R, int n, const double* keyL, const double* keyR) noexcept
    {
        const bool swapPending = type != want.type || route != want.route;
        const bool silentTarget = ! want.on || swapPending;       // fade to flat before switching topology
        gain.set (silentTarget ? 0.0 : want.gain);
        depth.set (silentTarget || ! want.dyn ? 0.0 : 1.0);
        freq.set (std::log (want.freq)); q.set (std::log (want.q));
        const double g = gain.next(), dp = depth.next(), f = std::exp (freq.next()), qq = std::exp (q.next());
        if (swapPending && std::abs (g) < 0.01 && dp < 0.01) { type = want.type; route = want.route; gain.snap (0); depth.snap (0); for (auto& b : flt) b.reset(); }

        double total = g;
        if (dp > 0.0)
        {
            const double* kl = keyL ? keyL : L; const double* kr = keyL ? keyR : R;
            const auto bp = detectorBandPass (fs, f, type == EqType::bell ? std::min (qq, 4.0) : 0.6);
            det[0].setCoefs (bp); det[1].setCoefs (bp);
            const double at = 1.0 - std::exp (-1000.0 / (want.attMs * fs)), rl = 1.0 - std::exp (-1000.0 / (want.relMs * fs));
            for (int i = 0; i < n; ++i)
            {
                double x;
                if (keyL || route == 0) { x = std::abs (det[0].process (kl[i])); if (kr) x = std::max (x, std::abs (det[1].process (kr[i]))); }
                else { const double r = kr ? kr[i] : kl[i]; x = std::abs (det[0].process (route == 1 ? 0.5 * (kl[i] + r) : 0.5 * (kl[i] - r))); }
                env += (x > env ? at : rl) * (x - env);
            }
            const double over = fastGainToDb (env) - want.thr, rng = std::abs (want.range);
            // starts as ~3:1 above threshold and approaches the range limit asymptotically
            const double d = over > 0 && rng > 0.01 ? rng * (1.0 - std::exp (-0.667 * over / rng)) : 0.0;
            dynDb = dp * (want.range < 0 ? -d : d);
            total += dynDb;
        }
        else { dynDb = 0; env = 0; }

        if (std::abs (total) < 1.0e-6 && ! gain.moving() && dp <= 0.0)
        {
            if (! active) return;                                   // bit-transparent when idle
            active = false;
        }
        const bool same = active && lastF <= f && lastF >= f && lastQ <= qq && lastQ >= qq && lastG <= total && lastG >= total; // nothing moved: keep the filter
        const auto c = same ? lastC : designMatched (type, fs, f, total, qq); lastF = f; lastQ = qq; lastG = total; lastC = c;
        const int nf = route == 0 && R ? 2 : 1;
        if (! active && std::abs (total) >= 1.0e-6)
        {
            active = true;
            for (auto& b : flt) { b.reset(); b.snap (BiquadCoefs::identity()); }
        }
        if (same && route == 0) { for (int i = 0; i < n; ++i) L[i] = flt[0].processStatic (L[i]); if (R) for (int i = 0; i < n; ++i) R[i] = flt[1].processStatic (R[i]); return; }
        for (int k = 0; k < nf; ++k) flt[k].glideTo (c, n);
        if (route == 0 || ! R)
        {
            if (! (route == 2 && ! R)) // a mono channel has no side signal
            {
                for (int i = 0; i < n; ++i) L[i] = flt[0].process (L[i]);
                if (R) for (int i = 0; i < n; ++i) R[i] = flt[1].process (R[i]);
            }
        }
        else if (route == 1) for (int i = 0; i < n; ++i) { const double m = 0.5 * (L[i] + R[i]), d = flt[0].process (m) - m; L[i] += d; R[i] += d; }
        else                 for (int i = 0; i < n; ++i) { const double s = 0.5 * (L[i] - R[i]), d = flt[0].process (s) - s; L[i] += d; R[i] -= d; }
        for (int k = 0; k < nf; ++k) flt[k].endGlide();
    }
private:
    double fs = 48000; EqBandParams want; EqType type = EqType::bell; int route = 0; bool first = true, active = false;
    Glide freq, gain, q, depth; GlideBiquad flt[2]; Biquad det[2]; double env = 0, dynDb = 0, lastF = -1, lastQ = -1, lastG = 0; BiquadCoefs lastC;
};

/** Click-free high-pass (12/24 dB/oct Butterworth) or low-pass (12 dB/oct). */
class CutFilter
{
public:
    void prepare (double sampleRate, bool highPass) noexcept { fs = sampleRate; hp = highPass; freq.prepare (fs, 0.02); wet.prepare (fs, 0.008); steep.prepare (fs, 0.008); freq.snap (std::log (hp ? 30.0 : 18000.0)); wet.snap (0); steep.snap (0); reset(); }
    void reset() noexcept { for (auto& c : f) for (auto& b : c) b.reset(); }
    void set (bool on, double hz, bool slope24) noexcept { wet.set (on ? 1 : 0); freq.set (std::log (hz)); steep.set (slope24 ? 1 : 0); if (first) { first = false; snap(); } }
    void snap() noexcept { wet.snap (wet.target()); freq.snap (freq.target()); steep.snap (steep.target()); running = false; }
    void process (double* const* ch, int nch, int n) noexcept
    {
        const double w0 = wet.get(), w1 = wet.next(), s0 = steep.get(), s1 = steep.next();
        if (w0 <= 0 && w1 <= 0) { running = false; return; }
        const double hz = std::exp (freq.next());
        const bool still = running && lastHz <= hz && lastHz >= hz && w0 >= 1 && w1 >= 1 && s0 <= s1 && s0 >= s1; lastHz = hz;
        if (still && (s0 <= 0 || s0 >= 1)) // settled: only the sections that are heard
        {
            for (int cc = 0; cc < nch; ++cc) { double* x = ch[cc]; auto& b = f[cc]; if (s0 <= 0) for (int i = 0; i < n; ++i) x[i] = b[0].processStatic (x[i]); else for (int i = 0; i < n; ++i) x[i] = b[2].processStatic (b[1].processStatic (x[i])); }
            slept = true; return;
        }
        BiquadCoefs c[3]; // [0] the 12 dB/oct Butterworth section, [1]+[2] the two 24 dB/oct sections
        const double Q[3] = { 0.70710678, 0.54119610, 1.30656296 };
        for (int k = 0; k < 3; ++k) c[k] = hp ? designMatchedHighPass (fs, hz, Q[k]) : designMatchedLowPass (fs, hz, Q[k]);
        if (slept) { slept = false; for (auto& x : f) { if (s0 <= 0) { x[1].reset(); x[2].reset(); } else x[0].reset(); } } // the unheard sections restart; they fade in with the slope
        if (! running) { running = true; reset(); for (int k = 0; k < 3; ++k) for (auto& x : f) x[k].snap (c[k]); }
        for (int cc = 0; cc < nch; ++cc)
        {
            double* x = ch[cc];
            for (int k = 0; k < 3; ++k) f[cc][k].glideTo (c[k], n);
            for (int i = 0; i < n; ++i)
            {
                const double t = (i + 1.0) / n, w = w0 + (w1 - w0) * t, s = s0 + (s1 - s0) * t;
                const double y12 = f[cc][0].process (x[i]), y24 = f[cc][2].process (f[cc][1].process (x[i]));
                x[i] += w * (y12 + s * (y24 - y12) - x[i]);
            }
            for (int k = 0; k < 3; ++k) f[cc][k].endGlide();
        }
    }
private:
    double fs = 48000; bool hp = true, first = true, running = false, slept = false; double lastHz = -1; Glide freq, wet, steep; GlideBiquad f[2][3];
};
}
