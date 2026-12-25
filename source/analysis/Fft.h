// FIVE CLICK MIX — analysis: power-of-two complex FFT
#pragma once
#include "../dsp/Common.h"
#include <complex>

namespace fcm
{
class Fft
{
public:
    explicit Fft (int size) : n (size), tw ((size_t) size / 2), rev ((size_t) size)
    {
        for (int i = 0; i < n / 2; ++i) tw[(size_t) i] = std::polar (1.0, -kTwoPi * i / n);
        int bits = 0; while ((1 << bits) < n) ++bits;
        for (int i = 0; i < n; ++i) { int r = 0; for (int b = 0; b < bits; ++b) if (i >> b & 1) r |= 1 << (bits - 1 - b); rev[(size_t) i] = r; }
    }
    int size() const noexcept { return n; }
    void forward (std::vector<std::complex<double>>& x) const noexcept
    {
        for (int i = 0; i < n; ++i) if (rev[(size_t) i] > i) std::swap (x[(size_t) i], x[(size_t) rev[(size_t) i]]);
        for (int len = 2; len <= n; len <<= 1)
        {
            const int h = len / 2, st = n / len;
            for (int i = 0; i < n; i += len) for (int k = 0; k < h; ++k)
            {
                auto &a = x[(size_t) (i + k)], &b = x[(size_t) (i + k + h)]; const auto w = tw[(size_t) (k * st)];
                const double re = b.real() * w.real() - b.imag() * w.imag(), im = b.real() * w.imag() + b.imag() * w.real();
                b = { a.real() - re, a.imag() - im }; a = { a.real() + re, a.imag() + im };
            }
        }
    }
private:
    int n; std::vector<std::complex<double>> tw; std::vector<int> rev;
};
}
