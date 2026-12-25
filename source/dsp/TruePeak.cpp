#include "TruePeak.h"
#include "Oversampler.h" // besselI0

namespace fcm
{
void TruePeakDetector::prepare (double sampleRate)
{
    phases = sampleRate > 100000.0 ? 2 : (sampleRate > 50000.0 ? 4 : 8);
    const double beta = 7.0, i0b = besselI0 (beta);
    const double D = kTapsPerPhase / 2;
    const double halfWidth = kTapsPerPhase / 2 + 0.5;
    for (int p = 0; p < phases; ++p)
    {
        // hp[j] = x[n-j]; we interpolate x at t = n - D + p/phases ... expressed relative to
        // sample n-j: u = (n - D + frac) - (n - j) = j - D + frac. To evaluate the interval
        // *preceding* the centre sample we use frac = -p/phases.
        const double frac = -(double) p / (double) phases;
        double sum = 0.0;
        for (int j = 0; j < kTapsPerPhase; ++j)
        {
            const double u = (double) j - D + frac;
            // sinc(u) with u measured in input samples (cutoff = input Nyquist)
            const double s = std::abs (u) < 1.0e-12 ? 1.0 : std::sin (kPi * u) / (kPi * u);
            const double r = u / halfWidth;
            const double w = std::abs (r) >= 1.0 ? 0.0 : besselI0 (beta * std::sqrt (1.0 - r * r)) / i0b;
            coefs[p][j] = s * w;
            sum += coefs[p][j];
        }
        for (int j = 0; j < kTapsPerPhase; ++j) coefs[p][j] /= sum; // unity DC gain per phase
    }
    reset();
}

void TruePeakDetector::reset() noexcept
{
    std::fill (hist.begin(), hist.end(), 0.0);
    pos = 0;
}

} // namespace fcm
