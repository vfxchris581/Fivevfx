// Deterministic synthetic multitrack used by the tests and the UI check: no samples, no licences.
#pragma once
#include "TestKit.h"
#include "dsp/Filters.h"
#include "engine/Session.h"

namespace synth
{
using tk::V; using fcm::kTwoPi;
struct Part { std::string name; V l, r; fcm::Role role; };
inline std::vector<Part> song (double fs = 48000, double secs = 24, double bpm = 120)
{
    const int N = (int) (fs * secs); const double beat = 60 / bpm; std::vector<Part> out; tk::Rng rng; auto add = [&] (const char* n, V l, V r, fcm::Role role) { out.push_back ({ n, std::move (l), std::move (r), role }); };
    auto lp = [&] (V& v, double f, double q = 0.707) { fcm::Biquad b; b.setCoefs (fcm::BiquadCoefs::lowPass (fs, f, q)); for (auto& x : v) x = b.process (x); }; auto hp = [&] (V& v, double f) { fcm::Biquad b; b.setCoefs (fcm::BiquadCoefs::highPass (fs, f, 0.707)); for (auto& x : v) x = b.process (x); };
    V kick ((size_t) N), sn ((size_t) N), hh ((size_t) N), tom ((size_t) N), ohl ((size_t) N), ohr ((size_t) N);
    for (int bt = 0; bt * beat < secs - 0.6; ++bt)
    {
        const int s = (int) (bt * beat * fs);
        if (bt % 2 == 0 || bt % 8 == 5) { double ph = 0; for (int i = 0; i < 0.4 * fs && s + i < N; ++i) { const double t = i / fs, f = 52 + 130 * std::exp (-t / 0.018); ph += kTwoPi * f / fs; kick[(size_t) (s + i)] += 0.8 * std::sin (ph) * std::exp (-t / 0.11) + 0.35 * rng() * std::exp (-t / 0.003); } }
        if (bt % 2 == 1) for (int i = 0; i < 0.35 * fs && s + i < N; ++i) { const double t = i / fs; const double x = 0.45 * std::sin (kTwoPi * 195 * t) * std::exp (-t / 0.06) + 0.5 * rng() * std::exp (-t / 0.075); sn[(size_t) (s + i)] += x; }
        for (int e = 0; e < 2; ++e) { const int q = s + (int) (e * beat * fs / 2); for (int i = 0; i < 0.12 * fs && q + i < N; ++i) hh[(size_t) (q + i)] += (e ? 0.3 : 0.45) * rng() * std::exp (-i / fs / 0.025); }
        if (bt % 16 == 15) for (int e = 0; e < 3; ++e) { const int q = s + (int) (e * beat * fs / 3); const double f0 = 130 - e * 0; double ph = 0; for (int i = 0; i < 0.5 * fs && q + i < N; ++i) { const double t = i / fs; ph += kTwoPi * (f0 + 40 * std::exp (-t / 0.03)) / fs; tom[(size_t) (q + i)] += 0.7 * std::sin (ph) * std::exp (-t / 0.16) + 0.1 * rng() * std::exp (-t / 0.01); } }
        if (bt % 8 == 0) for (int i = 0; i < 2.5 * fs && s + i < N; ++i) { const double e = 0.4 * std::exp (-i / fs / 0.7); ohl[(size_t) (s + i)] += e * rng(); ohr[(size_t) (s + i)] += e * rng(); }
    }
    hp (hh, 6000); hp (hh, 5000); hp (ohl, 3500); hp (ohr, 3500);
    for (int i = 0; i < N; ++i) { const size_t k = (size_t) i; const double bleed = 0.02 * (kick[k] + sn[k]); ohl[k] += 0.25 * sn[k] + 0.12 * kick[k] + 0.3 * hh[k]; ohr[k] += 0.22 * sn[k] + 0.12 * kick[k] + 0.18 * hh[k]; tom[k] += bleed + 0.01 * rng(); kick[k] += 0.015 * sn[k] + 0.0005 * rng(); }
    const double roots[4] = { 82.41 / 2, 98.0 / 2, 110.0 / 2, 73.42 / 2 }; V bass ((size_t) N), g1 ((size_t) N), g2 ((size_t) N), keys ((size_t) N), vox ((size_t) N), lead ((size_t) N);
    auto saw = [] (double p) { return 2 * (p - std::floor (p + 0.5)); }; double pb = 0, pg[2][3] {}, pv = 0, pl = 0, vibr = 0; const double mel[8] = { 57, 60, 62, 64, 62, 60, 59, 55 };
    for (int i = 0; i < N; ++i)
    {
        const double t = i / fs; const int bar = (int) (t / (4 * beat)); const double r = roots[bar % 4]; const size_t k = (size_t) i; const double inBeat = std::fmod (t, beat / 2) / (beat / 2); const int eighth = (int) (t / (beat / 2));
        const double bf = r * (eighth % 4 == 3 ? 1.5 : 1); pb += bf / fs; bass[k] = 0.5 * (std::sin (kTwoPi * pb) + 0.5 * std::sin (2 * kTwoPi * pb) + 0.25 * saw (pb)) * std::exp (-inBeat * 0.7) * std::min (1.0, inBeat * 40);
        for (int g = 0; g < 2; ++g) { const double det = g ? 1.003 : 0.997; double x = 0; const double c[3] = { 2, 3, 4 }; for (int n = 0; n < 3; ++n) { pg[g][n] += r * c[n] * det / fs; x += saw (pg[g][n]); } (g ? g2 : g1)[k] = std::tanh (3.0 * x) * (0.32 + 0.02 * rng()) * (0.85 + 0.15 * std::exp (-inBeat * 2)); }
        const int nb = (int) (t / beat); const double inNote = std::fmod (t, beat); const bool sing = nb % 8 < 6 && t > 2; const double target = 440 * std::pow (2.0, (mel[nb % 8] + 0 - 69) / 12.0) * (nb % 8 < 6 ? 1 : 1);
        vibr += (target - vibr) * (1 - std::exp (-1 / (0.04 * fs))); if (i == 0) vibr = target; const double f = vibr * (1 + 0.018 * std::sin (kTwoPi * 5.4 * t) + 0.02 * std::sin (kTwoPi * 0.7 * t)); pv += f / fs; const double env = sing ? std::min (1.0, inNote * 25) * std::min (1.0, (beat - inNote) * 12) : 0; vox[k] = env * (0.5 * saw (pv) + 0.02 * rng()) + (nb % 4 == 3 && inNote < 0.09 && t > 2 ? 0.0 : 0.0);
        pl += (t > secs / 2 ? 659.3 * std::pow (2.0, (mel[(nb * 2) % 8] - 60) / 12.0) : 0) / fs; lead[k] = t > secs / 2 ? 0.4 * std::tanh (4 * saw (pl)) : 0;
    }
    lp (g1, 4200, 1.0); lp (g2, 4500, 1.0); hp (g1, 90); hp (g2, 90); lp (lead, 4500); V v2 ((size_t) N, 0.0); for (auto fm : { std::pair<double, double> (650, 1.0), { 1150, 0.6 }, { 2700, 0.35 } }) { fcm::Biquad b; const double w = kTwoPi * fm.first / fs, al = std::sin (w) / 12, a0 = 1 + al; b.setCoefs ({ al / a0, 0, -al / a0, -2 * std::cos (w) / a0, (1 - al) / a0 }); for (int i = 0; i < N; ++i) v2[(size_t) i] += 2.5 * fm.second * b.process (vox[(size_t) i]); }
    V ess ((size_t) N); for (int i = 0; i < N; ++i) { const double t = i / fs, q = std::fmod (t, 2 * beat); if (t > 2 && q < 0.1 && (int) (t / beat) % 8 < 6) ess[(size_t) i] = 0.5 * rng() * std::sin (fcm::kPi * q / 0.1); } hp (ess, 5500); for (int i = 0; i < N; ++i) vox[(size_t) i] = 0.25 * vox[(size_t) i] + v2[(size_t) i] + ess[(size_t) i];
    for (int i = 0; i < N; ++i) { const double t = i / fs, q = std::fmod (t, 2 * beat); const double r = roots[(int) (t / (4 * beat)) % 4]; double x = 0; for (double c : { 4.0, 5.04, 6.0 }) for (int h = 1; h < 5; ++h) x += std::sin (kTwoPi * r * c * h * t) * std::pow (0.45, h) * std::exp (-q * h * 1.3); keys[(size_t) i] = 0.3 * x * std::min (1.0, q * 200); }
    add ("Audio 01", kick, {}, fcm::Role::kick); add ("Audio 02", sn, {}, fcm::Role::snare); add ("Audio 03", hh, {}, fcm::Role::hihat); add ("Audio 04", tom, {}, fcm::Role::tom); add ("Audio 05", ohl, ohr, fcm::Role::overhead); add ("Audio 06", bass, {}, fcm::Role::bass); add ("Audio 07", g1, {}, fcm::Role::rhythmGuitar); add ("Audio 08", g2, {}, fcm::Role::rhythmGuitar); add ("Audio 09", keys, {}, fcm::Role::keys); add ("Audio 10", vox, {}, fcm::Role::leadVocal); add ("Audio 11", lead, {}, fcm::Role::leadGuitar);
    const double gains[] = { 0.9, 0.35, 0.8, 0.5, 0.7, 0.4, 1.0, 0.7, 0.9, 0.3, 0.5 }; size_t gi = 0; for (auto& p : out) { double pk = 1e-9; for (auto x : p.l) pk = std::max (pk, std::abs (x)); for (auto x : p.r) pk = std::max (pk, std::abs (x)); const double g = 0.9 * gains[gi++] / pk; for (auto& x : p.l) x *= g; for (auto& x : p.r) x *= g; } return out; // deliberately unbalanced levels
}
inline std::shared_ptr<fcm::Session> session (double fs = 48000, double secs = 24) { auto s = std::make_shared<fcm::Session>(); s->sampleRate = fs; for (auto& p : song (fs, secs)) s->addTrack (p.name, fcm::AudioData::fromBuffers ({ p.l.begin(), p.l.end() }, { p.r.begin(), p.r.end() }, fs)); return s; }
}
