// FIVE CLICK MIX — DSP core (ported from AURUM Master): true-peak (inter-sample peak) estimation
//
// A polyphase windowed-sinc interpolator evaluates each input sample interval at
// several sub-sample positions (8x up to 50 kHz, 4x up to 100 kHz, 2x above), i.e. at
// least the 4x/192 kHz-equivalent resolution of ITU-R BS.1770-4 Annex 2. A
// parabolic fit through the largest sub-sample value and its neighbours then
// refines the estimate, so the residual under-read of the classic 4x method
// (up to ~0.5 dB near Nyquist) is reduced to a few hundredths of a dB.
// 64 taps per phase (Kaiser, beta 7): flat to ~20.5 kHz at 44.1 kHz.
#pragma once
#include "Common.h"

namespace fcm
{
class TruePeakDetector
{
public:
    static constexpr int kTapsPerPhase = 64;
    static constexpr int kMaxPhases = 8;

    void prepare (double sampleRate);
    void reset() noexcept;
    /** Latency (base-rate samples) between input and the interval the result refers to. */
    int getLatency() const noexcept { return kTapsPerPhase / 2; }
    int getNumPhases() const noexcept { return phases; }

    /** Feed one sample; returns the max |x| over the interpolated positions of the
        interval ending `getLatency()` samples ago (includes the sample itself). */
    inline double process (double x) noexcept
    {
        pos = (pos == 0 ? kTapsPerPhase : pos) - 1;
        hist[(size_t) pos] = x;
        hist[(size_t) (pos + kTapsPerPhase)] = x;
        const double* hp = hist.data() + pos;
        // v[0] = previous sample, v[1..phases-1] = sub-sample points (time order), v[phases] = current sample
        double v[kMaxPhases + 1];
        v[0] = std::abs (hp[kTapsPerPhase / 2 + 1]);
        v[phases] = std::abs (hp[kTapsPerPhase / 2]);
        for (int p = 1; p < phases; ++p)
        {
            const double* c = coefs[p];
            double acc = 0.0;
            for (int j = 0; j < kTapsPerPhase; ++j) acc += hp[j] * c[j];
            v[phases - p] = std::abs (acc);
        }
        double peak = std::max (v[0], v[phases]);
        int arg = -1;
        for (int k = 1; k < phases; ++k) if (v[k] > peak) { peak = v[k]; arg = k; }
        if (arg > 0)
        {
            const double y0 = v[arg - 1], y1 = v[arg], y2 = v[arg + 1];
            const double den = y0 - 2.0 * y1 + y2;
            if (den < 0.0) peak = std::max (peak, y1 - 0.125 * (y0 - y2) * (y0 - y2) / den);
        }
        return peak;
    }

private:
    int phases = 4;
    double coefs[kMaxPhases][kTapsPerPhase] {};
    std::vector<double> hist = std::vector<double> (kTapsPerPhase * 2, 0.0);
    int pos = 0;
};

} // namespace fcm
