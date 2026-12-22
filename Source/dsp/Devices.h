#pragma once

// The semiconductor models of the pedal, as plain functions of their controlling voltages.
// The independent reference analysis (tests/reference/mna_reference.py) uses exactly these
// equations; everything else about the two implementations is separate.

#include <cmath>
#include <cstdint>
#include <cstring>

// The kernel is compiled once per instruction set, each time inside its own inline namespace,
// so no two builds of an inline function can be mixed up by the linker (see KernelApi.h).
#ifndef BRU_ARCH
 #define BRU_ARCH generic
#endif

namespace bru
{
inline namespace BRU_ARCH
{
namespace dev
{
// Own versions of the tiny helpers, so this file needs nothing inline from the standard library.
inline double absd (double x) noexcept { return x < 0.0 ? -x : x; }
inline double maxd (double a, double b) noexcept { return a < b ? b : a; }

constexpr double vt = 0.025852;    // thermal voltage at 27 C
constexpr double invVt = 1.0 / vt;
constexpr double expLimit = 40.0;
constexpr double expAtLimit = 2.3538526683701998e17;   // e^40

/** e^x to within a couple of units in the last place, for x in [-700, 700] (clamped below).
    Range reduction to |r| <= ln2 / 2, then the Taylor series to r^12, evaluated by Estrin's
    scheme so its dependency chain is four multiply-adds deep rather than twelve: the solver
    waits on these exponentials every iteration. */
inline double fastExp (double x) noexcept
{
    x = x > -700.0 ? x : -700.0;
    constexpr double log2e = 1.4426950408889634074, ln2hi = 6.93147180369123816490e-01, ln2lo = 1.90821492927058770002e-10;
    const double t = x * log2e;
    const auto k = (std::int64_t) (t + (t >= 0.0 ? 0.5 : -0.5));
    const double kf = (double) k;
    const double r = (x - kf * ln2hi) - kf * ln2lo;
    const double r2 = r * r, r4 = r2 * r2, r8 = r4 * r4;
    const double q0 = 1.0 + r;
    const double q1 = 0.5 + 1.6666666666666666e-01 * r;
    const double q2 = 4.1666666666666664e-02 + 8.3333333333333332e-03 * r;
    const double q3 = 1.3888888888888889e-03 + 1.9841269841269841e-04 * r;
    const double q4 = 2.4801587301587302e-05 + 2.7557319223985888e-06 * r;
    const double q5 = 2.7557319223985893e-07 + 2.5052108385441719e-08 * r;
    const double q6 = 2.0876756987868099e-09;
    const double w0 = q0 + q1 * r2, w1 = q2 + q3 * r2, w2 = q4 + q5 * r2;
    const double t0 = w0 + w1 * r4, t1 = w2 + q6 * r4;
    double p = t0 + t1 * r8;
    std::uint64_t bits;
    std::memcpy (&bits, &p, sizeof bits);
    bits += (std::uint64_t) k << 52;
    std::memcpy (&p, &bits, sizeof p);
    return p;
}

/** ln(1 + e) for 0 <= e <= 1: a short series when e is small (the usual case here). */
inline double log1pSmall (double e) noexcept
{
    if (e < 1.0e-3)
        return e * (1.0 - e * (0.5 - e * (1.0 / 3.0 - e * 0.25)));
    return std::log1p (e);
}

/** exp(x), continued linearly above expLimit so no Newton iterate can overflow. d = slope.
    Below e^-36 it is taken as zero: a junction that far into reverse bias (most of them, most
    of the time) then costs no exponential. */
inline double limexp (double x, double& d) noexcept
{
    if (x < -36.0)
    {
        d = 0.0;
        return 0.0;
    }
    if (x < expLimit)
    {
        const double e = fastExp (x);
        d = e;
        return e;
    }
    d = expAtLimit;
    return expAtLimit * (1.0 + x - expLimit);
}

/** n-channel JFET (2SK880-GR, a 2SK117-GR class part). */
struct Jfet { double beta = 20.0e-3, vto = -0.45, lambda = 0.004, vsm = 0.02; };

/** Small-signal junction transistor (2SC4117-GR / 2SA1587-GR, 2SC1815 / 2SA1015 class). */
struct Bjt { double is = 1.0e-14, bf = 300.0, br = 5.0, vaf = 100.0; };

/** Small-signal silicon diode (1SS387 / 1SS362, 1N4148 class). */
struct Diode { double is = 2.52e-9, n = 1.752; };

/** Drain current into the drain: Shichman-Hodges with a softplus-rounded pinch-off (so the
    current and its slope stay smooth through cut-off) and channel-length modulation, symmetric
    in drain and source. Also returns d id / d vgs and d id / d vds. */
inline double jfet (const Jfet& m, double vgs, double vds, double& dVgs, double& dVds) noexcept
{
    const bool fwd = vds >= 0.0;
    const double vg = fwd ? vgs : vgs - vds;
    const double v = fwd ? vds : -vds;
    const double x = (vg - m.vto) * (1.0 / m.vsm);
    double sp, sig;
    if (x > 0.0)
    {
        const double e = fastExp (-x);
        sp = x + log1pSmall (e);
        sig = 1.0 / (1.0 + e);
    }
    else
    {
        const double e = fastExp (x);
        sp = log1pSmall (e);
        sig = e / (1.0 + e);
    }
    const double vov = m.vsm * sp;
    const double cl = 1.0 + m.lambda * v;
    double i, diVov, diV;
    if (v < vov)
    {
        const double q = 2.0 * vov * v - v * v;
        i = m.beta * q * cl;
        diVov = 2.0 * m.beta * v * cl;
        diV = m.beta * ((2.0 * vov - 2.0 * v) * cl + q * m.lambda);
    }
    else
    {
        i = m.beta * vov * vov * cl;
        diVov = 2.0 * m.beta * vov * cl;
        diV = m.beta * vov * vov * m.lambda;
    }
    const double diVg = diVov * sig;
    if (fwd)
    {
        dVgs = diVg;
        dVds = diV;
        return i;
    }
    dVgs = -diVg;
    dVds = diVg + diV;
    return -i;
}

/** Ebers-Moll injection model in two currents (NPN sense; for a PNP pass veb and vcb):
        z1 = Is (e^(vbe/Vt) - 1)(1 - vbc/Vaf)   enters at the collector (z1) and base (z1/bf),
                                                leaves at the emitter
        z2 = Is (e^(vbc/Vt) - 1)                enters at the emitter (z2) and base (z2/br),
                                                leaves at the collector                      */
inline double bjtForward (const Bjt& m, double vbe, double vbc, double& dVbe, double& dVbc) noexcept
{
    double de;
    const double e = limexp (vbe * invVt, de);
    const double early = 1.0 - vbc * (1.0 / m.vaf);
    const double i = m.is * (e - 1.0);
    dVbe = m.is * invVt * de * early;
    dVbc = -i * (1.0 / m.vaf);
    return i * early;
}

inline double bjtReverse (const Bjt& m, double vbc, double& dVbc) noexcept
{
    double de;
    const double e = limexp (vbc * invVt, de);
    dVbc = m.is * invVt * de;
    return m.is * (e - 1.0);
}

/** A string of nser diodes in series, anode to cathode. */
inline double diodeString (const Diode& m, double nser, double v, double& dV) noexcept
{
    const double invNvt = 1.0 / (nser * m.n * vt);   // a constant once inlined
    double de;
    const double e = limexp (v * invNvt, de);
    dV = m.is * invNvt * de;
    return m.is * (e - 1.0);
}

/** Two such strings in anti-parallel; the current flows in the direction of v. */
inline double diodePair (const Diode& m, double nser, double v, double& dV) noexcept
{
    double d1, d2;
    const double i = diodeString (m, nser, v, d1) - diodeString (m, nser, -v, d2);
    dV = d1 + d2;
    return i;
}

/** Junction limiting between Newton iterates, after SPICE's pnjlim but scaled to the currents
    in this circuit: microamps to a few milliamps, where SPICE's critical voltage sits at about
    18 mA and lets an iterate overshoot by ten n Vt, which a Newton step then takes back by one
    n Vt per iterate. von is the junction's voltage at a typical current here.

    A conducting junction (no further than four n Vt below von) moves in current, not in
    voltage: it goes to where the exponential carries the current its tangent predicted. That
    reaches the answer in a step or two from either side. When the tangent predicts the current
    reversing, the junction is turning off and drops by eight n Vt at least. A junction that
    is off may turn on no further than von. */
inline double junctionLimit (double vnew, double vold, double nvt, double von, bool& limited) noexcept
{
    const double d = vnew - vold;
    if (d > -0.1 * nvt && d < 2.0 * nvt)
        return vnew;   // a small step, as near convergence: Newton's own
    if (vold > von - 4.0 * nvt)
    {
        constexpr double floorRatio = 3.3546262790251185e-4;   // e^-8
        const double ratio = 1.0 + d / nvt;                   // the tangent's current over today's
        double v = vold + nvt * std::log (ratio > floorRatio ? ratio : floorRatio);
        if (d < 0.0 && vnew < v)
            v = vnew;   // turning off faster than that by itself
        if (d < -2.0 * nvt || d > 2.0 * nvt)
            limited = true;
        return v;
    }
    if (vnew > von)
    {
        limited = true;
        return von;
    }
    return vnew;
}

/** The voltage of a junction (saturation current is, n Vt nvt) at the current i. */
inline double junctionVoltage (double nvt, double is, double i) noexcept { return nvt * std::log (i / is); }

/** Limiting for a JFET's gate-source voltage, after SPICE's FET limiting: an iterate may not
    jump from conduction to far beyond pinch-off (where the device stops steering the Newton
    step) or back in one go, and moves at most a volt at a time. */
inline double gateLimit (double vnew, double vold, double vto, bool& limited) noexcept
{
    if (vold >= vto)
    {
        if (vnew < vto - 0.5) { limited = true; return vto - 0.5; }
        if (vnew > vold + 1.0) { limited = true; return vold + 1.0; }
    }
    else
    {
        if (vnew > vto + 0.5) { limited = true; return vto + 0.5; }
        if (vnew < vold - 1.0) { limited = true; return vold - 1.0; }
    }
    return vnew;
}

/** Limiting for a channel voltage: at most two volts per iterate, and no change of sign in one
    go unless it is already within 20 mV of zero (it halves instead), so an iterate does not
    swap the drain and source of a transistor that never runs backwards here. */
inline double channelLimit (double vnew, double vold, bool& limited) noexcept
{
    if (vnew > vold + 2.0) { limited = true; vnew = vold + 2.0; }
    else if (vnew < vold - 2.0) { limited = true; vnew = vold - 2.0; }
    if (vnew * vold < 0.0 && absd (vold) > 0.02)
    {
        limited = true;
        vnew = 0.5 * vold;
    }
    return vnew;
}

/** The parts used in the pedal. */
constexpr Jfet jfetModel {};
constexpr Bjt bjtModel {};
constexpr Diode diodeModel {};

/** A JFET's gate junctions, the source and drain sides lumped into one diode from gate to
    source: they only conduct when the gate is driven past the channel, which is then fully
    on, so both sides sit within millivolts of each other. */
constexpr Diode gateModel { 2.0e-14, 1.0 };
} // namespace dev
} // namespace BRU_ARCH
} // namespace bru
