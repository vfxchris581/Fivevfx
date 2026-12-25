// FIVE CLICK MIX — DSP core: analog-matched second-order filter design.
//
// The bilinear transform squeezes ("cramps") the response near Nyquist: a 16 kHz bell at
// 44.1 kHz ends up far too narrow. Here the poles come from impulse invariance and the
// numerator is solved so that |H| equals the analog prototype exactly at DC, at the
// filter's own frequency and at Nyquist (after M. Vicanek, "Matched Second Order
// Digital Filters", generalised to any prototype magnitude). When the filter sits in the
// upper part of the spectrum the poles are solved too: |H|^2 of a biquad is a ratio of two
// quadratics in sin^2(w/2), so DC plus four more frequencies determine it exactly through a
// 4x4 linear system. Bells and shelves therefore keep their analog shape at every sample
// rate without needing oversampling.
#pragma once
#include "Filters.h"

namespace fcm
{
enum class EqType { bell = 0, lowShelf = 1, highShelf = 2 };

struct AnalogBiquad // (n2 s^2 + n1 s + n0) / (s^2 + d1 s + d0), s normalised to f0
{
    double n2, n1, n0, d1, d0;
    double magSq (double w) const noexcept
    {
        const double w2 = w * w;
        const double nr = n0 - n2 * w2, ni = n1 * w, dr = d0 - w2, di = d1 * w;
        return (nr * nr + ni * ni) / (dr * dr + di * di);
    }
    static AnalogBiquad make (EqType t, double gainDb, double q) noexcept
    {
        const double A = std::pow (10.0, gainDb / 40.0), sA = std::sqrt (A);
        switch (t)
        {
            case EqType::lowShelf:  return { 1.0, sA / q, A, 1.0 / (sA * q), 1.0 / A }; // H = A(s²+..+A)/(A s²+..+1)
            case EqType::highShelf: return { A * A, A * sA / q, A, sA / q, A };
            case EqType::bell: default: return { 1.0, A / q, 1.0, 1.0 / (A * q), 1.0 };
        }
    }
};

inline BiquadCoefs matchedPoles (double w0, double d1, double d0) noexcept
{
    BiquadCoefs c;
    const double wp = w0 * std::sqrt (d0), zeta = 0.5 * d1 / std::sqrt (d0);
    const double r = std::exp (-zeta * wp);
    if (zeta < 1.0) c.a1 = -2.0 * r * std::cos (std::min (wp * std::sqrt (1.0 - zeta * zeta), kPi));
    else            { const double s = std::sqrt (zeta * zeta - 1.0) * wp; c.a1 = -(std::exp (-zeta * wp + s) + std::exp (-zeta * wp - s)); }
    c.a2 = r * r;
    return c;
}

/** Solves |H|^2 = |Ha|^2 at DC, f0, both flanks and Nyquist. Returns false if the fit is not a
    realisable minimum-phase biquad (the caller then uses the impulse-invariant poles). */
inline bool designFivePoint (const AnalogBiquad& an, double w0, double flank, BiquadCoefs& out) noexcept
{
    const double sn = std::sin (0.5 * w0), ps = sn * sn, b0 = an.magSq (0.0);
    const double wu = std::min (w0 * flank, 0.5 * (w0 + kPi)), pts[4] = { w0 / flank, w0, wu, kPi };
    double m[4][5];
    for (int r = 0; r < 4; ++r)
    {   // b0 + b1 u + b2 u^2 = Ha^2 (1 + a1 u + a2 u^2),  u = sin^2(w/2) / sin^2(w0/2)
        const double q = std::sin (0.5 * pts[r]), u = q * q / ps, h = an.magSq (pts[r] / w0), sc = 1.0 / (1.0 + u * u);
        m[r][0] = u * sc; m[r][1] = u * u * sc; m[r][2] = -h * u * sc; m[r][3] = -h * u * u * sc; m[r][4] = (h - b0) * sc;
    }
    for (int c = 0; c < 4; ++c)
    {
        int p = c; for (int r = c + 1; r < 4; ++r) if (std::abs (m[r][c]) > std::abs (m[p][c])) p = r;
        if (std::abs (m[p][c]) < 1.0e-13) return false;
        for (int k = 0; k < 5; ++k) std::swap (m[p][k], m[c][k]);
        for (int r = 0; r < 4; ++r) if (r != c) { const double f = m[r][c] / m[c][c]; for (int k = c; k < 5; ++k) m[r][k] -= f * m[c][k]; }
    }
    double x[4]; for (int r = 0; r < 4; ++r) x[r] = m[r][4] / m[r][r];
    auto factor = [ps] (double c0, double c1, double c2, double* z) noexcept
    {
        c1 /= ps; c2 /= ps * ps;                                       // back to sin^2(w/2)
        const double P0 = c0, P1 = c0 + c1 + c2, P2 = -0.25 * c2;
        if (! (P0 > 0) || ! (P1 > 0)) return false;
        const double r0 = std::sqrt (P0), r1 = std::sqrt (P1), W = 0.5 * (r0 + r1), D = W * W + P2;
        if (! (D >= 0)) return false;
        z[0] = 0.5 * (W + std::sqrt (D)); z[1] = 0.5 * (r0 - r1); z[2] = -P2 / (4.0 * z[0]);
        return true;
    };
    double nb[3], na[3];
    if (! factor (b0, x[0], x[1], nb) || ! factor (1.0, x[2], x[3], na)) return false;
    if (! (std::abs (na[2]) < na[0] * 0.99999)) return false;
    out = { nb[0] / na[0], nb[1] / na[0], nb[2] / na[0], na[1] / na[0], na[2] / na[0] };
    return true;
}

inline BiquadCoefs designMatched (EqType type, double fs, double f0, double gainDb, double q) noexcept
{
    if (std::abs (gainDb) < 1.0e-6) return BiquadCoefs::identity();
    f0 = clampv (f0, 5.0, 0.46 * fs);
    // Design the variant whose poles are resonant / low in frequency (bell and low-shelf boost,
    // high-shelf cut); the opposite gain is its exact inverse, so boost and cut null.
    const bool invert = type == EqType::highShelf ? gainDb > 0 : gainDb < 0;
    if (invert) gainDb = -gainDb;
    auto finish = [invert] (const BiquadCoefs& k) noexcept -> BiquadCoefs
    { return invert ? BiquadCoefs { 1.0 / k.b0, k.a1 / k.b0, k.a2 / k.b0, k.b1 / k.b0, k.b2 / k.b0 } : k; };
    const auto an = AnalogBiquad::make (type, gainDb, q);
    const double w0 = kTwoPi * f0 / fs;
    BiquadCoefs c;
    if (type == EqType::bell && q < 1.2 && f0 > 0.015 * fs && designFivePoint (an, w0, q < 0.6 ? 1.9 : 1.5, c)) return finish (c);
    c = matchedPoles (w0, an.d1, an.d0);
    const double A0 = (1 + c.a1 + c.a2) * (1 + c.a1 + c.a2), A1 = (1 - c.a1 + c.a2) * (1 - c.a1 + c.a2), A2 = -4.0 * c.a2;
    const double s = std::sin (0.5 * w0), p1 = s * s, p0 = 1.0 - p1, p2 = 4.0 * p0 * p1;
    const double B0 = A0 * an.magSq (0.0);
    const double B1 = A1 * an.magSq (kPi / w0);
    const double B2 = (an.magSq (1.0) * (A0 * p0 + A1 * p1 + A2 * p2) - B0 * p0 - B1 * p1) / p2;
    const double r0 = std::sqrt (B0), r1 = std::sqrt (B1), W = 0.5 * (r0 + r1);
    c.b0 = 0.5 * (W + std::sqrt (std::max (0.0, W * W + B2)));
    c.b1 = 0.5 * (r0 - r1);
    c.b2 = -B2 / (4.0 * c.b0);
    return finish (c);
}

/** Matched high-pass: exact double zero at DC, magnitude matched at f0. */
inline BiquadCoefs designMatchedHighPass (double fs, double f0, double q) noexcept
{
    const double w0 = kTwoPi * clampv (f0, 5.0, 0.46 * fs) / fs;
    auto c = matchedPoles (w0, 1.0 / q, 1.0);
    const double A0 = (1 + c.a1 + c.a2) * (1 + c.a1 + c.a2), A1 = (1 - c.a1 + c.a2) * (1 - c.a1 + c.a2), A2 = -4.0 * c.a2;
    const double s = std::sin (0.5 * w0), p1 = s * s, p0 = 1.0 - p1, p2 = 4.0 * p0 * p1;
    c.b0 = q * std::sqrt (std::max (0.0, A0 * p0 + A1 * p1 + A2 * p2)) / (4.0 * p1);
    c.b1 = -2.0 * c.b0; c.b2 = c.b0;
    return c;
}
/** Matched low-pass: exact at DC, f0 and Nyquist (keeps the "air" the bilinear version kills). */
inline BiquadCoefs designMatchedLowPass (double fs, double f0, double q) noexcept
{
    const double w0 = kTwoPi * clampv (f0, 5.0, 0.46 * fs) / fs;
    auto c = matchedPoles (w0, 1.0 / q, 1.0);
    const double A0 = (1 + c.a1 + c.a2) * (1 + c.a1 + c.a2), A1 = (1 - c.a1 + c.a2) * (1 - c.a1 + c.a2), A2 = -4.0 * c.a2;
    const double s = std::sin (0.5 * w0), p1 = s * s, p0 = 1.0 - p1, p2 = 4.0 * p0 * p1;
    const double R1 = (A0 * p0 + A1 * p1 + A2 * p2) * q * q;
    const double r0 = std::sqrt (A0), r1 = std::sqrt (std::max (0.0, (R1 - A0 * p0) / p1));
    c.b0 = 0.5 * (r0 + r1); c.b1 = r0 - c.b0; c.b2 = 0.0;
    return c;
}

/** Digital magnitude of a biquad at f (used by the EQ display and the tests). */
inline double biquadMagDb (const BiquadCoefs& c, double fs, double f) noexcept
{
    const double w = kTwoPi * f / fs, c1 = std::cos (w), s1 = std::sin (w), c2 = std::cos (2 * w), s2 = std::sin (2 * w);
    const double nr = c.b0 + c.b1 * c1 + c.b2 * c2, ni = c.b1 * s1 + c.b2 * s2;
    const double dr = 1 + c.a1 * c1 + c.a2 * c2, di = c.a1 * s1 + c.a2 * s2;
    return powerToDb ((nr * nr + ni * ni) / (dr * dr + di * di));
}

/** TDF-II biquad whose coefficients glide linearly over a control block (zipper-free;
    the stability triangle is convex, so every interpolated filter is stable). */
class GlideBiquad
{
public:
    void reset() noexcept { z1 = z2 = 0; }
    void snap (const BiquadCoefs& c) noexcept { k = c; d = { 0, 0, 0, 0, 0 }; }
    void glideTo (const BiquadCoefs& t, int n) noexcept
    {
        const double i = 1.0 / n;
        d = { (t.b0 - k.b0) * i, (t.b1 - k.b1) * i, (t.b2 - k.b2) * i, (t.a1 - k.a1) * i, (t.a2 - k.a2) * i };
        target = t;
    }
    void endGlide() noexcept { k = target; d = { 0, 0, 0, 0, 0 }; }
    inline double process (double x) noexcept
    {
        k.b0 += d.b0; k.b1 += d.b1; k.b2 += d.b2; k.a1 += d.a1; k.a2 += d.a2;
        return processStatic (x);
    }
    inline double processStatic (double x) noexcept
    {
        const double y = k.b0 * x + z1;
        z1 = k.b1 * x - k.a1 * y + z2 + kAntiDenormal;
        z2 = k.b2 * x - k.a2 * y;
        return y;
    }
private:
    BiquadCoefs k, target; BiquadCoefs d { 0, 0, 0, 0, 0 };
    double z1 = 0, z2 = 0;
};
}
