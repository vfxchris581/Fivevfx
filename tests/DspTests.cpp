#include "TestKit.h"
#include <chrono>
#include "dsp/ChannelStrip.h"
#include "dsp/Limiter.h"
#include "dsp/LoudnessMeter.h"
#include "dsp/Resampler.h"
#include "dsp/SpaceFx.h"
#include "dsp/TruePeak.h"
using namespace fcm; using namespace tk;

static const double kRates[] = { 44100, 48000, 88200, 96000, 176400, 192000 };
static void runStrip (ChannelStrip& s, const ParamSet& p, V& l, V* r = nullptr, const V* key = nullptr, int block = 128)
{
    for (size_t o = 0; o < l.size(); o += (size_t) block)
    {
        const int n = (int) std::min ((size_t) block, l.size() - o);
        s.process (l.data() + o, r ? r->data() + o : nullptr, n, key ? key->data() + o : nullptr, nullptr, p);
    }
}
static void flatStrip (ParamSet& p) { for (int b = 0; b < kEqBands; ++b) p.set (sp::eq (b, sp::eGain), 0); }

TEST (fastmath)
{
    double e1 = 0, e2 = 0;
    for (double x = 1e-7; x < 10; x *= 1.0137) { e1 = std::max (e1, std::abs (fastGainToDb (x) - 20 * std::log10 (x))); e2 = std::max (e2, std::abs (20 * std::log10 (fastDbToGain (20 * std::log10 (x)) / x))); }
    below ("fast log error", e1, 1e-5, "dB"); below ("fast exp error", e2, 1e-5, "dB");
}

TEST (eq_response)
{
    for (double fs : kRates)
    {
        double worst = 0, wf = 0, wg = 0; int wt = 0;
        for (int t = 0; t < 3; ++t) for (double f0 : { 50.0, 400.0, 3000.0, 10000.0, 16000.0 }) for (double g : { -12.0, -4.0, 6.0, 12.0 }) for (double q : { 0.707, 2.0 })
        {
            if (t && q > 1) continue;
            const auto c = designMatched ((EqType) t, fs, f0, g, q); const auto a = AnalogBiquad::make ((EqType) t, g, q);
            for (double f = 20; f <= 20000; f *= 1.06) { const double e = std::abs (biquadMagDb (c, fs, f) - powerToDb (a.magSq (f / f0))); if (e > worst) { worst = e; wf = f; wg = f0; wt = t; } }
        }
        char b[160]; std::snprintf (b, 160, "%.1f kHz: worst error vs analog EQ, 20 Hz-20 kHz [type %d f0 %.0f at %.0f Hz]", fs / 1000, wt, wg, wf);
        below (b, worst, fs < 50000 ? 1.0 : 0.3, "dB");
    }
    // the processed audio really follows the design
    const double fs = 48000; ParamSet p (sp::layout()); p.set (sp::eq (2, sp::eGain), 6); p.set (sp::eq (2, sp::eFreq), 1000);
    ChannelStrip s; s.prepare (fs, 1); auto x = sine (fs, 1000, 0.1, 48000); runStrip (s, p, x);
    near ("bell +6 dB @1 kHz through the strip", db (tone (x, fs, 1000, 24000, 48000) / 0.1), 6.0, 0.01, "dB");
}

TEST (cut_filters)
{
    for (double fs : { 44100.0, 96000.0 })
    {
        const auto h = designMatchedHighPass (fs, 100, 0.70710678);
        near ("HP -3 dB point", biquadMagDb (h, fs, 100), -3.01, 0.05, "dB"); near ("HP slope per octave", biquadMagDb (h, fs, 25) - biquadMagDb (h, fs, 12.5), 12.0, 0.2, "dB");
        const auto l = designMatchedLowPass (fs, 8000, 0.70710678); near ("LP -3 dB point", biquadMagDb (l, fs, 8000), -3.01, 0.05, "dB");
    }
}

