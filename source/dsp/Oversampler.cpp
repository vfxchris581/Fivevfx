#include "Oversampler.h"

namespace fcm
{
double besselI0 (double x) noexcept
{
    double sum = 1.0, term = 1.0; const double hx = 0.5 * x;
    for (int k = 1; k < 64; ++k) { term *= (hx / k) * (hx / k); sum += term; if (term < sum * 1.0e-17) break; }
    return sum;
}

std::vector<double> designHalfBand (int N, double stopbandDb)
{
    const double beta = 0.1102 * (stopbandDb - 8.7), i0b = besselI0 (beta);
    const int c = (N - 1) / 2;
    std::vector<double> h ((size_t) N, 0.0);
    double sum = 0.0;
    for (int i = 0; i < N; ++i)
    {
        const int n = i - c;
        const double s = n == 0 ? 0.5 : (n & 1) == 0 ? 0.0 : std::sin (kPi * n * 0.5) / (kPi * n);
        const double r = (double) n / (double) c;
        h[(size_t) i] = s * besselI0 (beta * std::sqrt (std::max (0.0, 1.0 - r * r))) / i0b;
        sum += h[(size_t) i];
    }
    for (auto& v : h) v /= sum;
    return h;
}

void HalfBandStage::prepare (const std::vector<double>& h)
{
    for (int p = 0; p < 2; ++p)
    {
        int first = -1, last = -1;
        for (int j = p; j < (int) h.size(); j += 2) if (h[(size_t) j] != 0.0) { if (first < 0) first = j / 2; last = j / 2; }
        ph[p].start = first; ph[p].len = last - first + 1; ph[p].half.clear();
        for (int k = 0; k < (ph[p].len + 1) / 2; ++k) ph[p].half.push_back (h[(size_t) (2 * (first + k) + p)]);
    }
    len = (int) (h.size() + 1) / 2 + 1;
    up.assign ((size_t) len * 2, 0.0); even = up; odd = up;
    reset();
}

void HalfBandStage::reset() noexcept
{
    std::fill (up.begin(), up.end(), 0.0); std::fill (even.begin(), even.end(), 0.0); std::fill (odd.begin(), odd.end(), 0.0);
    upPos = dnPos = 0;
}

double HalfBandStage::dot (const double* h, const Phase& p) noexcept
{
    const double* a = h + p.start;
    const double* c = p.half.data();
    if (p.len == 1) return a[0] * c[0];
    const double* b = a + p.len - 1;
    const int half = p.len / 2;
    double s0 = 0, s1 = 0, s2 = 0, s3 = 0; int k = 0;
    for (; k + 4 <= half; k += 4)
    {
        s0 += (a[k] + b[-k]) * c[k];         s1 += (a[k + 1] + b[-k - 1]) * c[k + 1];
        s2 += (a[k + 2] + b[-k - 2]) * c[k + 2]; s3 += (a[k + 3] + b[-k - 3]) * c[k + 3];
    }
    for (; k < half; ++k) s0 += (a[k] + b[-k]) * c[k];
    if (p.len & 1) s0 += a[half] * c[half];
    return (s0 + s1) + (s2 + s3);
}

void HalfBandStage::upsample (const double* in, double* out, int n) noexcept
{
    for (int i = 0; i < n; ++i)
    {
        upPos = (upPos == 0 ? len : upPos) - 1;
        up[(size_t) upPos] = up[(size_t) (upPos + len)] = in[i];
        out[2 * i]     = 2.0 * dot (up.data() + upPos, ph[0]);
        out[2 * i + 1] = 2.0 * dot (up.data() + upPos, ph[1]);
    }
}

void HalfBandStage::downsample (const double* in, double* out, int n) noexcept
{
    for (int i = 0; i < n; ++i)
    {
        dnPos = (dnPos == 0 ? len : dnPos) - 1;
        even[(size_t) dnPos] = even[(size_t) (dnPos + len)] = in[2 * i];
        out[i] = dot (even.data() + dnPos, ph[0]) + dot (odd.data() + dnPos, ph[1]);
        const int nx = (dnPos == 0 ? len : dnPos) - 1; // slot that becomes offset 0 at the next sample
        odd[(size_t) nx] = odd[(size_t) (nx + len)] = in[2 * i + 1];
    }
}

void Oversampler::prepare (int f, int channels, int maxBlock)
{
    factor = f >= 4 ? 4 : f >= 2 ? 2 : 1;
    stages = factor == 4 ? 2 : factor == 2 ? 1 : 0;
    static const std::vector<double> h1 = designHalfBand (171, 120.0); // 85 base samples up+down
    static const std::vector<double> h2 = designHalfBand (33, 120.0);  //  8 base samples up+down
    latency = stages == 2 ? 93 : stages == 1 ? 85 : 0;
    chans.assign ((size_t) channels, {});
    for (auto& c : chans)
    {
        c.st[0].prepare (h1); c.st[1].prepare (h2);
        for (int s = 0; s < 3; ++s) c.buf[s].assign ((size_t) (maxBlock << s) + 4, 0.0);
    }
}
void Oversampler::reset() noexcept { for (auto& c : chans) for (auto& s : c.st) s.reset(); }

double* Oversampler::up (int ch, const double* in, int n) noexcept
{
    auto& c = chans[(size_t) ch];
    std::copy (in, in + n, c.buf[0].begin());
    for (int s = 0; s < stages; ++s) c.st[s].upsample (c.buf[s].data(), c.buf[s + 1].data(), n << s);
    return c.buf[stages].data();
}
void Oversampler::down (int ch, double* out, int n) noexcept
{
    auto& c = chans[(size_t) ch];
    for (int s = stages - 1; s >= 0; --s) c.st[s].downsample (c.buf[s + 1].data(), c.buf[s].data(), n << s);
    std::copy (c.buf[0].begin(), c.buf[0].begin() + n, out);
}
}
