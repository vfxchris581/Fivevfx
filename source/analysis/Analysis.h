// FIVE CLICK MIX — measurement of a track: spectrum, dynamics, transients, pitch/harmonics,
// stereo, loudness, plus a 100 ms x 40-band energy map used by the masking engine.
#pragma once
#include "../engine/Session.h"
#include <array>

namespace fcm
{
constexpr int kBands = 40;
struct BandLayout { double lo[kBands], mid[kBands], hi[kBands], kWeight[kBands]; };
const BandLayout& bandLayout();                        // ERB-spaced, 25 Hz - 18.5 kHz
int bandForFreq (double hz) noexcept;
using BandArray = std::array<float, kBands>;

struct Resonance { double freq, excessDb, q; };

struct TrackAnalysis
{
    bool silent = true;
    // level
    double lufs = -200, activeLufs = -200, peakDb = -200, truePeakDb = -200, crestDb = 0, rangeDb = 0, noiseFloorDb = -200, activeRatio = 0, dc = 0;
    double levelP50 = -200, levelP95 = -200;           // distribution of 10 ms RMS levels while active, dBFS
    double peakP90 = -200;                             // typical hit / phrase peak, dBFS
    // spectrum
    BandArray ltas {};                                 // mean power per band while active, dB
    double centroid = 0, flatness = 0, rolloff = 0, lowPeakHz = 0; std::vector<Resonance> resonances;
    double sibilanceDb = -60, sibilanceHz = 6500;      // 95th percentile of 5-11 kHz level relative to the whole signal
    // transients
    double onsetRate = 0, decayMs = 0, attackMs = 0, percussiveness = 0;
    // harmonics
    double voiced = 0, f0 = 0, f0RangeSt = 0, glide = 0, oddEven = 0;
    // stereo
    double correlation = 1, widthDb = -100; bool stereo = false;
    // time map
    int frames = 0; std::vector<float> map;            // frames x kBands power (K-weighting NOT applied)
    std::vector<float> onsetEnv;                       // 10 ms onset strength
    int64_t bestStart = 0; int64_t bestLength = 0;     // most active stretch, for closed-loop measurement
    const float* frame (int i) const noexcept { return map.data() + (size_t) i * kBands; }
};
TrackAnalysis analyseTrack (const AudioData& a, int64_t offset = 0, const std::function<bool()>& cancelled = {});

/** Role recognition: file-name vocabulary combined with an acoustic classifier (diagonal
    Gaussian scoring over the measured features). Works from audio alone if names are useless. */
struct RoleGuess { Role role = Role::other; double confidence = 0; std::string reason; Role audioRole = Role::other; double audioConfidence = 0; std::vector<std::pair<Role, double>> ranking; };
RoleGuess classify (const TrackAnalysis& a, const std::string& name);
Role roleFromName (const std::string& name, bool& found);

double estimateTempo (const std::vector<std::pair<const TrackAnalysis*, double>>& sources); // analysis + weight; 0 if unclear

/** Compares two microphones on the same source; true if flipping b clearly strengthens the sum. */
bool shouldInvertPolarity (const AudioData& ref, const AudioData& b, int64_t start, int64_t len, double* gainDb = nullptr);
}
