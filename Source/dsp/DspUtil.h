#pragma once

// Small math and helper toolkit shared by the Bruise DSP (from Gilt Trip and Brownout).
// Everything here is header-only, allocation-free and real-time safe.

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace bru
{
constexpr double pi    = 3.14159265358979323846;
constexpr double twoPi = 2.0 * pi;

inline double dbToGain (double db) noexcept { return std::pow (10.0, db * 0.05); }

inline double gainToDb (double g, double floorDb = -120.0) noexcept
{
    return g > 1.0e-7 ? std::max (floorDb, 20.0 * std::log10 (g)) : floorDb;
}

template <typename T>
inline T clampv (T v, T lo, T hi) noexcept { return v < lo ? lo : (v > hi ? hi : v); }

inline double lerp (double a, double b, double t) noexcept { return a + (b - a) * t; }

/** True unless a and b are exactly equal (for "did this value change at all" checks). */
inline bool differs (double a, double b) noexcept { return a < b || a > b; }

/** Feedback coefficient of a one-pole lag with time constant tau (seconds). */
inline double onePoleCoeff (double tauSeconds, double sampleRate) noexcept
{
    if (tauSeconds <= 0.0 || sampleRate <= 0.0)
        return 0.0;
    return std::exp (-1.0 / (tauSeconds * sampleRate));
}

/** An op-amp output running into its rails: follows x exactly between -neg and +pos, except
    for a rounded corner 2 * knee volts wide (a quadratic blend, continuous in value and slope)
    where the output stage runs out of drive. No transcendental functions, so it is cheap
    enough to run several times per oversampled sample. */
inline double railClip (double x, double pos, double neg, double knee) noexcept
{
    if (x > pos - knee)
    {
        if (x >= pos + knee)
            return pos;
        const double d = x - pos + knee;
        return x - d * d / (4.0 * knee);
    }
    if (x < knee - neg)
    {
        if (x <= -neg - knee)
            return -neg;
        const double d = x + neg - knee;
        return x + d * d / (4.0 * knee);
    }
    return x;
}

/** Slope of railClip, for Newton iterations that run through a clipping stage. */
inline double railClipSlope (double x, double pos, double neg, double knee) noexcept
{
    if (x > pos - knee)
        return x >= pos + knee ? 0.0 : 1.0 - (x - pos + knee) / (2.0 * knee);
    if (x < knee - neg)
        return x <= -neg - knee ? 0.0 : 1.0 + (x + neg - knee) / (2.0 * knee);
    return 1.0;
}

/** Exponential parameter smoother. */
struct Smoothed
{
    double value = 0.0, target = 0.0, coeff = 0.0;

    void prepare (double rate, double tauSeconds) noexcept { coeff = onePoleCoeff (tauSeconds, rate); }
    void snap (double v) noexcept { value = target = v; }
    void setTarget (double t) noexcept { target = t; }
    double next() noexcept { value = target + (value - target) * coeff; return value; }
};

/** Linear 0..1 ramp used for click-free switching. */
struct Fade
{
    double value = 1.0, target = 1.0, step = 0.001;

    void prepare (double rate, double seconds) noexcept { step = 1.0 / std::max (1.0, seconds * rate); }
    void snap (double v) noexcept { value = target = v; }
    void setTarget (double t) noexcept { target = t; }

    double next() noexcept
    {
        if (value < target)      value = std::min (target, value + step);
        else if (value > target) value = std::max (target, value - step);
        return value;
    }
};
} // namespace bru
