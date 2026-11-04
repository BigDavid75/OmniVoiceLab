#pragma once
#include <algorithm>
#include <cmath>

namespace omni
{
/** Allocation-free RBJ biquad (transposed direct form II). Safe to retune on the audio thread. */
class Biquad
{
public:
    void reset() noexcept { z1 = z2 = 0.0f; }

    float process (float x) noexcept
    {
        const float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }

    void setPeak (double sr, double f, double q, double dB) noexcept
    {
        const double A = std::pow (10.0, dB / 40.0), w = omega (sr, f), al = std::sin (w) / (2.0 * q), c = std::cos (w);
        set (1 + al * A, -2 * c, 1 - al * A, 1 + al / A, -2 * c, 1 - al / A);
    }
    void setLowShelf (double sr, double f, double dB, double q = 0.7071) noexcept
    {
        const double A = std::pow (10.0, dB / 40.0), w = omega (sr, f), c = std::cos (w), al = std::sin (w) / (2.0 * q), sq = 2.0 * std::sqrt (A) * al;
        set (A * ((A + 1) - (A - 1) * c + sq), 2 * A * ((A - 1) - (A + 1) * c), A * ((A + 1) - (A - 1) * c - sq),
             (A + 1) + (A - 1) * c + sq, -2 * ((A - 1) + (A + 1) * c), (A + 1) + (A - 1) * c - sq);
    }
    void setHighShelf (double sr, double f, double dB, double q = 0.7071) noexcept
    {
        const double A = std::pow (10.0, dB / 40.0), w = omega (sr, f), c = std::cos (w), al = std::sin (w) / (2.0 * q), sq = 2.0 * std::sqrt (A) * al;
        set (A * ((A + 1) + (A - 1) * c + sq), -2 * A * ((A - 1) + (A + 1) * c), A * ((A + 1) + (A - 1) * c - sq),
             (A + 1) - (A - 1) * c + sq, 2 * ((A - 1) - (A + 1) * c), (A + 1) - (A - 1) * c - sq);
    }
    void setHighPass (double sr, double f, double q = 0.7071) noexcept
    {
        const double w = omega (sr, f), c = std::cos (w), al = std::sin (w) / (2.0 * q);
        set ((1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + al, -2 * c, 1 - al);
    }
    void setLowPass (double sr, double f, double q = 0.7071) noexcept
    {
        const double w = omega (sr, f), c = std::cos (w), al = std::sin (w) / (2.0 * q);
        set ((1 - c) / 2, 1 - c, (1 - c) / 2, 1 + al, -2 * c, 1 - al);
    }
    void setBandPass (double sr, double f, double q) noexcept // 0 dB peak gain
    {
        const double w = omega (sr, f), c = std::cos (w), al = std::sin (w) / (2.0 * q);
        set (al, 0, -al, 1 + al, -2 * c, 1 - al);
    }

private:
    static double omega (double sr, double f) noexcept
    {
        const double nyq = sr * 0.5;
        f = f < 10.0 ? 10.0 : (f > nyq * 0.95 ? nyq * 0.95 : f);
        return 2.0 * 3.14159265358979323846 * f / sr;
    }
    void set (double nb0, double nb1, double nb2, double na0, double na1, double na2) noexcept
    {
        b0 = (float) (nb0 / na0); b1 = (float) (nb1 / na0); b2 = (float) (nb2 / na0);
        a1 = (float) (na1 / na0); a2 = (float) (na2 / na0);
    }

    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
};

/** One-pole smoother toward a target (per-sample). */
struct Smooth
{
    float value = 0.0f, target = 0.0f, coeff = 0.0f;
    void prepare (double sr, double timeMs, float initial) noexcept
    {
        coeff = (float) std::exp (-1.0 / (sr * timeMs * 0.001));
        value = target = initial;
    }
    float next() noexcept { value = target + (value - target) * coeff; return value; }
};

inline bool changed (float a, float b) noexcept { return std::abs (a - b) > 1.0e-7f; }
inline float expMap (float v, float lo, float hi) noexcept { return lo * std::pow (hi / lo, v); }
inline float dbToGain (float db) noexcept { return std::pow (10.0f, db / 20.0f); }
inline float gainToDb (float g) noexcept { return 20.0f * std::log10 (g + 1.0e-9f); }
} // namespace omni