TEST (strip_transparency)
{
    for (double fs : kRates)
    {
        ParamSet p (sp::layout()); flatStrip (p); ChannelStrip s; s.prepare (fs, 2); Rng r; V l (20000), rr (20000); for (auto& v : l) v = 0.5 * r(); for (auto& v : rr) v = 0.5 * r();
        const V l0 = l, r0 = rr; runStrip (s, p, l, &rr); double e = 0; const int d = s.latency();
        for (size_t i = (size_t) d; i < l.size(); ++i) e = std::max ({ e, std::abs (l[i] - l0[i - (size_t) d]), std::abs (rr[i] - r0[i - (size_t) d]) });
        char b[100]; std::snprintf (b, 100, "%.1f kHz default strip is bit-transparent (latency %d)", fs / 1000, d); check (e == 0, b, e);
    }
    // saturation path latency matches the reported latency: near-linear drive must null closely
    for (double fs : { 44100.0, 48000.0, 96000.0 })
    {
        ParamSet p (sp::layout()); p.set (sp::clipOn, 1); p.set (sp::clipCeil, 0); p.set (sp::clipSoft, 0); ChannelStrip s; s.prepare (fs, 1); auto x = sine (fs, 997, 0.25, 48000); const V x0 = x; runStrip (s, p, x);
        double e = 0; const int d = s.latency(); for (int i = 20000; i < 40000; ++i) e = std::max (e, std::abs (x[(size_t) i] - x0[(size_t) (i - d)])); below ("oversampled path null, aligned to the reported latency", db (e / 0.25), -100, "dB");
    }
}

TEST (oversampler_response)
{
    for (double fs : { 44100.0, 48000.0 })
    {
        Oversampler o; o.prepare (4, 1, 32); double lo = 0, hi = 0;
        for (double f : { 100.0, 5000.0, 15000.0, 19000.0, 20000.0 })
        { auto x = sine (fs, f, 1, 16000); for (int i = 0; i < 16000; i += 32) { o.up (0, x.data() + i, 32); o.down (0, x.data() + i, 32); } const double g = db (tone (x, fs, f, 4000, 16000)); lo = std::min (lo, g); hi = std::max (hi, g); }
        below ("4x up/down ripple to 20 kHz", hi - lo, 0.01, "dB");
    }
}

TEST (saturation_aliasing)
{
    // 9.7 kHz at high drive: every non-harmonic product is aliasing
    const double fs = 48000, f = 9701; const int N = 48000;
    for (int type = 0; type < 3; ++type)
    {
        double res[2];
        for (int os = 0; os < 2; ++os)
        {
            ParamSet p (sp::layout()); p.set (sp::satOn, 1); p.set (sp::satType, (float) type); p.set (sp::satDrive, 12);
            ChannelStrip s; s.prepare (fs, 1, os == 1); auto x = sine (fs, f, 0.4, 2 * N); runStrip (s, p, x);
            const double fund = tone (x, fs, f, N, 2 * N); double al = 0;
            for (int h = 2; h < 60; ++h) { double a = std::fmod (h * f, fs); if (a > fs / 2) a = fs - a; if (h * f < fs / 2) continue; al = std::max (al, tone (x, fs, a, N, 2 * N)); }
            res[os] = db (al / fund);
        }
        const char* nm[3] = { "tape", "tube", "console" };
        below (std::string (nm[type]) + ": worst alias, 4x oversampled", res[1], -60, "dB"); below (std::string (nm[type]) + ": oversampling gain vs 1x", res[1] - res[0], -20, "dB");
    }
}

