#include "SpaceFx.h"

namespace fcm
{
static const double kLineMs[16] = { 23.7, 27.1, 30.9, 34.3, 37.9, 41.3, 44.9, 49.1, 53.3, 57.1, 61.7, 66.7, 71.3, 76.1, 81.7, 87.7 };
static const double kApMs[2][4] = { { 4.77, 3.59, 12.73, 9.31 }, { 4.99, 3.77, 12.23, 9.73 } };

void Reverb::prepare (double sampleRate)
{
    fs = sampleRate;
    for (int i = 0; i < N; ++i) { line[i].prepare ((int) (kLineMs[i] * 0.0013 * fs) + 64); ph[i] = i * 0.7; rate[i] = kTwoPi * (0.23 + 0.061 * i) / fs; }
    for (int c = 0; c < 2; ++c) { pre[c].prepare ((int) (0.21 * fs)); for (int k = 0; k < 4; ++k) ap[c][k].prepare ((int) (kApMs[c][k] * 0.001 * fs) + 8); }
    have = false; reset();
}
void Reverb::reset() noexcept { for (auto& l : line) l.clear(); for (auto& l : lp) l = 0; for (int c = 0; c < 2; ++c) { pre[c].clear(); lc[c].reset(); hc[c].reset(); for (auto& a : ap[c]) a.clear(); } }
void Reverb::update (const ParamSet& p) noexcept
{
    seen = p.version();
    const double t60 = p.get (rp::decay), sz = 0.4 + 0.9 * p.get (rp::size) * 0.01, t60h = t60 * 0.35;
    double avg = 0;
    for (int i = 0; i < N; ++i)
    {
        lenT[i] = kLineMs[i] * 0.001 * fs * sz;
        gL[i] = std::pow (10.0, -3.0 * lenT[i] / (t60 * fs)); gH[i] = std::pow (10.0, -3.0 * lenT[i] / (t60h * fs)); avg += gL[i] * gL[i] / N;
    }
    norm = std::sqrt ((1 - avg) / N) * 1.4;                             // keeps level roughly constant with decay
    dampC = std::exp (-kTwoPi * p.get (rp::damp) / fs); modD = p.get (rp::mod) * 0.01 * 0.0004 * fs; wid = p.get (rp::width) * 0.01;
    preT = std::max (1.0, p.get (rp::predelay) * 0.001 * fs);
    for (int c = 0; c < 2; ++c) { lc[c].setCoefs (BiquadCoefs::highPass (fs, p.get (rp::lowCut), 0.7071)); hc[c].setCoefs (BiquadCoefs::lowPass (fs, p.get (rp::highCut), 0.7071)); }
    if (! have) { have = true; preD = preT; for (int i = 0; i < N; ++i) len[i] = lenT[i]; }
}
void Reverb::process (double* L, double* R, int n, const ParamSet& p) noexcept
{
    if (! have || p.version() != seen) update (p);
    const double gl = 1.0 - std::exp (-1.0 / (0.15 * fs));
    for (int s = 0; s < n; ++s)
    {
        double in[2] = { L[s], R[s] };
        preD += gl * (preT - preD);
        for (int c = 0; c < 2; ++c)
        {
            pre[c].push (hc[c].process (lc[c].process (in[c])));
            double x = pre[c].read (std::max (1.0, preD));
            for (int k = 0; k < 4; ++k)
            {
                const double g = k < 2 ? 0.7 : 0.6, d = ap[c][k].at ((int) (kApMs[c][k] * 0.001 * fs) - 1), v = x - g * d;
                ap[c][k].push (v); x = d + g * v;
            }
            in[c] = x;
        }
        double y[N]; double ol = 0, orr = 0;
        for (int i = 0; i < N; ++i)
        {
            len[i] += gl * (lenT[i] - len[i]);
            ph[i] += rate[i]; if (ph[i] > kTwoPi) ph[i] -= kTwoPi;
            const double u = ph[i] < kPi ? ph[i] / kPi : ph[i] / kPi - 1; // parabolic sine
            const double m = (ph[i] < kPi ? 1 : -1) * 4 * u * (1 - u);
            const double v = line[i].read (len[i] - 1 + modD * (1 + m));
            lp[i] = v + dampC * (lp[i] - v) + kAntiDenormal;
            y[i] = gH[i] * v + (gL[i] - gH[i]) * lp[i];
            if (i & 1) orr += (i & 2 ? -y[i] : y[i]); else ol += (i & 2 ? -y[i] : y[i]);
        }
        for (int h = 1; h < N; h <<= 1) for (int i = 0; i < N; i += h << 1) for (int j = i; j < i + h; ++j) { const double a = y[j], b = y[j + h]; y[j] = a + b; y[j + h] = a - b; }
        for (int i = 0; i < N; ++i) line[i].push (0.25 * y[i] + ((i >> 2) & 1 ? -1.0 : 1.0) * in[i & 1]);
        const double m = 0.5 * (ol + orr), sd = 0.5 * (ol - orr) * wid;
        L[s] = norm * 1.41 * (m + sd); R[s] = norm * 1.41 * (m - sd);
    }
}

void StereoDelay::prepare (double sampleRate) { fs = sampleRate; for (auto& l : d) l.prepare ((int) (2.05 * fs)); have = false; reset(); }
void StereoDelay::reset() noexcept { for (auto& l : d) l.clear(); for (int c = 0; c < 2; ++c) { lc[c].reset(); hc[c].reset(); } }
void StereoDelay::process (double* L, double* R, int n, const ParamSet& p) noexcept
{
    if (! have || p.version() != seen)
    {
        seen = p.version(); fbT = p.get (dp::feedback) * 0.01; wid = p.get (dp::width) * 0.01; ppT = p.get (dp::pingPong);
        for (int c = 0; c < 2; ++c) { lc[c].setCoefs (BiquadCoefs::highPass (fs, p.get (dp::lowCut), 0.7071)); hc[c].setCoefs (BiquadCoefs::lowPass (fs, p.get (dp::highCut), 0.7071)); }
    }
    const double want = p.get (dp::timeMs) * 0.001 * fs;
    if (! have) { have = true; cur = next = want; x = 1; fb = fbT; pp = ppT; }
    if (x >= 1 && (want > next + 0.5 || want < next - 0.5)) { cur = next; next = want; x = 0; }
    const double dx = 1.0 / (0.05 * fs), a = 1 - std::exp (-1 / (0.02 * fs));
    for (int i = 0; i < n; ++i)
    {
        fb += a * (fbT - fb); pp += a * (ppT - pp);
        double w[2];
        for (int c = 0; c < 2; ++c) { const double nw = d[c].read (next - 1); w[c] = x < 1 ? d[c].read (cur - 1) * (1 - x) + nw * x : nw; w[c] = hc[c].process (lc[c].process (w[c])); }
        if (x < 1) x = std::min (1.0, x + dx);
        const double mono = 0.5 * (L[i] + R[i]);
        d[0].push (L[i] + pp * (mono - L[i]) + fb * (w[0] + pp * (w[1] - w[0])) + kAntiDenormal);
        d[1].push ((1 - pp) * R[i] + fb * (w[1] + pp * (w[0] - w[1])) + kAntiDenormal);
        const double m = 0.5 * (w[0] + w[1]), s = 0.5 * (w[0] - w[1]) * wid;
        L[i] = m + s; R[i] = m - s;
    }
}
}
