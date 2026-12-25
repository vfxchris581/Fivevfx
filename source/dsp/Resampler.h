// FIVE CLICK MIX — DSP core (ported from AURUM Master): offline high-quality sample-rate conversion
//
// Kaiser-windowed sinc interpolation (beta 12, ~120 dB stop-band) evaluated from a
// 4096-phase table with linear interpolation between phases. The anti-alias cutoff
// is placed at 0.5·min(fsIn, fsOut) with a pass-band up to 0.4535·min(fsIn, fsOut)
// (20 kHz at 44.1 kHz). Intended for file import/export — it allocates and must
// not be used on the audio thread.
#pragma once
#include "Common.h"

namespace fcm
{
class SincResampler
{
public:
    SincResampler (double fsIn, double fsOut);
    /** Converts a whole channel. Output length = ceil(n * fsOut / fsIn). */
    std::vector<double> process (const double* in, size_t n) const;
    size_t outputLength (size_t n) const { return (size_t) std::ceil ((double) n * ratio); }
private:
    inline double kernel (double u) const noexcept; // u in input samples
    double ratio = 1.0, fc = 0.5; // fc in cycles per input sample
    int halfTaps = 32;
    static constexpr int kPhases = 4096;
    std::vector<double> table; // kernel sampled at u = k / kPhases, k = 0..halfTaps*kPhases+1
};

} // namespace fcm
