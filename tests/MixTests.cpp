#include "SynthSong.h"
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include "mixing/AutoMixer.h"
using namespace fcm; using namespace tk;
static double secs() { return std::chrono::duration<double> (std::chrono::steady_clock::now().time_since_epoch()).count(); }
static void dump (const MixReport& r) { for (auto& d : r.decisions) std::printf ("    %-28s %s\n", d.scope.c_str(), d.text.c_str()); }

TEST (analysis_measurements)
{
    const double fs = 48000; auto mk = [&] (const V& v, V r = {}) { return analyseTrack (*AudioData::fromBuffers ({ v.begin(), v.end() }, { r.begin(), r.end() }, fs)); };
    auto a = mk (sine (fs, 220, 0.5, 480000)); near ("pitch of a 220 Hz tone", a.f0, 220, 1, "Hz"); near ("peak", a.peakDb, -6.02, 0.05, "dBFS"); near ("loudness of a mono -9 dBFS RMS 220 Hz tone", a.lufs, -9.9 - 0, 0.6, "LUFS"); near ("active loudness agrees with BS.1770", a.activeLufs, a.lufs, 0.7, "LUFS");
    Rng r; V n (480000), m (480000); for (auto& x : n) x = 0.3 * r(); for (auto& x : m) x = 0.3 * r(); auto b = mk (n, m); near ("independent stereo noise: correlation", b.correlation, 0, 0.02); check (b.flatness > 0.4, "white noise is spectrally flat", b.flatness); near ("side = mid for decorrelated stereo", b.widthDb, 0, 0.2, "dB"); check (mk (V (480000, 0.0)).silent, "silence detected");
    V res = n; { Biquad q; const auto c = designMatched (EqType::bell, fs, 1200, 15, 6); q.setCoefs (c); for (auto& x : res) x = q.process (x); } auto d = mk (res); check (! d.resonances.empty() && std::abs (std::log2 (d.resonances[0].freq / 1200)) < 0.06, "finds a +15 dB resonance at 1200 Hz", d.resonances.empty() ? 0 : d.resonances[0].freq, "Hz");
}
TEST (names)
{
    struct N { const char* n; Role r; }; int bad = 0; for (auto& x : { N { "01_Kick In.wav", Role::kick }, N { "SN_Top_03", Role::snare }, N { "Bass Drum", Role::kick }, N { "Bass DI", Role::bass }, N { "GTR Rhythm L", Role::rhythmGuitar }, N { "LeadVox_dbl", Role::backingVocal }, N { "Lead Vocal", Role::leadVocal }, N { "BGV 2", Role::backingVocal }, N { "gtr_solo", Role::leadGuitar }, N { "OH_L", Role::overhead }, N { "Floor Tom", Role::tom }, N { "HiHat", Role::hihat }, N { "Acoustic Gtr", Role::acousticGuitar }, N { "Piano", Role::keys }, N { "Room Mics", Role::room }, N { "Synth Pad", Role::synth }, N { "bass guitar", Role::bass }, N { "Tambourine", Role::percussion } }) { bool f = false; const auto r = roleFromName (x.n, f); if (r != x.r) { ++bad; std::printf ("    %s -> %s\n", x.n, roleName (r)); } } check (bad == 0, "typical file names understood (18 cases)", bad);
}
TEST (masking_model)
{
    std::vector<float> a (200 * kBands, 1e-9f), b = a, c = a; for (int f = 0; f < 200; ++f) { a[(size_t) (f * kBands + 20)] = 0.01f; b[(size_t) (f * kBands + 20)] = 0.1f; c[(size_t) (f * kBands + 5)] = 0.1f; } BandArray one; one.fill (1); auto s = [&] (std::vector<float>& m, int id) { MaskSource x; x.id = id; x.frames = 200; x.map = m.data(); x.gain = one; return x; };
    const auto r = computeMasking ({ s (a, 0), s (b, 1), s (c, 2) }); below ("quiet part under a 10 dB louder one in the same band is mostly hidden", r.audible[0], 0.35); check (r.audible[2] > 0.95, "part in its own band stays audible", r.audible[2]); check (r.pair[0][1] > 0.6 && r.pair[0][2] < 0.05, "the culprit is identified", r.pair[0][1]); check (r.owner[20] == 1 && r.owner[5] == 2, "frequency ownership");
}
TEST (five_steps_synthetic_song)
{
    auto parts = synth::song(); auto s = synth::session(); MixReport r; double t0 = secs(); AutoMixer::analyse (*s, r); std::printf ("  analysis of 11 x 24 s: %.1f s\n", secs() - t0); int ok = 0, grp = 0;
    for (size_t i = 0; i < parts.size(); ++i) { const auto got = s->tracks[i]->role; ok += got == parts[i].role; grp += busForRole (got) == busForRole (parts[i].role); std::printf ("    %-10s is %-14s -> %-14s %3.0f %%  %s\n", s->tracks[i]->name.c_str(), roleName (parts[i].role), roleName (got), s->tracks[i]->roleConfidence * 100, s->tracks[i]->roleReason.c_str()); }
    check (grp >= 10, "instrument group recognised from audio alone (of 11)", grp); check (ok >= 8, "exact instrument recognised from audio alone (of 11)", ok); near ("tempo", r.bpm, 120, 1, "BPM");
    for (size_t i = 0; i < parts.size(); ++i) AutoMixer::assignRole (*s->tracks[i], parts[i].role, true); // what a user does with one click per wrong guess
    const auto before = MixSnapshot::take (*s, "import"); UndoHistory u; u.push (*s, "Five Click Mix"); t0 = secs(); AutoMixer::buildStrips (*s, Direction::rock, r); const double t1 = secs(); AutoMixer::mix (*s, Direction::rock, r); const double t2 = secs(); AutoMixer::finalise (*s, Direction::rock, -10, r); std::printf ("  build %.1f s, mix %.1f s, finalise %.1f s\n", t1 - t0, t2 - t1, secs() - t2); dump (r);
    const auto e = renderMix (*s, {}); near ("exported loudness hits the target", e.lufs, -10, 0.25, "LUFS"); below ("exported true peak", e.truePeakDb, -0.95, "dBTP"); near ("report equals the export", r.finalLufs, e.lufs, 0.15, "LUFS");
    auto at = [&] (Role q, const std::vector<double>& a) { for (size_t i = 0; i < r.ids.size(); ++i) if (s->find (r.ids[i])->role == q) return a[i]; return -1.0; }; for (size_t i = 0; i < r.ids.size(); ++i) std::printf ("    audible %-10s %-14s %3.0f %% -> %3.0f %%\n", r.names[i].c_str(), roleName (s->find (r.ids[i])->role), r.audibleBefore[i] * 100, r.audibleAfter[i] * 100);
    check (at (Role::leadVocal, r.audibleAfter) > at (Role::leadVocal, r.audibleBefore) + 0.1, "lead vocal clearly more audible after mixing", at (Role::leadVocal, r.audibleAfter)); check (at (Role::snare, r.audibleAfter) > at (Role::snare, r.audibleBefore), "snare more audible after mixing", at (Role::snare, r.audibleAfter));
    check (s->tracks[5]->duckKey == s->tracks[0]->id, "bass is keyed by the kick"); check (s->buses[(size_t) BusKind::guitars]->strip.on (sp::duckOn) && s->buses[(size_t) BusKind::guitars]->duckKeyBus == (int) BusKind::vocals, "guitar bus makes room for the vocal"); check (s->tracks[6]->mix.get (mp::pan) * s->tracks[7]->mix.get (mp::pan) < 0, "rhythm guitars panned apart");
    const auto after = MixSnapshot::take (*s, ""); u.undo (*s); check (MixSnapshot::take (*s, "") == before, "one undo restores the untouched session"); u.redo (*s); check (MixSnapshot::take (*s, "") == after, "redo brings the mix back");
}
TEST (locks_priorities_directions)
{
    auto parts = synth::song (48000, 12); auto s = synth::session (48000, 12); MixReport r; AutoMixer::analyse (*s, r); for (size_t i = 0; i < parts.size(); ++i) AutoMixer::assignRole (*s->tracks[i], parts[i].role, true);
    auto& l = *s->tracks[8]; l.locked = true; l.strip.set (sp::eq (2, sp::eGain), 5); l.mix.set (mp::fader, -12.5f); l.mix.set (mp::pan, 44); const auto st = l.strip.snapshot(), mx = l.mix.snapshot(); AutoMixer::buildStrips (*s, Direction::pop, r); AutoMixer::mix (*s, Direction::pop, r); check (l.strip.snapshot() == st && l.mix.snapshot() == mx, "a locked track is not touched"); l.locked = false;
    auto rel = [&] { return (double) s->tracks[9]->mix.get (mp::fader) - s->tracks[8]->mix.get (mp::fader); }; AutoMixer::buildStrips (*s, Direction::pop, r); AutoMixer::mix (*s, Direction::pop, r); const double a = rel(); s->tracks[9]->priority = 5; AutoMixer::mix (*s, Direction::pop, r); check (rel() > a + 1.5, "priority 5 lifts the vocal against the keys", rel() - a, "dB");
    auto gv = [&] (Direction d) { s->tracks[9]->priority = 3; AutoMixer::buildStrips (*s, d, r); AutoMixer::mix (*s, d, r); const auto m1 = measureStrip (*s->tracks[6]->audio, *s->tracks[6]->analysis, s->tracks[6]->strip), m2 = measureStrip (*s->tracks[9]->audio, *s->tracks[9]->analysis, s->tracks[9]->strip); return m1.activeLufs + s->tracks[6]->mix.get (mp::fader) - m2.activeLufs - s->tracks[9]->mix.get (mp::fader); }; const double mt = gv (Direction::modernMetal), pp = gv (Direction::pop); check (mt > pp + 3, "guitars sit louder in Modern Metal than in Pop", mt - pp, "LU");
}
TEST (cancel)
{
    auto s = synth::session (48000, 12); MixReport r; int n = 0; check (! AutoMixer::analyse (*s, r, [&] (double, const std::string&) { return ++n < 3; }), "analysis can be cancelled"); AutoMixer::analyse (*s, r); const auto a = MixSnapshot::take (*s, ""); n = 0; check (! AutoMixer::buildStrips (*s, Direction::rock, r, [&] (double, const std::string&) { return ++n < 3; }), "build can be cancelled"); check (MixSnapshot::take (*s, "") == a, "a cancelled build changes nothing");
}
TEST (real_stems)
{
    // optional: raw mono/stereo float files listed as "name channels path" in FCM_REAL_STEMS
    const char* env = std::getenv ("FCM_REAL_STEMS"); if (! env) { std::printf ("  (set FCM_REAL_STEMS to test with real recordings)\n"); check (true, "skipped"); return; }
    auto s = std::make_shared<Session>(); s->sampleRate = 44100; std::ifstream f (env); std::string n, p; int ch; while (f >> n >> ch >> p) { std::ifstream b (p, std::ios::binary); std::vector<char> d ((std::istreambuf_iterator<char> (b)), {}); std::vector<float> v (d.size() / 4), l, r; std::memcpy (v.data(), d.data(), v.size() * 4); for (size_t i = 0; i + 1 < v.size(); i += (size_t) ch) { l.push_back (v[i]); if (ch == 2) r.push_back (v[i + 1]); } s->addTrack (n, AudioData::fromBuffers (l, r, 44100)); }
    MixReport r; AutoMixer::analyse (*s, r); AutoMixer::buildStrips (*s, Direction::pop, r); AutoMixer::mix (*s, Direction::pop, r); AutoMixer::finalise (*s, Direction::pop, -11, r); dump (r); for (size_t i = 0; i < r.ids.size(); ++i) std::printf ("    audible %-10s %3.0f %% -> %3.0f %%\n", r.names[i].c_str(), r.audibleBefore[i] * 100, r.audibleAfter[i] * 100); const auto e = renderMix (*s, {}); near ("real song: exported loudness", e.lufs, -11, 0.3, "LUFS"); below ("real song: true peak", e.truePeakDb, -0.95, "dBTP");
    if (const char* o = std::getenv ("FCM_REAL_OUT")) { std::ofstream w (o, std::ios::binary); for (size_t i = 0; i < e.l.size(); ++i) { w.write ((const char*) &e.l[i], 4); w.write ((const char*) &e.r[i], 4); } }
}
int main (int c, char** v) { return tk::run (c, v); }