TEST (saturation_character)
{
    const double fs = 48000; const int N = 48000;
    for (int type = 0; type < 3; ++type)
    {
        ParamSet p (sp::layout()); p.set (sp::satOn, 1); p.set (sp::satType, (float) type); p.set (sp::satDrive, 12); ChannelStrip s; s.prepare (fs, 1); auto x = sine (fs, 500, 0.25, 2 * N); runStrip (s, p, x);
        const double a1 = tone (x, fs, 500, N, 2 * N), a2 = tone (x, fs, 1000, N, 2 * N), a3 = tone (x, fs, 1500, N, 2 * N);
        const char* nm[3] = { "tape", "tube", "console" };
        check (a3 / a1 > 0.001, std::string (nm[type]) + " produces 3rd harmonic", db (a3 / a1), "dBc"); check (type == 1 ? db (a2 / a1) > -50 : db (a2 / a1) < -90, std::string (nm[type]) + (type == 1 ? " produces 2nd harmonic" : " is symmetric (no 2nd)"), db (a2 / a1), "dBc");
        ChannelStrip q; q.prepare (fs, 1); auto y = sine (fs, 500, 0.001, 2 * N); runStrip (q, p, y); near ("  small-signal gain stays at unity", db (tone (y, fs, 500, N, 2 * N) / 0.001), 0, 0.05, "dB");
    }
    ParamSet p (sp::layout()); p.set (sp::exOn, 1); p.set (sp::exAmount, 60); p.set (sp::exFreq, 2000); ChannelStrip s; s.prepare (fs, 1); auto x = sine (fs, 3000, 0.1, 2 * N); runStrip (s, p, x);
    check (db (tone (x, fs, 6000, N, 2 * N) / 0.1) > -40, "exciter generates 2nd harmonic above its corner", db (tone (x, fs, 6000, N, 2 * N) / 0.1), "dBc");
}

TEST (clean_path_distortion)
{
    const double fs = 48000; const int N = 48000; ParamSet p (sp::layout());
    p.set (sp::hpOn, 1); p.set (sp::eq (1, sp::eGain), -4); p.set (sp::eq (4, sp::eGain), 3); p.set (sp::imgOn, 1); p.set (sp::imgWidth, 120);
    ChannelStrip s; s.prepare (fs, 1); auto x = sine (fs, 1000, 0.5, 2 * N); runStrip (s, p, x); double h = 0; const double a = tone (x, fs, 1000, N, 2 * N); for (int k = 2; k < 20; ++k) { const double t = tone (x, fs, 1000.0 * k, N, 2 * N); h += t * t; }
    below ("THD of the EQ/filter path", db (std::sqrt (h) / a), -140, "dB");
    V z ((size_t) N, 0.0); ChannelStrip q; q.prepare (fs, 1); p.set (sp::compOn, 1); p.set (sp::satOn, 1); runStrip (q, p, z); below ("idle noise with comp + saturation on", db (rms (z, N / 2, N)), -200, "dBFS");
}

TEST (compressor)
{
    const double fs = 48000; const int N = 96000;
    for (double lvl : { -30.0, -10.0, 0.0 })
    {
        ParamSet p (sp::layout()); p.set (sp::compOn, 1); p.set (sp::compThr, -20); p.set (sp::compRatio, 4); p.set (sp::compKnee, 0); p.set (sp::compRms, 1); p.set (sp::compAuto, 0); p.set (sp::compRel, 400); ChannelStrip s; s.prepare (fs, 1); auto x = sine (fs, 1000, dbToGain (lvl), N); runStrip (s, p, x);
        const double want = lvl > -20 ? -20 + (lvl + 20) / 4 : lvl; near ("4:1 @ -20 dB static curve", db (tone (x, fs, 1000, N / 2, N)), want, 0.15, "dB");
    }
    ParamSet p (sp::layout()); p.set (sp::compOn, 1); p.set (sp::compThr, -20); p.set (sp::compRatio, 20); p.set (sp::compKnee, 0); p.set (sp::compAtt, 20); p.set (sp::compRel, 200); p.set (sp::compAuto, 0);
    ChannelStrip s; s.prepare (fs, 1); V x ((size_t) N); for (int i = 0; i < N; ++i) x[(size_t) i] = (i > 24000 ? 1.0 : 0.05) * (i & 1 ? 1 : -1); runStrip (s, p, x);
    const int t0 = 24001 + s.latency(); const double tgt = 19.0; int t = 0; while (t < 20000 && -db (std::abs (x[(size_t) (t0 + t)])) < 0.632 * tgt) ++t; near ("attack: 63 % of the gain reduction after 20 ms", t / fs * 1000, 20, 1.0, "ms");
    ParamSet w (sp::layout()); w.set (sp::compOn, 1); w.set (sp::compThr, -40); w.set (sp::compMix, 0); ChannelStrip d; d.prepare (fs, 1); auto y = sine (fs, 300, 0.5, N); const V y0 = y; runStrip (d, w, y); double e = 0; for (int i = 5000; i < N; ++i) e = std::max (e, std::abs (y[(size_t) i] - y0[(size_t) (i - d.latency())])); below ("mix 0 % is dry", e, 1e-12);
}

