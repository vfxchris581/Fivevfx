// FIVE CLICK MIX — DSP core (ported from AURUM Master): look-ahead true-peak limiter
//
// Gain computation (all in the dB domain, stereo-linked):
//   1. detection: max over channels of the true-peak estimate (or sample peak)
//   2. required gain r[n] = knee curve that is never above min(0, T - peak)
//      where T = ceiling + allowance (allowance > 0 hands short peaks to the clipper)
//   3. adaptive release: e[n] = min(r[n], e[n-1]·c)   (instant attack, release in dB)
//        - program dependent: GR spikes above the running GR average recover fast,
//          sustained GR recovers slowly (no pumping / no distortion on dense material)
//        - frequency aware: release can't be faster than lfRatio·tLF, so bass-heavy
//          material is not modulated within its own waveform period (LF distortion)
//   4. sliding minimum over H = lookahead+2 samples
//   5. two cascaded moving averages (total support <= lookahead+1 samples): smooth
//      S-shaped attack whose shape/length is the mode's "attack"
// Because each stage can only lower the gain relative to every r[] inside its
// window and the audio is delayed by lookahead+1 (+ detector latency), the gain
// applied to every sample is <= the gain required for both adjacent inter-sample
// intervals. Peak control is therefore guaranteed, not approximated.
#pragma once
#include "Common.h"
#include "Filters.h"
#include "TruePeak.h"

namespace fcm
{
struct LimiterConfig
{
    double attackMs = 4.0;
    double kneeDb = 0.0;
    double releaseFastMs = 40.0;
    double releaseSlowMs = 400.0;
    double grAverageMs = 800.0;
    double lfReleaseMs = 60.0;      // minimum release for pure-LF material
    double allowBaseDb = 0.0;       // constant clipper allowance
    double allowTransientDb = 0.0;  // extra allowance for transient peaks only
};

class LookaheadLimiter
{
public:
    void prepare (double sampleRate, double lookaheadMs);
    void reset() noexcept;
    void setConfig (const LimiterConfig& c) noexcept;
    void setCeilingDb (double db) noexcept { ceilingTarget = db; }
    void setTruePeak (bool enabled) noexcept { useTruePeak = enabled; }
    void setExtraAllowanceDb (double db) noexcept { extraAllow = std::max (0.0, db); }

    /** In-place.
        ceilingDb  (optional) per-sample ceiling; otherwise setCeilingDb() is ramped per block.
        allowanceOut / ceilingOut (optional) receive, time-aligned with each OUTPUT sample, the
        allowance and ceiling (dB) the limiter used for it, so a downstream clipper completes
        exactly the job the limiter left for it. */
    void process (double* L, double* R, int n, const double* ceilingDb = nullptr,
                  double* allowanceOut = nullptr, double* ceilingOut = nullptr) noexcept;

    int getLatency() const noexcept { return lookahead + 1 + tpLatency; }
    float takeGr() noexcept { return grMeter.exchange (0.0f); }
    double getLastGainDb() const noexcept { return lastGainDb; }

private:
    double slidingMin (double v) noexcept;
    double box (int which, double v) noexcept;
    void setBoxLengths (int total) noexcept;

    double fs = 48000;
    int lookahead = 0, tpLatency = 0, cap = 0, capMask = 0;
    TruePeakDetector tp[2];
    DelayLine spDelay[2], audioDelay[2], allowDelay, ceilDelay;
    LimiterConfig cfg;
    bool useTruePeak = true;
    double ceilingTarget = -1.0, ceiling = -1.0, ceilingStep = 0.0, extraAllow = 0.0;

    // release / adaptivity
    double e = 0.0, grAvg = 0.0, avgCoef = 0.0, fastSec = 0.04, slowSec = 0.4, lfSec = 0.06;
    Biquad lfLp; double lfE = 0, allE = 0, lfCoef = 0;
    double envFast = 0, envSlow = 0, envFastRel = 0, envSlowAtt = 0, envSlowRel = 0;
    int envHold = 0, envHoldLen = 0;
    double allowBase = 0, allowBaseCoef = 0;

    // sliding minimum (monotonic deque)
    std::vector<double> dqVal; std::vector<int64_t> dqIdx;
    int dqHead = 0, dqTail = 0; int64_t counter = 0; int holdLen = 2;
    // boxcars
    std::vector<double> boxRing[2]; double boxSum[2] {}; int boxLen[2] { 1, 1 }, boxTarget[2] { 1, 1 }; int boxPos[2] {}; int boxRecount[2] {};

    double lastGainDb = 0.0;
    std::atomic<float> grMeter { 0.0f };
};

} // namespace fcm
