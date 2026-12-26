// FIVE CLICK MIX — step 3: derive a channel strip from the measurements of one track
#include "AutoMixer.h"
#include <cstdarg>

namespace fcm
{
static std::string fmt (const char* f, ...) { char b[320]; va_list a; va_start (a, f); std::vsnprintf (b, sizeof b, f, a); va_end (a); return b; }

namespace
{
// Tonal goal per instrument in dB relative to the track's own total power, for five regions:
// lows 60-120, low-mids 200-450, mids 700-1500, presence 2.2-5 k, air 8-14 k.
struct Tone { Role r; float t[5]; float tol; };
const Tone kTone[] = {
    { Role::kick, { -2, -15, -22, -20, -30 }, 4 },          { Role::snare, { -20, -6, -10, -10, -13 }, 4 },     { Role::tom, { -5, -8, -18, -18, -28 }, 4 },
    { Role::hihat, { -45, -32, -20, -9, -3 }, 5 },          { Role::overhead, { -26, -17, -13, -8, -5 }, 5 },   { Role::room, { -10, -8, -9, -10, -15 }, 5 },
    { Role::percussion, { -28, -12, -9, -8, -12 }, 6 },     { Role::drumLoop, { -4, -10, -13, -11, -13 }, 5 },  { Role::bass, { -3, -8, -16, -22, -45 }, 4 },
    { Role::rhythmGuitar, { -14, -6, -6, -8, -27 }, 3.5f }, { Role::leadGuitar, { -40, -9, -4, -7, -24 }, 4 },  { Role::acousticGuitar, { -22, -7, -9, -10, -16 }, 4 },
    { Role::keys, { -16, -5, -8, -15, -28 }, 6 },           { Role::synth, { -14, -7, -8, -12, -22 }, 7 },      { Role::strings, { -22, -6, -7, -12, -24 }, 6 },
    { Role::leadVocal, { -30, -5, -6, -10, -18 }, 3 },      { Role::backingVocal, { -36, -8, -6, -8, -16 }, 4 } };
const double kLo[5] { 60, 200, 700, 2200, 8000 }, kHi[5] { 120, 450, 1500, 5000, 14000 };
const char* kReg[5] { "lows", "low-mids", "mids", "presence", "air" };
struct Hp { Role r; float lo, hi; bool steep; };
const Hp kHp[] = { { Role::kick, 25, 32, true }, { Role::snare, 70, 110, false }, { Role::tom, 40, 70, false }, { Role::hihat, 200, 400, true }, { Role::overhead, 90, 250, false }, { Role::room, 40, 90, false }, { Role::percussion, 80, 250, false },
    { Role::drumLoop, 25, 35, false }, { Role::bass, 25, 38, true }, { Role::rhythmGuitar, 65, 100, true }, { Role::leadGuitar, 100, 180, false }, { Role::acousticGuitar, 70, 120, false }, { Role::keys, 30, 100, false }, { Role::synth, 25, 120, false },
    { Role::strings, 60, 140, false }, { Role::leadVocal, 70, 120, true }, { Role::backingVocal, 110, 180, true }, { Role::fx, 30, 100, false } };
struct Cp { Role r; float ratio, att, rel, gr, knee; bool rms; };
const Cp kCp[] = { { Role::kick, 4, 18, 90, 4, 4, false }, { Role::snare, 4, 12, 110, 4.5f, 4, false }, { Role::tom, 3.5f, 15, 140, 3.5f, 4, false }, { Role::overhead, 2, 20, 200, 2, 8, true }, { Role::room, 4, 5, 120, 6, 6, true }, { Role::drumLoop, 2, 25, 140, 2, 8, true },
    { Role::percussion, 2.5f, 12, 120, 2, 6, false }, { Role::bass, 4, 22, 160, 6, 6, true }, { Role::rhythmGuitar, 2, 25, 150, 1.5f, 8, true }, { Role::leadGuitar, 2.5f, 15, 180, 3, 8, true }, { Role::acousticGuitar, 3, 12, 160, 3.5f, 8, true },
    { Role::keys, 2, 20, 200, 2, 10, true }, { Role::synth, 2, 25, 200, 1.5f, 10, true }, { Role::strings, 1.8f, 30, 300, 1.5f, 10, true }, { Role::leadVocal, 3.5f, 6, 110, 6, 8, true }, { Role::backingVocal, 4, 5, 110, 6.5f, 8, true } };
}

StripMeasure measureStrip (const AudioData& a, const TrackAnalysis& t, const ParamSet& p, const InsertRack* rack)
{
    ScopedNoDenormals nd; StripMeasure m; const double fs = a.sampleRate; const int64_t s0 = t.bestStart, len = std::min<int64_t> (t.bestLength > 0 ? t.bestLength : a.length, a.length - s0); if (len < 2048) return m;
    ChannelStrip st; st.prepare (fs, a.channels); st.snap (p); int lat = st.latency(); std::vector<std::shared_ptr<InsertProcessor>> ins; if (rack) for (auto& i : *rack) if (i.proc) if (auto q = i.proc->offlineTwin()) { if (std::abs (q->rate() - fs) > 0.5) q->prepare (fs, 256); q->reset(); lat += q->latency(); ins.push_back (q); } const int outs = ins.empty() ? a.channels : 2; // your plug-ins are part of what is measured
    StripMeters mt; std::vector<float> o[2]; for (int c = 0; c < outs; ++c) o[c].reserve ((size_t) len); double l[256], r[256]; std::vector<std::pair<double, double>> lv; double top = 0;
    for (int64_t i = 0; i < len + lat; i += 256)
    {
        const int n = (int) std::min<int64_t> (256, len + lat - i); double pk = 0; for (int k = 0; k < n; ++k) { const int64_t q = s0 + i + k; const bool in = q < s0 + len; l[k] = in ? a.ch[0][q] : 0; r[k] = in && a.channels > 1 ? a.ch[1][q] : 0; pk = std::max (pk, std::abs (l[k])); }
        st.process (l, r, n, nullptr, nullptr, p, &mt); lv.push_back ({ pk, mt.compGr.load() }); if (! ins.empty()) { if (a.channels == 1) std::copy (l, l + n, r); for (auto& q : ins) q->process (l, r, n, s0 + i, true); } top = std::max (top, pk); for (int k = 0; k < n; ++k) if (i + k >= lat) { o[0].push_back ((float) l[k]); if (outs > 1) o[1].push_back ((float) r[k]); }
    }
    std::vector<double> gr; for (auto& q : lv) if (q.first > 0.12 * top) gr.push_back (q.second); // judge the playing, not the pauses
    if (! gr.empty()) { const size_t k = (size_t) (0.9 * (double) (gr.size() - 1)); std::nth_element (gr.begin(), gr.begin() + (std::ptrdiff_t) k, gr.end()); m.grP90 = gr[k]; }
    const auto an = analyseTrack (*AudioData::fromBuffers (std::move (o[0]), std::move (o[1]), fs)); if (an.silent) return m; m.activeLufs = an.activeLufs - (outs > a.channels ? 3.0103 : 0.0); m.peakDb = an.peakDb; m.ltas = an.ltas; return m;
}

void AutoMixer::buildStrip (ParamSet& p, const AudioData& a, const TrackAnalysis& t, Role role, Direction dir, std::vector<std::string>& why)
{
    const bool polarity = p.on (sp::phase); p.reset(); p.set (sp::phase, polarity); if (t.silent) { why.push_back ("silent - left untouched"); return; }
    const auto& bl = bandLayout(); const bool perc = role == Role::kick || role == Role::snare || role == Role::tom || role == Role::hihat || role == Role::percussion, vox = role == Role::leadVocal || role == Role::backingVocal;
    const bool heavy = dir == Direction::modernMetal, punchy = heavy || dir == Direction::rock || dir == Direction::hiphop || dir == Direction::electronic || dir == Direction::pop, natural = dir == Direction::acoustic || dir == Direction::vintage;

    // ---- gain staging: a common working level, so thresholds and saturation behave ----
    const double trim = clampv (std::min (-20.0 - t.activeLufs, -6.0 - t.peakP90), -30.0, 30.0); p.set (sp::trim, (float) trim);
    why.push_back (fmt ("input trim %+.1f dB (plays at %.1f LUFS, peaks %.1f dBFS)", trim, t.activeLufs, t.peakDb));
    double total = 0, mx = -200; for (int b = 0; b < kBands; ++b) { total += std::pow (10.0, t.ltas[(size_t) b] * 0.1); mx = std::max (mx, (double) t.ltas[(size_t) b]); } const double totDb = powerToDb (total);

    // ---- high-pass: below the lowest band that carries real energy ----
    for (auto& h : kHp) if (h.r == role)
    {
        double lowest = 20; for (int b = 0; b < kBands; ++b) if (t.ltas[(size_t) b] > mx - 24) { lowest = bl.lo[b]; break; }
        double f = clampv (lowest * 0.8, (double) h.lo, (double) h.hi); if (vox && t.f0 > 60) f = clampv (t.f0 * 0.6, (double) h.lo, (double) h.hi);
        p.set (sp::hpOn, 1); p.set (sp::hpFreq, (float) f); p.set (sp::hpSlope, h.steep ? 1 : 0); why.push_back (fmt ("high-pass %.0f Hz (first musical energy at %.0f Hz)", f, lowest));
    }
    if (role == Role::rhythmGuitar && t.flatness > 0.003) { const double f = heavy ? 10500 : 12000; p.set (sp::lpOn, 1); p.set (sp::lpFreq, (float) f); why.push_back (fmt ("low-pass %.1f kHz removes amp fizz", f / 1000)); }

    // ---- tone: move half-way from the measured balance towards the instrument's goal ----
    for (auto& k : kTone) if (k.r == role)
    {
        double got[5]; for (int g = 0; g < 5; ++g) { double e = 0; for (int b = 0; b < kBands; ++b) if (bl.mid[b] >= kLo[g] * 0.95 && bl.mid[b] < kHi[g] * 1.05) e += std::pow (10.0, t.ltas[(size_t) b] * 0.1); got[g] = powerToDb (e) - totDb; }
        const int slot[5] { 0, 1, 2, 3, 5 }; std::string txt;
        for (int g = 0; g < 5; ++g)
        {
            double goal = k.t[g]; if (g == 4 && natural) goal -= 2; if (g == 3 && heavy && role == Role::rhythmGuitar) goal += 1.5; if (g == 2 && heavy && (role == Role::kick || role == Role::tom)) goal -= 4; if (g == 3 && heavy && role == Role::kick) goal += 5; if (g == 0 && (dir == Direction::hiphop || dir == Direction::electronic) && role == Role::kick) goal += 1;
            const double d = goal - got[g], ex = std::abs (d) - k.tol; if (ex <= 0 || got[g] < -58) continue;             // nothing there to boost: leave it alone
            const double lim = d > 0 ? (g == 4 ? 4.0 : 4.5) : 6.0, gain = (d > 0 ? 1 : -1) * std::min (lim, 0.55 * ex + 0.8); if (d > 0 && g == 0 && role != Role::kick && role != Role::bass && role != Role::tom) continue;
            if (d > 0 && (got[g] < goal - 20 || ((role == Role::kick || role == Role::tom) && (g == 1 || g == 2)) || (g == 4 && busForRole (role) == BusKind::guitars && role != Role::acousticGuitar) || (role == Role::leadVocal && g == 1))) continue; // never boost boxiness, amp fizz, or a region the instrument simply does not have
            double fc = std::sqrt (kLo[g] * kHi[g]), q = 0.8; if (g == 0) { fc = role == Role::kick || role == Role::bass || role == Role::tom ? clampv (t.lowPeakHz, 40.0, 160.0) : 110; q = 0.9; }
            const int b = slot[g]; p.set (sp::eq (b, sp::eType), g == 4 ? 2 : (g == 0 && role != Role::kick && role != Role::tom ? 1 : 0)); p.set (sp::eq (b, sp::eFreq), (float) (g == 4 ? 8500 : fc)); p.set (sp::eq (b, sp::eGain), (float) gain); p.set (sp::eq (b, sp::eQ), (float) (g == 4 ? 0.707 : q));
            txt += fmt ("%s%s %+.1f dB @ %.0f Hz (measured %.0f, goal %.0f dB)", txt.empty() ? "EQ: " : ", ", kReg[g], gain, g == 4 ? 8500.0 : fc, got[g], goal);
        }
        if (! txt.empty()) why.push_back (txt);
    }
    // ---- resonances: dynamic cuts that only work while the ringing is there ----
    if (! (role == Role::kick || role == Role::hihat || role == Role::fx || role == Role::other))
    {
        int used = 0; for (auto& r : t.resonances)
        {
            if (used >= 1 || r.excessDb < 9 || r.excessDb > 18 || r.q > 9 || r.freq < 180 || r.freq > 7000) continue; if (t.voiced > 0.4 && t.f0 > 0) { const double h = r.freq / t.f0; if (h < 6 && std::abs (h - std::round (h)) < 0.06) continue; } // a harmonic of the note, not a resonance (very tall or very narrow peaks are notes too)
            const int b = 4; const double rng = -std::min (6.0, (r.excessDb - 6) * 0.6); double lv = t.ltas[(size_t) bandForFreq (r.freq)] + trim + 3; ++used;
            p.set (sp::eq (b, sp::eType), 0); p.set (sp::eq (b, sp::eFreq), (float) r.freq); p.set (sp::eq (b, sp::eQ), (float) std::min (5.0, r.q)); p.set (sp::eq (b, sp::eDynOn), 1); p.set (sp::eq (b, sp::eDynThr), (float) (lv - 2)); p.set (sp::eq (b, sp::eDynRange), (float) rng); p.set (sp::eq (b, sp::eDynAtt), 8); p.set (sp::eq (b, sp::eDynRel), 140);
            why.push_back (fmt ("dynamic EQ up to %.1f dB @ %.0f Hz: resonance %.0f dB above its surroundings", rng, r.freq, r.excessDb));
        }
    }
    // ---- gate: only for close drum mics that really have bleed between the hits ----
    if ((role == Role::kick || role == Role::snare || role == Role::tom) && t.onsetRate > 0.05 && t.rangeDb > 10 && t.noiseFloorDb > -110 && t.peakP90 - t.noiseFloorDb > 14)
    {
        const double thr = clampv (0.5 * (t.peakP90 + std::max (t.noiseFloorDb + 6, t.peakP90 - 36)) + trim, -60.0, -8.0), rng = role == Role::tom ? 22 : natural ? 8 : 14;
        p.set (sp::gateOn, 1); p.set (sp::gateThr, (float) thr); p.set (sp::gateRange, (float) rng); p.set (sp::gateAtt, 0.3f); p.set (sp::gateHold, (float) clampv (t.decayMs * 0.6, 40.0, 220.0)); p.set (sp::gateRel, role == Role::tom ? 260 : 140); why.push_back (fmt ("gate at %.0f dB, %.0f dB range (bleed at %.0f, hits at %.0f dBFS)", thr, rng, t.noiseFloorDb + trim, t.peakP90 + trim));
    }
    if (vox && t.sibilanceDb > -13)
    {
        const double rng = clampv ((t.sibilanceDb + 13) * 0.8 + 3, 3.0, 9.0); p.set (sp::deOn, 1); p.set (sp::deFreq, (float) clampv (t.sibilanceHz * 0.85, 4500.0, 8500.0)); p.set (sp::deThr, (float) clampv (t.sibilanceDb - 3, -16.0, -3.0)); p.set (sp::deRange, (float) rng);
        why.push_back (fmt ("de-esser at %.1f kHz, up to %.0f dB (sibilance reaches %.0f dB of the voice)", p.get (sp::deFreq) / 1000, rng, t.sibilanceDb));
    }
    if ((role == Role::kick || role == Role::snare || role == Role::tom) && punchy) { const double am = clampv ((18 - t.crestDb) * 3.0, 0.0, heavy ? 30.0 : 22.0); if (am > 4) { p.set (sp::trOn, 1); p.set (sp::trAttack, (float) am); why.push_back (fmt ("transient attack +%.0f %% (crest only %.0f dB)", am, t.crestDb)); } }
    if (role == Role::room && punchy) { p.set (sp::trOn, 1); p.set (sp::trSustain, 20); }

    // ---- colour ----
    auto sat = [&] (int type, double drive, double mix, const char* w) { p.set (sp::satOn, 1); p.set (sp::satType, (float) type); p.set (sp::satDrive, (float) drive); p.set (sp::satMix, (float) mix); why.push_back (fmt ("%s saturation, %.0f dB drive, %.0f %% mix", w, drive, mix)); };
    if (role == Role::bass) sat (1, heavy ? 16 : natural ? 6 : 10, heavy ? 45 : 35, "tube"); else if (vox && ! natural) sat (0, 8, 35, "tape"); else if (role == Role::snare && punchy) sat (2, 6, 40, "console"); else if (dir == Direction::vintage && role != Role::hihat && role != Role::fx) sat (0, 9, 55, "tape");
    if (role == Role::kick && punchy) { p.set (sp::clipOn, 1); p.set (sp::clipCeil, -5); p.set (sp::clipSoft, 40); why.push_back ("clipper at -5 dB shaves the loudest kick peaks"); }
    if (a.channels > 1 && t.stereo && role != Role::kick && role != Role::snare && role != Role::bass) { p.set (sp::imgOn, 1); p.set (sp::imgMonoBelow, role == Role::overhead ? 180 : 120); if (t.widthDb > -2) { p.set (sp::imgWidth, 80); why.push_back ("width 80 %: side level exceeded a safe range"); } }
    if (role == Role::bass && a.channels > 1) { p.set (sp::imgOn, 1); p.set (sp::imgMonoBelow, 200); }

    // ---- compression: threshold solved on the real audio until the gain reduction is right ----
    for (auto& c : kCp) if (c.r == role)
    {
        double goal = c.gr * (natural ? 0.6 : heavy && ! perc ? 1.15 : 1.0); if (t.rangeDb < 7 && ! perc) goal *= 0.5; if (role == Role::rhythmGuitar && t.crestDb < 13) { why.push_back (fmt ("no compressor: already dense (crest %.0f dB)", t.crestDb)); break; }
        p.set (sp::compOn, 1); p.set (sp::compRatio, c.ratio); p.set (sp::compAtt, c.att); p.set (sp::compRel, c.rel); p.set (sp::compKnee, c.knee); p.set (sp::compRms, c.rms); p.set (sp::compAuto, ! perc); p.set (sp::compScHp, role == Role::bass || role == Role::kick ? 20.0f : 90.0f);
        double thr = (c.rms ? t.levelP95 + 3 : t.peakP90) + trim - goal / (1 - 1 / c.ratio); double got = 0; for (int it = 0; it < 4; ++it) { p.set (sp::compThr, (float) clampv (thr, -58.0, 0.0)); got = measureStrip (a, t, p).grP90; if (std::abs (got - goal) < 0.4) break; thr -= (goal - got) / (1 - 1 / c.ratio) * 0.85; }
        p.set (sp::compMakeup, (float) clampv (got * 0.5, 0.0, 6.0)); why.push_back (fmt ("compressor %.1f:1, %.0f/%.0f ms, threshold %.1f dB -> %.1f dB reduction measured on loud passages", c.ratio, c.att, c.rel, p.get (sp::compThr), got));
    }
    if (heavy && role == Role::rhythmGuitar)
    {   // palm-mute control: only the 80-250 Hz region is compressed
        double e = 0; for (int b = 0; b < kBands; ++b) if (bl.mid[b] < 230) e += std::pow (10.0, t.ltas[(size_t) b] * 0.1); const double lv = powerToDb (e) + trim + 3; p.set (sp::mbOn, 1); p.set (sp::mbXlo, 230); p.set (sp::mbXhi, 5000); p.set (sp::mbThrL, (float) (lv + 1)); p.set (sp::mbRatL, 4); p.set (sp::mbThrM, 0); p.set (sp::mbRatM, 1); p.set (sp::mbThrH, 0); p.set (sp::mbRatH, 1); p.set (sp::mbAtt, 6);
        why.push_back (fmt ("multiband holds palm-mute boom below 230 Hz (threshold %.0f dB)", lv + 1));
    }
}
}