TEST (gate)
{
    const double fs = 48000; const int N = 96000; ParamSet p (sp::layout()); p.set (sp::gateOn, 1); p.set (sp::gateThr, -40); p.set (sp::gateRange, 60);
    ChannelStrip s; s.prepare (fs, 1); auto q = sine (fs, 500, dbToGain (-60), N); runStrip (s, p, q); near ("closed gate attenuates by its range", db (tone (q, fs, 500, N / 2, N)), -120, 0.1, "dB");
    ChannelStrip t; t.prepare (fs, 1); auto l = sine (fs, 500, dbToGain (-20), N); runStrip (t, p, l); near ("open gate is unity", db (tone (l, fs, 500, N / 2, N)), -20, 0.01, "dB");
}

TEST (multiband)
{
    const double fs = 48000; const int N = 48000; double lo = 0, hi = 0; ParamSet p (sp::layout()); p.set (sp::mbOn, 1); for (int b = 0; b < 3; ++b) p.set (sp::mbThrL + 3 * b, 0);
    for (double f = 25; f < 20000; f *= 1.5) { ChannelStrip s; s.prepare (fs, 1); auto x = sine (fs, f, 0.1, N); runStrip (s, p, x); const double g = db (tone (x, fs, f, N / 2, N) / 0.1); lo = std::min (lo, g); hi = std::max (hi, g); }
    below ("3-band crossover sums flat", hi - lo, 0.02, "dB");
    p.set (sp::mbThrL, -40); p.set (sp::mbRatL, 10); ChannelStrip s; s.prepare (fs, 1); auto x = sine (fs, 60, 0.3, N); const auto k = sine (fs, 1500, 0.1, N); for (int i = 0; i < N; ++i) x[(size_t) i] += k[(size_t) i]; runStrip (s, p, x);
    below ("low band compressed", db (tone (x, fs, 60, N / 2, N) / 0.3), -15, "dB"); near ("mid band untouched by the low band", db (tone (x, fs, 1500, N / 2, N) / 0.1), 0, 0.3, "dB");
}

TEST (dynamic_eq_and_ducker)
{
    const double fs = 48000; const int N = 96000; ParamSet p (sp::layout()); p.set (sp::eq (3, sp::eDynOn), 1); p.set (sp::eq (3, sp::eFreq), 3000); p.set (sp::eq (3, sp::eQ), 1.5f); p.set (sp::eq (3, sp::eDynThr), -30); p.set (sp::eq (3, sp::eDynRange), -8);
    ChannelStrip a; a.prepare (fs, 1); auto x = sine (fs, 3000, dbToGain (-45), N); runStrip (a, p, x); near ("dynamic EQ idle below threshold", db (tone (x, fs, 3000, N / 2, N)), -45, 0.05, "dB");
    ChannelStrip b; b.prepare (fs, 1); auto y = sine (fs, 3000, dbToGain (-6), N); runStrip (b, p, y); near ("dynamic EQ cuts near its range when loud", db (tone (y, fs, 3000, N / 2, N)) + 6, -7, 1.0, "dB");
    ParamSet d (sp::layout()); d.set (sp::duckOn, 1); d.set (sp::duckFreq, 60); d.set (sp::duckRange, -8); d.set (sp::duckThr, -30);
    ChannelStrip k; k.prepare (fs, 1); auto bass = sine (fs, 60, 0.2, N), hi = sine (fs, 900, 0.2, N); V key ((size_t) N, 0.0); for (int i = N / 2; i < N; ++i) key[(size_t) i] = 0.7 * std::sin (kTwoPi * 60 * i / fs);
    V mix = bass; for (int i = 0; i < N; ++i) mix[(size_t) i] += hi[(size_t) i]; runStrip (k, d, mix, nullptr, &key);
    near ("ducker: bass untouched without kick", db (tone (mix, fs, 60, N / 4, N / 2) / 0.2), 0, 0.05, "dB"); below ("ducker: 60 Hz ducked while kick plays", db (tone (mix, fs, 60, N * 3 / 4, N) / 0.2), -5, "dB"); near ("ducker: 900 Hz unaffected", db (tone (mix, fs, 900, N * 3 / 4, N) / 0.2), 0, 0.2, "dB");
}

