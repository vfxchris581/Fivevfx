#include "Analysis.h"
#include <cctype>

namespace fcm
{
static bool has (const std::vector<std::string>& t, std::initializer_list<const char*> w) { for (auto& x : t) for (auto* q : w) if (x == q) return true; return false; }

Role roleFromName (const std::string& name, bool& found)
{
    // tokens: split on anything that is not a letter, on camelCase humps, and off digits
    std::vector<std::string> t; std::string cur, raw; auto flush = [&] { if (! cur.empty()) t.push_back (cur); cur.clear(); };
    for (size_t i = 0; i < name.size(); ++i) { const char c = name[i]; if (! std::isalpha ((unsigned char) c)) { flush(); continue; } if (std::isupper ((unsigned char) c) && i && std::islower ((unsigned char) name[i - 1])) flush(); cur += (char) std::tolower ((unsigned char) c); raw += (char) std::tolower ((unsigned char) c); }
    flush(); found = true; auto in = [&] (const char* s) { return raw.find (s) != std::string::npos; };
    const bool gtr = in ("guitar") || in ("gitarre") || has (t, { "gtr", "gtrs", "git", "gt", "gits", "strat", "tele", "lespaul" });
    const bool vox = in ("vocal") || in ("vox") || has (t, { "voc", "vocs", "voice", "singer", "vx" });
    if (has (t, { "bgv", "bgvs", "bv", "bvs", "bvox", "choir", "harmony", "harmonies", "harm", "backing", "gang", "adlib", "adlibs" }) || (vox && (has (t, { "back", "bg", "double", "dbl", "dub", "background", "stack", "chant" }) || in ("backvo")))) return Role::backingVocal;
    if (vox || has (t, { "lv", "ldvox", "lvox", "scream", "screams", "growl", "growls", "rap" })) return Role::leadVocal;
    if (in ("kick") || in ("bassdrum") || has (t, { "kik", "bd", "kd", "kck" }) || (has (t, { "bass" }) && has (t, { "drum" }))) return Role::kick;
    if (in ("snare") || has (t, { "sn", "sd", "snr", "snares", "rim", "sidestick" })) return Role::snare;
    if (in ("hihat") || has (t, { "hh", "hat", "hats", "hihats" })) return Role::hihat;
    if (has (t, { "tom", "toms", "floortom", "racktom", "ft", "rt" }) || in ("floortom") || in ("racktom")) return Role::tom;
    if (in ("overhead") || in ("cymbal") || has (t, { "oh", "ohs", "cym", "cyms", "crash", "ride", "china", "splash", "spot" })) return Role::overhead;
    if (has (t, { "room", "rooms", "rm", "amb", "ambience", "ambient" }) && ! gtr) return Role::room;
    if (in ("percussion") || in ("tambourine") || in ("shaker") || has (t, { "perc", "tamb", "clap", "claps", "conga", "congas", "bongo", "bongos", "cowbell", "cajon", "snap", "snaps", "triangle", "tabla" })) return Role::percussion;
    if (has (t, { "drums", "drum", "drumloop", "loop", "beat", "breakbeat", "kit" })) return Role::drumLoop;
    if ((in ("bass") || has (t, { "bs", "sub", "bg", "808" })) && ! (gtr && has (t, { "rhythm", "lead" }))) return Role::bass;
    if (has (t, { "acoustic", "acou", "acgtr", "acgt", "agtr", "nylon", "ukulele", "uke", "banjo", "mandolin", "ac" }) || in ("acoustic")) return Role::acousticGuitar;
    if (gtr) return has (t, { "lead", "solo", "ld", "melody", "lick", "licks", "harmony" }) ? Role::leadGuitar : Role::rhythmGuitar;
    if (has (t, { "rhythm", "rhy", "rhythms", "chug", "chugs", "riff", "powerchord", "gtrl", "gtrr" })) return Role::rhythmGuitar;
    if (in ("piano") || in ("organ") || in ("rhodes") || in ("wurli") || has (t, { "keys", "key", "pno", "clav", "epiano", "ep", "hammond", "keyboard" })) return Role::keys;
    if (in ("string") || in ("violin") || in ("cello") || in ("orchestra") || in ("brass") || has (t, { "viola", "strs", "orch", "horn", "horns", "trumpet", "sax", "flute" })) return Role::strings;
    if (in ("synth") || has (t, { "pad", "pads", "arp", "pluck", "syn", "lead" })) return has (t, { "solo" }) ? Role::leadGuitar : Role::synth;
    if (has (t, { "fx", "sfx", "riser", "impact", "noise", "sweep", "effect", "effects", "drop" })) return Role::fx;
    if (has (t, { "solo" })) return Role::leadGuitar;
    found = false; return Role::other;
}

namespace
{
enum F { cent, low, high, crest, onset, dec, voiced, pitch, glide, flat, lowpk, nF };
struct G { float m, s; };
struct Model { Role r; G g[nF]; };
// mean / deviation of each feature per instrument, set from measurements of real one-shots,
// loops, speech and stems (docs/ANALYSIS.md) and widened for microphone bleed.
const Model kModels[] = {
    //                      centroid      <120 Hz dB   >5 kHz dB     crest       onsets/s    decay       voiced       pitch        glide       flatness     low peak
    { Role::kick,         { { -.7f, 1.2f }, { -1, 2.5f }, { -34, 15 }, { 13, 3 },  { 2, 1 },    { .8f, 1.3f }, { .6f, .4f },  { -2, .6f },  { .1f, .3f },  { -3, 1 },     { 0, .4f } } },
    { Role::snare,        { { 2.1f, .9f },  { -21, 7 },   { -9, 7 },   { 14.5f, 3 }, { 1.6f, .7f }, { .1f, .9f }, { .3f, .35f }, { -.3f, .8f }, { .1f, .3f }, { -.9f, .7f }, { 1.6f, .35f } } },
    { Role::tom,          { { .1f, .7f },   { -3, 4.5f }, { -34, 9 },  { 14, 3 },  { 2, 1.3f }, { 1, .9f },   { .85f, .25f }, { -1.25f, .5f }, { .7f, .5f }, { -3.2f, .7f }, { .9f, .4f } } },
    { Role::hihat,        { { 2.9f, .7f },  { -33, 8 },   { -1.8f, 3 }, { 15.5f, 3 }, { 4, 1.7f }, { 2, 3 },  { .05f, .2f }, { 0, 3 },     { 0, .3f },   { -.95f, .7f }, { 1.3f, 1 } } },
    { Role::overhead,     { { 2.8f, .4f },  { -33, 11 },  { -2, 2.5f }, { 20, 4 }, { 1, 1 },    { 2.4f, 1.2f }, { .04f, .12f }, { 0, 3 }, { 0, .2f },   { -.95f, .3f }, { 1.2f, 1 } } },
    { Role::drumLoop,     { { 2, .45f },    { -9, 6.5f }, { -11, 5 },  { 17, 3 },  { 3.4f, 1.6f }, { .7f, 1 }, { .1f, .17f }, { -1.5f, 2 }, { 0, .3f },   { -.95f, .4f }, { .6f, .8f } } },
    { Role::percussion,   { { 1.2f, .9f },  { -20, 9 },   { -23, 9 },  { 18, 4 },  { 3.2f, 1.2f }, { .3f, 1.6f }, { .55f, .4f }, { -.8f, 1.2f }, { .1f, .3f }, { -2, .8f }, { 1, 1 } } },
    { Role::bass,         { { -.7f, .8f },  { -2.2f, 3 }, { -40, 13 }, { 11.5f, 4 }, { 1.6f, 1.2f }, { 3, 2 }, { .85f, .25f }, { -2.1f, .5f }, { .05f, .2f }, { -3.1f, .9f }, { .1f, .7f } } },
    { Role::rhythmGuitar, { { .8f, .5f },   { -13, 6 },   { -29, 8 },  { 11.5f, 3 }, { 1.2f, 1.1f }, { 3.8f, 1.4f }, { .6f, .3f }, { -1.1f, .6f }, { .04f, .1f }, { -2, .5f }, { 1, .6f } } },
    { Role::leadGuitar,   { { 1, .6f },     { -36, 8 },   { -27, 8 },  { 12, 3 },  { .8f, .8f }, { 4, 1.3f },  { .93f, .12f }, { 1, .6f },   { .25f, .2f }, { -2.1f, .5f }, { 1.7f, .3f } } },
    { Role::acousticGuitar, { { 1.1f, .6f }, { -19, 7 },  { -21, 7 },  { 17, 3 },  { 2.4f, 1.3f }, { 2.8f, 1.3f }, { .7f, .25f }, { -.5f, .6f }, { .03f, .08f }, { -2.3f, .5f }, { 1.4f, .5f } } },
    { Role::keys,         { { -.4f, .8f },  { -13, 8 },   { -40, 11 }, { 15, 3.5f }, { 1.6f, 1 }, { 3.2f, 1.4f }, { .85f, .2f }, { .1f, .8f }, { .01f, .06f }, { -3.6f, .8f }, { 1.3f, .7f } } },
    { Role::synth,        { { -.5f, 1.3f }, { -9, 11 },   { -40, 16 }, { 13, 3.5f }, { 1.4f, 1.5f }, { 3.4f, 1.6f }, { .85f, .3f }, { -.6f, 1.2f }, { .02f, .1f }, { -3.6f, 1 }, { .9f, .9f } } },
    { Role::leadVocal,    { { .9f, .7f },   { -24, 8 },   { -23, 8 },  { 16, 4 },  { 1.7f, 1 }, { 2.7f, 1.8f }, { .6f, .25f }, { .1f, .8f }, { .62f, .25f }, { -2.2f, .7f }, { 1.7f, .35f } } },
};
}

RoleGuess classify (const TrackAnalysis& a, const std::string& name)
{
    RoleGuess g; bool named = false; const Role nr = roleFromName (name, named); if (a.silent) { g.role = named ? nr : Role::other; g.confidence = named ? 0.9 : 0; g.reason = "silent track"; return g; }
    double lo = 0, hi = 0, tot = 0; const auto& bl = bandLayout(); for (int i = 0; i < kBands; ++i) { const double e = std::pow (10.0, a.ltas[(size_t) i] * 0.1); tot += e; if (bl.mid[i] < 120) lo += e; if (bl.mid[i] > 5000) hi += e; }
    const double x[nF] = { std::log2 (std::max (50.0, a.centroid) / 1000), powerToDb (lo / tot, -40), powerToDb (hi / tot, -60), a.crestDb, std::min (8.0, a.onsetRate), std::log2 (a.decayMs / 100 + 0.01), a.voiced, a.f0 > 0 ? std::log2 (a.f0 / 220) : 0, a.glide, std::log10 (std::max (1e-6, a.flatness)), std::log2 (std::max (20.0, a.lowPeakHz) / 60) };
    const double wt[nF] = { 1, 1, 0.8, 0.6, 0.6, 0.6, 1, 1, 1, 0.7, 0.6 }; std::vector<std::pair<Role, double>> sc;
    for (auto& m : kModels)
    {
        double s = 0; for (int f = 0; f < nF; ++f) { if ((f == pitch || f == glide) && a.voiced < 0.2) continue; if (f == lowpk && x[low] < -30) continue; const double z = (x[f] - m.g[f].m) / m.g[f].s; s -= wt[f] * (0.5 * std::min (z * z, 16.0) + 0.6 * std::log (m.g[f].s)); }
        if (m.r == Role::overhead && a.stereo) s += 1.5; if (m.r == Role::hihat && a.stereo && a.widthDb > -15) s -= 1.5; if ((m.r == Role::kick || m.r == Role::snare || m.r == Role::bass) && a.widthDb > -12) s -= 2;
        if (m.r == Role::kick && a.voiced > 0.5 && a.f0RangeSt > 2.5) s -= 2.5;                 // a kick does not play a bass line
        sc.push_back ({ m.r, s });
    }
    std::sort (sc.begin(), sc.end(), [] (auto& p, auto& q) { return p.second > q.second; }); double z = 0; const double best = sc[0].second; for (auto& s : sc) { s.second = std::exp ((s.second - best) / 1.6); z += s.second; } for (auto& s : sc) s.second /= z;
    g.ranking = sc; g.audioRole = sc[0].first; g.audioConfidence = sc[0].second; char b[256];
    if (named)
    {
        g.role = nr; double agree = 0; for (auto& s : sc) if (s.first == nr || busForRole (s.first) == busForRole (nr)) agree += s.second; g.confidence = 0.8 + 0.19 * agree;
        std::snprintf (b, sizeof b, "track name; audio %s (%s %.0f %%)", agree > 0.3 ? "agrees" : "suggests otherwise", roleName (g.audioRole), g.audioConfidence * 100);
    }
    else
    {
        g.role = g.audioRole; g.confidence = g.audioConfidence;
        std::snprintf (b, sizeof b, "audio: centre %.0f Hz, %.1f hits/s, crest %.0f dB, %.0f %% pitched%s", a.centroid, a.onsetRate, a.crestDb, a.voiced * 100, a.glide > 0.35 && a.voiced > 0.2 ? ", gliding pitch" : "");
    }
    g.reason = b; return g;
}
}
