// FIVE CLICK MIX — DSP core (ported from AURUM Master): level metering (sample peak, true peak, RMS, VU, correlation)
#pragma once
#include "Common.h"
#include "TruePeak.h"

namespace fcm
{
inline void atomicMax (std::atomic<float>& a, float v) noexcept
{
    float cur = a.load (std::memory_order_relaxed);
    while (v > cur && ! a.compare_exchange_weak (cur, v, std::memory_order_relaxed)) {}
}

class LevelMeters
{
public:
    void prepare (double sampleRate)
    {
        fs = sampleRate;
        rmsCoef = tauToCoef (0.3 / 2.0, fs);   // ~300 ms integration (mean-square, tau = T/2)
        vuCoef  = tauToCoef (0.045, fs);        // two cascaded poles: 99 % of step in ~300 ms
        corrCoef = tauToCoef (0.3, fs);
        for (auto& t : tp) t.prepare (fs);
        reset();
    }
    void reset() noexcept
    {
        for (int c = 0; c < 2; ++c) { ms[c] = 0; vu1[c] = vu2[c] = 0; tp[c].reset(); }
        lr = ll = rr = 0;
        for (int c = 0; c < 2; ++c)
        {
            pendingPeak[c] = 0.0f; pendingTp[c] = 0.0f; holdPeak[c] = 0.0f; holdTp[c] = 0.0f;
            rmsOut[c] = 0.0f; vuOut[c] = 0.0f;
        }
        corrOut = 1.0f;
    }
    void requestHoldReset() noexcept { holdResetRequested.store (true); }

    void process (const double* L, const double* R, int n) noexcept
    {
        if (holdResetRequested.exchange (false))
            for (int c = 0; c < 2; ++c) { holdPeak[c] = 0.0f; holdTp[c] = 0.0f; }
        const double* in[2] = { L, R };
        float pk[2] = { 0, 0 }, tpk[2] = { 0, 0 };
        for (int i = 0; i < n; ++i)
        {
            for (int c = 0; c < 2; ++c)
            {
                const double x = in[c][i], ax = std::abs (x);
                pk[c] = std::max (pk[c], (float) ax);
                tpk[c] = std::max (tpk[c], (float) tp[c].process (x));
                ms[c] = x * x + rmsCoef * (ms[c] - x * x);
                vu1[c] = ax + vuCoef * (vu1[c] - ax);
                vu2[c] = vu1[c] + vuCoef * (vu2[c] - vu1[c]);
            }
            const double l = L[i], r = R[i];
            lr = l * r + corrCoef * (lr - l * r);
            ll = l * l + corrCoef * (ll - l * l);
            rr = r * r + corrCoef * (rr - r * r);
        }
        for (int c = 0; c < 2; ++c)
        {
            atomicMax (pendingPeak[c], pk[c]);
            atomicMax (pendingTp[c], tpk[c]);
            atomicMax (holdPeak[c], pk[c]);
            atomicMax (holdTp[c], tpk[c]);
            rmsOut[c].store ((float) std::sqrt (std::max (0.0, ms[c])), std::memory_order_relaxed);
            vuOut[c].store ((float) (vu2[c] * 1.1107207345395915), std::memory_order_relaxed); // avg-rectified -> sine RMS
        }
        const double den = std::sqrt (ll * rr);
        corrOut.store (den > 1.0e-12 ? (float) clampv (lr / den, -1.0, 1.0) : 1.0f, std::memory_order_relaxed);
    }

    // UI-side readers. "take" functions return the max since the previous call.
    float takePeak (int ch) noexcept { return pendingPeak[ch].exchange (0.0f); }
    float takeTruePeak (int ch) noexcept { return pendingTp[ch].exchange (0.0f); }
    float getHoldPeak (int ch) const noexcept { return holdPeak[ch].load(); }
    float getHoldTruePeak (int ch) const noexcept { return holdTp[ch].load(); }
    float getRms (int ch) const noexcept { return rmsOut[ch].load(); }
    float getVu (int ch) const noexcept { return vuOut[ch].load(); }
    float getCorrelation() const noexcept { return corrOut.load(); }

private:
    double fs = 48000, rmsCoef = 0, vuCoef = 0, corrCoef = 0;
    double ms[2] {}, vu1[2] {}, vu2[2] {}, lr = 0, ll = 0, rr = 0;
    TruePeakDetector tp[2];
    std::atomic<float> pendingPeak[2] {}, pendingTp[2] {}, holdPeak[2] {}, holdTp[2] {}, rmsOut[2] {}, vuOut[2] {};
    std::atomic<float> corrOut { 1.0f };
    std::atomic<bool> holdResetRequested { false };
};

} // namespace fcm
