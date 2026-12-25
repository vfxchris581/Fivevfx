// FIVE CLICK MIX — DSP core (ported from AURUM Master): filters
#pragma once
#include "Common.h"

namespace fcm
{
/** Normalised biquad coefficients (a0 == 1). */
struct BiquadCoefs
{
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;

    static BiquadCoefs identity() noexcept { return {}; }

    // RBJ cookbook designs (bilinear with prewarping)
    static BiquadCoefs lowPass (double fs, double f0, double q) noexcept
    {
        const double w = kTwoPi * clampv (f0, 1.0, fs * 0.4999) / fs, c = std::cos (w), al = std::sin (w) / (2.0 * q);
        const double a0 = 1.0 + al;
        return { (1.0 - c) * 0.5 / a0, (1.0 - c) / a0, (1.0 - c) * 0.5 / a0, -2.0 * c / a0, (1.0 - al) / a0 };
    }
    static BiquadCoefs highPass (double fs, double f0, double q) noexcept
    {
        const double w = kTwoPi * clampv (f0, 1.0, fs * 0.4999) / fs, c = std::cos (w), al = std::sin (w) / (2.0 * q);
        const double a0 = 1.0 + al;
        return { (1.0 + c) * 0.5 / a0, -(1.0 + c) / a0, (1.0 + c) * 0.5 / a0, -2.0 * c / a0, (1.0 - al) / a0 };
    }
    static BiquadCoefs onePoleLowPass (double fs, double f0) noexcept
    {
        const double k = std::tan (kPi * clampv (f0, 1.0, fs * 0.4999) / fs);
        const double n = 1.0 / (1.0 + k);
        return { k * n, k * n, 0.0, (k - 1.0) * n, 0.0 };
    }
    static BiquadCoefs onePoleHighPass (double fs, double f0) noexcept
    {
        const double k = std::tan (kPi * clampv (f0, 1.0, fs * 0.4999) / fs);
        const double n = 1.0 / (1.0 + k);
        return { n, -n, 0.0, (k - 1.0) * n, 0.0 };
    }

    /** ITU-R BS.1770-4 K-weighting stage 1 (high shelf, "head" filter) for any sample rate.
        Analog prototype parameters as used by libebur128 so that 48 kHz reproduces the
        coefficients tabulated in the Recommendation. */
    static BiquadCoefs kWeightShelf (double fs) noexcept
    {
        const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
        const double K = std::tan (kPi * f0 / fs), Vh = std::pow (10.0, G / 20.0), Vb = std::pow (Vh, 0.4996667741545416);
        const double a0 = 1.0 + K / Q + K * K;
        return { (Vh + Vb * K / Q + K * K) / a0, 2.0 * (K * K - Vh) / a0, (Vh - Vb * K / Q + K * K) / a0,
                 2.0 * (K * K - 1.0) / a0, (1.0 - K / Q + K * K) / a0 };
    }
    /** BS.1770 K-weighting stage 2 (RLB high-pass). */
    static BiquadCoefs kWeightHighPass (double fs) noexcept
    {
        const double f0 = 38.13547087602444, Q = 0.5003270373238773;
        const double K = std::tan (kPi * f0 / fs);
        const double a0 = 1.0 + K / Q + K * K;
        return { 1.0, -2.0, 1.0, 2.0 * (K * K - 1.0) / a0, (1.0 - K / Q + K * K) / a0 };
    }
};

/** Transposed direct form II biquad, double precision. */
class Biquad
{
public:
    void setCoefs (const BiquadCoefs& c) noexcept { k = c; }
    void reset() noexcept { z1 = z2 = 0.0; }
    inline double process (double x) noexcept
    {
        const double y = k.b0 * x + z1;
        z1 = k.b1 * x - k.a1 * y + z2 + kAntiDenormal;
        z2 = k.b2 * x - k.a2 * y;
        return y;
    }
private:
    BiquadCoefs k;
    double z1 = 0, z2 = 0;
};

/** Topology-preserving (Zavalishin/Simper) state-variable filter configured as a
    shelving EQ whose gain may be modulated every sample without instability or
    zipper noise. With gain == 1 the output is bit-exactly the input, which keeps
    the dynamic EQ stages null-transparent when idle. */
class DynamicShelf
{
public:
    enum class Type { low, high };

    void prepare (double sampleRate, Type t, double freq, double q) noexcept
    {
        fs = sampleRate; type = t; setFrequency (freq); k = 1.0 / q; reset();
    }
    void setFrequency (double f) noexcept { g0 = std::tan (kPi * clampv (f, 10.0, fs * 0.45) / fs); }
    void reset() noexcept { ic1 = ic2 = 0.0; }

    /** gainLin: linear shelf gain (e.g. 2.0 = +6 dB). */
    inline double process (double x, double gainLin) noexcept
    {
        const double A = std::sqrt (std::max (gainLin, 1.0e-4));
        const double sA = std::sqrt (A);
        const double g = (type == Type::low) ? g0 / sA : g0 * sA;
        const double a1 = 1.0 / (1.0 + g * (g + k));
        const double a2 = g * a1, a3 = g * a2;
        const double v3 = x - ic2;
        const double v1 = a1 * ic1 + a2 * v3;
        const double v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0 * v1 - ic1 + kAntiDenormal;
        ic2 = 2.0 * v2 - ic2;
        if (! (gainLin < 1.0) && ! (gainLin > 1.0)) return x; // exact identity when idle (filter state still tracks)
        if (type == Type::low)
            return x + k * (A - 1.0) * v1 + (A * A - 1.0) * v2;
        // high shelf: A^2 * x + k(1-A)A v1 + (1-A^2) v2
        return A * A * x + k * (1.0 - A) * A * v1 + (1.0 - A * A) * v2;
    }
private:
    Type type = Type::low;
    double fs = 48000, g0 = 0.01, k = 1.414, ic1 = 0, ic2 = 0;
};

/** First-order DC blocker (~5 Hz). */
class DcBlocker
{
public:
    void prepare (double fs, double hz = 5.0) noexcept { R = std::exp (-kTwoPi * hz / fs); x1 = y1 = 0; }
    void reset() noexcept { x1 = y1 = 0; }
    inline double process (double x) noexcept
    {
        const double y = x - x1 + R * y1 + kAntiDenormal;
        x1 = x; y1 = y;
        return y;
    }
private:
    double R = 0.999, x1 = 0, y1 = 0;
};

} // namespace fcm
