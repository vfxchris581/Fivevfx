// FIVE CLICK MIX — frequency-masking model
//
// Works on 100 ms x 40 ERB-band energy maps of every source AFTER its strip and fader.
// Each source's energy is spread to neighbouring bands (steep downwards, shallow upwards, as
// in human hearing); a target band is audible to the extent that its own energy stands above
// the spread energy of everything else at that moment.
#pragma once
#include "../analysis/Analysis.h"

namespace fcm
{
struct MaskSource { std::string name; int id = 0; int group = 0; int frames = 0; const float* map = nullptr; BandArray gain {}; double importance = 1; }; // gain: linear power per band (strip + fader)

struct MaskResult
{
    std::vector<double> audible;                       // 0..1 per source, loudness weighted
    std::vector<std::vector<double>> pair;             // pair[t][m]: share of target t hidden by m alone, 0..1
    std::vector<BandArray> bandLoss;                   // per target: hidden loudness share by band
    int owner[kBands] {}; double ownerShare[kBands] {}; // frequency ownership (index of source, -1 = nobody)
};
MaskResult computeMasking (const std::vector<MaskSource>& s, int maxFrames = 1200);
}
