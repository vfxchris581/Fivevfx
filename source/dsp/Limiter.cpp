#include "Limiter.h"
#include "Meters.h"

namespace fcm
{
void LookaheadLimiter::prepare (double sampleRate, double lookaheadMs)
{
    fs = sampleRate;
    lookahead = std::max (1, (int) std::lround (lookaheadMs * 0.001 * fs));
    holdLen = lookahead + 2;
    for (auto& t : tp) t.prepare (fs);
    tpLatency = tp[0].getLatency();
    cap = 1; while (cap < holdLen + 4) cap <<= 1;
    capMask = cap - 1;
    dqVal.assign ((size_t) cap, 0.0);
    dqIdx.assign ((size_t) cap, 0);
    for (auto& r : boxRing) r.assign ((size_t) cap, 0.0);
    for (int c = 0; c < 2; ++c)
    {
        spDelay[c].prepare (tpLatency); spDelay[c].setDelay (tpLatency);
        audioDelay[c].prepare (lookahead + 1 + tpLatency); audioDelay[c].setDelay (lookahead + 1 + tpLatency);
    }
    allowDelay.prepare (lookahead + 1); allowDelay.setDelay (lookahead + 1);
    ceilDelay.prepare (lookahead + 1);  ceilDelay.setDelay (lookahead + 1);
    lfLp.setCoefs (BiquadCoefs::lowPass (fs, 150.0, 0.7071));
    lfCoef = tauToCoef (0.05, fs);
    // transientness: peak envelope with a 15 ms hold (covers a half period of 33 Hz, so steady
    // tones read as non-transient) against a slower envelope of that held peak
    envHoldLen = (int) std::lround (0.015 * fs);
    envFastRel = tauToCoef (0.010, fs);
    envSlowAtt = tauToCoef (0.080, fs);  // a drum hit stays "transient" for its first ~50-100 ms
    envSlowRel = tauToCoef (0.300, fs);
    allowBaseCoef = tauToCoef (0.020, fs);
    ceiling = ceilingTarget;
    setConfig (cfg);
    reset();
}

void LookaheadLimiter::reset() noexcept
{
    for (int c = 0; c < 2; ++c) { tp[c].reset(); spDelay[c].clear(); audioDelay[c].clear(); }
    allowDelay.clear(); ceilDelay.clear();
    e = grAvg = 0; lfLp.reset(); lfE = allE = 0; envFast = envSlow = 0; envHold = 0;
    allowBase = cfg.allowBaseDb + extraAllow;
    for (int b = 0; b < 2; ++b) boxLen[b] = boxTarget[b];
    dqHead = dqTail = 0; counter = 0;
    for (int b = 0; b < 2; ++b) { std::fill (boxRing[b].begin(), boxRing[b].end(), 0.0); boxSum[b] = 0; boxPos[b] = 0; boxRecount[b] = 0; }
    lastGainDb = 0;
    ceiling = ceilingTarget;
}

void LookaheadLimiter::setConfig (const LimiterConfig& c) noexcept
{
    cfg = c;
    avgCoef = tauToCoef (cfg.grAverageMs * 0.001, fs);
    fastSec = cfg.releaseFastMs * 0.001;
    slowSec = cfg.releaseSlowMs * 0.001;
    lfSec = cfg.lfReleaseMs * 0.001;
    const int total = clampv ((int) std::lround (cfg.attackMs * 0.001 * fs), 1, lookahead + 1);
    setBoxLengths (total);
}

void LookaheadLimiter::setBoxLengths (int total) noexcept
{
    // Lengths move towards their targets by one sample per sample (see box()), so a mode
    // change morphs the attack shape smoothly instead of stepping the gain.
    const int b1 = (total + 1) / 2;
    const int b2 = total - b1 + 1;
    boxTarget[0] = b1;
    boxTarget[1] = std::max (1, b2);
}

double LookaheadLimiter::slidingMin (double v) noexcept
{
    // pop larger-or-equal values from the back
    while (dqTail != dqHead && dqVal[(size_t) ((dqTail - 1) & capMask)] >= v) dqTail = (dqTail - 1) & capMask;
    dqVal[(size_t) dqTail] = v; dqIdx[(size_t) dqTail] = counter;
    dqTail = (dqTail + 1) & capMask;
    while (dqIdx[(size_t) dqHead] <= counter - holdLen) dqHead = (dqHead + 1) & capMask;
    ++counter;
    return dqVal[(size_t) dqHead];
}

double LookaheadLimiter::box (int b, double v) noexcept
{
    auto& ring = boxRing[b];
    // the window [pos-len, pos) is the current history; grow/shrink by at most one per sample
    if (boxLen[b] < boxTarget[b]) { boxSum[b] += ring[(size_t) ((boxPos[b] - boxLen[b] - 1) & capMask)]; ++boxLen[b]; }
    else if (boxLen[b] > boxTarget[b]) { boxSum[b] -= ring[(size_t) ((boxPos[b] - boxLen[b]) & capMask)]; --boxLen[b]; }
    const double old = ring[(size_t) ((boxPos[b] - boxLen[b]) & capMask)];
    ring[(size_t) boxPos[b]] = v;
    boxPos[b] = (boxPos[b] + 1) & capMask;
    boxSum[b] += v - old;
    if (++boxRecount[b] >= cap) // exact resynchronisation, removes floating-point drift
    {
        boxRecount[b] = 0;
        double s = 0.0;
        for (int k = 0; k < boxLen[b]; ++k) s += ring[(size_t) ((boxPos[b] - 1 - k) & capMask)];
        boxSum[b] = s;
    }
    const double avg = boxSum[b] / (double) boxLen[b];
    return avg > 0.0 ? 0.0 : avg;
}

void LookaheadLimiter::process (double* L, double* R, int n, const double* ceilingDb,
                                double* allowanceOut, double* ceilingOut) noexcept
{
    float maxGr = 0.0f;
    const double maxAllow = 4.0;
    // ceiling changes are ramped over the block to avoid steps in the required gain
    ceilingStep = (ceilingTarget - ceiling) / (double) std::max (1, n);
    for (int i = 0; i < n; ++i)
    {
        ceiling = ceilingDb ? ceilingDb[i] : ceiling + ceilingStep;
        const double xl = L[i], xr = R[i];

        // ---- 1. detection ----
        const double tpl = tp[0].process (xl), tpr = tp[1].process (xr);
        const double spl = std::abs (spDelay[0].process (xl)), spr = std::abs (spDelay[1].process (xr));
        const double pk = useTruePeak ? std::max (tpl, tpr) : std::max (spl, spr);
        const double pkDb = gainToDb (pk, -150.0);

        // ---- transientness of the peak signal (drives clipper allowance) ----
        if (pk >= envFast) { envFast = pk; envHold = envHoldLen; }
        else if (envHold > 0) --envHold;
        else envFast = pk + envFastRel * (envFast - pk);
        envSlow = envFast + (envFast > envSlow ? envSlowAtt : envSlowRel) * (envSlow - envFast);
        const double tr = clampv ((gainToDb (envFast + 1e-12) - gainToDb (envSlow + 1e-12) - 1.0) / 6.0, 0.0, 1.0);
        const double baseTarget = cfg.allowBaseDb + extraAllow;
        allowBase = baseTarget + allowBaseCoef * (allowBase - baseTarget);
        const double A = std::min (maxAllow, allowBase + cfg.allowTransientDb * tr);

        // ---- 2. required gain with knee (never above the hard requirement) ----
        const double over = pkDb - (ceiling + A);
        const double K = cfg.kneeDb;
        double r;
        if (K > 0.0 && over > -0.5 * K && over < 0.5 * K) r = -(over + 0.5 * K) * (over + 0.5 * K) / (2.0 * K);
        else r = over > 0.0 ? -over : 0.0;

        // ---- 3. adaptive release ----
        const double m = 0.5 * (xl + xr);
        const double lm = lfLp.process (m);
        lfE = lm * lm + lfCoef * (lfE - lm * lm);
        allE = m * m + lfCoef * (allE - m * m);
        const double lfRatio = allE > 1.0e-12 ? clampv (lfE / allE, 0.0, 1.0) : 0.0;
        const double gr = -e;
        grAvg = gr + avgCoef * (grAvg - gr);
        const double tt = clampv ((gr - grAvg) / 3.0, 0.0, 1.0);
        double tau = slowSec + tt * (fastSec - slowSec);
        tau = std::max (tau, lfRatio * lfSec);
        const double c = std::exp (-1.0 / (tau * fs));
        e = std::min (r, e * c);
        if (e > -1.0e-7) e = std::min (r, 0.0);

        // ---- 4./5. hold + smoothing ----
        const double held = slidingMin (e);
        const double g1 = box (0, held);
        const double gDb = box (1, g1);
        lastGainDb = gDb;
        const double g = gDb < 0.0 ? dbToGain (gDb) : 1.0;

        L[i] = audioDelay[0].process (xl) * g;
        R[i] = audioDelay[1].process (xr) * g;
        const double aOut = allowDelay.process (A);
        const double cOut = ceilDelay.process (ceiling);
        if (allowanceOut) allowanceOut[i] = aOut;
        if (ceilingOut) ceilingOut[i] = cOut;
        maxGr = std::max (maxGr, (float) -gDb);
    }
    if (! ceilingDb) ceiling = ceilingTarget;
    atomicMax (grMeter, maxGr);
}

} // namespace fcm