TEST (deesser_transient)
{
    const double fs = 48000; const int N = 96000; Rng r; ParamSet p (sp::layout()); p.set (sp::deOn, 1); p.set (sp::deRange, 10);
    ChannelStrip s; s.prepare (fs, 1); auto v = sine (fs, 300, 0.3, N); const V v0 = v; runStrip (s, p, v); near ("de-esser ignores a vowel", db (tone (v, fs, 300, N / 2, N) / 0.3), 0, 0.05, "dB");
    ChannelStrip t; t.prepare (fs, 1); auto e = sine (fs, 8000, 0.1, N); runStrip (t, p, e); below ("de-esser reduces sibilance", db (tone (e, fs, 8000, N / 2, N) / 0.1), -6, "dB");
    auto hit = [&] (float a, float su) { ParamSet q (sp::layout()); q.set (sp::trOn, 1); q.set (sp::trAttack, a); q.set (sp::trSustain, su); ChannelStrip c; c.prepare (fs, 1); V x (48000, 0.0); for (int i = 0; i < 38400; ++i) x[(size_t) (i + 9600)] = 0.3 * std::exp (-i / 4800.0) * std::sin (0.05 * i + 1); runStrip (c, q, x); double pk = 0; for (auto q2 : x) pk = std::max (pk, std::abs (q2)); return std::pair<double, double> (db (pk), db (rms (x, 20000, 30000))); };
    const auto n = hit (0, 0), a = hit (100, 0), u = hit (0, 100); check (a.first - n.first > 2.5, "transient attack raises the hit", a.first - n.first, "dB"); check (u.second - n.second > 3, "sustain raises the tail", u.second - n.second, "dB"); (void) r;
}

TEST (clipper_limiter)
{
    const double fs = 48000; const int N = 96000; ParamSet p (sp::layout()); p.set (sp::clipOn, 1); p.set (sp::clipCeil, -6);
    ChannelStrip s; s.prepare (fs, 1); auto x = sine (fs, 200, 1.0, N); runStrip (s, p, x); double pk = 0; for (int i = N / 2; i < N; ++i) pk = std::max (pk, std::abs (x[(size_t) i])); below ("clipper holds -6 dB ceiling", db (pk), -5.8, "dB");
    for (double r : kRates)
    {
        LookaheadLimiter lim; lim.setCeilingDb (-1); lim.prepare (r, 3); lim.reset(); Rng g; const int M = (int) r * 2; V l ((size_t) M), q ((size_t) M); for (int i = 0; i < M; ++i) { l[(size_t) i] = 1.8 * std::sin (kTwoPi * i / 4.0 + 0.785) * (i % 9000 < 4000 ? 1 : 0.2) + 0.6 * g(); q[(size_t) i] = 1.5 * g(); }
        for (int o = 0; o < M; o += 256) lim.process (l.data() + o, q.data() + o, std::min (256, M - o));
        TruePeakDetector t; t.prepare (r); double tp = 0; for (int i = 0; i < M; ++i) tp = std::max (tp, t.process (l[(size_t) i]));
        char b[80]; std::snprintf (b, 80, "limiter true peak at %.1f kHz, ceiling -1 dBTP", r / 1000); below (b, db (tp), -0.95, "dBTP");
    }
}

