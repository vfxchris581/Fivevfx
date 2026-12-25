// FIVE CLICK MIX — DSP core: non-linear section (exciter -> saturation -> clipper)
//
// All three stages share one oversampled block (4x up to 50 kHz, 2x up to 100 kHz), so a
// strip pays for the anti-alias filters once. When everything is off the signal goes
// through a plain delay of the same length: latency never changes while mixing.
#pragma once
#include "Dynamics.h"
#include "Oversampler.h"

namespace fcm
{
class ColorStage
{
public:
    struct Params { bool satOn = false; int type = 0; double drive = 6, mix = 1; bool exOn = false; double exFreq = 3500, exAmt = 0.2; bool clipOn = false; double clipCeil = -1, clipSoft = 0.4; };

    void prepare (double sampleRate, int channels, bool oversample)
    {
        fs = sampleRate; nch = channels;
        const int f = ! oversample ? 1 : fs <= 50000 ? 4 : fs <= 100000 ? 2 : 1;
        os.prepare (f, channels, kCtl); osr = fs * f; lat = os.getLatency();
        for (auto& d : dly) { d.prepare (lat + 1); d.setDelay (lat); }
        wet.prepare (fs); sat.prepare (osr); ex.prepare (osr); clip.prepare (osr);
        for (auto* g : { &drive, &mix, &amt, &ceil, &soft }) g->prepare (fs, 0.015);
        const double w = std::exp (-kTwoPi * 3200.0 / osr); emph = w;
        exC = msCoef (15, osr);
        for (auto& d : dc) d.prepare (osr, 4.0);
        reset();
    }
    void reset() noexcept { os.reset(); for (auto& d : dly) d.clear(); for (auto& d : dc) d.reset(); for (int c = 0; c < 2; ++c) { hp1[c].reset(); hp2[c].reset(); pre[c] = de[c] = exEnv[c] = 0; } warm = 0; }
    void set (const Params& p) noexcept
    {
        P = p; sat.set (p.satOn); ex.set (p.exOn); clip.set (p.clipOn);
        drive.set (p.drive); mix.set (p.mix); amt.set (p.exAmt); ceil.set (p.clipCeil); soft.set (p.clipSoft);
        const auto h = BiquadCoefs::highPass (osr, p.exFreq, 0.7071); for (int c = 0; c < 2; ++c) { hp1[c].setCoefs (h); hp2[c].setCoefs (h); }
        if (first) { first = false; snap(); wet.v = wet.t = (p.satOn || p.exOn || p.clipOn) ? 1 : 0; wet.first = false; }
    }
    void snap() noexcept { for (auto* g : { &drive, &mix, &amt, &ceil, &soft }) g->snap (g->target()); sat.snap(); ex.snap(); clip.snap(); wet.v = wet.t = (P.satOn || P.exOn || P.clipOn) ? 1 : 0; warm = 1 << 20; }
    int latency() const noexcept { return lat; }
    double clipDb() const noexcept { return clipMeter; }

    static inline double saturate (int type, double u) noexcept
    {
        switch (type)
        {
            case 1: { constexpr double b = 0.25, tb = 0.24491866240370913, k = 1.0 / (1.0 - tb * tb); return (std::tanh (u + b) - tb) * k; } // tube: asymmetric
            case 2: return u / std::sqrt (1.0 + u * u);                                                                                     // console: soft algebraic
            default: return std::tanh (u);                                                                                                  // tape (with emphasis)
        }
    }

