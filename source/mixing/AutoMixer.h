// FIVE CLICK MIX — automatic mixing. Everything here is measurement-driven signal
// processing (no neural network): parameters are derived from the analysis, then verified by
// processing the real audio and correcting ("closed loop"). Results are ordinary strip and
// mixer parameters, so every decision stays editable and undoable.
#pragma once
#include "../engine/MixEngine.h"
#include "Masking.h"

namespace fcm
{
enum class Direction { balanced, modernMetal, rock, pop, hiphop, electronic, acoustic, vintage, count };
const char* directionName (Direction d) noexcept;
const char* directionId (Direction d) noexcept;
Direction directionFromId (const std::string& s) noexcept;
double directionLoudness (Direction d) noexcept; // default integrated target, LUFS

struct Decision { std::string scope, text; };
struct MixReport
{
    std::vector<Decision> decisions; double bpm = 0;
    std::vector<std::string> names; std::vector<int> ids; std::vector<double> audibleBefore, audibleAfter; std::vector<std::vector<double>> pairBefore, pairAfter;
    int owner[kBands]; double ownerShare[kBands]; double premasterLufs = -200, finalLufs = -200, finalTruePeak = -200, finalLra = 0;
    MixReport() { for (int b = 0; b < kBands; ++b) { owner[b] = -1; ownerShare[b] = 0; } }
    void add (std::string s, std::string t) { decisions.push_back ({ std::move (s), std::move (t) }); }
    void clearScope (const std::string& prefix);
};
using Progress = std::function<bool (double, const std::string&)>; // return false to cancel

/** Runs fn(i) for all i on several background threads (never used on the audio thread). */
void parallelFor (int n, const std::function<void (int)>& fn, int threads = 0);

struct StripMeasure { double activeLufs = -200, peakDb = -200, grP90 = 0; BandArray ltas {}; };
/** Processes the busiest part of a track through its real strip and measures the result. */
StripMeasure measureStrip (const AudioData& a, const TrackAnalysis& t, const ParamSet& p, const InsertRack* inserts = nullptr);

class AutoMixer
{
public:
    /** Step 2: analysis + instrument recognition + bus assignment. */
    static bool analyse (Session& s, MixReport& r, const Progress& p = {});
    static void assignRole (Track& t, Role role, bool byUser);
    /** Step 3: channel strips. */
    static bool buildStrips (Session& s, Direction d, MixReport& r, const Progress& p = {});
    /** Step 4: levels, panorama, masking, sends, buses. */
    static bool mix (Session& s, Direction d, MixReport& r, const Progress& p = {});
    /** Step 5: mix-bus tone, glue, loudness. */
    static bool finalise (Session& s, Direction d, double targetLufs, MixReport& r, const Progress& p = {});

    /** Builds one strip (also used by the plug-in). Resets the strip first. */
    static void buildStrip (ParamSet& p, const AudioData& a, const TrackAnalysis& t, Role role, Direction d, std::vector<std::string>& why);
    /** Loudness of each role relative to the lead vocal, LU. */
    static double roleLevel (Role r, Direction d) noexcept;
    static BandArray mixTarget (Direction d) noexcept;
    static MaskResult maskingOf (const Session& s, std::vector<int>* ids = nullptr, std::vector<std::string>* names = nullptr, bool raw = false, const std::vector<StripMeasure>* measured = nullptr);
};
}
