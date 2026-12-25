#pragma once
#include <cmath>
#include <complex>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>
#include "dsp/Common.h"

namespace tk
{
inline int fails = 0, checks = 0;
inline void check (bool ok, const std::string& what, double v = 0, const char* unit = "")
{ ++checks; if (! ok) ++fails; std::printf ("  [%s] %-72s %12.5g %s\n", ok ? "PASS" : "FAIL", what.c_str(), v, unit); }
inline void below (const std::string& w, double v, double lim, const char* u = "") { char b[256]; std::snprintf (b, 256, "%s (< %g)", w.c_str(), lim); check (v < lim, b, v, u); }
inline void near (const std::string& w, double v, double t, double tol, const char* u = "") { char b[256]; std::snprintf (b, 256, "%s (= %g +/- %g)", w.c_str(), t, tol); check (std::abs (v - t) <= tol, b, v, u); }
struct Test { const char* name; std::function<void()> f; };
inline std::vector<Test>& tests() { static std::vector<Test> t; return t; }
struct Reg { Reg (const char* n, std::function<void()> f) { tests().push_back ({ n, f }); } };
#define TEST(name) static void test_##name(); static tk::Reg reg_##name (#name, test_##name); static void test_##name()
inline int run (int argc, char** argv)
{
    std::setvbuf (stdout, nullptr, _IOLBF, 1 << 12);
    if (argc > 1 && std::string (argv[1]) == "--list") { for (auto& t : tests()) std::puts (t.name); return 0; }
    int ran = 0;
    for (auto& t : tests()) if (argc < 2 || std::string (argv[1]) == t.name) { std::printf ("== %s\n", t.name); t.f(); ++ran; }
    std::printf ("%d checks, %d failures\n", checks, fails);
    return fails || ! ran ? 1 : 0;
}
using V = std::vector<double>;
inline V sine (double fs, double f, double amp, int n, double ph = 0) { V v ((size_t) n); for (int i = 0; i < n; ++i) v[(size_t) i] = amp * std::sin (fcm::kTwoPi * f * i / fs + ph); return v; }
/** amplitude of one frequency, 4-term Blackman-Harris windowed projection over [from,to) */
inline double tone (const V& x, double fs, double f, int from, int to)
{
    std::complex<double> a = 0; double ws = 0; const int N = to - from;
    for (int i = 0; i < N; ++i)
    {
        const double p = fcm::kTwoPi * i / N, w = 0.35875 - 0.48829 * std::cos (p) + 0.14128 * std::cos (2 * p) - 0.01168 * std::cos (3 * p);
        a += w * x[(size_t) (from + i)] * std::polar (1.0, -fcm::kTwoPi * f * i / fs); ws += w;
    }
    return 2 * std::abs (a) / ws;
}
inline double db (double g) { return 20 * std::log10 (std::max (g, 1e-15)); }
inline double rms (const V& x, int a, int b) { double s = 0; for (int i = a; i < b; ++i) s += x[(size_t) i] * x[(size_t) i]; return std::sqrt (s / (b - a)); }
struct Rng { uint64_t s = 88172645463325252ull; double operator()() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return (double) (s >> 11) / 4503599627370496.0 - 1.0; } };
}
