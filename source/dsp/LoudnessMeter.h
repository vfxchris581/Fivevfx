// FIVE CLICK MIX — DSP core (ported from AURUM Master): ITU-R BS.1770-4 / EBU R128 loudness measurement
//
//  * K-weighting (stage 1 shelf + stage 2 RLB high-pass) computed for any sample rate
//  * Momentary (400 ms), Short-term (3 s) sliding windows updated every 100 ms
//  * Integrated loudness: 400 ms blocks with 75 % overlap, absolute gate -70 LUFS,
//    relative gate -10 LU (BS.1770-4 §2.7)
//  * Loudness range (EBU Tech 3342): short-term values, absolute gate -70 LUFS,
//    relative gate -20 LU, LRA = P95 - P10
// All storage is allocated in prepare(); the audio-thread path never allocates.
// Readers on other threads use the atomic getters.
#pragma once
#include "Common.h"
#include "Filters.h"

namespace fcm
{
class LoudnessMeter
{
public:
    static constexpr double kMinLufs = -70.0;
    static constexpr double kMaxLufs = 10.0;
    static constexpr double kBinWidth = 0.01;
    static constexpr int    kNumBins = 8001; // -70 .. +10 LUFS in 0.01 LU steps
    static constexpr int    kGraphLen = 6000; // 10 minutes of 100 ms points
    static constexpr int    kUiHistBins = 120; // -60 .. 0 LUFS, 0.5 LU per bin

    void prepare (double sampleRate);
    /** Clears all measurement state (integrated, LRA, histograms, graph). Audio thread only. */
    void reset() noexcept;
    /** Thread-safe request: the audio thread resets at the start of its next block. */
    void requestReset() noexcept { resetRequested.store (true); }

    void process (const double* L, const double* R, int n) noexcept;

    // ---- results (thread-safe) ----
    float getMomentary() const noexcept  { return momentary.load (std::memory_order_relaxed); }
    float getShortTerm() const noexcept  { return shortTerm.load (std::memory_order_relaxed); }
    float getIntegrated() const noexcept { return integrated.load (std::memory_order_relaxed); }
    float getLoudnessRange() const noexcept { return lra.load (std::memory_order_relaxed); }
    float getMaxMomentary() const noexcept { return maxMomentary.load (std::memory_order_relaxed); }
    float getMaxShortTerm() const noexcept { return maxShortTerm.load (std::memory_order_relaxed); }

    /** Loudness graph: returns number of points written so far (monotonic). */
    uint64_t getGraphWriteCount() const noexcept { return graphCount.load (std::memory_order_acquire); }
    float getGraphMomentary (uint64_t index) const noexcept { return graphM[(size_t) (index % kGraphLen)].load (std::memory_order_relaxed); }
    float getGraphShortTerm (uint64_t index) const noexcept { return graphS[(size_t) (index % kGraphLen)].load (std::memory_order_relaxed); }
    uint32_t getUiHistogram (int bin) const noexcept { return uiHist[(size_t) bin].load (std::memory_order_relaxed); }

    static double energyToLufs (double meanSquare) noexcept { return meanSquare > 0.0 ? -0.691 + 10.0 * std::log10 (meanSquare) : -200.0; }
    static double lufsToEnergy (double lufs) noexcept { return std::pow (10.0, (lufs + 0.691) / 10.0); }

private:
    void finishSubBlock() noexcept;
    void recomputeIntegrated() noexcept;
    void recomputeRange() noexcept;
    static int binFor (double lufs) noexcept { return (int) std::lround ((lufs - kMinLufs) / kBinWidth); }

    double fs = 48000.0;
    Biquad shelf[2], hp[2];
    int subBlockLen = 4800, subPos = 0;
    double subAcc = 0.0;
    double ring[30] {};
    int ringPos = 0, subBlocksSeen = 0;

    // integrated (gating blocks)
    std::vector<uint32_t> blkCount;
    std::vector<double>   blkEnergy;
    // loudness range (short-term values)
    std::vector<uint32_t> stCount;
    std::vector<double>   stEnergy;

    std::atomic<float> momentary { -200.0f }, shortTerm { -200.0f }, integrated { -200.0f }, lra { 0.0f },
                       maxMomentary { -200.0f }, maxShortTerm { -200.0f };
    std::atomic<bool> resetRequested { false };

    std::vector<std::atomic<float>> graphM, graphS;
    std::atomic<uint64_t> graphCount { 0 };
    std::vector<std::atomic<uint32_t>> uiHist;
};

} // namespace fcm
