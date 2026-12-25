// FIVE CLICK MIX — DSP core: the complete channel strip (used by tracks, buses, master and plug-in)
//
// trim/polarity > HP/LP > gate > 6-band static/dynamic EQ > keyed ducker > compressor >
// multiband > de-esser > transient designer > exciter/saturation/clipper > imager > output
#pragma once
#include "Color.h"
#include "Params.h"

namespace fcm
{
struct StripMeters
{
    std::atomic<float> inPeak { 0 }, outPeakL { 0 }, outPeakR { 0 }, outMs { 0 }, compGr { 0 }, gateGr { 0 }, deGr { 0 }, duckGr { 0 }, mbGr[3] {}, clipGr { 0 };
};

class ChannelStrip
{
public:
    void prepare (double sampleRate, int channels, bool oversample = true);
    void reset() noexcept;
    /** Jump all smoothers to the current parameters (offline render start, session load). */
    void snap (const ParamSet& p) noexcept { pull (p); snapAll(); }
    int latency() const noexcept { return color.latency(); }
    /** In place. R is ignored for mono strips. key may be null (ducker then stays idle). Any n. */
    void process (double* L, double* R, int n, const double* keyL, const double* keyR, const ParamSet& p, StripMeters* m = nullptr) noexcept;
    double bandDynamicDb (int b) const noexcept { return bands[b].dynamicGainDb(); }
private:
    void pull (const ParamSet& p) noexcept;
    void snapAll() noexcept;
    double fs = 48000; int nch = 2; uint32_t seen = 0; bool have = false, duckOn = false;
    Glide in, out; CutFilter hp, lpf; Gate gate; EqBand bands[kEqBands], duck; Compressor comp; MultibandComp mb; DeEsser de; TransientDesigner tr; ColorStage color; Imager img;
    double msAcc = 0; int64_t silent = 0; bool asleep = false;
};
}
