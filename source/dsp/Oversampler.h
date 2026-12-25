// FIVE CLICK MIX — DSP core: linear-phase polyphase half-band oversampling
//
// Kaiser half-band FIR stages, 120 dB stop-band; stage 1 is flat to 20 kHz at 44.1 kHz.
// Tap counts give an exact integer base-rate latency for up+down, so dry and wet paths
// align sample-exactly. Symmetric folding halves the multiply count.
#pragma once
#include "Common.h"

namespace fcm
{
std::vector<double> designHalfBand (int numTaps, double stopbandDb);
double besselI0 (double x) noexcept;

class HalfBandStage
{
public:
    void prepare (const std::vector<double>& taps);
    void reset() noexcept;
    void upsample (const double* in, double* out, int n) noexcept;
    void downsample (const double* in, double* out, int n) noexcept;
private:
    struct Phase { int start = 0; std::vector<double> half; int len = 0; };
    static double dot (const double* h, const Phase& p) noexcept;
    Phase ph[2];
    std::vector<double> up, even, odd;
    int upPos = 0, dnPos = 0, len = 0;
};

/** Per-channel oversampler, factor 1, 2 or 4. */
class Oversampler
{
public:
    void prepare (int factor, int channels, int maxBlock);
    void reset() noexcept;
    int getFactor() const noexcept { return factor; }
    int getLatency() const noexcept { return latency; }
    /** returns the internal buffer with n*factor samples */
    double* up (int ch, const double* in, int n) noexcept;
    void down (int ch, double* out, int n) noexcept;
private:
    int factor = 1, stages = 0, latency = 0;
    struct Chan { HalfBandStage st[2]; std::vector<double> buf[3]; };
    std::vector<Chan> chans;
};
}
