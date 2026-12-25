#include "Analysis.h"
#include "../dsp/LoudnessMeter.h"
#include "../dsp/MatchedFilter.h"
#include "../dsp/TruePeak.h"
#include "Fft.h"

namespace fcm
{
static double hzToErb (double f) { return 21.4 * std::log10 (1 + 0.00437 * f); }
static double erbToHz (double e) { return (std::pow (10.0, e / 21.4) - 1) / 0.00437; }
const BandLayout& bandLayout()
{
    static const BandLayout b = [] {
        BandLayout l {}; const double e0 = hzToErb (25), e1 = hzToErb (18500); const auto s = BiquadCoefs::kWeightShelf (48000), h = BiquadCoefs::kWeightHighPass (48000);
        for (int i = 0; i < kBands; ++i) { l.lo[i] = erbToHz (e0 + (e1 - e0) * i / kBands); l.hi[i] = erbToHz (e0 + (e1 - e0) * (i + 1) / kBands); l.mid[i] = std::sqrt (l.lo[i] * l.hi[i]); l.kWeight[i] = std::pow (10.0, 0.1 * (biquadMagDb (s, 48000, l.mid[i]) + biquadMagDb (h, 48000, l.mid[i]))); }
        return l; }();
    return b;
}
int bandForFreq (double hz) noexcept { const auto& l = bandLayout(); for (int i = 0; i < kBands; ++i) if (hz < l.hi[i]) return i; return kBands - 1; }

static double pct (std::vector<double> v, double p) { if (v.empty()) return -200; const size_t k = (size_t) std::lround (p * (double) (v.size() - 1)); std::nth_element (v.begin(), v.begin() + (std::ptrdiff_t) k, v.end()); return v[k]; }

TrackAnalysis analyseTrack (const AudioData& a, int64_t offset, const std::function<bool()>& cancelled)
{
    TrackAnalysis r; const double fs = a.sampleRate; const int64_t N = a.length; if (N < 1024 || a.channels < 1) return r;
    const float *L = a.ch[0], *R = a.channels > 1 ? a.ch[1] : nullptr; const auto& bl = bandLayout();

    // ---- level pass: 10 ms blocks, true peak, loudness, stereo ----
    const int hop = std::max (1, (int) std::lround (fs * 0.01)); const int nb = (int) (N / hop) + 1; std::vector<double> rmsDb ((size_t) nb, -200), pkDb ((size_t) nb, -200);
    LoudnessMeter lm; lm.prepare (fs); TruePeakDetector tpL, tpR; tpL.prepare (fs); tpR.prepare (fs);
    double pk = 0, tp = 0, dc = 0, mm = 0, ss = 0, lr = 0, ll = 0, rr = 0; std::vector<double> bufL ((size_t) hop), bufR ((size_t) hop);
    for (int b = 0; b < nb; ++b)
    {
        const int64_t s = (int64_t) b * hop; const int n = (int) std::min<int64_t> (hop, N - s); if (n <= 0) break; double e = 0, p = 0;
        for (int i = 0; i < n; ++i)
        {
            const double l = L[s + i], q = R ? R[s + i] : l; bufL[(size_t) i] = l; bufR[(size_t) i] = q; e += 0.5 * (l * l + q * q); p = std::max ({ p, std::abs (l), std::abs (q) }); dc += 0.5 * (l + q);
            const double m = 0.5 * (l + q), d = 0.5 * (l - q); mm += m * m; ss += d * d; lr += l * q; ll += l * l; rr += q * q;
        }
        lm.process (bufL.data(), bufR.data(), n); rmsDb[(size_t) b] = powerToDb (e / n); pkDb[(size_t) b] = gainToDb (p); pk = std::max (pk, p);
        if ((b & 1023) == 0 && cancelled && cancelled()) return r;
    }
    int tpBlocks = 0; for (int b = 0; b < nb && tpBlocks < 400; ++b) if (pkDb[(size_t) b] > gainToDb (pk) - 2.0) // only the loudest blocks can hold the true peak
    {
        ++tpBlocks; tpL.reset(); tpR.reset(); const int64_t s0 = std::max<int64_t> (0, (int64_t) b * hop - 64), s1 = std::min<int64_t> (N, (int64_t) (b + 1) * hop + 64);
        for (int64_t i = s0; i < s1; ++i) { tp = std::max (tp, i > s0 + 70 || s0 == 0 ? tpL.process (L[i]) : (tpL.process (L[i]), 0.0)); if (R) tp = std::max (tp, i > s0 + 70 || s0 == 0 ? tpR.process (R[i]) : (tpR.process (R[i]), 0.0)); }
    }
    r.peakDb = gainToDb (pk); r.truePeakDb = gainToDb (std::max (tp, pk)); r.dc = dc / (double) N; if (r.peakDb < -75) return r;
    r.silent = false; r.lufs = lm.getIntegrated(); if (! R) r.lufs -= 3.0103; // report mono files as one channel at the pan-law centre
    r.stereo = R != nullptr && powerToDb (ss) - powerToDb (mm) > -45; r.widthDb = R ? powerToDb (ss) - powerToDb (mm) : -100; r.correlation = R && ll > 0 && rr > 0 ? lr / std::sqrt (ll * rr) : 1;
    double top = pct (rmsDb, 0.995); const double gate = std::max (top - 32.0, -72.0); std::vector<double> act, actPk; std::vector<char> on ((size_t) nb, 0);
    for (int b = 0; b < nb; ++b) if (rmsDb[(size_t) b] > gate) { act.push_back (rmsDb[(size_t) b]); actPk.push_back (pkDb[(size_t) b]); on[(size_t) b] = 1; }
    if (act.empty()) { r.silent = true; return r; }
    r.levelP50 = pct (act, 0.5); r.levelP95 = pct (act, 0.95); r.rangeDb = r.levelP95 - pct (act, 0.1); { double e = 0; for (double d : act) e += std::pow (10.0, d * 0.1); r.crestDb = r.peakDb - powerToDb (e / (double) act.size()); }
    { std::vector<double> q; for (int b = 0; b < nb; ++b) if (! on[(size_t) b] && rmsDb[(size_t) b] > -140) q.push_back (rmsDb[(size_t) b]); r.noiseFloorDb = q.size() > 50 ? pct (q, 0.5) : -200; }
    { int k = 0; const int w = 40; for (int b = 0; b < nb; b += w) { bool any = false; for (int i = b; i < std::min (nb, b + w); ++i) any |= on[(size_t) i] != 0; k += any; } r.activeRatio = (double) k * w / nb; if (r.activeRatio > 1) r.activeRatio = 1; }

    // ---- transients: rise of the 10 ms level, decay to -20 dB ----
    r.onsetEnv.assign ((size_t) nb, 0.0f); std::vector<double> dec, attk, hits; int last = -100, count = 0;
    for (int b = 2; b < nb; ++b) { const double rise = std::max (rmsDb[(size_t) b], gate - 6) - std::max (std::min (rmsDb[(size_t) b - 1], rmsDb[(size_t) b - 2]), gate - 6); r.onsetEnv[(size_t) b] = (float) std::max (0.0, rise) * (rmsDb[(size_t) b] > gate ? 1.0f : 0.0f); }
    for (int b = 2; b < nb - 2; ++b) if (r.onsetEnv[(size_t) b] > 6 && b - last > 6 && rmsDb[(size_t) std::min (nb - 1, b + 1)] > top - 26)
    {
        last = b; ++count; int p = b; for (int i = b; i < std::min (nb, b + 6); ++i) if (rmsDb[(size_t) i] > rmsDb[(size_t) p]) p = i;
        int d = p; while (d < nb - 1 && rmsDb[(size_t) d] > rmsDb[(size_t) p] - 20 && d - p < 300) ++d;
        dec.push_back ((d - p) * 10.0); attk.push_back ((p - b + 1) * 10.0); hits.push_back (pkDb[(size_t) p]);
    }
    const double actSec = std::max (0.5, r.activeRatio * (double) N / fs); r.onsetRate = count / actSec; r.decayMs = dec.empty() ? 2000 : pct (dec, 0.5); r.attackMs = attk.empty() ? 200 : pct (attk, 0.5);
    r.peakP90 = hits.size() > 3 ? pct (hits, 0.75) : pct (actPk, 0.97); r.percussiveness = clampv (count / 4.0, 0.0, 1.0) * clampv ((600 - r.decayMs) / 500, 0.0, 1.0) * clampv ((r.crestDb - 8) / 10, 0.0, 1.0);

    // ---- spectral pass ----
    int fz = 1024; while (fz < fs * 0.07) fz <<= 1;
    const int fh = (int) std::lround (fs * 0.05); Fft fft (fz); std::vector<double> win ((size_t) fz); double wp = 0; for (int i = 0; i < fz; ++i) { win[(size_t) i] = 0.5 - 0.5 * std::cos (kTwoPi * i / fz); wp += win[(size_t) i] * win[(size_t) i]; }
    std::vector<int> bandOf ((size_t) fz / 2 + 1, -1); for (int k = 1; k <= fz / 2; ++k) { const double f = k * fs / fz; if (f >= bl.lo[0] && f < bl.hi[kBands - 1]) bandOf[(size_t) k] = bandForFreq (f); }
    // bands narrower than a bin borrow the nearest bin, scaled by width
    std::vector<int> nearBin (kBands, -1); { std::vector<int> cnt (kBands, 0); for (int k = 1; k <= fz / 2; ++k) if (bandOf[(size_t) k] >= 0) ++cnt[(size_t) bandOf[(size_t) k]]; for (int b = 0; b < kBands; ++b) if (! cnt[(size_t) b]) nearBin[(size_t) b] = std::max (1, (int) std::lround (bl.mid[b] * fz / fs)); }
    const int off100 = (int) std::lround ((double) offset / fs * 10); const int F = (int) (N / (2 * fh)) + 1; r.frames = off100 + F; r.map.assign ((size_t) r.frames * kBands, 0.0f);
    std::vector<std::complex<double>> x ((size_t) fz); std::vector<double> pw ((size_t) fz / 2 + 1), acc ((size_t) fz / 2 + 1, 0.0); std::array<double, kBands> lt {}; double nAct = 0, cN = 0, cD = 0, flat = 0; std::vector<double> sib; double sibSpec[64] {};
    std::vector<double> f0s; std::vector<double> clar; int f0Frames = 0, voicedFrames = 0; double odd = 0, even = 0; const int pitchEvery = std::max (2, (int) (N / fh / 1200));
    for (int f = 0; f < 2 * F; ++f)
    {
        const int64_t c = (int64_t) f * fh + fh / 2, s = c - fz / 2; const int blk = (int) std::min<int64_t> (nb - 1, c / hop); double e = 0;
        for (int i = 0; i < fz; ++i) { const int64_t q = s + i; const double v = q >= 0 && q < N ? (R ? 0.5 * (L[q] + R[q]) : L[q]) : 0.0, u = q >= 0 && q < N && R ? 0.5 * (L[q] - R[q]) : 0.0; x[(size_t) i] = { v * win[(size_t) i], u * win[(size_t) i] }; e += v * v + u * u; }
        if (e < 1e-10) continue;
        fft.forward (x); const double nrm = 2.0 / (wp * fz) ;
        for (int k = 1; k < fz / 2; ++k) pw[(size_t) k] = nrm * 0.5 * (std::norm (x[(size_t) k]) + std::norm (x[(size_t) (fz - k)])); // |M|^2 + |S|^2 via the packed transform
        float* m = r.map.data() + (size_t) (off100 + f / 2) * kBands; double B[kBands] {}; for (int k = 1; k < fz / 2; ++k) if (bandOf[(size_t) k] >= 0) B[bandOf[(size_t) k]] += pw[(size_t) k];
        for (int b = 0; b < kBands; ++b) if (nearBin[(size_t) b] > 0) B[b] = pw[(size_t) nearBin[(size_t) b]] * std::min (1.0, (bl.hi[b] - bl.lo[b]) * fz / fs);
        for (int b = 0; b < kBands; ++b) m[b] += (float) (0.5 * B[b]);
        const bool active = on[(size_t) blk] || on[(size_t) std::min (nb - 1, blk + 2)] || on[(size_t) std::max (0, blk - 2)]; if (! active) continue;
        ++nAct; double tot = 0, lg = 0; int lc = 0; for (int k = 1; k < fz / 2; ++k) { const double q = pw[(size_t) k]; acc[(size_t) k] += q; const double hz = k * fs / fz; if (hz > 60 && hz < 12000 && (k & 3) == 0) { lg += fastLog2 (q + 1e-20) * 0.6931471805599453; tot += q; ++lc; } if (hz < 16000 && (f & 1) == 0) { cN += std::sqrt (q) * hz; cD += std::sqrt (q); } }
        for (int b = 0; b < kBands; ++b) lt[(size_t) b] += B[b];
        if (tot > 0) flat += std::exp (lg / lc) / (tot / lc + 1e-20);
        double sb = 0, al = 0; for (int k = 1; k < fz / 2; ++k) { const double hz = k * fs / fz; if (hz > 150) al += pw[(size_t) k]; if (hz > 4500 && hz < 11000) { sb += pw[(size_t) k]; } } const double sr = powerToDb (sb + 1e-20) - powerToDb (al + 1e-20); sib.push_back (sr);
        if (sr > -6) for (int k = 1; k < fz / 2; ++k) { const double hz = k * fs / fz; if (hz > 4000 && hz < 12000) sibSpec[(int) ((hz - 4000) / 8000 * 63.9)] += pw[(size_t) k] / (sb + 1e-20); }

        if (f % pitchEvery == 0)
        {   // McLeod-style normalised autocorrelation from the power spectrum of the same frame
            for (int k = 0; k < fz; ++k) { const int q = k <= fz / 2 ? k : fz - k; const double hz = q * fs / fz; x[(size_t) k] = { q > 0 && q < fz / 2 && hz > 35 && hz < 3500 ? pw[(size_t) q] : 0.0, 0.0 }; }
            fft.forward (x); const double z = x[0].real(); ++f0Frames; const int lo = (int) (fs / 1100), hi = std::min (fz / 2 - 2, (int) (fs / 38)); auto ac = [&] (int q) { return x[(size_t) q].real() / (z * std::max (0.2, 1.0 - 1.1 * q / fz)); }; // window correction
            if (z > 0) { int q = lo; while (q < hi && ac (q) > 0.3 && ac (q) > ac (q + 1)) ++q; double best = 0; int at = 0; for (; q < hi; ++q) { const double v = ac (q); if (v > ac (q - 1) && v >= ac (q + 1) && v > best * 1.12) { best = v; at = q; } }
                if (at && best > 0.72) { ++voicedFrames; const double d = ac (at - 1) - 2 * best + ac (at + 1), sh = d < 0 ? 0.5 * (ac (at - 1) - ac (at + 1)) / d : 0; const double f0 = fs / (at + sh); f0s.push_back (69 + 12 * std::log2 (f0 / 440)); clar.push_back (f);
                    for (int h = 2; h < 8; ++h) { const int b = (int) std::lround (h * f0 * fz / fs); if (b + 1 < fz / 2) { const double v = pw[(size_t) b - 1] + pw[(size_t) b] + pw[(size_t) b + 1]; (h & 1 ? odd : even) += v; } } } }
        }
        if ((f & 127) == 0 && cancelled && cancelled()) { r.silent = true; return r; }
    }
    if (nAct < 1) { r.silent = true; return r; }
    for (int b = 0; b < kBands; ++b) r.ltas[(size_t) b] = (float) powerToDb (lt[(size_t) b] / nAct, -140);
    r.centroid = cD > 0 ? cN / cD : 0; r.flatness = flat / nAct; r.sibilanceDb = pct (sib, 0.95); { int k = 0; for (int i = 0; i < 64; ++i) if (sibSpec[i] > sibSpec[k]) k = i; if (sibSpec[k] > 0) r.sibilanceHz = 4000 + (k + 0.5) * 125; }
    { double t = 0, c = 0; for (double v : acc) t += v; for (int k = 1; k < fz / 2; ++k) { c += acc[(size_t) k]; if (c > 0.95 * t) { r.rolloff = k * fs / fz; break; } } }
    r.voiced = f0Frames ? (double) voicedFrames / f0Frames : 0; r.oddEven = even > 0 ? powerToDb (odd / even) : 0;
    if (f0s.size() > 4) { r.f0 = 440 * std::pow (2.0, (pct (f0s, 0.5) - 69) / 12); r.f0RangeSt = pct (f0s, 0.9) - pct (f0s, 0.1); double g = 0, c = 0; for (size_t i = 1; i < f0s.size(); ++i) if (clar[i] - clar[i - 1] < 1.5 * pitchEvery) { const double d = std::abs (f0s[i] - f0s[i - 1]); if (d < 3) { ++c; g += d > 0.12 && d < 2.5; } } r.glide = c > 8 ? g / c : 0; }

    // ---- high-resolution average spectrum: low fundamental and resonances ----
    { const int hz = 16384 * (fs > 50000 ? 2 : 1) * (fs > 100000 ? 2 : 1); Fft hf (hz); std::vector<std::complex<double>> y ((size_t) hz); std::vector<double> sp ((size_t) hz / 2, 0.0); const int64_t step = std::max<int64_t> (hz / 2, N / 40); std::vector<double> hw ((size_t) hz); for (int i = 0; i < hz; ++i) hw[(size_t) i] = 0.5 - 0.5 * std::cos (kTwoPi * i / hz);
        for (int64_t s = 0; s + hz / 4 < N; s += step) { if (! on[(size_t) std::min<int64_t> (nb - 1, (s + hz / 4) / hop)] && ! on[(size_t) std::min<int64_t> (nb - 1, (s + hz / 2) / hop)]) continue; for (int i = 0; i < hz; ++i) { const int64_t q = s + i; y[(size_t) i] = q < N ? (R ? 0.5 * (L[q] + R[q]) : L[q]) * hw[(size_t) i] : 0.0; } hf.forward (y); for (int k = 1; k < hz / 2; ++k) sp[(size_t) k] += std::norm (y[(size_t) k]); }
        const double bw = fs / hz; double bst = 0; for (int k = (int) (32 / bw); k * bw < 220; ++k) { const double v = sp[(size_t) k - 1] + sp[(size_t) k] + sp[(size_t) k + 1]; if (v > bst) { bst = v; r.lowPeakHz = k * bw; } }
        std::vector<double> d, base; const double st = std::pow (2.0, 1.0 / 24); std::vector<double> fr; for (double q = 120; q < 9000; q *= st) { double e = 0; int c = 0; for (int k = std::max (1, (int) (q / std::sqrt (st) / bw)); k * bw <= q * std::sqrt (st) && k < hz / 2; ++k) { e += sp[(size_t) k]; ++c; } fr.push_back (q); d.push_back (powerToDb (c ? e / c : 1e-20) ); }
        for (size_t i = 0; i < d.size(); ++i) { std::vector<double> nbh; for (int k = -24; k <= 24; ++k) if ((int) i + k >= 0 && (int) i + k < (int) d.size() && std::abs (k) > 3) nbh.push_back (d[(size_t) ((int) i + k)]); base.push_back (pct (nbh, 0.6)); }
        for (size_t i = 2; i + 2 < d.size(); ++i) if (d[i] >= d[i - 1] && d[i] > d[i + 1] && d[i] - base[i] > 7) { size_t a0 = i, b0 = i; while (a0 > 0 && d[a0] > d[i] - 3) --a0; while (b0 + 1 < d.size() && d[b0] > d[i] - 3) ++b0; r.resonances.push_back ({ fr[i], d[i] - base[i], clampv (fr[i] / std::max (1.0, fr[b0] - fr[a0]), 1.0, 10.0) }); }
        std::sort (r.resonances.begin(), r.resonances.end(), [] (auto& p, auto& q) { return p.excessDb > q.excessDb; }); if (r.resonances.size() > 6) r.resonances.resize (6); }

    // ---- loudness while playing, and the busiest stretch ----
    { std::vector<double> fl; for (int f = off100; f < r.frames; ++f) { double e = 0; for (int b = 0; b < kBands; ++b) e += r.frame (f)[b] * bl.kWeight[b]; fl.push_back (e); } auto v = fl; std::sort (v.begin(), v.end()); const double g = v.back() * std::pow (10.0, -1.6); double e = 0; int c = 0; // frames within 16 dB of the loudest
        std::vector<double> mom; for (size_t i = 0; i < fl.size(); ++i) { double s = 0; int k = 0; for (size_t j = i; j < std::min (fl.size(), i + 4); ++j) { s += fl[j]; ++k; } mom.push_back (s / k); } for (double m : mom) if (m > g) { e += m; ++c; }
        r.activeLufs = c ? -0.691 + powerToDb (e / c) + (R ? 3.0103 : 0.0) : r.lufs; // the map holds the mean of L and R power; mono sits at the -3 dB pan centre
        const int w = std::min ((int) fl.size(), 120); double s = 0, bst = -1; int at = 0; for (int i = 0; i < (int) fl.size(); ++i) { s += std::sqrt (fl[(size_t) i]); if (i >= w) s -= std::sqrt (fl[(size_t) (i - w)]); if (i >= w - 1 && s > bst) { bst = s; at = i - w + 1; } }
        r.bestStart = (int64_t) (at * 0.1 * fs); r.bestLength = std::min<int64_t> (N - r.bestStart, (int64_t) (w * 0.1 * fs)); }
    return r;
}

double estimateTempo (const std::vector<std::pair<const TrackAnalysis*, double>>& src)
{
    size_t n = 0; for (auto& s : src) n = std::max (n, s.first->onsetEnv.size()); if (n < 800) return 0;
    std::vector<double> e (n, 0.0); for (auto& s : src) for (size_t i = 0; i < s.first->onsetEnv.size(); ++i) e[i] += s.second * s.first->onsetEnv[i];
    double m = 0; for (double v : e) m += v; m /= (double) n; for (auto& v : e) v -= m;
    std::vector<double> ac (420, 0.0); for (size_t k = 0; k < ac.size(); ++k) for (size_t i = 0; i + k < n; ++i) ac[k] += e[i] * e[i + k]; if (ac[0] <= 0) return 0;
    auto at = [&] (double lag) { const int i = (int) lag; const double f = lag - i; return i + 1 < (int) ac.size() ? ac[(size_t) i] * (1 - f) + ac[(size_t) i + 1] * f : 0.0; };
    double best = 0, bpm = 0; for (double b = 60; b < 200; b += 0.25) { const double lag = 6000 / b; double s = at (lag) + 0.5 * at (2 * lag) + 0.25 * at (3 * lag) + 0.4 * at (lag * 0.5); s *= std::exp (-0.5 * std::pow (std::log2 (b / 118) / 0.7, 2)); if (s > best) { best = s; bpm = b; } }
    return best / ac[0] > 0.12 ? bpm : 0;
}

bool shouldInvertPolarity (const AudioData& r, const AudioData& b, int64_t s, int64_t len, double* gainDb)
{
    const double fs = r.sampleRate; Biquad f[4]; const auto lp = BiquadCoefs::lowPass (fs, 900, 0.7071), hp = BiquadCoefs::highPass (fs, 45, 0.7071); f[0].setCoefs (lp); f[1].setCoefs (lp); f[2].setCoefs (hp); f[3].setCoefs (hp); double xx = 0, yy = 0, xy = 0;
    for (int64_t i = s; i < std::min ({ s + len, r.length, b.length }); ++i) { const double x = f[2].process (f[0].process (r.ch[1] ? 0.5 * (r.ch[0][i] + r.ch[1][i]) : r.ch[0][i])), y = f[3].process (f[1].process (b.ch[1] ? 0.5 * (b.ch[0][i] + b.ch[1][i]) : b.ch[0][i])); xx += x * x; yy += y * y; xy += x * y; }
    if (xx <= 1e-12 || yy <= 1e-12) return false;
    const double c = xy / std::sqrt (xx * yy), g = powerToDb ((2 - 2 * c) / std::max (1e-6, 2 + 2 * c)); if (gainDb) *gainDb = g; // energy of the level-matched sum, flipped vs normal
    return c < -0.2;
}
}