TEST (truepeak_loudness_resample)
{
    TruePeakDetector t; t.prepare (48000); double pk = 0; for (int i = 0; i < 9600; ++i) pk = std::max (pk, t.process (0.5 * std::sin (kTwoPi * i / 4.0 + kPi / 4))); near ("fs/4 sine, 45 deg phase: true peak", db (pk), -6.02, 0.1, "dBTP");
    LoudnessMeter m; m.prepare (48000); auto x = sine (48000, 997, 1, 48000 * 5), z = V (48000 * 5, 0.0); m.process (x.data(), z.data(), (int) x.size()); near ("BS.1770: 0 dBFS 997 Hz in one channel", m.getIntegrated(), -3.01, 0.05, "LUFS");
    for (auto q : { std::pair<double, double> (44100, 48000), { 48000, 44100 }, { 96000, 44100 } })
    {
        SincResampler r (q.first, q.second); auto in = sine (q.first, 1000, 0.5, (int) q.first); auto out = r.process (in.data(), in.size()); const int n = (int) out.size(); double e = 0; for (int i = n / 4; i < n * 3 / 4; ++i) e = std::max (e, std::abs (out[(size_t) i] - 0.5 * std::sin (kTwoPi * 1000 * i / q.second)));
        below ("resampler error", db (e / 0.5), -100, "dB");
    }
}

TEST (reverb_delay)
{
    const double fs = 48000; ParamSet p (rp::layout()); p.set (rp::decay, 2.0f); p.set (rp::mod, 0); p.set (rp::predelay, 0); Reverb r; r.prepare (fs); const int N = 48000 * 4; V l ((size_t) N, 0.0), q ((size_t) N, 0.0); l[0] = q[0] = 1; for (int o = 0; o < N; o += 256) r.process (l.data() + o, q.data() + o, 256, p);
    // T60 of the mid band via a 500-1000 Hz filtered energy slope
    Biquad b1, b2; b1.setCoefs (detectorBandPass (fs, 700, 1)); V f ((size_t) N); for (int i = 0; i < N; ++i) f[(size_t) i] = b1.process (l[(size_t) i]);
    const double e1 = db (rms (f, 14400, 24000)), e2 = db (rms (f, 62400, 72000)); near ("reverb mid-band T60 for a 2.0 s setting", 60.0 / (e1 - e2), 2.0, 0.25, "s");
    double c = 0, a = 0, d = 0; for (int i = 5000; i < 90000; ++i) { c += l[(size_t) i] * q[(size_t) i]; a += l[(size_t) i] * l[(size_t) i]; d += q[(size_t) i] * q[(size_t) i]; } below ("reverb tail L/R correlation", std::abs (c / std::sqrt (a * d)), 0.25);
    ParamSet y (dp::layout()); y.set (dp::timeMs, 250); y.set (dp::pingPong, 0); y.set (dp::width, 100); StereoDelay s; s.prepare (fs); V u (48000, 0.0), v (48000, 0.0); u[0] = 1; for (int o = 0; o < 48000; o += 250) s.process (u.data() + o, v.data() + o, 250, y); int at = 0; double m = 0; for (int i = 0; i < 20000; ++i) if (std::abs (u[(size_t) i]) > m) { m = std::abs (u[(size_t) i]); at = i; } near ("delay echo position for 250 ms", at / 48.0, 250, 0.1, "ms");
}

