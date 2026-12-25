// FIVE CLICK MIX — DSP core (ported from AURUM Master)
// Shared utilities. This core is deliberately framework-free (plain C++17) so it
// can be unit-tested and measured headlessly, and so the standalone app and the
// VST3 plugin are guaranteed to run the exact same engine.
#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

#if defined(__SSE__) || defined(_M_X64) || defined(_M_IX86) || defined(__x86_64__)
 #include <xmmintrin.h>
 #define FCM_X86 1
#endif

namespace fcm
{
constexpr double kPi    = 3.14159265358979323846;
constexpr double kTwoPi = 2.0 * kPi;

inline double dbToGain (double db) noexcept { return std::pow (10.0, db * 0.05); }
inline double gainToDb (double g, double floorDb = -200.0) noexcept
{
    return g > 0.0 ? std::max (floorDb, 20.0 * std::log10 (g)) : floorDb;
}
inline double powerToDb (double p, double floorDb = -200.0) noexcept
{
    return p > 0.0 ? std::max (floorDb, 10.0 * std::log10 (p)) : floorDb;
}

template <typename T> inline T clampv (T v, T lo, T hi) noexcept { return v < lo ? lo : (v > hi ? hi : v); }

/** One-pole coefficient for a given time constant (time to reach 1-1/e). */
inline double tauToCoef (double seconds, double sampleRate) noexcept
{
    if (seconds <= 0.0) return 0.0;
    return std::exp (-1.0 / (seconds * sampleRate));
}

/** Flush-to-zero / denormals-are-zero for the scope of an audio callback. */
class ScopedNoDenormals
{
public:
    ScopedNoDenormals() noexcept
    {
#if FCM_X86
        saved = _mm_getcsr();
        _mm_setcsr (saved | 0x8040); // FTZ | DAZ
#elif defined(__aarch64__)
        uint64_t fpcr;
        asm volatile ("mrs %0, fpcr" : "=r"(fpcr));
        saved = fpcr;
        fpcr |= (1ull << 24); // FZ
        asm volatile ("msr fpcr, %0" : : "r"(fpcr));
#endif
    }
    ~ScopedNoDenormals() noexcept
    {
#if FCM_X86
        _mm_setcsr ((unsigned int) saved);
#elif defined(__aarch64__)
        uint64_t fpcr = saved;
        asm volatile ("msr fpcr, %0" : : "r"(fpcr));
#endif
    }
private:
    uint64_t saved = 0;
};

/** Tiny DC offset injected into recursive filters as a portable denormal guard. */
constexpr double kAntiDenormal = 1.0e-30;

/** Linear-ramp parameter smoother. setTarget() may be called once per sub-block;
    next() is called per sample. No allocation. */
class LinearSmoother
{
public:
    void reset (double sampleRate, double rampSeconds, double initial) noexcept
    {
        rampLen = std::max (1, (int) std::lround (sampleRate * rampSeconds));
        current = target = initial;
        remaining = 0;
    }
    void setTarget (double t) noexcept
    {
        if (! (t < target) && ! (t > target)) return; // exact equality without -Wfloat-equal noise
        target = t;
        remaining = rampLen;
        step = (target - current) / (double) rampLen;
    }
    void snap (double v) noexcept { current = target = v; remaining = 0; }
    void snapToTarget() noexcept { current = target; remaining = 0; }
    double next() noexcept
    {
        if (remaining > 0)
        {
            current += step;
            if (--remaining == 0) current = target;
        }
        return current;
    }
    double get() const noexcept { return current; }
    double getTarget() const noexcept { return target; }
    bool isSmoothing() const noexcept { return remaining > 0; }
private:
    double current = 0, target = 0, step = 0;
    int rampLen = 1, remaining = 0;
};

/** Fixed-capacity integer-delay line (capacity chosen at prepare time). */
class DelayLine
{
public:
    void prepare (int maxDelay)
    {
        size = 1;
        while (size < maxDelay + 2) size <<= 1;
        mask = size - 1;
        buf.assign ((size_t) size, 0.0);
        w = 0;
        setDelay (std::min (delay, maxDelay));
    }
    void setDelay (int d) noexcept { delay = std::max (0, std::min (d, size - 2)); }
    int getDelay() const noexcept { return delay; }
    void clear() noexcept { std::fill (buf.begin(), buf.end(), 0.0); }
    double process (double x) noexcept
    {
        buf[(size_t) w] = x;
        const double y = buf[(size_t) ((w - delay) & mask)];
        w = (w + 1) & mask;
        return y;
    }
private:
    std::vector<double> buf { 0.0, 0.0 };
    int size = 2, mask = 1, w = 0, delay = 0;
};

/** Equal-power-free linear crossfader used for click-free bypass switching. */
class BypassFader
{
public:
    void reset (double sampleRate, double seconds, bool engaged) noexcept
    {
        len = std::max (1, (int) (sampleRate * seconds));
        pos = engaged ? len : 0;
        targetEngaged = engaged;
    }
    void setEngaged (bool e) noexcept { targetEngaged = e; }
    /** returns wet amount in [0,1] and advances. */
    double next() noexcept
    {
        if (targetEngaged) { if (pos < len) ++pos; }
        else               { if (pos > 0)   --pos; }
        return (double) pos / (double) len;
    }
    void snapToTarget() noexcept { pos = targetEngaged ? len : 0; }
    bool isFullyEngaged() const noexcept { return pos == len && targetEngaged; }
    bool isFullyBypassed() const noexcept { return pos == 0 && ! targetEngaged; }
private:
    int len = 1, pos = 0;
    bool targetEngaged = true;
};

/** Mid/side helpers (orthonormal-free 0.5 convention: M=(L+R)/2, S=(L-R)/2). */
inline void lrToMs (double l, double r, double& m, double& s) noexcept { m = 0.5 * (l + r); s = 0.5 * (l - r); }
inline void msToLr (double m, double s, double& l, double& r) noexcept { l = m + s; r = m - s; }

} // namespace fcm
