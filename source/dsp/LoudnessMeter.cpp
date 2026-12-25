#include "LoudnessMeter.h"

namespace fcm
{
void LoudnessMeter::prepare (double sampleRate)
{
    fs = sampleRate;
    for (int c = 0; c < 2; ++c)
    {
        shelf[c].setCoefs (BiquadCoefs::kWeightShelf (fs));
        hp[c].setCoefs (BiquadCoefs::kWeightHighPass (fs));
    }
    subBlockLen = (int) std::lround (fs * 0.1);
    blkCount.assign (kNumBins, 0);
    blkEnergy.assign (kNumBins, 0.0);
    stCount.assign (kNumBins, 0);
    stEnergy.assign (kNumBins, 0.0);
    if (graphM.size() != (size_t) kGraphLen)
    {
        graphM = std::vector<std::atomic<float>> ((size_t) kGraphLen);
        graphS = std::vector<std::atomic<float>> ((size_t) kGraphLen);
        uiHist = std::vector<std::atomic<uint32_t>> ((size_t) kUiHistBins);
    }
    reset();
}

void LoudnessMeter::reset() noexcept
{
    for (int c = 0; c < 2; ++c) { shelf[c].reset(); hp[c].reset(); }
    subPos = 0; subAcc = 0.0; ringPos = 0; subBlocksSeen = 0;
    std::fill (std::begin (ring), std::end (ring), 0.0);
    std::fill (blkCount.begin(), blkCount.end(), 0u);
    std::fill (blkEnergy.begin(), blkEnergy.end(), 0.0);
    std::fill (stCount.begin(), stCount.end(), 0u);
    std::fill (stEnergy.begin(), stEnergy.end(), 0.0);
    momentary = -200.0f; shortTerm = -200.0f; integrated = -200.0f; lra = 0.0f;
    maxMomentary = -200.0f; maxShortTerm = -200.0f;
    for (auto& g : graphM) g.store (-200.0f, std::memory_order_relaxed);
    for (auto& g : graphS) g.store (-200.0f, std::memory_order_relaxed);
    for (auto& h : uiHist) h.store (0, std::memory_order_relaxed);
    graphCount.store (0);
}

void LoudnessMeter::process (const double* L, const double* R, int n) noexcept
{
    if (resetRequested.exchange (false)) reset();
    for (int i = 0; i < n; ++i)
    {
        const double l = hp[0].process (shelf[0].process (L[i]));
        const double r = hp[1].process (shelf[1].process (R[i]));
        subAcc += l * l + r * r; // channel weights G_L = G_R = 1.0
        if (++subPos >= subBlockLen) finishSubBlock();
    }
}

void LoudnessMeter::finishSubBlock() noexcept
{
    ring[ringPos] = subAcc / (double) subBlockLen;
    ringPos = (ringPos + 1) % 30;
    subAcc = 0.0; subPos = 0;
    ++subBlocksSeen;

    auto meanOfLast = [this] (int count)
    {
        const int avail = std::min (count, subBlocksSeen);
        double s = 0.0;
        for (int k = 1; k <= avail; ++k) s += ring[(ringPos - k + 30) % 30];
        return s / (double) count; // windows are zero-padded at start-up
    };

    const double mEnergy = meanOfLast (4);
    const double sEnergy = meanOfLast (30);
    const double mL = energyToLufs (mEnergy);
    const double sL = energyToLufs (sEnergy);
    momentary.store ((float) mL, std::memory_order_relaxed);
    shortTerm.store ((float) sL, std::memory_order_relaxed);
    if (mL > maxMomentary.load()) maxMomentary.store ((float) mL);
    if (subBlocksSeen >= 30 && sL > maxShortTerm.load()) maxShortTerm.store ((float) sL);

    // Gating block (400 ms, 75 % overlap) completes every 100 ms once 4 sub-blocks exist.
    if (subBlocksSeen >= 4 && mL >= kMinLufs)
    {
        const int b = std::min (kNumBins - 1, std::max (0, binFor (mL)));
        ++blkCount[(size_t) b];
        blkEnergy[(size_t) b] += mEnergy;
        recomputeIntegrated();
    }
    // Short-term values for LRA, only once a full 3 s window exists.
    if (subBlocksSeen >= 30 && sL >= kMinLufs)
    {
        const int b = std::min (kNumBins - 1, std::max (0, binFor (sL)));
        ++stCount[(size_t) b];
        stEnergy[(size_t) b] += sEnergy;
        recomputeRange();
        const int ub = (int) std::floor ((sL + 60.0) / 0.5);
        if (ub >= 0 && ub < kUiHistBins) uiHist[(size_t) ub].fetch_add (1, std::memory_order_relaxed);
    }

    const uint64_t gc = graphCount.load (std::memory_order_relaxed);
    graphM[(size_t) (gc % kGraphLen)].store ((float) mL, std::memory_order_relaxed);
    graphS[(size_t) (gc % kGraphLen)].store ((float) sL, std::memory_order_relaxed);
    graphCount.store (gc + 1, std::memory_order_release);
}

void LoudnessMeter::recomputeIntegrated() noexcept
{
    double eSum = 0.0; uint64_t cnt = 0;
    for (int b = 0; b < kNumBins; ++b) { eSum += blkEnergy[(size_t) b]; cnt += blkCount[(size_t) b]; }
    if (cnt == 0) return;
    const double relGate = energyToLufs (eSum / (double) cnt) - 10.0;
    const int startBin = std::max (0, binFor (relGate));
    double e2 = 0.0; uint64_t c2 = 0;
    for (int b = startBin; b < kNumBins; ++b)
    {
        // a bin straddling the gate is included only if its centre is above the gate
        if (kMinLufs + b * kBinWidth <= relGate) continue;
        e2 += blkEnergy[(size_t) b]; c2 += blkCount[(size_t) b];
    }
    if (c2 > 0) integrated.store ((float) energyToLufs (e2 / (double) c2), std::memory_order_relaxed);
}

void LoudnessMeter::recomputeRange() noexcept
{
    double eSum = 0.0; uint64_t cnt = 0;
    for (int b = 0; b < kNumBins; ++b) { eSum += stEnergy[(size_t) b]; cnt += stCount[(size_t) b]; }
    if (cnt == 0) return;
    const double relGate = energyToLufs (eSum / (double) cnt) - 20.0;
    const int startBin = std::max (0, binFor (relGate));
    uint64_t c2 = 0;
    for (int b = startBin; b < kNumBins; ++b)
        if (kMinLufs + b * kBinWidth > relGate) c2 += stCount[(size_t) b];
    if (c2 < 2) { lra.store (0.0f); return; }
    const double lo = 0.10 * (double) (c2 - 1), hi = 0.95 * (double) (c2 - 1);
    double loVal = 0, hiVal = 0; bool gotLo = false;
    uint64_t acc = 0;
    for (int b = startBin; b < kNumBins; ++b)
    {
        if (kMinLufs + b * kBinWidth <= relGate) continue;
        const uint32_t c = stCount[(size_t) b];
        if (c == 0) continue;
        acc += c;
        const double v = kMinLufs + b * kBinWidth;
        if (! gotLo && (double) acc > lo) { loVal = v; gotLo = true; }
        if ((double) acc > hi) { hiVal = v; break; }
    }
    lra.store ((float) (hiVal - loVal), std::memory_order_relaxed);
}

} // namespace fcm
