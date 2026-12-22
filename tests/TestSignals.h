#pragma once

// Test signals and measurements shared by BruiseTests and BruiseLV2Check. Plain C++, so the LV2
// check can be built for (and run on) a Raspberry Pi without JUCE.

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <random>
#include <vector>

namespace bru::testsig
{
constexpr double twoPiD = 6.283185307179586476925286766559;

inline double toDb (double lin) { return 20.0 * std::log10 (std::max (lin, 1.0e-12)); }
inline double fromDb (double db) { return std::pow (10.0, db * 0.05); }   // as juce::Decibels, above -100 dB

/** Simple biquads for the measurements. */
struct Biquad
{
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;

    static Biquad make (bool high, double f, double q, double sr)
    {
        Biquad b;
        const double w = twoPiD * f / sr, al = std::sin (w) / (2.0 * q), c = std::cos (w);
        const double a0 = 1.0 + al;
        b.b0 = (high ? (1.0 + c) : (1.0 - c)) * 0.5 / a0;
        b.b1 = (high ? -(1.0 + c) : (1.0 - c)) / a0;
        b.b2 = b.b0;
        b.a1 = -2.0 * c / a0;
        b.a2 = (1.0 - al) / a0;
        return b;
    }

    double process (double x)
    {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
};

/** A synthetic guitar DI: Karplus-Strong strings with a pick-ish excitation and a pickup
    resonance. Strums an E chord twice, then plays a short run up the neck. Made at 48 kHz
    and resampled, so it is the same performance at every sample rate. */
inline std::vector<float> makeGuitar (double sr, double peakDbfs, double seconds = 4.0)
{
    constexpr double base = 48000.0;
    std::vector<double> g48 ((size_t) (seconds * base), 0.0);
    std::mt19937 rng (7);
    std::uniform_real_distribution<double> uni (-1.0, 1.0);

    auto pluck = [&] (double t0, double hz, double amp, double decay, double bright)
    {
        const int n = std::max (2, (int) std::lround (base / hz));
        std::vector<double> buf ((size_t) n);
        double lp = 0.0, mean = 0.0;
        const double c = std::exp (-twoPiD * bright / base);
        for (auto& b : buf) { lp = c * lp + (1.0 - c) * uni (rng); b = lp; mean += lp; }
        for (auto& b : buf) b -= mean / n;
        const double fb = std::pow (0.001, 1.0 / (decay * hz));
        size_t idx = 0;
        for (size_t i = (size_t) (t0 * base); i < g48.size(); ++i)
        {
            const double cur = buf[idx], nxt = buf[(idx + 1) % (size_t) n];
            buf[idx] = fb * 0.5 * (cur + nxt);
            g48[i] += amp * cur;
            idx = (idx + 1) % (size_t) n;
        }
    };

    const double chord[6] = { 82.41, 123.47, 164.81, 207.65, 246.94, 329.63 };
    for (int k = 0; k < 2; ++k)
        for (int s = 0; s < 6; ++s)
            pluck (k * 1.0 + s * 0.012, chord[s], 1.0, 2.5, 2500.0);
    const double run[6] = { 329.63, 392.0, 440.0, 493.88, 587.33, 659.25 };
    for (int s = 0; s < 6; ++s)
        pluck (2.1 + s * 0.3, run[s], 1.3, 1.5, 3000.0);

    auto pickup = Biquad::make (false, 4500.0, 1.4, base), dc = Biquad::make (true, 30.0, 0.707, base);
    double peak = 0.0;
    for (auto& v : g48) { v = dc.process (pickup.process (v)); peak = std::max (peak, std::abs (v)); }

    const double gain = fromDb (peakDbfs) / peak;
    std::vector<float> out ((size_t) (seconds * sr));
    for (size_t i = 0; i < out.size(); ++i)
    {
        const double pos = (double) i * base / sr;
        const auto k = (size_t) pos;
        const double f = pos - (double) k;
        const double a = k < g48.size() ? g48[k] : 0.0, b = k + 1 < g48.size() ? g48[k + 1] : 0.0;
        out[i] = (float) (gain * (a + (b - a) * f));
    }
    return out;
}

inline std::vector<float> makeSine (double sr, double hz, double ampDbfs, double seconds)
{
    std::vector<float> s ((size_t) (seconds * sr));
    const double a = fromDb (ampDbfs);
    for (size_t i = 0; i < s.size(); ++i)
        s[i] = (float) (a * std::sin (twoPiD * hz * (double) i / sr));
    return s;
}


/** The signal as a guitar speaker would let it through, roughly: band-passed 80 Hz to 5 kHz. */
inline std::vector<float> speakerBand (const std::vector<float>& y, double sr)
{
    auto h = Biquad::make (true, 80.0, 0.707, sr), l1 = Biquad::make (false, 5000.0, 0.54, sr), l2 = Biquad::make (false, 5000.0, 1.31, sr);
    std::vector<float> out (y.size());
    for (size_t i = 0; i < y.size(); ++i)
        out[i] = (float) l2.process (l1.process (h.process (y[i])));
    return out;
}

/** Loudness as an amp would put it out: band-passed 80 Hz to 5 kHz, dBFS RMS from 'from' seconds on. */
inline double ampRmsDb (const std::vector<float>& y, double sr, double from = 0.0)
{
    auto h = Biquad::make (true, 80.0, 0.707, sr), l1 = Biquad::make (false, 5000.0, 0.54, sr), l2 = Biquad::make (false, 5000.0, 1.31, sr);
    double sq = 0.0;
    int64_t n = 0;
    for (size_t i = 0; i < y.size(); ++i)
    {
        const double o = l2.process (l1.process (h.process (y[i])));
        if ((double) i >= from * sr) { sq += o * o; ++n; }
    }
    return 10.0 * std::log10 (sq / (double) std::max<int64_t> (1, n) + 1.0e-30);
}

struct Tone { double fundDb = -200.0, thd = 0.0, dc = 0.0; };

/** Fundamental level (dBFS) and THD of a steady tone, over whole cycles after 'from' seconds. */
inline Tone analyseTone (const std::vector<float>& y, double sr, double hz, double from)
{
    const auto start = (size_t) (from * sr);
    const auto len = (size_t) (std::floor ((double) (y.size() - start) * hz / sr) * sr / hz);
    double re = 0.0, im = 0.0, sq = 0.0, dc = 0.0;
    for (size_t i = start; i < start + len; ++i)
    {
        const double v = y[i], ph = twoPiD * hz * (double) (i - start) / sr;
        re += v * std::cos (ph);
        im += v * std::sin (ph);
        sq += v * v;
        dc += v;
    }
    Tone t;
    const double n = (double) std::max<size_t> (1, len);
    dc /= n;
    const double fund = 2.0 * std::sqrt (re * re + im * im) / n;
    const double fp = 0.5 * fund * fund, total = sq / n - dc * dc;
    t.fundDb = toDb (fund);
    t.thd = fp > 1.0e-24 ? std::sqrt (std::max (0.0, total - fp) / fp) : 0.0;
    t.dc = dc;
    return t;
}
/** In-place radix-2 FFT; the size must be a power of two. */
inline void fft (std::vector<std::complex<double>>& a)
{
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i)
    {
        size_t bit = n >> 1;
        for (; (j & bit) != 0; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j)
            std::swap (a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1)
    {
        const double ang = -twoPiD / (double) len;
        for (size_t k = 0; k < len / 2; ++k)
        {
            const std::complex<double> w (std::cos (ang * (double) k), std::sin (ang * (double) k));
            for (size_t i = 0; i < n; i += len)
            {
                const auto u = a[i + k], v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
            }
        }
    }
}

/** How much of a steady tone's output is not a harmonic of it, in dB against the harmonics: the
    aliasing (plus any noise). From a 4-term Blackman-Harris spectrum of the longest power-of-two
    stretch after 'from' seconds; each harmonic below Nyquist (and DC) owns the bins within 8 of it,
    which holds the window's main lobe. Use a frequency that does not divide the sample rate, or
    the aliases land on harmonics and hide. */
inline double inharmonicDb (const std::vector<float>& y, double sr, double hz, double from)
{
    const auto start = (size_t) (from * sr);
    size_t n = 1;
    while (start + n * 2 <= y.size())
        n *= 2;
    std::vector<std::complex<double>> a (n);
    for (size_t i = 0; i < n; ++i)
    {
        const double t = twoPiD * (double) i / (double) n;
        const double w = 0.35875 - 0.48829 * std::cos (t) + 0.14128 * std::cos (2.0 * t) - 0.01168 * std::cos (3.0 * t);
        a[i] = w * (double) y[start + i];
    }
    fft (a);

    const int half = (int) (n / 2), guard = 8;
    const double binHz = sr / (double) n;
    std::vector<int> owner ((size_t) half + 1, 0);   // 0 nobody, 1 a harmonic, 2 DC
    for (int b = 0; b <= std::min (guard, half); ++b)
        owner[(size_t) b] = 2;
    for (int k = 1; k * hz < 0.5 * sr; ++k)
    {
        const int c = (int) std::lround (k * hz / binHz);
        for (int b = std::max (0, c - guard); b <= std::min (half, c + guard); ++b)
            owner[(size_t) b] = owner[(size_t) b] == 2 ? 2 : 1;
    }
    double harmonics = 0.0, other = 0.0;
    for (int b = 0; b <= half; ++b)
    {
        const double pw = std::norm (a[(size_t) b]);
        if (owner[(size_t) b] == 1)
            harmonics += pw;
        else if (owner[(size_t) b] == 0)
            other += pw;
    }
    return 10.0 * std::log10 (std::max (other, 1.0e-300) / std::max (harmonics, 1.0e-300));
}
} // namespace bru::testsig