    void process (double* const* io, int n) noexcept
    {
        const bool any = P.satOn || P.exOn || P.clipOn || ! sat.idle() || ! ex.idle() || ! clip.idle();
        const double d0 = drive.get(), d1 = drive.next(), m0 = mix.get(), m1 = mix.next(), a0 = amt.get(), a1 = amt.next(),
                     c = fastDbToGain (ceil.next()), s = soft.next();
        if (! any && wet.v <= 0)
        {
            for (int ch = 0; ch < nch; ++ch) for (int i = 0; i < n; ++i) io[ch][i] = dly[ch].process (io[ch][i]);
            warm = 0; clipMeter = 0; wet.t = 0; wet.first = false; return;
        }
        if (warm == 0) { os.reset(); }
        warm += n; wet.first = false;
        wet.t = any && warm > 4 * lat ? 1 : (any ? wet.v : 0);          // let the filters fill before fading in
        const int f = os.getFactor(), N = n * f;
        const double knee = 1.0 - 0.85 * s, ik = 1.0 / std::max (0.02, 1.0 - knee);
        double maxClip = 0;
        const Fade s0 = sat, e0 = ex, cl0 = clip;
        for (int ch = 0; ch < nch; ++ch)
        {
            sat = s0; ex = e0; clip = cl0;                              // identical fades on both channels
            double* x = os.up (ch, io[ch], n);
            const double is = 1.0 / N;
            const bool doEx = ! ex.idle(), doSat = ! sat.idle(), doClip = ! clip.idle();
            if (doEx) for (int i = 0; i < N; ++i)
            {
                // harmonics of the band above "freq", normalised by its own envelope: the
                // generated 2nd + 3rd harmonic follow the playing level instead of a threshold
                const double h = hp1[ch].process (x[i]), ah = std::abs (h);
                exEnv[ch] = ah > exEnv[ch] ? ah : ah + exC * (exEnv[ch] - ah);
                const double u = exEnv[ch] > 1e-7 ? h / exEnv[ch] : 0.0;
                const double harm = exEnv[ch] * (0.6 * (2 * u * u - 1) + 0.4 * (4 * u * u * u - 3 * u));
                const double am = a0 + (a1 - a0) * i * is;
                x[i] += am * am * 0.5 * ex.next() * hp2[ch].process (harm);
            }
            if (doSat) for (int i = 0; i < N; ++i)
            {
                const double t = i * is, g = fastDbToGain (d0 + (d1 - d0) * t), in = x[i];
                double y;
                if (P.type == 0)
                {   // first-order high-frequency emphasis into the curve and its exact inverse after it
                    const double e = in + 1.0 * (in - pre[ch]);         // y[n] = 2x[n] - lp-ish history
                    pre[ch] = in + emph * (pre[ch] - in);
                    y = saturate (0, g * 0.5 * e) / (0.5 * g);
                    // inverse of e = 2x - p, p = (1-w)x + w p'  ->  solve for x
                    const double xr = (y + de[ch]) * 0.5; de[ch] = xr + emph * (de[ch] - xr); y = xr;
                }
                else { y = saturate (P.type, g * in) / g; if (P.type == 1) y = dc[ch].process (y); }
                x[i] = in + sat.next() * (m0 + (m1 - m0) * t) * (y - in);
            }
            if (doClip) for (int i = 0; i < N; ++i)
            {
                const double u = std::abs (x[i]) / c;
                if (u > knee)
                {
                    const double y = knee + (1.0 - knee) * std::tanh ((u - knee) * ik), k = 1.0 + clip.v * (y / u - 1.0);
                    if (u / y > maxClip) maxClip = u / y;
                    x[i] *= k;
                }
                clip.next();
            }
            double tmp[kCtl]; os.down (ch, tmp, n);
            Fade w = wet;
            for (int i = 0; i < n; ++i) { const double dry = dly[ch].process (io[ch][i]); io[ch][i] = dry + w.next() * (tmp[i] - dry); }
            if (ch == nch - 1) wet = w;
        }
        clipMeter = maxClip > 1 ? fastGainToDb (maxClip) : 0;
    }
private:
    double fs = 48000, osr = 192000; int nch = 2, lat = 0; long warm = 0; Params P; Oversampler os; DelayLine dly[2]; Fade wet, sat, ex, clip;
    Glide drive, mix, amt, ceil, soft; Biquad hp1[2], hp2[2]; DcBlocker dc[2]; double pre[2] {}, de[2] {}, exEnv[2] {}, emph = 0, exC = 0, clipMeter = 0; bool first = true;
};

/** Mid/side width with a phase-coherent "mono below" crossover on the side signal. */
class Imager
{
public:
    void prepare (double sampleRate) noexcept { fs = sampleRate; width.prepare (fs, 0.015); mono.prepare (fs, 0.02); wet.prepare (fs, 0.01); width.snap (1); mono.snap (std::log (20.0)); wet.snap (0); hp.reset(); }
    void reset() noexcept { hp.reset(); }
    void set (bool on, double w, double monoHz) noexcept { width.set (on ? w : 1.0); wet.set (on && monoHz > 21 ? 1 : 0); mono.set (std::log (monoHz)); if (first) { first = false; snap(); } }
    void snap() noexcept { width.snap (width.target()); wet.snap (wet.target()); mono.snap (mono.target()); }
    void process (double* L, double* R, int n) noexcept
    {
        const double w0 = width.get(), w1 = width.next(), m0 = wet.get(), m1 = wet.next();
        if (w0 == 1.0 && w1 == 1.0 && m0 <= 0 && m1 <= 0) return;
        hp.setCoefs (BiquadCoefs::highPass (fs, std::exp (mono.next()), 0.7071));
        for (int i = 0; i < n; ++i)
        {
            const double t = (i + 1.0) / n; double m, s; lrToMs (L[i], R[i], m, s);
            s += (m0 + (m1 - m0) * t) * (hp.process (s) - s);
            s *= w0 + (w1 - w0) * t; msToLr (m, s, L[i], R[i]);
        }
    }
private:
    double fs = 48000; Glide width, mono, wet; Biquad hp; bool first = true;
};
}
