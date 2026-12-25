// FIVE CLICK MIX — DSP core: reverb (16-line feedback delay network) and stereo delay
#pragma once
#include "Eq.h"
#include "Params.h"

namespace fcm
{
class FracDelay
{
public:
    void prepare (int maxLen) { int s = 1; while (s < maxLen + 8) s <<= 1; b.assign ((size_t) s, 0.0); mask = s - 1; w = 0; }
    void clear() noexcept { std::fill (b.begin(), b.end(), 0.0); }
    inline void push (double x) noexcept { w = (w + 1) & mask; b[(size_t) w] = x; }
    /** delay in samples (>= 1); 0 would be the sample just pushed. 4-point Hermite. */
    inline double read (double d) const noexcept
    {
        const int i = (int) d; const double f = d - i;
        const double xm = at (i - 1), x0 = at (i), x1 = at (i + 1), x2 = at (i + 2);
        const double c = 0.5 * (x1 - xm), v = x0 - x1, ww = c + v, a = ww + v + 0.5 * (x2 - x0), bn = ww + a;
        return ((a * f - bn) * f + c) * f + x0;
    }
    inline double at (int d) const noexcept { return b[(size_t) ((w - d) & mask)]; }
private:
    std::vector<double> b { 0.0 }; int mask = 0, w = 0;
};

/** 100 %-wet stereo reverb. Hadamard-mixed 16-line FDN, per-line two-band decay so the
    mid and high-frequency T60 are set exactly, input diffusion and slow line modulation. */
class Reverb
{
public:
    void prepare (double sampleRate);
    void reset() noexcept;
    void process (double* L, double* R, int n, const ParamSet& p) noexcept;
private:
    static constexpr int N = 16;
    void update (const ParamSet& p) noexcept;
    double fs = 48000; FracDelay line[N], pre[2]; FracDelay ap[2][4]; double lp[N] {}, gL[N] {}, gH[N] {}, len[N] {}, lenT[N] {}, ph[N] {}, rate[N] {}, dampC = 0, modD = 0, wid = 1, preD = 1, preT = 1, norm = 1;
    Biquad lc[2], hc[2]; uint32_t seen = 0; bool have = false;
};

/** 100 %-wet stereo / ping-pong delay with filtered feedback; time changes crossfade (no pitch glitches). */
class StereoDelay
{
public:
    void prepare (double sampleRate);
    void reset() noexcept;
    void process (double* L, double* R, int n, const ParamSet& p) noexcept;
private:
    double fs = 48000; FracDelay d[2]; Biquad lc[2], hc[2]; double cur = 0, next = 0, x = 1, fb = 0, fbT = 0, wid = 1, pp = 1, ppT = 1; uint32_t seen = 0; bool have = false;
};
}
