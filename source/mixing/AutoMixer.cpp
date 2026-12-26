#include "Dialer.h"
#include <cctype>
#include <cstdarg>
#include <map>

namespace fcm
{
static std::string fmt (const char* f, ...) { char b[400]; va_list a; va_start (a, f); std::vsnprintf (b, sizeof b, f, a); va_end (a); return b; }
static const char* kDirNames[] = { "Balanced", "Modern Metal", "Rock", "Pop", "Hip-Hop", "Electronic", "Acoustic", "Vintage" };
static const char* kDirIds[] = { "balanced", "metal", "rock", "pop", "hiphop", "electronic", "acoustic", "vintage" };
const char* directionName (Direction d) noexcept { return kDirNames[(int) d]; }
const char* directionId (Direction d) noexcept { return kDirIds[(int) d]; }
Direction directionFromId (const std::string& s) noexcept { for (int i = 0; i < (int) Direction::count; ++i) if (s == kDirIds[i]) return (Direction) i; return Direction::balanced; }
double directionLoudness (Direction d) noexcept { const double l[] = { -12, -9, -10, -10, -9.5, -9, -14, -13 }; return l[(int) d]; }
void MixReport::clearScope (const std::string& pre) { std::vector<Decision> k; for (auto& d : decisions) if (d.scope.rfind (pre, 0) != 0) k.push_back (d); decisions = k; }

void parallelFor (int n, const std::function<void (int)>& fn, int threads)
{
    if (threads <= 0) threads = (int) std::max (1u, std::thread::hardware_concurrency()); threads = std::min (threads, n); std::atomic<int> next { 0 };
    std::vector<std::thread> t; auto body = [&] { for (int i; (i = next.fetch_add (1)) < n;) fn (i); }; for (int k = 1; k < threads; ++k) t.emplace_back (body); body(); for (auto& x : t) x.join();
}
/** parallelFor plus progress from the calling thread. */
static bool runJobs (int n, const std::function<void (int)>& fn, const Progress& p, double from, double to, const std::string& what)
{
    std::atomic<int> done { 0 }; std::atomic<bool> stop { false }; std::thread runner ([&] { parallelFor (n, [&] (int i) { if (! stop) fn (i); ++done; }); });
    while (done < n) { std::this_thread::sleep_for (std::chrono::milliseconds (15)); if (p && ! p (from + (to - from) * done / std::max (1, n), what)) stop = true; } runner.join(); return ! stop;
}

// ------------------------------------------------------------------ step 2
void AutoMixer::assignRole (Track& t, Role role, bool byUser) { t.role = role; t.roleByUser = byUser; t.bus = busForRole (role); if (byUser) { t.roleConfidence = 1; t.roleReason = "set by you"; } }

bool AutoMixer::analyse (Session& s, MixReport& r, const Progress& p)
{
    std::vector<Track*> todo; for (auto& t : s.tracks) if (t->audio && ! t->analysis) todo.push_back (t.get()); std::vector<std::shared_ptr<TrackAnalysis>> out (todo.size()); std::atomic<bool> stop { false };
    const Progress q = p ? Progress ([&] (double v, const std::string& w) { if (! p (v, w)) { stop = true; return false; } return true; }) : Progress(); // lets a long file be cancelled half-way
    if (! runJobs ((int) todo.size(), [&] (int i) { out[(size_t) i] = std::make_shared<TrackAnalysis> (analyseTrack (*todo[(size_t) i]->audio, todo[(size_t) i]->offset, [&] { return stop.load(); })); }, q, 0, 0.95, "Listening to every track")) return false;
    for (size_t i = 0; i < todo.size(); ++i) todo[i]->analysis = out[i];
    r.clearScope ("Analysis"); std::vector<std::pair<const TrackAnalysis*, double>> on;
    for (auto& t : s.tracks) if (t->analysis)
    {
        if (! t->roleByUser) { const auto g = classify (*t->analysis, t->name); if (g.role != t->role || t->roleConfidence <= 0) assignRole (*t, g.role, false); t->roleConfidence = (float) g.confidence; t->roleReason = g.reason; }
        if (! t->analysis->silent) on.push_back ({ t->analysis.get(), t->bus == BusKind::drums ? (t->role == Role::kick || t->role == Role::snare || t->role == Role::drumLoop ? 3.0 : 1.5) : 0.4 });
        r.add ("Analysis", fmt ("%s: %s, %.0f %% sure (%s)", t->name.c_str(), roleName (t->role), t->roleConfidence * 100, t->roleReason.c_str())); if (std::abs (t->analysis->dc) > 0.003) r.add ("Analysis", fmt ("%s: DC offset %.1f %%, removed by the high-pass", t->name.c_str(), t->analysis->dc * 100));
    }
    r.bpm = estimateTempo (on); s.bpm = r.bpm; r.add ("Analysis", r.bpm > 0 ? fmt ("Tempo about %.1f BPM", r.bpm) : "No clear tempo - the delay uses a neutral time"); s.updateBusUse(); if (p) p (1, "Analysis complete"); return true;
}

// ------------------------------------------------------------------ step 3
static bool hasAutomatic (const Channel& c) { for (auto& i : c.inserts) if (i.proc && i.automatic && (i.role == replacesEq || i.role == replacesComp)) return true; return false; }
static void addInsertNotes (MixReport& r, const std::string& scope, const Channel& c)
{
    static const char* what[insertRoleCount] = { "", "EQ", "compressor", "de-esser", "gate", "saturation" }; for (auto& i : c.inserts) if (i.proc && ! (i.automatic && (i.role == replacesEq || i.role == replacesComp))) r.add (scope, i.role == adds ? "your " + i.proc->displayName() + " is part of the chain; levels are measured after it" : "your " + i.proc->displayName() + " replaces the built-in " + what[i.role] + "; levels are measured after it");
}
bool AutoMixer::buildStrips (Session& s, Direction d, MixReport& r, const Progress& p)
{
    std::vector<Track*> todo; for (auto& t : s.tracks) if (t->audio && t->analysis && ! t->locked) todo.push_back (t.get()); std::vector<std::vector<std::string>> why (todo.size()); std::vector<std::unique_ptr<ParamSet>> np; for (size_t i = 0; i < todo.size(); ++i) { np.push_back (std::make_unique<ParamSet> (sp::layout())); }
    if (! runJobs ((int) todo.size(), [&] (int i) { auto& t = *todo[(size_t) i]; buildStrip (*np[(size_t) i], *t.audio, *t.analysis, t.role, d, why[(size_t) i]); }, p, 0, std::any_of (todo.begin(), todo.end(), [] (auto* t) { return hasAutomatic (*t); }) ? 0.4 : 0.98, "Building channel strips")) return false;
    r.clearScope ("Strip"); for (size_t i = 0; i < todo.size(); ++i) { todo[i]->strip.restore (np[i]->snapshot()); addInsertNotes (r, "Strip / " + todo[i]->name, *todo[i]); for (auto& w : why[i]) r.add ("Strip / " + todo[i]->name, w); }
    { std::vector<MixReport> own (todo.size()); std::vector<Track*> with; for (auto* t : todo) if (hasAutomatic (*t)) with.push_back (t); else t->applyReplacements(); if (! runJobs ((int) with.size(), [&] (int i) { auto& t = *with[(size_t) i]; dialChannel (t, *t.audio, *t.analysis, true, true, nullptr, "Strip / " + t.name, own[(size_t) i]); }, p, 0.4, 0.98, "Setting the knobs on your plugins")) return false; for (auto& o : own) for (auto& q : o.decisions) r.decisions.push_back (q); }
    for (auto& t : s.tracks) if (t->locked) r.add ("Strip / " + t->name, "locked - kept your settings"); if (p) p (1, "Channel strips ready"); return true;
}

// ------------------------------------------------------------------ step 4 helpers
double AutoMixer::roleLevel (Role r, Direction d) noexcept
{
    //                        kick  snr   tom   hh   oh   room perc loop  bass  rgt   lgt   agt  keys syn  str  lv bv  fx   other
    static const double b[] = { -5, -3.5, -5, -15, -10, -14, -12, -1.5, -5, -4, -2.5, -7, -8, -9, -10, 0, -6, -11, -9 };
    struct A { Direction d; Role r; double v; }; static const A adj[] = {
        { Direction::modernMetal, Role::kick, 2 }, { Direction::modernMetal, Role::snare, 2 }, { Direction::modernMetal, Role::tom, 1.5 }, { Direction::modernMetal, Role::rhythmGuitar, 2.5 }, { Direction::modernMetal, Role::leadGuitar, 1.5 }, { Direction::modernMetal, Role::room, -2 },
        { Direction::rock, Role::kick, 1 }, { Direction::rock, Role::snare, 1.5 }, { Direction::rock, Role::rhythmGuitar, 1.5 }, { Direction::rock, Role::leadGuitar, 1 }, { Direction::rock, Role::room, 3 },
        { Direction::pop, Role::rhythmGuitar, -3 }, { Direction::pop, Role::acousticGuitar, -1 }, { Direction::pop, Role::kick, 0.5 }, { Direction::pop, Role::overhead, -2 }, { Direction::pop, Role::room, -3 }, { Direction::pop, Role::synth, 1 },
        { Direction::hiphop, Role::kick, 2.5 }, { Direction::hiphop, Role::bass, 2.5 }, { Direction::hiphop, Role::snare, 1 }, { Direction::hiphop, Role::drumLoop, 1 }, { Direction::hiphop, Role::keys, -1 }, { Direction::hiphop, Role::rhythmGuitar, -3 },
        { Direction::electronic, Role::kick, 3 }, { Direction::electronic, Role::bass, 1.5 }, { Direction::electronic, Role::synth, 4 }, { Direction::electronic, Role::drumLoop, 1 },
        { Direction::acoustic, Role::kick, -2 }, { Direction::acoustic, Role::snare, -2 }, { Direction::acoustic, Role::acousticGuitar, 3 }, { Direction::acoustic, Role::keys, 2 }, { Direction::acoustic, Role::strings, 2 }, { Direction::acoustic, Role::bass, -1 }, { Direction::acoustic, Role::overhead, 2 },
        { Direction::vintage, Role::kick, -1.5 }, { Direction::vintage, Role::overhead, 2 }, { Direction::vintage, Role::room, 3 }, { Direction::vintage, Role::keys, 1 } };
    double v = b[(int) r]; for (auto& a : adj) if (a.d == d && a.r == r) v += a.v; return v;
}

BandArray AutoMixer::mixTarget (Direction d) noexcept
{
    // long-term average spectrum goal as power-density points, converted to ERB-band power
    static const double f[] = { 25, 40, 60, 90, 150, 250, 500, 1000, 2000, 4000, 8000, 12000, 18000 }, db[] = { -9, -2, 0, -0.5, -4.5, -9, -15, -20.5, -25.5, -31, -38, -44, -54 }; const auto& bl = bandLayout(); BandArray t {};
    double low = 0, high = 0; switch (d) { case Direction::modernMetal: low = 0; high = 1.5; break; case Direction::hiphop: low = 2.5; high = 0; break; case Direction::electronic: low = 2; high = 1; break; case Direction::pop: low = 1; high = 1.5; break; case Direction::acoustic: low = -3; high = -0.5; break; case Direction::vintage: low = -1.5; high = -3; break; default: break; }
    for (int b = 0; b < kBands; ++b) { const double x = std::log2 (bl.mid[b]); int i = 0; while (i < 11 && x > std::log2 (f[i + 1])) ++i; const double k = clampv ((x - std::log2 (f[i])) / (std::log2 (f[i + 1]) - std::log2 (f[i])), 0.0, 1.0); double v = db[i] + k * (db[i + 1] - db[i]) + 10 * std::log10 (bl.hi[b] - bl.lo[b]); v += low * clampv ((std::log2 (150.0) - x) / 1.0, 0.0, 1.0) + high * clampv ((x - std::log2 (3000.0)) / 1.5, 0.0, 1.0); t[(size_t) b] = (float) v; }
    return t;
}

static int sideFromName (const std::string& n)
{
    std::string cur; int side = 0; auto end = [&] { if (cur == "l" || cur == "left" || cur == "gtrl" || cur == "ohl") side = -1; if (cur == "r" || cur == "right" || cur == "gtrr" || cur == "ohr") side = 1; cur.clear(); };
    for (size_t i = 0; i < n.size(); ++i) { const char c = n[i]; if (! std::isalpha ((unsigned char) c)) { end(); continue; } if (std::isupper ((unsigned char) c) && i && std::islower ((unsigned char) n[i - 1])) end(); cur += (char) std::tolower ((unsigned char) c); } end(); return side;
}
static bool audible (const Track& t) { return t.audio && t.analysis && ! t.analysis->silent && ! t.mix.on (mp::mute); }

MaskResult AutoMixer::maskingOf (const Session& s, std::vector<int>* ids, std::vector<std::string>* names, bool raw, const std::vector<StripMeasure>* measured)
{
    std::vector<const Track*> ts; for (auto& t : s.tracks) if (audible (*t)) ts.push_back (t.get()); std::vector<StripMeasure> m (ts.size()); if (measured && measured->size() == ts.size()) m = *measured; else if (! raw) parallelFor ((int) ts.size(), [&] (int i) { m[(size_t) i] = measureStrip (*ts[(size_t) i]->audio, *ts[(size_t) i]->analysis, ts[(size_t) i]->strip, &ts[(size_t) i]->inserts); });
    std::vector<MaskSource> src; for (size_t i = 0; i < ts.size(); ++i) { auto& t = *ts[i]; MaskSource k; k.id = t.id; k.name = t.name; k.frames = t.analysis->frames; k.map = t.analysis->map.data(); k.group = (int) t.bus; k.importance = std::pow (2.0, (t.priority - 3) * 0.5) * (t.role == Role::leadVocal ? 1.3 : 1); for (int b = 0; b < kBands; ++b) k.gain[(size_t) b] = (float) std::pow (10.0, 0.1 * ((raw ? 0.0 : clampv ((double) m[i].ltas[(size_t) b] - t.analysis->ltas[(size_t) b], -60.0, 40.0) + t.mix.get (mp::fader)) + (t.audio->channels > 1 ? 3.0 : 0.0))); src.push_back (k); if (ids) ids->push_back (t.id); if (names) names->push_back (t.name); }
    return computeMasking (src);
}

static std::pair<int64_t, int64_t> busiest (const Session& s, double seconds)
{
    int F = 0; for (auto& t : s.tracks) if (audible (*t)) F = std::max (F, t->analysis->frames); std::vector<double> e ((size_t) F + 1, 0.0); const auto& bl = bandLayout();
    for (auto& t : s.tracks) if (audible (*t)) { const double g = std::pow (10.0, 0.1 * (t->mix.get (mp::fader) + t->strip.get (sp::trim))); for (int f = 0; f < t->analysis->frames; ++f) for (int b = 0; b < kBands; b += 2) e[(size_t) f] += g * t->analysis->frame (f)[b] * bl.kWeight[b]; }
    const int w = std::min (F, (int) (seconds * 10)); double c = 0, best = -1; int at = 0; for (int i = 0; i < F; ++i) { c += e[(size_t) i]; if (i >= w) c -= e[(size_t) (i - w)]; if (i >= w - 1 && c > best) { best = c; at = i - w + 1; } } return { (int64_t) (at * 0.1 * s.sampleRate), (int64_t) (w * 0.1 * s.sampleRate) };
}
static int freeBand (const ParamSet& p, std::initializer_list<int> pref) { for (int b : pref) if (std::abs (p.get (sp::eq (b, sp::eGain))) < 0.05f && ! p.on (sp::eq (b, sp::eDynOn))) return b; return -1; }
static void bell (ParamSet& p, int b, double f, double g, double q) { p.set (sp::eq (b, sp::eType), 0); p.set (sp::eq (b, sp::eFreq), (float) f); p.set (sp::eq (b, sp::eGain), (float) g); p.set (sp::eq (b, sp::eQ), (float) q); }

// ------------------------------------------------------------------ step 4
bool AutoMixer::mix (Session& s, Direction d, MixReport& r, const Progress& p)
{
    r.clearScope ("Mix"); r.pairBefore.clear(); r.pairAfter.clear(); r.names.clear(); r.ids.clear(); auto tick = [&] (double v, const char* w) { return ! p || p (v, w); };
    std::vector<Track*> T; for (auto& t : s.tracks) if (audible (*t)) T.push_back (t.get()); if (T.empty()) return true; if (! tick (0.02, "Measuring the unmixed tracks")) return false;
    { const auto m = maskingOf (s, &r.ids, &r.names, true); r.audibleBefore = m.audible; r.pairBefore = m.pair; }
    s.updateBusUse(); for (auto& b : s.buses) { b->strip.reset(); b->duckKeyBus = -1; b->mix.set (mp::fader, 0); b->mix.set (mp::pan, 0); }
    for (auto* t : T) if (! t->locked) { t->duckKey = 0; t->strip.set (sp::duckOn, 0); }

    for (auto& b : s.buses) { for (auto& i : b->inserts) if (i.automatic) i.ready = false; b->applyReplacements(); addInsertNotes (r, std::string ("Mix / ") + busName (b->kind) + " bus", *b); }
    // ---- polarity of microphones that share a source ----
    std::map<Role, Track*> refs; for (auto* t : T) if (t->role == Role::kick || t->role == Role::snare) { auto*& ref = refs[t->role]; if (! ref) { ref = t; continue; } if (t->locked || t->offset != ref->offset) continue; double g = 0; const bool inv = shouldInvertPolarity (*ref->audio, *t->audio, ref->analysis->bestStart, ref->analysis->bestLength, &g); const bool want = inv != ref->strip.on (sp::phase); t->strip.set (sp::phase, want); if (inv) r.add ("Mix / Phase", fmt ("%s: polarity inverted against %s, %.1f dB more body when summed", t->name.c_str(), ref->name.c_str(), g)); }

    // ---- loudness after the real strip ----
    std::vector<StripMeasure> M (T.size()); auto measureAll = [&] (double a, double b) { return runJobs ((int) T.size(), [&] (int i) { M[(size_t) i] = measureStrip (*T[(size_t) i]->audio, *T[(size_t) i]->analysis, T[(size_t) i]->strip, &T[(size_t) i]->inserts); }, p, a, b, "Balancing: measuring processed tracks"); };
    if (! measureAll (0.05, 0.3)) return false;
    std::map<Role, int> cnt; for (auto* t : T) ++cnt[t->role]; auto target = [&] (const Track& t) { double v = roleLevel (t.role, d) + (t.priority - 3) * 1.5 - 10 * std::log10 ((double) cnt[t.role]); std::string l = t.name; for (auto& c : l) c = (char) std::tolower ((unsigned char) c); if (t.role == Role::snare && cnt[Role::snare] > 1 && (l.find ("bot") != std::string::npos || l.find ("btm") != std::string::npos || l.find ("under") != std::string::npos)) v -= 7; return v; };
    double ref = -23; { double a = 0; int n = 0; for (size_t i = 0; i < T.size(); ++i) if (T[i]->locked) { a += M[i].activeLufs + T[i]->mix.get (mp::fader) - target (*T[i]); ++n; } if (n) ref = a / n; }
    std::vector<double> nudge (T.size(), 0.0); auto applyFaders = [&] { for (size_t i = 0; i < T.size(); ++i) if (! T[i]->locked) T[i]->mix.set (mp::fader, (float) clampv (ref + target (*T[i]) + nudge[i] - M[i].activeLufs, -50.0, 12.0)); }; applyFaders();

    // ---- panorama ----
    std::map<Role, int> seen; std::vector<Track*> toms; const bool wide = d == Direction::modernMetal || d == Direction::rock;
    for (auto* t : T)
    {
        if (t->locked) continue; const int n = cnt[t->role], k = seen[t->role]++, side = sideFromName (t->name), alt = k & 1 ? 1 : -1; double pan = 0; const bool mono = t->audio->channels == 1 || ! t->analysis->stereo; if (t->role == Role::tom && ! side) { toms.push_back (t); continue; }
        if (mono) switch (t->role)
        {
            case Role::rhythmGuitar: pan = side ? side * (wide ? 100 : 85) : n == 1 ? -30 : (n & 1) && k == n - 1 ? 0 : alt * (k < 2 ? (wide ? 100 : 80) : (wide ? 80 : 55)); break;
            case Role::overhead: case Role::room: pan = side ? side * 95 : n >= 2 ? alt * 90 : 0; break; case Role::hihat: pan = side ? side * 40 : 30; break;
            case Role::acousticGuitar: pan = side ? side * 75 : n == 1 ? 25 : alt * 70; break; case Role::leadGuitar: pan = side ? side * 45 : n == 1 ? 0 : alt * 35; break; case Role::backingVocal: pan = side ? side * 70 : n == 1 ? 20 : alt * (40 + 40.0 * (k / 2) / std::max (1, n / 2)); break;
            case Role::percussion: pan = side ? side * 60 : alt * (40 + 10 * (k / 2)); break; case Role::keys: pan = side ? side * 80 : n == 1 ? 30 : alt * -55; break; case Role::synth: case Role::strings: case Role::other: case Role::fx: pan = side ? side * 80 : n == 1 ? (t->role == Role::other ? 0 : -25) : alt * 50; break; default: break;
        }
        t->mix.set (mp::pan, (float) clampv (pan, -100.0, 100.0)); if (pan < -1 || pan > 1) r.add ("Mix / Panorama", fmt ("%s: %s %.0f %%", t->name.c_str(), pan < 0 ? "left" : "right", std::abs (pan)));
    }
    std::sort (toms.begin(), toms.end(), [] (auto* a, auto* b) { return a->analysis->lowPeakHz > b->analysis->lowPeakHz; }); for (size_t i = 0; i < toms.size(); ++i) { const double pan = toms.size() == 1 ? 0 : -45 + 90.0 * i / (toms.size() - 1); toms[i]->mix.set (mp::pan, (float) pan); r.add ("Mix / Panorama", fmt ("%s: %+.0f, ordered by pitch (%.0f Hz)", toms[i]->name.c_str(), pan, toms[i]->analysis->lowPeakHz)); }
    if (! tick (0.32, "Resolving frequency conflicts")) return false;

    // ---- kick versus bass ----
    auto mk = maskingOf (s, nullptr, nullptr, false, &M); auto idx = [&] (const Track* t) { for (size_t i = 0; i < T.size(); ++i) if (T[i] == t) return i; return (size_t) 0; }; Track* kick = nullptr; for (auto* t : T) if (t->role == Role::kick && (! kick || (t->analysis->ltas[4] - t->analysis->peakDb) > (kick->analysis->ltas[4] - kick->analysis->peakDb))) kick = t;
    if (kick) for (auto* t : T) if (t->role == Role::bass && ! t->locked)
    {
        const double fk = clampv (kick->analysis->lowPeakHz, 40.0, 110.0), fb = clampv (t->analysis->lowPeakHz, 35.0, 200.0), hide = std::max (mk.pair[idx (t)][idx (kick)], mk.pair[idx (kick)][idx (t)]), soft = d == Direction::acoustic || d == Direction::vintage ? 0.5 : d == Direction::electronic || d == Direction::hiphop ? 1.4 : 1.0;
        const double range = -clampv ((2.5 + 12 * hide) * soft, 1.5, 10.0); t->duckKey = kick->id; t->strip.set (sp::duckOn, 1); t->strip.set (sp::duckFreq, (float) fk); t->strip.set (sp::duckQ, 0.9f); t->strip.set (sp::duckRange, (float) range); t->strip.set (sp::duckThr, (float) clampv (M[idx (kick)].peakDb - 16, -50.0, -6.0)); t->strip.set (sp::duckAtt, 1.5f); t->strip.set (sp::duckRel, (float) clampv (kick->analysis->decayMs * 0.6, 50.0, 160.0));
        r.add ("Mix / Kick vs bass", fmt ("%s ducks up to %.1f dB around %.0f Hz while %s hits (%.0f %% of one hidden by the other)", t->name.c_str(), -range, fk, kick->name.c_str(), hide * 100));
        if (std::abs (std::log2 (fb / fk)) > 0.25) { const int b = freeBand (t->strip, { 2, 1, 4 }), c = kick->locked ? -1 : freeBand (kick->strip, { 1, 2, 4 }); if (b >= 0) bell (t->strip, b, fk, -2.0 * soft, 1.4); if (c >= 0) bell (kick->strip, c, fb, -2.0 * soft, 1.4); if (b >= 0 || c >= 0) r.add ("Mix / Kick vs bass", fmt ("low end shared: kick owns %.0f Hz, bass owns %.0f Hz", fk, fb)); }
        else r.add ("Mix / Kick vs bass", fmt ("both centre on %.0f-%.0f Hz, so they are separated in time (ducking) instead of by EQ", std::min (fk, fb), std::max (fk, fb)));
    }
    { std::vector<Track*> moved; for (auto* t : T) if (! t->locked && t->replaced (replacesEq) && hasAutomatic (*t) && (t->role == Role::bass || t == kick)) moved.push_back (t); for (auto* t : moved) if (kick) dialChannel (*t, *t->audio, *t->analysis, true, false, nullptr, "Mix / Kick vs bass", r); } // the low-end moves belong on your EQ too
    // ---- lead vocal versus guitars and keys ----
    Track* lv = nullptr; for (auto* t : T) if (t->role == Role::leadVocal && (! lv || t->analysis->activeRatio > lv->analysis->activeRatio)) lv = t; const auto& bl = bandLayout();
    if (lv) for (BusKind bk : { BusKind::guitars, BusKind::keys, BusKind::other })
    {
        double hide = 0; bool any = false; for (size_t i = 0; i < T.size(); ++i) if (T[i]->bus == bk) { any = true; hide += mk.pair[idx (lv)][i]; } if (! any || hide < 0.03) continue; auto& bus = *s.buses[(size_t) bk];
        int at = bandForFreq (2500); double worst = 0; for (int b = 0; b < kBands; ++b) if (bl.mid[b] > 900 && bl.mid[b] < 5000 && mk.bandLoss[idx (lv)][(size_t) b] > worst) { worst = mk.bandLoss[idx (lv)][(size_t) b]; at = b; }
        const double range = -clampv (1.2 + 7 * hide, 1.5, 5.0), lev = M[idx (lv)].ltas[(size_t) at] + lv->mix.get (mp::fader); bus.duckKeyBus = (int) BusKind::vocals; bus.strip.set (sp::duckOn, 1); bus.strip.set (sp::duckFreq, (float) bl.mid[at]); bus.strip.set (sp::duckQ, 0.7f); bus.strip.set (sp::duckRange, (float) range); bus.strip.set (sp::duckThr, (float) clampv (lev - 4, -65.0, -8.0)); bus.strip.set (sp::duckAtt, 8); bus.strip.set (sp::duckRel, 180);
        r.add ("Mix / Vocal space", fmt ("%s bus steps back up to %.1f dB around %.1f kHz while the lead vocal sings (it hid %.0f %% of the voice)", busName (bk), -range, bl.mid[at] / 1000, hide * 100));
    }
    // ---- audibility: small fader corrections until the important parts are heard ----
    struct Goal { Role r; double a; }; const Goal goals[] = { { Role::leadVocal, 0.62 }, { Role::kick, 0.45 }, { Role::snare, 0.45 }, { Role::bass, 0.42 }, { Role::leadGuitar, 0.45 }, { Role::rhythmGuitar, 0.35 }, { Role::keys, 0.28 }, { Role::acousticGuitar, 0.3 }, { Role::backingVocal, 0.3 } };
    if (! measureAll (0.35, 0.55)) return false; applyFaders();
    for (int it = 0; it < 3; ++it) { const auto m = maskingOf (s, nullptr, nullptr, false, &M); bool moved = false; for (size_t i = 0; i < T.size(); ++i) for (auto& g : goals) if (g.r == T[i]->role && ! T[i]->locked && T[i]->analysis->activeRatio > 0.05) { const double goal = g.a / std::sqrt ((double) cnt[g.r]) + 0.04 * (T[i]->priority - 3), miss = goal - m.audible[i]; if (miss > 0.03 && nudge[i] < 2.5) { nudge[i] = std::min (2.5, nudge[i] + miss * 5); moved = true; } } applyFaders(); if (! moved || ! tick (0.58 + 0.05 * it, "Checking that every part is audible")) break; }
    for (size_t i = 0; i < T.size(); ++i) if (nudge[i] > 0.2) r.add ("Mix / Masking", fmt ("%s raised %.1f dB because other tracks were hiding it", T[i]->name.c_str(), nudge[i]));

    // ---- space ----
    struct Send { Role r; float rev, dly; }; const Send sends[] = { { Role::leadVocal, -17, -21 }, { Role::backingVocal, -12, -24 }, { Role::snare, -15, -60 }, { Role::tom, -17, -60 }, { Role::leadGuitar, -16, -15 }, { Role::acousticGuitar, -18, -60 }, { Role::keys, -18, -60 }, { Role::strings, -12, -60 }, { Role::synth, -20, -60 }, { Role::percussion, -17, -60 } };
    const double revO[] = { 0, -3, -1, 0, -3, -1, 1.5, 2 }, dec[] = { 1.7, 1.2, 1.5, 1.8, 1.3, 1.8, 2.2, 1.9 }; s.reverb.reset(); s.delay.reset(); s.reverb.set (rp::decay, (float) dec[(int) d]); s.reverb.set (rp::damp, d == Direction::vintage ? 4200 : 6500); s.reverb.set (rp::predelay, r.bpm > 0 ? (float) clampv (60000 / r.bpm / 16, 12.0, 45.0) : 25);
    for (auto* t : T) if (! t->locked) { t->mix.set (mp::sendRev, -60); t->mix.set (mp::sendDly, -60); for (auto& q : sends) if (q.r == t->role) { t->mix.set (mp::sendRev, (float) (q.rev + revO[(int) d])); if (q.dly > -60) t->mix.set (mp::sendDly, q.dly + (d == Direction::hiphop || d == Direction::pop ? 2.0f : 0.0f)); } }
    const double beat = r.bpm > 0 ? 60000 / r.bpm : 500, dt = beat * (d == Direction::vintage ? 0.25 : beat > 620 ? 0.5 : 0.75); s.delay.set (dp::timeMs, (float) clampv (dt, 60.0, 900.0)); s.reverbReturn->mix.set (mp::fader, 0); s.delayReturn->mix.set (mp::fader, 0);
    r.add ("Mix / Space", fmt ("reverb %.1f s; delay %.0f ms%s", dec[(int) d], dt, r.bpm > 0 ? fmt (" in time with %.1f BPM", r.bpm).c_str() : ""));

    // ---- headroom and bus glue, both solved on a render of the busiest section ----
    if (! tick (0.75, "Setting headroom and buses")) return false; const auto win = busiest (s, 14); RenderOptions o; o.start = win.first; o.length = win.second; o.limiter = false; o.helpers = (int) std::min (3u, std::max (1u, std::thread::hardware_concurrency()) - 1); s.master->strip.reset(); s.master->mix.set (mp::fader, 0); s.limiter.reset(); auto rr = renderMix (s, o); bool locked = false; for (auto* t : T) locked |= t->locked;
    if (! locked && rr.lufs > -100) { const double sh = -19.0 - rr.lufs; ref += sh; applyFaders(); for (auto& b : s.buses) if (b->strip.on (sp::duckOn)) b->strip.set (sp::duckThr, (float) clampv (b->strip.get (sp::duckThr) + sh, -70.0, 0.0)); r.add ("Mix / Headroom", fmt ("faders shifted %+.1f dB together: the loudest section sits at -19 LUFS", sh)); }
    o.stems = true; rr = renderMix (s, o); struct Glue { BusKind b; float ratio, att, rel, gr; }; const bool soft = d == Direction::acoustic; const Glue gl[] = { { BusKind::drums, 2, 25, 120, d == Direction::modernMetal || d == Direction::rock ? 3.0f : 2.0f }, { BusKind::vocals, 2, 12, 140, 1.5f }, { BusKind::guitars, 1.5f, 30, 200, 1.0f } };
    for (auto& g : gl) { auto& b = *s.buses[(size_t) g.b]; if (! b.used || b.replaced (replacesComp)) continue; const auto& v = rr.busStems[(size_t) g.b]; std::vector<float> L, R; for (size_t i = 0; i + 1 < v.size(); i += 2) { L.push_back (v[i]); R.push_back (v[i + 1]); } const auto au = AudioData::fromBuffers (std::move (L), std::move (R), s.sampleRate); const auto an = analyseTrack (*au); if (an.silent) continue;
        ParamSet q (sp::layout()); q.set (sp::compOn, 1); q.set (sp::compRms, 1); q.set (sp::compKnee, 10); q.set (sp::compRatio, g.ratio); q.set (sp::compAtt, g.att); q.set (sp::compRel, g.rel); q.set (sp::compScHp, g.b == BusKind::drums ? 90.0f : 60.0f); const double goal = g.gr * (soft ? 0.5 : 1); double thr = an.levelP95 + 3 - goal / (1 - 1 / g.ratio), got = 0; for (int it = 0; it < 4; ++it) { q.set (sp::compThr, (float) clampv (thr, -58.0, 0.0)); got = measureStrip (*au, an, q).grP90; if (std::abs (got - goal) < 0.3) break; thr -= (goal - got) / (1 - 1 / g.ratio) * 0.85; }
        for (int id : { sp::compOn, sp::compRms, sp::compKnee, sp::compRatio, sp::compAtt, sp::compRel, sp::compScHp, sp::compThr }) b.strip.set (id, q.get (id)); b.strip.set (sp::compMakeup, (float) (got * 0.5)); if (hasAutomatic (b)) { const CompGoal cg { g.ratio, g.att, g.rel, got }; dialChannel (b, *au, an, false, true, &cg, std::string ("Mix / ") + busName (g.b) + " bus", r); } if (g.b == BusKind::drums && ! soft) { b.strip.set (sp::satOn, 1); b.strip.set (sp::satType, 2); b.strip.set (sp::satDrive, 8); b.strip.set (sp::satMix, 35); b.applyReplacements(); } r.add ("Mix / Buses", fmt ("%s bus: %.1f:1 glue compression, %.1f dB measured", busName (g.b), g.ratio, got)); }
    { std::vector<int> i2; std::vector<std::string> n2; const auto m = maskingOf (s, &i2, &n2, false, &M); r.audibleAfter = m.audible; r.pairAfter = m.pair; for (int b = 0; b < kBands; ++b) { r.owner[b] = m.owner[b] >= 0 ? i2[(size_t) m.owner[b]] : -1; r.ownerShare[b] = m.ownerShare[b]; } }
    for (auto* t : T) r.add ("Mix / Balance", fmt ("%s: fader %+.1f dB, %+.1f LU against the lead level%s", t->name.c_str(), t->mix.get (mp::fader), target (*t), t->locked ? " (locked - unchanged)" : "")); if (p) p (1, "Mix ready"); return true;
}

// ------------------------------------------------------------------ step 5
bool AutoMixer::finalise (Session& s, Direction d, double target, MixReport& r, const Progress& p)
{
    r.clearScope ("Master"); addInsertNotes (r, "Master", *s.master); for (auto& i : s.master->inserts) if (i.automatic) i.ready = false; const bool ownComp = s.master->replaced (replacesComp); auto& m = s.master->strip; m.reset(); s.master->mix.set (mp::fader, 0); s.limiter.reset(); RenderOptions o; o.limiter = false; o.masterInserts = false; o.helpers = (int) std::min (6u, std::max (1u, std::thread::hardware_concurrency()) - 1); bool stop = false;
    o.progress = [&] (double v) { stop = p && ! p (0.6 * v, "Rendering the whole song for the final measurement"); return ! stop; }; auto pre = renderMix (s, o); if (pre.cancelled || stop) return false; if (pre.lufs < -100) { r.add ("Master", "nothing audible to finalise"); return true; } r.premasterLufs = pre.lufs;
    const auto au = AudioData::fromBuffers (std::move (pre.l), std::move (pre.r), s.sampleRate); const auto an = analyseTrack (*au); const auto tg = mixTarget (d); const auto& bl = bandLayout();
    // ---- tone: half of the smoothed distance to the direction's average spectrum ----
    double off = 0; int n = 0; for (int b = 0; b < kBands; ++b) if (bl.mid[b] > 50 && bl.mid[b] < 12000) { off += an.ltas[(size_t) b] - tg[(size_t) b]; ++n; } off /= n; const double fc[6] = { 70, 200, 600, 2000, 5000, 10000 }; std::string txt;
    m.set (sp::hpOn, 1); m.set (sp::hpFreq, 20); for (int k = 0; k < 6; ++k) { double w = 0, e = 0; for (int b = 0; b < kBands; ++b) { const double z = std::log2 (bl.mid[b] / fc[k]) / 0.8, g = std::exp (-0.5 * z * z); w += g; e += g * (tg[(size_t) b] + off - an.ltas[(size_t) b]); } double g = clampv (0.5 * e / w, k == 0 || k == 5 ? -3.0 : -2.5, k == 5 ? 3.0 : 2.5); if (std::abs (g) < 0.4) g = 0; m.set (sp::eq (k, sp::eType), k == 0 ? 1 : k == 5 ? 2 : 0); m.set (sp::eq (k, sp::eFreq), (float) fc[k]); m.set (sp::eq (k, sp::eQ), k == 0 || k == 5 ? 0.707f : 0.7f); m.set (sp::eq (k, sp::eGain), (float) g); if (g < 0 || g > 0) txt += fmt ("%s%+.1f dB @ %.0f Hz", txt.empty() ? "" : ", ", g, fc[k]); }
    r.add ("Master", txt.empty() ? "tone already matches the direction - no EQ" : "mix-bus EQ towards the " + std::string (directionName (d)) + " balance: " + txt); m.set (sp::imgOn, 1); m.set (sp::imgMonoBelow, 90); m.set (sp::imgWidth, d == Direction::modernMetal || d == Direction::electronic || d == Direction::pop ? 108.0f : 100.0f);
    s.master->applyReplacements(); // ---- glue ----
    const double ratio = 1.8, goal = d == Direction::acoustic ? 0.8 : 1.6; m.set (sp::compOn, ownComp ? 0.0f : 1.0f); m.set (sp::compRms, 1); m.set (sp::compRatio, (float) ratio); m.set (sp::compKnee, 12); m.set (sp::compAtt, 30); m.set (sp::compRel, 150); m.set (sp::compScHp, 80); double thr = an.levelP95 + 3 - goal / (1 - 1 / ratio), got = 0; StripMeasure sm; for (int it = 0; it < 4; ++it) { m.set (sp::compThr, (float) clampv (thr, -58.0, 0.0)); sm = measureStrip (*au, an, m); got = sm.grP90; if (ownComp || std::abs (got - goal) < 0.25) break; thr -= (goal - got) / (1 - 1 / ratio) * 0.85; } if (! ownComp) r.add ("Master", fmt ("glue compression %.1f:1, %.1f dB on loud passages", ratio, got));
    if (d == Direction::vintage || d == Direction::rock || d == Direction::hiphop) { m.set (sp::satOn, 1); m.set (sp::satType, 0); m.set (sp::satDrive, d == Direction::vintage ? 10.0f : 6.0f); m.set (sp::satMix, 50); s.master->applyReplacements(); }
    if (hasAutomatic (*s.master)) { const CompGoal cg { ratio, 30, 150, got }; dialChannel (*s.master, *au, an, true, true, &cg, "Master", r); }
    if (target > -11.5) { const double c = clampv (sm.peakDb - 2.5, -24.0, -0.3); m.set (sp::clipOn, 1); m.set (sp::clipCeil, (float) c); m.set (sp::clipSoft, 35); r.add ("Master", fmt ("clipper takes the top 2.5 dB of peaks (ceiling %.1f dB) so the limiter can stay gentle", c)); }
    if (p && ! p (0.66, "Solving loudness")) return false;
    // ---- loudness: run the real master chain over the whole song, adjust drive, repeat ----
    const int64_t N = au->length; std::vector<double> L ((size_t) N), R ((size_t) N); double lufs = -200; { ScopedNoDenormals nd; ChannelStrip st; st.prepare (s.sampleRate, 2); st.snap (m); for (int64_t i = 0; i < N; ++i) { L[(size_t) i] = au->ch[0][i]; R[(size_t) i] = au->ch[1][i]; } for (int64_t i = 0; i < N; i += 256) st.process (L.data() + i, R.data() + i, (int) std::min<int64_t> (256, N - i), nullptr, nullptr, m);
        for (auto& ins : s.master->inserts) if (ins.proc) if (auto q = ins.proc->offlineTwin()) { if (std::abs (q->rate() - s.sampleRate) > 0.5) q->prepare (s.sampleRate, 256); q->reset(); const int64_t la = q->latency(); double x[256], y[256]; for (int64_t i = 0; i < N + la; i += 256) { const int nn = (int) std::min<int64_t> (256, N + la - i); for (int j = 0; j < nn; ++j) { const bool in = i + j < N; x[j] = in ? L[(size_t) (i + j)] : 0; y[j] = in ? R[(size_t) (i + j)] : 0; } q->process (x, y, nn, i, true); for (int j = 0; j < nn; ++j) if (i + j >= la) { L[(size_t) (i + j - la)] = x[j]; R[(size_t) (i + j - la)] = y[j]; } } }
        LoudnessMeter lm; lm.prepare (s.sampleRate); lm.process (L.data(), R.data(), (int) N); lufs = lm.getIntegrated(); }
    double g = target - lufs, res = -200, tp = 0, lra = 0, bestG = g; const double ceil = s.limiter.get (lp::ceiling), rel = s.limiter.get (lp::release);
    for (int it = 0; it < 5; ++it)
    {
        ScopedNoDenormals nd; LookaheadLimiter lim; lim.setCeilingDb (ceil); lim.prepare (s.sampleRate, 3.0); LimiterConfig c; c.releaseSlowMs = rel * 2; c.releaseFastMs = rel * 0.25; c.attackMs = 3; lim.setConfig (c); lim.reset(); LoudnessMeter lm; lm.prepare (s.sampleRate); TruePeakDetector t0, t1; t0.prepare (s.sampleRate); t1.prepare (s.sampleRate); tp = 0; const double k = dbToGain (g); double l[256], q[256];
        for (int64_t i = 0; i < N; i += 256) { const int nn = (int) std::min<int64_t> (256, N - i); for (int j = 0; j < nn; ++j) { l[j] = L[(size_t) (i + j)] * k; q[j] = R[(size_t) (i + j)] * k; } lim.process (l, q, nn); lm.process (l, q, nn); if (it) for (int j = 0; j < nn; ++j) tp = std::max ({ tp, t0.process (l[j]), t1.process (q[j]) }); }
        res = lm.getIntegrated(); lra = lm.getLoudnessRange(); bestG = g; if (p && ! p (0.7 + 0.06 * it, "Solving loudness")) return false; if (it && std::abs (res - target) < 0.1) break; if (g - (target - lufs) > 6) break; g = clampv (g + (target - res) * 1.2, -12.0, 30.0);
    }
    s.limiter.set (lp::gain, (float) bestG); r.finalLufs = res; r.finalTruePeak = gainToDb (tp); r.finalLra = lra; const double lost = bestG + lufs - res; r.add ("Master", fmt ("limiter drive %+.1f dB -> %.1f LUFS integrated, true peak %.1f dBTP, loudness range %.1f LU", bestG, res, r.finalTruePeak, lra)); if (res < target - 0.4) r.add ("Master", fmt ("stopped at %.1f LUFS: reaching %.1f would cost more than 6 dB of punch in the limiter", res, target)); else if (lost > 2.5) r.add ("Master", fmt ("note: %.1f dB of the drive is lost to limiting at %.1f LUFS; a target 2-3 LU quieter will keep more punch", lost, target)); if (p) p (1, "Finalised"); return true;
}
}
