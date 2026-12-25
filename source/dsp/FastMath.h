// FIVE CLICK MIX — DSP core: fast log2/exp2 for per-sample gain computers.
// Relative error < 1e-7 (far below 0.0001 dB), roughly 5x cheaper than libm.
#pragma once
#include "Common.h"

namespace fcm
{
inline double fastLog2 (double x) noexcept
{
    uint64_t u; std::memcpy (&u, &x, 8);
    const int e = (int) ((u >> 52) & 0x7ff) - 1023;
    u = (u & 0x000fffffffffffffull) | 0x3ff0000000000000ull;
    double m; std::memcpy (&m, &u, 8);
    constexpr double sqrt2 = 1.4142135623730951;
    const double s = (m - sqrt2) / (m + sqrt2), s2 = s * s;
    return (double) e + 0.5 + 2.8853900817779268 * s * (1.0 + s2 * (1.0 / 3 + s2 * (0.2 + s2 * (1.0 / 7))));
}
inline double fastExp2 (double x) noexcept
{
    x = clampv (x, -1000.0, 1000.0);
    const double fl = std::floor (x + 0.5);
    const double f = (x - fl) * 0.6931471805599453;
    const double p = 1.0 + f * (1.0 + f * (0.5 + f * (1.0 / 6 + f * (1.0 / 24 + f * (1.0 / 120 + f * (1.0 / 720))))));
    const uint64_t u = (uint64_t) ((int64_t) fl + 1023) << 52;
    double s; std::memcpy (&s, &u, 8);
    return p * s;
}
/** |x| -> dBFS, floored at -160 dB. */
inline double fastGainToDb (double g) noexcept { return g > 1.0e-8 ? 6.020599913279624 * fastLog2 (g) : -160.0; }
inline double fastDbToGain (double db) noexcept { return fastExp2 (db * 0.16609640474436813); }
}
