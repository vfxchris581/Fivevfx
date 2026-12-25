#include "Masking.h"

namespace fcm
{
MaskResult computeMasking (const std::vector<MaskSource>& src, int maxFrames)
{
    MaskResult r; const size_t S = src.size(); int F = 0; for (auto& s : src) F = std::max (F, s.frames);
    r.audible.assign (S, 1.0); r.pair.assign (S, std::vector<double> (S, 0.0)); r.bandLoss.assign (S, BandArray {}); for (int b = 0; b < kBands; ++b) r.owner[b] = -1; if (S == 0 || F == 0) return r;
    const auto& bl = bandLayout(); const int step = std::max (1, F / maxFrames); constexpr double up = 0.158, down = 0.0032; // -8 dB / -25 dB per ERB band
    std::vector<std::array<double, kBands>> e (S), sp (S), wB (S, std::array<double, kBands> {}), lB (S, std::array<double, kBands> {}); std::vector<double> w (S, 0), a (S, 0); std::vector<std::array<double, kBands>> own (S, std::array<double, kBands> {});
    std::vector<double> own0 (S, 0.0); double peak = 1e-20; for (size_t s = 0; s < S; ++s) for (int f = 0; f < src[s].frames; f += step) { double t = 0; for (int b = 0; b < kBands; ++b) t += src[s].map[f * kBands + b] * src[s].gain[(size_t) b] * bl.kWeight[b]; peak = std::max (peak, t); own0[s] = std::max (own0[s], t); }
    const double floorE = peak * 1e-6;
    for (int f = 0; f < F; f += step)
    {
        std::array<double, kBands> tot {};
        for (size_t s = 0; s < S; ++s)
        {
            for (int b = 0; b < kBands; ++b) e[s][(size_t) b] = f < src[s].frames ? src[s].map[(size_t) f * kBands + (size_t) b] * src[s].gain[(size_t) b] * bl.kWeight[b] : 0.0;
            auto& q = sp[s]; double c = 0; for (int b = 0; b < kBands; ++b) { c = std::max (e[s][(size_t) b], c * up); q[(size_t) b] = c; } c = 0; for (int b = kBands - 1; b >= 0; --b) { c = std::max (e[s][(size_t) b], c * down); q[(size_t) b] = std::max (q[(size_t) b], c); tot[(size_t) b] += q[(size_t) b]; }
        }
        for (size_t t = 0; t < S; ++t)
        {
            double now = 0; for (double q : e[t]) now += q; if (now < own0[t] * 2.0e-3) continue; // bleed and decay tails are not the part itself
            for (int b = 0; b < kBands; ++b)
        {
            const double x = e[t][(size_t) b]; if (x < floorE) continue;
            const double ld = std::pow (x / peak, 0.3), others = tot[(size_t) b] - sp[t][(size_t) b]; auto aud = [x] (double m) { return x / (x + 0.5 * m); }; // -3 dB relative to the masker is half hidden
            const double au = aud (std::max (0.0, others)); w[t] += ld; a[t] += ld * au; wB[t][(size_t) b] += ld; lB[t][(size_t) b] += ld * (1 - au); own[t][(size_t) b] += ld * src[t].importance;
            for (size_t m = 0; m < S; ++m) if (m != t && sp[m][(size_t) b] > 0.05 * x) r.pair[t][m] += ld * (1 - aud (sp[m][(size_t) b]));
        }
        }
    }
    for (size_t t = 0; t < S; ++t) if (w[t] > 0) { r.audible[t] = a[t] / w[t]; for (auto& p : r.pair[t]) p /= w[t]; for (int b = 0; b < kBands; ++b) r.bandLoss[t][(size_t) b] = (float) (lB[t][(size_t) b] / w[t]); }
    for (int b = 0; b < kBands; ++b) { double sum = 0, best = 0; for (size_t s = 0; s < S; ++s) { sum += own[s][(size_t) b]; if (own[s][(size_t) b] > best) { best = own[s][(size_t) b]; r.owner[b] = (int) s; } } r.ownerShare[b] = sum > 0 ? best / sum : 0; }
    return r;
}
}