TEST (parameter_clicks)
{
    // jump every gain-type parameter while a pure tone plays; energy far above the tone reveals clicks
    const double fs = 48000; const int N = 96000; struct J { int id; float a, b; const char* n; };
    for (auto j : { J { sp::trim, 0, 12, "trim" }, J { sp::outGain, 0, -20, "output" }, J { sp::eq (2, sp::eGain), 0, 15, "EQ gain" }, J { sp::eq (2, sp::eFreq), 200, 4000, "EQ freq" }, J { sp::hpOn, 0, 1, "HP switch" }, J { sp::compOn, 0, 1, "compressor switch" }, J { sp::satOn, 0, 1, "saturation switch" }, J { sp::mbOn, 0, 1, "multiband switch" }, J { sp::phase, 0, 1, "polarity" }, J { sp::eq (2, sp::eType), 0, 1, "EQ type" } })
    {
        ParamSet p (sp::layout()); p.set (sp::eq (2, sp::eFreq), 200); if (j.id == sp::eq (2, sp::eFreq) || j.id == sp::eq (2, sp::eType)) p.set (sp::eq (2, sp::eGain), 6); p.set (j.id, j.a); ChannelStrip s; s.prepare (fs, 1); auto x = sine (fs, 200, 0.25, N);
        for (int o = 0; o < N; o += 128) { if (o == N / 2 / 128 * 128) p.set (j.id, j.b); s.process (x.data() + o, nullptr, std::min (128, N - o), nullptr, nullptr, p); }
        Biquad h[4]; double pk = 0; for (int k = 0; k < 4; ++k) h[k].setCoefs (BiquadCoefs::highPass (fs, 9000, 0.7)); for (int i = 0; i < N; ++i) { double v = x[(size_t) i]; for (auto& q : h) v = q.process (v); if (i > 20000) pk = std::max (pk, std::abs (v)); }
        below (std::string ("HF splash when changing ") + j.n, db (pk), -60, "dBFS");
    }
}

TEST (block_size_independence)
{
    ParamSet p (sp::layout()); p.set (sp::compOn, 1); p.set (sp::satOn, 1); p.set (sp::mbOn, 1); p.set (sp::hpOn, 1); Rng r; V x (30720); for (auto& v : x) v = 0.4 * r(); V a = x, b = x; ChannelStrip s, t; s.prepare (48000, 1); t.prepare (48000, 1); runStrip (s, p, a, nullptr, nullptr, 64); runStrip (t, p, b, nullptr, nullptr, 512); double e = 0; for (size_t i = 0; i < a.size(); ++i) e = std::max (e, std::abs (a[i] - b[i])); check (e == 0, "64 vs 512 sample buffers give identical audio", e);
}

TEST (robustness)
{
    Rng r; int bad = 0; double pk = 0; for (double fs : kRates) for (int k = 0; k < 40; ++k)
    {
        ParamSet p (sp::layout()); ChannelStrip s; s.prepare (fs, 2); V l (4096), q (4096);
        for (int z = 0; z < 4; ++z) { for (int i = 0; i < p.size(); ++i) p.set (i, p.layout()[(size_t) i].fromNorm ((float) (0.5 + 0.5 * r()))); p.set (sp::trim, 0); for (auto& v : l) v = r(); for (auto& v : q) v = r(); runStrip (s, p, l, &q, &l, 97); for (auto v : l) { if (! std::isfinite (v)) ++bad; pk = std::max (pk, std::abs (v)); } }
    }
    check (bad == 0, "960 random settings on noise: no NaN/Inf", bad); below ("... and no runaway level", db (pk), 120, "dB");
}

TEST (cpu)
{
    const double fs = 48000; const int N = 48000 * 4; Rng r; V x ((size_t) N), y ((size_t) N); for (auto& v : x) v = 0.3 * r(); y = x; ParamSet p (sp::layout()); p.set (sp::hpOn, 1); p.set (sp::compOn, 1); for (int b = 0; b < 4; ++b) p.set (sp::eq (b, sp::eGain), 3); 
    auto time = [&] (int ch) { ChannelStrip s; s.prepare (fs, ch); const auto t = std::chrono::steady_clock::now(); runStrip (s, p, x, ch == 2 ? &y : nullptr); return std::chrono::duration<double> (std::chrono::steady_clock::now() - t).count() / 4 * 100; };
    const double a = time (1); p.set (sp::satOn, 1); const double b = time (1), c = time (2); p.set (sp::mbOn, 1); p.set (sp::deOn, 1); p.set (sp::trOn, 1); p.set (sp::gateOn, 1); p.set (sp::exOn, 1); p.set (sp::clipOn, 1); const double d = time (2);
    std::printf ("  CPU per strip (%% of one core @48k): mono EQ+comp %.2f, +saturation %.2f, stereo %.2f, stereo everything on %.2f\n", a, b, c, d); check (d < 60, "worst-case strip is real-time", d, "%");
}
int main (int c, char** v) { return tk::run (c, v); }
