#pragma once

// The complete Bruise signal path:
//
//   in -> input trim -> volts at the input jack -> [oversampled: the pedal circuit, Pedal.h]
//      -> volts at the output jack -> output trim -> footswitch (latency-aligned bypass) -> out
//
// A pedal is a mono device. A mono input feeds one circuit whose output goes to every output
// channel; a stereo input runs two identical circuits side by side (dual mono).
//
// The oversampling factor follows the host rate so the circuit runs at a fixed minimum rate, set by
// the quality: the desktop plug-in runs it at about 176-192 kHz (4x at 44.1/48 kHz, 2x at 88.2/96 kHz,
// none at 176.4/192 kHz) and HQ doubles that. Lower qualities exist for small computers such as a
// Raspberry Pi, where the circuit at 192 kHz would not keep up in real time.

#include "Pedal.h"

#include <juce_dsp/juce_dsp.h>
#include <atomic>
#include <memory>
#include <vector>

namespace bru
{
/** How fast the circuit runs: at the host's rate times the smallest power of two that reaches the
    quality's minimum rate (minCircuitRate). */
enum class Quality : int
{
    low = 0,   // at least 40 kHz: 1x at 44.1 and 48 kHz
    medium,    // at least 85 kHz: 2x
    high,      // at least 170 kHz: 4x, the desktop plug-in's normal setting
    ultra      // at least 340 kHz: 8x, the desktop plug-in's HQ
};

inline constexpr int numQualities = 4;
inline constexpr double minCircuitRate[numQualities] = { 40000.0, 85000.0, 170000.0, 340000.0 };

struct EngineParams
{
    double gain = 0.3, tone = 0.5, level = 0.3;   // pot rotations, 0 .. 1
    bool custom = false;                          // the mode toggle: Standard or Custom
    double inTrimDb = 0.0, outTrimDb = 0.0;
    bool bypass = false;
    Quality quality = Quality::high;
};

/** Values the editor polls. Peaks are max-held until the editor reads them. */
struct MeterValues
{
    std::atomic<float> inPeak { 0.0f };    // after the input trim, 1 = 0 dBFS = 2 V at the jack
    std::atomic<float> outPeak { 0.0f };
    std::atomic<float> diodePeak { 0.0f }; // peak current through the clipping diodes, in mA

    static void raiseMax (std::atomic<float>& a, float v) noexcept
    {
        float cur = a.load (std::memory_order_relaxed);
        while (v > cur && ! a.compare_exchange_weak (cur, v, std::memory_order_relaxed)) {}
    }
};

class Engine
{
public:
    /** 0 dBFS at the input is this many volts peak at the input jack (a hot humbucker). */
    static constexpr double inputVolts = 2.0;
    /** This many volts peak at the output jack is 0 dBFS. */
    static constexpr double outputVolts = 2.0;

    Engine() = default;

    /** Allocates everything for every quality, so switching quality later never allocates. */
    void prepare (double sampleRate, int maxBlockSize, Quality startQuality);
    void reset();

    /** Process in place: 'numIn' input channels (0..2), written to 'numOut' (1..2). */
    void process (float* const* io, int numIn, int numOut, int numSamples, const EngineParams& p) noexcept;

    int getLatencySamples() const noexcept { return latency.load(); }
    int latencyFor (Quality q) const noexcept;

    /** Oversampling ratio used at a host rate (1, 2, 4, 8 or 16). */
    static int oversamplingFactor (double sampleRate, Quality q) noexcept;
    double getOversampledRate() const noexcept { return osRate; }
    Quality getActiveQuality() const noexcept { return activeQuality; }

    /** How many times the circuit has had to be restarted because its numbers stopped being
        finite. It never should; the tests check that it stays at zero. */
    int getRecoveries() const noexcept { return recoveries.load(); }

    /** Most Newton iterations any block of the circuit needed for one sample since the last call. */
    int takeMaxIterations() noexcept { return pedal.takeMaxIterations(); }

    /** The circuit, for tests. */
    const Pedal& getPedal() const noexcept { return pedal; }
    Pedal& getPedal() noexcept { return pedal; }

    MeterValues meters;

private:
    struct CtlSmooth
    {
        double v = 0.0, c = 0.0;
        void prepare (double ctlRate, double tau) noexcept { c = onePoleCoeff (tau, ctlRate); }
        double step (double target) noexcept
        {
            v = target + (v - target) * c;
            if (std::abs (v - target) < 1.0e-6)
                v = target;   // land exactly, so the "nothing moved" check can kick in
            return v;
        }
    };

    /** The mode toggle's travel, 0 = Standard to 1 = Custom: a straight run that takes a fixed
        time and lands exactly (the circuit eases it, see Pedal.h). */
    struct CtlRamp
    {
        double v = 0.0, inc = 0.1;
        void prepare (double ctlRate, double seconds) noexcept { inc = 1.0 / std::max (1.0, seconds * ctlRate); }
        double step (double target) noexcept
        {
            v = v < target ? std::min (target, v + inc) : std::max (target, v - inc);
            return v;
        }
    };

    /** How long a flip of the mode toggle takes. */
    static constexpr double modeFlipSeconds = 0.03;
    /** The input is held to this (x 2 V at the jack): more than any real source can deliver,
        and enough to keep a runaway sample from charging the circuit's capacitors for minutes. */
    static constexpr float inputCeiling = 16.0f;

    static Quality clampQuality (Quality q) noexcept { return (Quality) juce::jlimit (0, numQualities - 1, (int) q); }
    void setupRate (Quality q);
    void controlUpdate (const EngineParams& p, bool snap) noexcept;

    double baseRate = 48000.0, osRate = 192000.0;
    int maxBlock = 512, ctlInterval = 64, ctlCountdown = 0;
    Quality activeQuality = Quality::high;
    bool firstBlock = true;
    std::atomic<int> latency { 0 }, recoveries { 0 };

    std::unique_ptr<juce::dsp::Oversampling<float>> osUnits[numQualities];
    juce::dsp::Oversampling<float>* os = nullptr;

    Pedal pedal;
    CtlSmooth gainSm, toneSm, levelSm;
    CtlRamp modeRamp;

    Smoothed inTrimSm, outTrimSm;
    Fade bypassFade, duck;

    juce::AudioBuffer<float> work;           // the circuits' input and output, host rate
    std::vector<double> volts;               // one control period of one circuit, oversampled
    std::vector<float> dryBuf[2];
    int dryMask = 0, dryWrite = 0;
};
} // namespace bru
