// FIVE CLICK MIX — DSP core: TPDF dither for 16/24-bit export
#pragma once
#include "Common.h"

namespace fcm
{
/** Adds +/-1 LSB triangular dither and quantises exactly to the target grid. */
class Dither
{
public:
    explicit Dither (int bits) : scale (std::pow (2.0, bits - 1)) {}
    double process (double x, int ch) noexcept
    {
        const double q = std::floor (x * scale + (uni (ch) - uni (ch)) + 0.5);
        return clampv (q, -scale, scale - 1.0) / scale;
    }
private:
    double uni (int c) noexcept { auto& x = s[c & 1]; x ^= x >> 12; x ^= x << 25; x ^= x >> 27; return (double) ((x * 2685821657736338717ull) >> 11) * (1.0 / 9007199254740992.0); }
    double scale; uint64_t s[2] { 0x9E3779B97F4A7C15ull, 0xD1B54A32D192ED03ull };
};
}
