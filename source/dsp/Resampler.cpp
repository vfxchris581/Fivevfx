#include "Resampler.h"
#include "Oversampler.h" // besselI0

namespace fcm
{
SincResampler::SincResampler (double fsIn, double fsOut)
{
    ratio = fsOut / fsIn;
    const double minFs = std::min (fsIn, fsOut);
    // pass-band edge 0.4535*minFs, stop-band edge 0.5*minFs; cutoff midway
    const double passEdge = 0.4535 * minFs / fsIn, stopEdge = 0.5 * minFs / fsIn;
    fc = 0.5 * (passEdge + stopEdge);
    const double A = 120.0, beta = 0.1102 * (A - 8.7);
    const double dw = kTwoPi * (stopEdge - passEdge);
    const int N = (int) std::ceil ((A - 7.95) / (2.285 * dw)) + 1;
    halfTaps = std::max (16, N / 2 + 1);
    const double i0b = besselI0 (beta);
    const int len = halfTaps * kPhases + 2;
    table.resize ((size_t) len);
    for (int k = 0; k < len; ++k)
    {
        const double u = (double) k / kPhases;
        const double x = 2.0 * fc * u;
        const double s = u == 0.0 ? 2.0 * fc : std::sin (kPi * x) / (kPi * u);
        const double r = u / (double) halfTaps;
        const double w = r >= 1.0 ? 0.0 : besselI0 (beta * std::sqrt (1.0 - r * r)) / i0b;
        table[(size_t) k] = s * w;
    }
}

inline double SincResampler::kernel (double u) const noexcept
{
    const double a = std::abs (u) * kPhases;
    const int k = (int) a;
    if (k >= (int) table.size() - 1) return 0.0;
    const double f = a - k;
    return table[(size_t) k] + f * (table[(size_t) k + 1] - table[(size_t) k]);
}

std::vector<double> SincResampler::process (const double* in, size_t n) const
{
    const size_t outN = outputLength (n);
    std::vector<double> out (outN, 0.0);
    if (std::abs (ratio - 1.0) < 1.0e-12) { std::copy (in, in + n, out.begin()); return out; }
    const double step = 1.0 / ratio;
    for (size_t m = 0; m < outN; ++m)
    {
        const double t = (double) m * step;            // position in input samples
        const long i0 = (long) std::floor (t);
        const double frac = t - (double) i0;
        double acc = 0.0;
        for (int k = -halfTaps + 1; k <= halfTaps; ++k)
        {
            const long idx = i0 + k;
            if (idx < 0 || idx >= (long) n) continue;
            acc += in[idx] * kernel ((double) k - frac);
        }
        out[m] = acc;
    }
    return out;
}

} // namespace fcm
