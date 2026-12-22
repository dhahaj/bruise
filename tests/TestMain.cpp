// Offline test runner for Bruise.
//
// First it checks the circuit model on its own: its operating point, small-signal response and
// large-signal waveforms against an independent transistor-level analysis of the same schematic
// (one modified-nodal-analysis system over the whole circuit, tests/reference/mna_reference.py,
// stored in ReferenceData.h), and its responses against the figures published for the original
// circuit. Then it plays a synthetic guitar and test tones through the real BruiseProcessor (the
// same code the VST3 runs): the knobs and the mode toggle do what they should, bypass nulls,
// nothing blows up under abuse, state round-trips and the editor paints.
//
//   BruiseTests [snapshot.png [preset name [snapshot scale, default 1.5]]]
//
// Exit code = number of failed checks.

#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "Presets.h"
#include "ReferenceData.h"
#include "TestSignals.h"
#include "MiniTurtle.h"
#include "lv2plugin/AutoQuality.h"
#include "lv2plugin/Ports.h"

#include <iostream>
#include <iomanip>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstring>
#include <functional>
#include <map>
#include <random>

using namespace bru;
using namespace bru::testsig;

namespace
{
int failures = 0, passes = 0;

void check (bool ok, const juce::String& what)
{
    std::cout << (ok ? "  PASS  " : "  FAIL  ") << what << std::endl;
    (ok ? passes : failures)++;
}

/** Starts a section of the report. Set BRUISE_ONLY to a word from section titles (several,
    separated by commas) to run only those sections. */
bool section (const char* name)
{
    const juce::String only (std::getenv ("BRUISE_ONLY") != nullptr ? std::getenv ("BRUISE_ONLY") : "");
    if (only.isNotEmpty())
    {
        bool wanted = false;
        for (const auto& word : juce::StringArray::fromTokens (only, ",", ""))
            wanted = wanted || juce::String (name).containsIgnoreCase (word.trim());
        if (! wanted)
            return false;
    }
    std::cout << "\n== " << name << " ==" << std::endl;
    return true;
}

juce::String fmt (double v, int dp = 2) { return juce::String (v, dp); }
juce::String signedDb (double v, int dp = 2) { return (v >= 0.0 ? "+" : "") + juce::String (v, dp); }

constexpr double circuitRate = 192000.0;

//==============================================================================
// The circuit on its own

using Cx = std::complex<double>;
using ProbeFn = std::function<double (const Probes&, double vin)>;

ProbeFn atInput()  { return [] (const Probes&, double vin) { return vin; }; }
ProbeFn atOutput() { return [] (const Probes& p, double) { return p.out; }; }
ProbeFn atGate1()  { return [] (const Probes& p, double) { return p.gate1; }; }
ProbeFn atStage1() { return [] (const Probes& p, double) { return p.stage1; }; }
ProbeFn atDiode()  { return [] (const Probes& p, double) { return p.diode; }; }
ProbeFn atGate3()  { return [] (const Probes& p, double) { return p.gate3; }; }
ProbeFn atStage3() { return [] (const Probes& p, double) { return p.stage3; }; }

Pedal::Controls controls (char mode, double gain, double tone, double level)
{
    Pedal::Controls c;
    c.gain = gain; c.tone = tone; c.level = level; c.custom = mode == 'C';
    return c;
}

/** Small-signal transfer from probe 'den' to probe 'num' at each frequency, measured with a
    quiet multitone (2 uV per tone) after a second of settling, over one second. Every
    frequency used here completes a whole number of cycles in a second, so the tones do not
    leak into one another. */
std::vector<Cx> response (Pedal& p, const std::vector<double>& freqs, ProbeFn num, ProbeFn den, double fs = circuitRate)
{
    p.reset();
    const auto& rest = p.restingProbes();
    const int settle = (int) fs, win = (int) fs;
    const double amp = 2.0e-6;
    const size_t n = freqs.size();
    std::vector<Cx> accN (n), accD (n);
    for (int i = 0; i < settle + win; ++i)
    {
        const double t = i / fs;
        const double fade = i < settle / 2 ? 0.5 - 0.5 * std::cos (juce::MathConstants<double>::pi * i / (settle / 2)) : 1.0;
        double x = 0.0;
        for (double f : freqs)
            x += std::sin (twoPiD * f * t);
        x *= amp * fade;
        p.process (0, x);
        if (i < settle)
            continue;
        const auto& pr = p.probes();
        const double yn = num (pr, x) - num (rest, 0.0), yd = den (pr, x) - den (rest, 0.0);
        for (size_t k = 0; k < n; ++k)
        {
            const auto e = std::exp (Cx (0.0, -twoPiD * freqs[k] * t));
            accN[k] += yn * e;
            accD[k] += yd * e;
        }
    }
    std::vector<Cx> h (n);
    for (size_t k = 0; k < n; ++k)
        h[k] = accN[k] / accD[k];
    return h;
}

double db (Cx h) { return toDb (std::abs (h)); }

struct Harmonics { double fundVpk = 0, thd = 0, h[8] {}; double stage1Lo = 1e9, stage1Hi = -1e9, diodePk = 0, outPk = 0; };

/** A steady sine through the circuit: fundamental, THD (up to the 8th harmonic), harmonic levels
    relative to the fundamental (dB) and the voltages inside. */
Harmonics circuitHarmonics (Pedal& p, double hz, double ampVolts, double fs = circuitRate)
{
    p.reset();
    const int settle = (int) (fs * 0.6), cycles = std::max (8, (int) (hz * 0.2));
    const int n = (int) std::lround (cycles * fs / hz);
    std::vector<double> y ((size_t) n);
    Harmonics r;
    for (int i = 0; i < settle + n; ++i)
    {
        const double v = p.process (0, ampVolts * std::sin (twoPiD * hz * i / fs));
        if (i < settle)
            continue;
        y[(size_t) (i - settle)] = v;
        const auto& pr = p.probes();
        r.stage1Lo = std::min (r.stage1Lo, pr.stage1);
        r.stage1Hi = std::max (r.stage1Hi, pr.stage1);
        r.diodePk = std::max (r.diodePk, std::abs (pr.diode));
        r.outPk = std::max (r.outPk, std::abs (v));
    }
    double amps[9] {};
    for (int k = 1; k <= 8; ++k)
    {
        double s = 0, c = 0;
        for (int i = 0; i < n; ++i)
        {
            const double ph = twoPiD * hz * k * (i + settle) / fs;
            s += y[(size_t) i] * std::sin (ph);
            c += y[(size_t) i] * std::cos (ph);
        }
        amps[k] = 2.0 * std::sqrt (s * s + c * c) / n;
    }
    double hs = 0;
    for (int k = 2; k <= 8; ++k)
    {
        hs += amps[k] * amps[k];
        r.h[k - 2] = toDb (amps[k] / amps[1]);
    }
    r.fundVpk = amps[1];
    r.thd = std::sqrt (hs) / amps[1];
    return r;
}

/** The input of a stored transient case: a sine (or two), or a decaying pluck. */
double tranInput (const ref::TranCase& tc, double t)
{
    if (tc.kind == 0)
    {
        const double w = t < 0.002 ? 0.5 - 0.5 * std::cos (juce::MathConstants<double>::pi * t / 0.002) : 1.0;
        return (tc.a1 * std::sin (twoPiD * tc.f1 * t) + tc.a2 * std::sin (twoPiD * tc.f2 * t)) * w;
    }
    const double w = t < 0.001 ? 0.5 - 0.5 * std::cos (juce::MathConstants<double>::pi * t / 0.001) : 1.0;
    double s = 0.0;
    for (int h = 1; h <= 6; ++h)
        s += std::sin (twoPiD * h * tc.f1 * t) / h;
    return tc.a1 * s * std::exp (-t / tc.tau) * w;
}

struct TranError { double maxErr = 0, peak = 0, relDb = -300, itersPerSample = 0; };

TranError runTransient (const ref::TranCase& tc, Pedal::Kernel kernel)
{
    Pedal q;
    q.setControls (controls (tc.mode, tc.gain, tc.tone, tc.level), true);
    q.prepare (ref::tranSampleRate);
    q.setKernel (kernel);
    const int n = (int) std::lround (tc.seconds * ref::tranSampleRate);
    TranError e;
    double sumE = 0, sumR = 0;
    long iters = 0;
    int k = 0;
    for (int i = 0; i < n; ++i)
    {
        const double y = q.process (0, tranInput (tc, i / ref::tranSampleRate));
        iters += q.takeMaxIterations();
        if (i >= tc.firstSample && (i - tc.firstSample) % ref::tranStep == 0 && k < tc.count)
        {
            const double r = tc.out[k++];
            e.maxErr = std::max (e.maxErr, std::abs (y - r));
            e.peak = std::max (e.peak, std::abs (r));
            sumE += (y - r) * (y - r);
            sumR += r * r;
        }
    }
    e.relDb = 10.0 * std::log10 (std::max (sumE, 1.0e-300) / sumR);
    e.itersPerSample = (double) iters / n;
    return e;
}

double refDc (const char* node)
{
    for (const auto& d : ref::dcStandard)
        if (std::strcmp (d.node, node) == 0)
            return d.volts;
    return std::nan ("");
}

//==============================================================================
// The plugin

void setParam (BruiseProcessor& p, const char* id, float value)
{
    auto* param = p.apvts.getParameter (id);
    jassert (param != nullptr);
    param->setValueNotifyingHost (param->convertTo0to1 (value));
}

using Settings = std::vector<std::pair<const char*, float>>;

void apply (BruiseProcessor& p, const Settings& s)
{
    for (const auto& [id, v] : s)
        setParam (p, id, v);
}

bool setLayout (BruiseProcessor& p, int inCh, int outCh)
{
    auto set = [] (int n) { return n == 1 ? juce::AudioChannelSet::mono() : juce::AudioChannelSet::stereo(); };
    juce::AudioProcessor::BusesLayout layout;
    layout.inputBuses.add (set (inCh));
    layout.outputBuses.add (set (outCh));
    return p.setBusesLayout (layout);
}

std::unique_ptr<BruiseProcessor> makeProcessor (double sr = 48000.0, int block = 512, int inCh = 2, int outCh = 2,
                                                  const Settings& s = {})
{
    auto p = std::make_unique<BruiseProcessor>();
    setLayout (*p, inCh, outCh);
    apply (*p, s);
    p->setRateAndBufferSizeDetails (sr, block);
    p->prepareToPlay (sr, block);
    return p;
}

struct Render
{
    std::vector<float> out[2];
    double peak = 0.0, rms = 0.0, cpuSeconds = 0.0, seconds = 0.0;
    bool finite = true, channelsMatch = true;

    double cpuPercent() const { return 100.0 * cpuSeconds / std::max (1.0e-9, seconds); }
};

/** Runs 'left' (and 'right', or 'left' again) through the processor in blocks of random size up to
    maxBlock, like a real host. perBlock runs before each block with the block's first sample index.
    Peak and RMS are measured after 'settle' seconds. */
Render render (BruiseProcessor& p, const std::vector<float>& left, double sr, double settle = 1.0, int maxBlock = 512,
               bool varyBlocks = true, std::function<void (int64_t)> perBlock = {}, const std::vector<float>* right = nullptr,
               bool useBypassedCall = false)
{
    const int numIn = p.getTotalNumInputChannels(), numOut = p.getTotalNumOutputChannels();
    juce::AudioBuffer<float> buffer (std::max (numIn, numOut), maxBlock);
    juce::MidiBuffer midi;
    juce::Random sizes (99);

    Render r;
    for (int c = 0; c < numOut; ++c)
        r.out[c].resize (left.size());
    const auto total = (int64_t) left.size();
    const auto settleSamples = (int64_t) (settle * sr);
    double sq = 0.0;
    int64_t measured = 0;

    const auto t0 = std::chrono::steady_clock::now();
    for (int64_t done = 0; done < total;)
    {
        int n = varyBlocks ? 1 + sizes.nextInt (maxBlock) : maxBlock;
        n = (int) std::min<int64_t> (n, total - done);
        if (perBlock)
            perBlock (done);

        buffer.setSize (buffer.getNumChannels(), n, false, false, true);
        for (int c = 0; c < numIn; ++c)
        {
            const auto& src = (c == 1 && right != nullptr) ? *right : left;
            for (int i = 0; i < n; ++i)
                buffer.setSample (c, i, src[(size_t) (done + i)]);
        }
        for (int c = numIn; c < buffer.getNumChannels(); ++c)
            buffer.clear (c, 0, n);

        if (useBypassedCall)
            p.processBlockBypassed (buffer, midi);
        else
            p.processBlock (buffer, midi);

        for (int i = 0; i < n; ++i)
        {
            const auto idx = done + i;
            for (int c = 0; c < numOut; ++c)
            {
                const float y = buffer.getSample (c, i);
                r.out[c][(size_t) idx] = y;
                if (! std::isfinite (y)) r.finite = false;
                if (idx >= settleSamples)
                {
                    r.peak = std::max (r.peak, (double) std::abs (y));
                    sq += (double) y * y / numOut;
                }
            }
            if (numOut > 1 && right == nullptr && std::abs (buffer.getSample (0, i) - buffer.getSample (1, i)) > 0.0f)
                r.channelsMatch = false;
            if (idx >= settleSamples)
                ++measured;
        }
        done += n;
    }
    r.cpuSeconds = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
    r.seconds = (double) total / sr;
    r.rms = std::sqrt (sq / (double) std::max<int64_t> (1, measured));
    return r;
}

/** Plays a sine through a fresh processor with the given settings and analyses it. */
Tone toneThrough (const Settings& s, double hz, double ampDbfs, double sr = 48000.0)
{
    auto p = makeProcessor (sr, 512, 2, 2, s);
    const auto sig = makeSine (sr, hz, ampDbfs, 1.2);
    const auto r = render (*p, sig, sr, 0.6);
    return analyseTone (r.out[0], sr, hz, 0.6);
}

/** Output must be the input delayed by exactly the reported latency, channel by channel. */
double bypassNullError (BruiseProcessor& p, double sr, bool useBypassedCall)
{
    const auto left = makeGuitar (sr, -12.0, 2.0);
    auto right = makeSine (sr, 440.0, -20.0, 2.0);
    const auto r = render (p, left, sr, 0.0, 256, true, {}, &right, useBypassedCall);
    const int lat = p.getLatencySamples();
    double worst = 0.0;
    for (size_t i = (size_t) (0.5 * sr); i < left.size(); ++i)
    {
        const auto j = (int64_t) i - lat;
        if (j < 0)
            continue;
        worst = std::max (worst, (double) std::abs (r.out[0][i] - left[(size_t) j]));
        worst = std::max (worst, (double) std::abs (r.out[1][i] - right[(size_t) j]));
    }
    return worst;
}

/** Largest jump between neighbouring samples after 'from' seconds: a click detector. */
double largestStep (const std::vector<float>& y, double sr, double from)
{
    double worst = 0.0;
    for (size_t i = std::max<size_t> (1, (size_t) (from * sr)); i < y.size(); ++i)
        worst = std::max (worst, (double) std::abs (y[i] - y[i - 1]));
    return worst;
}

//==============================================================================
// The engine on its own, at any quality (the LV2 build drives it like this)

const char* qualityName (Quality q)
{
    static const char* names[] = { "Low", "Medium", "High", "Ultra" };
    return names[(int) q];
}

EngineParams engineParams (double gain, double tone, double level, bool custom, double inTrimDb = 0.0)
{
    EngineParams e;
    e.gain = gain / 10.0; e.tone = tone / 10.0; e.level = level / 10.0; e.custom = custom; e.inTrimDb = inTrimDb;
    return e;
}

struct EngineRun
{
    std::vector<float> y;
    double cpuPercent = 0.0, circuitRate = 0.0;
    int latency = 0, recoveries = 0;
    bool finite = true;
    double peak = 0.0;
};

/** Mono through a fresh Engine at one quality, in fixed blocks. perBlock may change the params. */
EngineRun throughEngine (Quality q, const std::vector<float>& x, EngineParams p, double sr = 48000.0, int block = 128,
                         std::function<void (int64_t, EngineParams&)> perBlock = {})
{
    juce::ScopedNoDenormals noDenormals;
    Engine e;
    p.quality = q;
    e.prepare (sr, block, q);
    EngineRun r;
    r.y = x;
    const auto t0 = std::chrono::steady_clock::now();
    for (size_t i = 0; i < r.y.size(); i += (size_t) block)
    {
        if (perBlock)
            perBlock ((int64_t) i, p);
        float* io[1] = { r.y.data() + i };
        e.process (io, 1, 1, (int) std::min<size_t> ((size_t) block, r.y.size() - i), p);
    }
    r.cpuPercent = 100.0 * std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count() / ((double) x.size() / sr);
    r.circuitRate = e.getOversampledRate();
    r.latency = e.getLatencySamples();
    r.recoveries = e.getRecoveries();
    for (float v : r.y)
    {
        r.finite &= std::isfinite (v);
        r.peak = std::max (r.peak, (double) std::abs (v));
    }
    return r;
}

Tone toneThroughEngine (Quality q, const EngineParams& p, double hz, double ampDbfs, double sr = 48000.0)
{
    const auto r = throughEngine (q, makeSine (sr, hz, ampDbfs, 1.2), p, sr);
    return analyseTone (r.y, sr, hz, 0.6);
}
} // namespace

//==============================================================================
int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    std::cout << std::fixed << std::setprecision (2);
    std::cout << "Bruise offline tests" << std::endl;

    const double sr = 48000.0;
    const auto guitar = makeGuitar (sr, -12.0);

    //--------------------------------------------------------------------------
    if (section ("Circuit model: structure and operating point"))
    {
        Pedal p;
        p.prepare (circuitRate);
        check (p.isValid(), "all four blocks compile and the operating point solves (buffer 4 capacitors, stage 1 and the clipper 10, "
                            "stage 2 and the tone and level controls 10, output stage 7)");
        check (p.isUsingAvx2() == Pedal::avx2Available(),
               Pedal::avx2Available() ? juce::String ("the solver runs its AVX2/FMA build on this processor")
                                      : juce::String ("the solver runs its generic build (no AVX2 kernel in this build or on this processor)"));

        bool allOk = true;
        for (char mode : { 'S', 'C' })
            for (double g : { 0.0, 0.002, 0.5, 0.998, 1.0 })
                for (double t : { 0.0, 1.0 })
                    for (double l : { 0.0, 1.0 })
                    {
                        p.setControls (controls (mode, g, t, l));
                        allOk &= p.isValid();
                    }
        check (allOk, "every pot setting in both modes, including the very ends of each track, compiles");

        // The resting voltages against the reference's operating point (Standard, noon).
        Pedal q;
        q.setControls (controls ('S', 0.5, 0.5, 0.5), true);
        q.prepare (circuitRate);
        const auto& r = q.restingProbes();
        struct Node { const char* name; double model; } nodes[] = {
            { "g7", r.gate1 }, { "o1", r.stage1 }, { "T", r.diode }, { "o2", r.stage2 }, { "g13", r.gate3 }, { "o3", r.stage3 }, { "out", r.out } };
        double worst = 0.0;
        juce::String list;
        for (const auto& nd : nodes)
        {
            const double d = nd.model - refDc (nd.name);
            worst = std::max (worst, std::abs (d));
            list << (list.isEmpty() ? "" : ", ") << nd.name << " " << juce::String (nd.model, 3) << " V";
        }
        check (worst < 2.0e-3, "operating point matches the reference within " + juce::String (worst * 1000.0, 3) + " mV (" + list + ")");
        check (r.stage1 > 3.5 && r.stage1 < 4.5 && r.stage3 > 3.5 && r.stage3 < 4.5,
               "the discrete op-amps idle near the 4 V bias rail, as designed (stage 1 at " + juce::String (r.stage1, 3) + " V)");
    }

    //--------------------------------------------------------------------------
    if (section ("Circuit model vs the independent analysis: small signal (circuit alone at 192 kHz, 1 Mohm load)"))
    {
        const std::vector<double> freqs (std::begin (ref::acFreqs), std::end (ref::acFreqs));
        double worstDisc = 0.0, worstAnalog = 0.0;
        for (const auto& cs : ref::acCases)
        {
            Pedal p;
            p.setControls (controls (cs.mode, cs.gain, cs.tone, cs.level), true);
            p.prepare (ref::acSampleRate);
            const auto h = response (p, freqs, atOutput(), atInput(), ref::acSampleRate);
            juce::String row;
            double rowWorst = 0.0, rowAnalog = 0.0;
            for (size_t k = 0; k < freqs.size(); ++k)
            {
                const double d = db (h[k]) - cs.db[k];
                rowWorst = std::max (rowWorst, std::abs (d));
                if (freqs[k] <= 8000.0)
                    rowAnalog = std::max (rowAnalog, std::abs (db (h[k]) - cs.dbAnalog[k]));
                row << (k ? " " : "") << signedDb (d, 3);
            }
            worstDisc = std::max (worstDisc, rowWorst);
            worstAnalog = std::max (worstAnalog, rowAnalog);
            check (rowWorst < 0.01, juce::String::charToString (cs.mode) + " gain " + fmt (cs.gain) + " tone " + fmt (cs.tone) + " level "
                                       + fmt (cs.level) + ": " + fmt (db (h[5]), 1) + " dB at 1 kHz; deviation 30 Hz .. 16 kHz " + row + " dB");
        }
        check (worstDisc < 0.01 && worstAnalog < 0.1,
               "the real-time model matches the analysis of the same discretisation within " + fmt (worstDisc, 4)
                   + " dB, and the analog circuit within " + fmt (worstAnalog, 3) + " dB up to 8 kHz");
    }

    //--------------------------------------------------------------------------
    if (section ("Circuit model vs the independent analysis: large signal (circuit alone at 192 kHz)"))
    {
        for (const auto& tc : ref::tranCases)
        {
            const auto e = runTransient (tc, Pedal::Kernel::automatic);
            const bool hot = tc.a1 > 1.5;
            check (e.relDb < (hot ? -60.0 : -75.0) && e.maxErr < (hot ? 0.005 : 0.0015) * std::max (1.0, e.peak),
                   juce::String::charToString (tc.mode) + " gain " + fmt (tc.gain, 1) + " tone " + fmt (tc.tone, 1) + " level " + fmt (tc.level, 1) + ", "
                       + (tc.kind == 0 ? juce::String (tc.f1, 0) + " Hz" : juce::String ("pluck ") + juce::String (tc.f1, 0) + " Hz")
                       + (tc.a2 > 0.0 ? " + " + juce::String (tc.f2, 0) + " Hz" : juce::String()) + " at " + fmt (tc.a1, 2) + " V: error "
                       + fmt (e.relDb, 1) + " dB, worst " + juce::String (1000.0 * e.maxErr, 2) + " mV of " + fmt (e.peak, 3)
                       + " V peak, " + fmt (e.itersPerSample) + " Newton iterations per sample");
        }
    }

    //--------------------------------------------------------------------------
    if (section ("Circuit model vs published figures for the original circuit"))
    {
        // The analysis's own values for every published figure (written by mna_reference.py).
        double worstRef = 0.0;
        for (const auto& row : ref::published)
            worstRef = std::max (worstRef, std::abs (row.model - row.published) / row.tolerance);
        check (worstRef <= 1.0, "the reference analysis meets all " + juce::String ((int) std::size (ref::published))
                                    + " published figures (worst at " + fmt (worstRef) + " of its tolerance)");

        // And the real-time model measured the same way, for the ones its probes can reach.
        auto pub = [] (const char* what) -> const ref::Published&
        {
            for (const auto& row : ref::published)
                if (std::strcmp (row.what, what) == 0)
                    return row;
            jassertfalse;
            return ref::published[0];
        };
        auto against = [&] (const char* what, double model)
        {
            const auto& row = pub (what);
            check (std::abs (model - row.published) <= row.tolerance,
                   juce::String (what) + ": " + fmt (model) + " (published " + fmt (row.published, 1) + " +- " + fmt (row.tolerance, 1) + ")");
        };

        const std::vector<double> plateau { 300, 500, 700, 1000, 1500, 2000, 3000 };
        const char* stageRows[3] = { "stage 1 gain, gain knob min (plateau)", "stage 1 gain, gain knob noon (plateau)", "stage 1 gain, gain knob max (plateau)" };
        int k = 0;
        for (double g : { 0.0, 0.5, 1.0 })
        {
            Pedal p;
            p.setControls (controls ('S', g, 0.5, 1.0), true);
            p.prepare (circuitRate);
            double best = -100.0;
            for (auto h : response (p, plateau, atStage1(), atGate1()))
                best = std::max (best, db (h));
            against (stageRows[k++], best);
        }

        Pedal s, c;
        s.setControls (controls ('S', 0.5, 0.5, 1.0), true);
        c.setControls (controls ('C', 0.5, 0.5, 1.0), true);
        s.prepare (circuitRate);
        c.prepare (circuitRate);
        const auto ts = response (s, { 20, 100, 1000, 10000 }, atDiode(), atStage1());
        against ("diode node vs stage 1, Standard, 20 Hz", db (ts[0]));
        against ("diode node vs stage 1, Standard, 100 Hz", db (ts[1]));
        against ("diode node vs stage 1, Standard, 1 kHz", db (ts[2]));
        against ("diode node vs stage 1, Standard, 10 kHz", db (ts[3]));
        const auto tc = response (c, { 100, 1000 }, atDiode(), atStage1());
        against ("diode node vs stage 1, Custom, 100 Hz", db (tc[0]));
        against ("diode node vs stage 1, Custom, 1 kHz", db (tc[1]));

        const auto os = response (s, { 125, 700, 1000, 10000, 20000 }, atOutput(), atInput());
        const auto oc = response (c, { 140, 700, 10000, 20000 }, atOutput(), atInput());
        against ("overall, Standard, gain/tone noon, 125 Hz vs 1 kHz", db (os[0]) - db (os[2]));
        against ("overall, Standard, gain/tone noon, 10 kHz vs 1 kHz", db (os[3]) - db (os[2]));
        against ("overall, Standard, gain/tone noon, 20 kHz vs 1 kHz", db (os[4]) - db (os[2]));
        against ("overall, Custom, gain/tone noon, 140 Hz vs 700 Hz", db (oc[0]) - db (oc[1]));
        against ("overall, Custom, gain/tone noon, 10 kHz vs 700 Hz", db (oc[2]) - db (oc[1]));
        against ("overall, Custom, gain/tone noon, 20 kHz vs 700 Hz", db (oc[3]) - db (oc[1]));
        against ("overall, Custom minus Standard at 700 Hz", db (oc[1]) - db (os[1]));

        Pedal g0, g1;
        g0.setControls (controls ('S', 0.0, 0.5, 1.0), true);
        g1.setControls (controls ('S', 1.0, 0.5, 1.0), true);
        g0.prepare (circuitRate);
        g1.prepare (circuitRate);
        const auto r0 = response (g0, { 1000, 10000 }, atOutput(), atInput());
        const auto r1 = response (g1, { 1000, 10000 }, atOutput(), atInput());
        against ("measured unit: gain knob min to max at 1 kHz", db (r1[0]) - db (r0[0]));
        against ("measured unit: 10 kHz vs 1 kHz at max gain", db (r1[1]) - db (r1[0]));
        against ("measured unit: 10 kHz vs 1 kHz at min gain", db (r0[1]) - db (r0[0]));

        // The output stage's bass bump, from its gate to its output.
        std::vector<double> low;
        for (int f = 60; f <= 300; f += 2)
            low.push_back (f);
        double peakS = -100, peakSf = 0, peakC = -100, peakCf = 0;
        const auto bs = response (s, low, atStage3(), atGate3()), bc = response (c, low, atStage3(), atGate3());
        for (size_t i = 0; i < low.size(); ++i)
        {
            if (db (bs[i]) > peakS) { peakS = db (bs[i]); peakSf = low[i]; }
            if (db (bc[i]) > peakC) { peakC = db (bc[i]); peakCf = low[i]; }
        }
        against ("output stage bass peak, Standard", peakS);
        against ("output stage bass peak frequency, Standard (Hz)", peakSf);
        against ("output stage bass peak frequency, Custom (Hz)", peakCf);
    }

    //--------------------------------------------------------------------------
    if (section ("Clipping and dynamics (circuit alone at 192 kHz)"))
    {
        Pedal p;
        p.prepare (circuitRate);

        p.setControls (controls ('S', 1.0, 0.5, 1.0), true);
        const auto hot = circuitHarmonics (p, 220.0, 0.3);
        check (hot.diodePk > 0.45 && hot.diodePk < 0.8, "the silicon diode pairs hold the clipping node to " + juce::String (hot.diodePk, 3)
                                                           + " V peak at full gain (300 mV in)");
        check (hot.stage1Hi < 8.0 && hot.stage1Lo > 0.0 && hot.stage1Hi - hot.stage1Lo > 5.0,
               "and the first discrete op-amp runs out of swing between " + fmt (hot.stage1Lo) + " V and " + fmt (hot.stage1Hi)
                   + " V on its 8 V supply: the two stages clip as well as the diodes");

        juce::String report;
        double last = -1.0;
        bool rising = true;
        for (double g : { 0.0, 0.25, 0.5, 0.75, 1.0 })
        {
            p.setControls (controls ('S', g, 0.5, 0.5));
            const auto h = circuitHarmonics (p, 220.0, 0.1);
            rising &= h.thd > last;
            last = h.thd;
            report << (report.isEmpty() ? "" : ", ") << juce::String (100.0 * h.thd, 2) << "%";
        }
        check (rising, "THD rises with the gain knob 0 / 2.5 / 5 / 7.5 / 10 (100 mV in, Standard): " + report);

        p.setControls (controls ('S', 0.3, 0.5, 0.5));
        const auto soft = circuitHarmonics (p, 220.0, 0.03), firm = circuitHarmonics (p, 220.0, 0.6);
        check (soft.thd < 0.03 && firm.thd > 0.1, "at gain 3 it cleans up when you play softly (" + juce::String (100.0 * soft.thd, 2)
                                                       + "% at 30 mV) and breaks up when you dig in (" + juce::String (100.0 * firm.thd, 1) + "% at 600 mV)");
        const double comp = toDb (firm.fundVpk / soft.fundVpk);
        check (comp < 20.0 && comp > 4.0, "and it compresses: 26 dB more input gives " + fmt (comp) + " dB more output");
        check (firm.h[0] > -40.0, "the discrete op-amps clip a little asymmetrically: the 2nd harmonic is at " + fmt (firm.h[0], 1)
                                      + " dB with the 3rd at " + fmt (firm.h[1], 1) + " dB (600 mV in)");

        // Custom vs Standard at the same knobs: fatter low end, smoother top, a bit more level.
        Pedal s, c;
        s.setControls (controls ('S', 0.5, 0.5, 0.5), true);
        c.setControls (controls ('C', 0.5, 0.5, 0.5), true);
        s.prepare (circuitRate);
        c.prepare (circuitRate);
        const auto hs = circuitHarmonics (s, 110.0, 0.3), hc = circuitHarmonics (c, 110.0, 0.3);
        check (hc.fundVpk > hs.fundVpk, "Custom is a little louder at gain 5 with a 300 mV low A (" + fmt (toDb (hc.fundVpk / hs.fundVpk)) + " dB)");
    }

    //--------------------------------------------------------------------------
    if (section ("The two builds of the circuit kernel"))
    {
        if (Pedal::avx2Available())
        {
            double worstRel = -300.0, speedup = 0.0;
            juce::String list;
            for (int idx : { 1, 4, 8 })
            {
                const auto& tc = ref::tranCases[idx];
                const auto a = runTransient (tc, Pedal::Kernel::generic), b = runTransient (tc, Pedal::Kernel::avx2);
                worstRel = std::max ({ worstRel, a.relDb, b.relDb });
                list << (list.isEmpty() ? "" : ", ") << fmt (a.relDb, 1) << " / " << fmt (b.relDb, 1);
            }
            check (worstRel < -60.0, "the generic and AVX2 builds both match the reference (error generic / AVX2: " + list + " dB)");

            Pedal g, v;
            g.setKernel (Pedal::Kernel::generic);
            v.setKernel (Pedal::Kernel::avx2);
            for (auto* q : { &g, &v })
            {
                q->setControls (controls ('S', 0.6, 0.5, 0.5), true);
                q->prepare (circuitRate);
            }
            const auto music = makeGuitar (circuitRate, -9.0, 2.0);
            std::vector<double> bufG (music.begin(), music.end()), bufV (music.begin(), music.end());
            for (auto& x : bufG) x *= Engine::inputVolts;
            for (auto& x : bufV) x *= Engine::inputVolts;
            const auto t0 = std::chrono::steady_clock::now();
            g.process (0, bufG.data(), (int) bufG.size());
            const auto t1 = std::chrono::steady_clock::now();
            v.process (0, bufV.data(), (int) bufV.size());
            const auto t2 = std::chrono::steady_clock::now();
            double num = 0.0, den = 0.0;
            for (size_t i = 0; i < bufG.size(); ++i)
            {
                num += (bufG[i] - bufV[i]) * (bufG[i] - bufV[i]);
                den += bufG[i] * bufG[i];
            }
            const double diff = 10.0 * std::log10 (std::max (num, 1.0e-300) / den);
            speedup = std::chrono::duration<double> (t1 - t0).count() / std::chrono::duration<double> (t2 - t1).count();
            check (diff < -60.0, "on a guitar part they agree to " + fmt (diff, 1) + " dB; AVX2 runs " + fmt (speedup) + "x as fast");
        }
        else
        {
            check (true, "this build or processor has no AVX2 kernel; the generic one runs");
        }
    }

    //--------------------------------------------------------------------------
    if (section ("Basics"))
    {
        auto p = makeProcessor();
        check (p->getParameters().size() == 8, "parameter count is 8 (got " + juce::String (p->getParameters().size()) + ")");
        check (p->getNumPrograms() == (int) factoryPresets().size() && p->getNumPrograms() >= 12,
               juce::String (p->getNumPrograms()) + " factory presets");

        juce::StringArray ids;
        bool unique = true;
        for (auto* param : p->getParameters())
            if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (param))
            {
                unique &= ! ids.contains (rp->getParameterID());
                ids.add (rp->getParameterID());
            }
        check (unique, "parameter IDs are unique");

        bool allNamed = true;
        for (int i = 0; i < p->getNumPrograms(); ++i)
            allNamed &= p->getProgramName (i).isNotEmpty();
        check (allNamed, "every preset has a name");

        auto* bp = dynamic_cast<juce::RangedAudioParameter*> (p->getBypassParameter());
        check (bp != nullptr && bp->getParameterID() == pid::bypass, "the host bypass is the footswitch");

        auto* mp = p->apvts.getParameter (pid::mode);
        check (mp != nullptr && mp->getText (0.0f, 32) == "Standard" && mp->getText (1.0f, 32) == "Custom",
               "the mode is a two-way choice the host shows as Standard / Custom");

        check (p->getLatencySamples() > 0 && p->getLatencySamples() < 32,
               "latency at 48 kHz is tiny: " + juce::String (p->getLatencySamples()) + " samples (low-latency IIR oversampling)");
    }

    //--------------------------------------------------------------------------
    if (section ("Through the plugin: response vs the analysis at 48 kHz (oversampled, -80 dBFS sine)"))
    {
        double worst = 0.0;
        for (int k : { 0, 1, 2, 7 })
        {
            const auto& cs = ref::acCases[k];
            const Settings s { { pid::gain, (float) (cs.gain * 10.0) }, { pid::tone, (float) (cs.tone * 10.0) },
                               { pid::level, (float) (cs.level * 10.0) }, { pid::mode, cs.mode == 'C' ? 1.0f : 0.0f } };
            for (int i : { 3, 5, 7 })
            {
                // Quiet enough that even at full gain the diodes stay in their small-signal region.
                const auto t = toneThrough (s, ref::acFreqs[i], -80.0);
                // dBFS out minus dBFS in = volts out over volts in, since both ends use 2 V.
                worst = std::max (worst, std::abs ((t.fundDb + 80.0) - ref::acCases[k].dbAnalog[i]));
            }
        }
        check (worst < 0.3, "the whole plugin matches the analog circuit within " + fmt (worst, 2)
                                + " dB at 250 Hz, 1 kHz and 4 kHz (gain 0, 5 and 10 in Standard, 5 in Custom)");
    }

    //--------------------------------------------------------------------------
    if (section ("Sample rates and layouts (defaults, guitar peaking at -12 dBFS)"))
    {
        double ref = 0.0;
        bool rateIndependent = true, first = true;
        juce::String rates;
        for (double rate : { 48000.0, 44100.0, 88200.0, 96000.0, 192000.0 })
        {
            const auto sig = makeGuitar (rate, -12.0, 3.0);
            for (auto [inCh, outCh] : { std::pair<int, int> { 2, 2 }, { 1, 2 }, { 1, 1 } })
            {
                auto p = makeProcessor (rate, 512, inCh, outCh);
                const auto r = render (*p, sig, rate, 0.2);
                const double loud = ampRmsDb (r.out[0], rate, 0.2);
                const int factor = (int) std::lround (p->getEngine().getOversampledRate() / rate);
                check (r.finite && r.peak < 1.0 && loud > -40.0 && (outCh == 1 || r.channelsMatch),
                       juce::String ((int) rate) + " Hz, " + juce::String (inCh) + "->" + juce::String (outCh) + ": "
                           + juce::String (factor) + "x, latency " + juce::String (p->getLatencySamples()) + ", peak "
                           + fmt (toDb (r.peak)) + " dBFS, loudness " + fmt (loud) + " dB");
                if (inCh == 2 && outCh == 2)
                {
                    if (first) ref = loud;
                    first = false;
                    rateIndependent &= std::abs (loud - ref) < 0.5;
                    rates << (rates.isEmpty() ? "" : ", ") << juce::String ((int) rate) << ": " << signedDb (loud - ref) << " dB";
                }
            }
        }
        check (rateIndependent, "sounds the same at every host rate (" + rates + ")");

        auto p = makeProcessor();
        check (! setLayout (*p, 2, 1), "stereo->mono layout is rejected");

        // Stereo in: two independent circuits.
        auto s = makeProcessor (sr, 512, 2, 2, { { pid::gain, 0.0f } });
        const auto left = makeGuitar (sr, -12.0, 2.0);
        const auto right = makeSine (sr, 330.0, -30.0, 2.0);
        const auto r = render (*s, left, sr, 0.5, 512, true, {}, &right);
        const auto tl = analyseTone (r.out[0], sr, 330.0, 0.5), tr = analyseTone (r.out[1], sr, 330.0, 0.5);
        check (r.finite && tr.fundDb - tl.fundDb > 15.0, "a stereo input runs two circuits side by side (the 330 Hz tone is only on the right: "
                                                             + fmt (tr.fundDb) + " vs " + fmt (tl.fundDb) + " dBFS)");
    }

    //--------------------------------------------------------------------------
    if (section ("Knobs and the mode toggle (through the plugin)"))
    {
        // Level: nearly silent at 0, rising steadily.
        juce::String report;
        double last = -1000.0;
        bool rising = true;
        for (float l : { 0.0f, 2.5f, 5.0f, 7.5f, 10.0f })
        {
            const auto t = toneThrough ({ { pid::level, l } }, 440.0, -40.0);
            rising &= t.fundDb > last + 3.0 || l < 0.5f;
            if (l < 0.5f)
                check (t.fundDb < -80.0, "Level at 0 is all but silent (" + fmt (t.fundDb) + " dBFS)");
            last = t.fundDb;
            report << (report.isEmpty() ? "" : ", ") << fmt (t.fundDb, 1);
        }
        check (rising, "Level knob 0 / 2.5 / 5 / 7.5 / 10 raises the level: " + report + " dBFS (-40 dBFS in)");

        // Where unity is with the defaults: switching the pedal on leaves a guitar part about as
        // loud as it was. Soft notes come out a little louder and hard ones quieter: it compresses.
        {
            auto on = makeProcessor (sr, 512, 1, 2);
            const auto r = render (*on, guitar, sr, 0.2);
            const double change = ampRmsDb (r.out[0], sr, 0.2) - ampRmsDb (guitar, sr, 0.2);
            const auto quiet = toneThrough ({}, 330.0, -30.0), loud = toneThrough ({}, 330.0, -12.0);
            check (std::abs (change) < 2.0 && quiet.fundDb + 30.0 > loud.fundDb + 12.0,
                   "on its defaults it keeps a guitar part as loud as in bypass (" + signedDb (change) + " dB); a soft note comes out "
                       + signedDb (quiet.fundDb + 30.0) + " dB, a hard one " + signedDb (loud.fundDb + 12.0) + " dB");
        }

        // Tone: works at the top, leaves the bass.
        const auto tDown = toneThrough ({ { pid::tone, 0.0f } }, 5000.0, -60.0), tUp = toneThrough ({ { pid::tone, 10.0f } }, 5000.0, -60.0);
        const auto bDown = toneThrough ({ { pid::tone, 0.0f } }, 100.0, -60.0), bUp = toneThrough ({ { pid::tone, 10.0f } }, 100.0, -60.0);
        check (tUp.fundDb - tDown.fundDb > 15.0 && std::abs (bUp.fundDb - bDown.fundDb) < 3.0,
               "Tone 0 -> 10 lifts 5 kHz by " + fmt (tUp.fundDb - tDown.fundDb) + " dB and moves 100 Hz by only "
                   + signedDb (bUp.fundDb - bDown.fundDb) + " dB");

        // Gain: more drive, more distortion.
        juce::String thd;
        double lastThd = -1.0;
        bool more = true;
        for (float g : { 0.0f, 3.0f, 6.0f, 10.0f })
        {
            const auto t = toneThrough ({ { pid::gain, g } }, 220.0, -26.0);
            more &= t.thd > lastThd;
            lastThd = t.thd;
            thd << (thd.isEmpty() ? "" : ", ") << fmt (100.0 * t.thd, 2) << "%";
        }
        check (more, "Gain 0 / 3 / 6 / 10 with a -26 dBFS (100 mV) sine: THD " + thd);

        // Mode, as the published analysis has it: Custom is fuller from 150 Hz up through the mids
        // and darker at the top. (Before the clipper it trims the deep bass; see the circuit tests.)
        {
            const Settings std5 { { pid::gain, 5.0f } }, cus5 { { pid::gain, 5.0f }, { pid::mode, 1.0f } };
            const auto sBody = toneThrough (std5, 200.0, -60.0), cBody = toneThrough (cus5, 200.0, -60.0);
            const auto sMid = toneThrough (std5, 700.0, -60.0), cMid = toneThrough (cus5, 700.0, -60.0);
            const auto sTop = toneThrough (std5, 10000.0, -60.0), cTop = toneThrough (cus5, 10000.0, -60.0);
            const double body = cBody.fundDb - sBody.fundDb, mid = cMid.fundDb - sMid.fundDb, top = cTop.fundDb - sTop.fundDb;
            check (body > 1.5 && mid > 1.0 && top < -1.5,
                   "Custom vs Standard: " + signedDb (body) + " dB at 200 Hz, " + signedDb (mid) + " dB at 700 Hz, " + signedDb (top)
                       + " dB at 10 kHz (gain 5)");
        }

        // Input trim moves the drive, not just the level.
        const auto trimDown = toneThrough ({ { pid::gain, 6.0f }, { pid::inTrim, -12.0f } }, 220.0, -26.0);
        const auto trimUp = toneThrough ({ { pid::gain, 6.0f }, { pid::inTrim, 12.0f } }, 220.0, -26.0);
        check (trimUp.thd > 2.0 * trimDown.thd, "Input trim drives the circuit: THD " + fmt (100.0 * trimDown.thd, 2) + "% at -12 dB, "
                                                    + fmt (100.0 * trimUp.thd, 2) + "% at +12 dB");

        const auto o1 = toneThrough ({}, 440.0, -30.0), o2 = toneThrough ({ { pid::outTrim, -6.0f } }, 440.0, -30.0);
        check (std::abs ((o1.fundDb - o2.fundDb) - 6.0) < 0.05, "Output trim is a clean level change (" + fmt (o1.fundDb - o2.fundDb) + " dB for -6 dB)");
    }

    //--------------------------------------------------------------------------
    if (section ("Bypass and silence"))
    {
        {
            auto p = makeProcessor (sr, 512, 2, 2, { { pid::bypass, 1.0f } });
            const double err = bypassNullError (*p, sr, false);
            check (err < 1.0e-6, "Bypass nulls against the latency-delayed input, left and right (max error " + juce::String (err, 9) + ")");
        }
        {
            auto p = makeProcessor();
            const double err = bypassNullError (*p, sr, true);
            check (err < 1.0e-6, "a host that bypasses without our parameter gets the same aligned dry signal (max error " + juce::String (err, 9) + ")");
        }
        {
            for (const auto& [name, s] : { std::pair<const char*, Settings> { "defaults", {} },
                                           { "every knob on 10, Custom", { { pid::gain, 10.0f }, { pid::tone, 10.0f }, { pid::level, 10.0f },
                                                                           { pid::mode, 1.0f }, { pid::inTrim, 18.0f } } } })
            {
                auto p = makeProcessor (sr, 512, 2, 2, s);
                const auto r = render (*p, std::vector<float> ((size_t) (3.0 * sr), 0.0f), sr, 2.0);
                check (r.finite && toDb (r.peak) < -100.0, juce::String ("silence in, silence out (") + name + "): " + fmt (toDb (r.peak)) + " dBFS");
            }
        }
        {
            auto p = makeProcessor();
            std::vector<float> sig = makeSine (sr, 220.0, -20.0, 3.0);
            for (auto& v : sig) v += 0.25f;   // a big DC offset riding on the input
            const auto r = render (*p, sig, sr, 1.5);
            const auto t = analyseTone (r.out[0], sr, 220.0, 1.5);
            check (std::abs (t.dc) < 1.0e-4, "no DC at the output, even with DC at the input (" + juce::String (t.dc, 7) + ")");
        }
        {
            // Stomping on the footswitch while playing must not click.
            auto p = makeProcessor (sr, 512, 2, 2, { { pid::gain, 6.0f } });
            const auto sig = makeSine (sr, 196.0, -14.0, 4.0);
            const auto r = render (*p, sig, sr, 0.5, 512, true, [&] (int64_t at)
            {
                setParam (*p, pid::bypass, ((at / (int64_t) (0.3 * sr)) % 2) == 1 ? 1.0f : 0.0f);
            });
            auto ref = makeProcessor (sr, 512, 2, 2, { { pid::gain, 6.0f } });
            const auto rr = render (*ref, sig, sr, 0.5);
            const double steps = largestStep (r.out[0], sr, 0.5), natural = std::max (largestStep (rr.out[0], sr, 0.5), largestStep (sig, sr, 0.5));
            check (r.finite && steps < natural * 1.2, "stomping the footswitch every 300 ms is click-free (largest sample step "
                                                         + juce::String (steps, 4) + " vs " + juce::String (natural, 4) + " in the signals themselves)");
        }
    }

    //--------------------------------------------------------------------------
    if (section ("Moving knobs and switching while playing"))
    {
        {
            auto p = makeProcessor();
            const auto sig = makeGuitar (sr, -10.0, 6.0);
            const auto r = render (*p, sig, sr, 0.2, 512, true, [&] (int64_t at)
            {
                const double t = (double) at / sr;
                setParam (*p, pid::gain, (float) (5.0 + 5.0 * std::sin (t * 2.1)));
                setParam (*p, pid::tone, (float) (5.0 + 5.0 * std::sin (t * 3.3)));
                setParam (*p, pid::level, (float) (4.0 + 2.0 * std::sin (t * 1.7)));
            });
            check (r.finite && r.peak < 1.5 && p->getEngine().getRecoveries() == 0,
                   "sweeping all three knobs while playing: finite, peak " + fmt (toDb (r.peak)) + " dBFS, CPU " + fmt (r.cpuPercent(), 1) + "% while they move");

            auto q = makeProcessor (sr, 512, 2, 2, { { pid::gain, 4.0f } });
            const auto sine = makeSine (sr, 330.0, -24.0, 3.0);
            const auto rs = render (*q, sine, sr, 0.5, 512, true, [&] (int64_t at)
            {
                setParam (*q, pid::gain, at > (int64_t) (1.5 * sr) ? 8.0f : 4.0f);   // a sudden jump
            });
            auto q2 = makeProcessor (sr, 512, 2, 2, { { pid::gain, 8.0f } });
            const auto rs2 = render (*q2, sine, sr, 0.5);
            const double jump = largestStep (rs.out[0], sr, 0.5), natural = largestStep (rs2.out[0], sr, 0.5);
            check (jump < natural * 1.2, "a sudden Gain jump is smoothed like a turning pot (largest step " + juce::String (jump, 4)
                                             + " vs " + juce::String (natural, 4) + ")");
        }
        {
            // Flipping the mode toggle while a chord rings.
            auto p = makeProcessor (sr, 512, 2, 2, { { pid::gain, 5.0f } });
            const auto sig = makeSine (sr, 196.0, -18.0, 4.0);
            const auto r = render (*p, sig, sr, 0.5, 512, true, [&] (int64_t at)
            {
                setParam (*p, pid::mode, ((at / (int64_t) (0.3 * sr)) % 2) == 1 ? 1.0f : 0.0f);
            });
            auto a = makeProcessor (sr, 512, 2, 2, { { pid::gain, 5.0f } });
            auto b = makeProcessor (sr, 512, 2, 2, { { pid::gain, 5.0f }, { pid::mode, 1.0f } });
            const auto ra = render (*a, sig, sr, 0.5), rb = render (*b, sig, sr, 0.5);
            const double steps = largestStep (r.out[0], sr, 0.5), natural = std::max (largestStep (ra.out[0], sr, 0.5), largestStep (rb.out[0], sr, 0.5));
            check (r.finite && steps < natural * 1.5, "flipping the mode toggle every 300 ms while playing does not click (largest step "
                                                         + juce::String (steps, 4) + " vs " + juce::String (natural, 4) + " in either mode)");
        }
        {
            auto p = makeProcessor();
            const int normalLat = p->getLatencySamples();
            const auto sig = makeGuitar (sr, -12.0, 4.0);
            const auto r = render (*p, sig, sr, 0.2, 512, true, [&] (int64_t at)
            {
                setParam (*p, pid::hq, ((at / (int64_t) (0.5 * sr)) % 2) == 1 ? 1.0f : 0.0f);
            });
            setParam (*p, pid::hq, 1.0f);
            render (*p, makeGuitar (sr, -12.0, 0.5), sr);
            juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
            const int hqLat = p->getLatencySamples();
            const int factor = (int) std::lround (p->getEngine().getOversampledRate() / sr);
            check (r.finite && r.peak < 1.0 && factor == 8 && hqLat == p->getEngine().getLatencySamples(),
                   "toggling HQ while playing stays clean (peak " + fmt (toDb (r.peak)) + " dBFS), switches 4x -> " + juce::String (factor)
                       + "x and reports latency " + juce::String (normalLat) + " -> " + juce::String (hqLat) + " samples");
        }
    }

    //--------------------------------------------------------------------------
    if (section ("Block sizes"))
    {
        {
            auto a = makeProcessor (sr, 512), b = makeProcessor (sr, 512);
            const auto ra = render (*a, guitar, sr, 0.0, 512, false);
            const auto rb = render (*b, guitar, sr, 0.0, 37, true);
            double worst = 0.0;
            for (size_t i = 0; i < guitar.size(); ++i)
                worst = std::max (worst, (double) std::abs (ra.out[0][i] - rb.out[0][i]));
            check (worst < 1.0e-4, "the sound does not depend on the host's block size (1 to 37 vs 512: max diff " + juce::String (worst, 7) + ")");
        }
        {
            auto p = makeProcessor (sr, 256);
            juce::AudioBuffer<float> big (2, 4096);
            juce::MidiBuffer midi;
            for (int i = 0; i < 4096; ++i)
                for (int c = 0; c < 2; ++c)
                    big.setSample (c, i, guitar[(size_t) i]);
            p->processBlock (big, midi);
            bool fin = true;
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < 4096; ++i)
                    fin &= std::isfinite (big.getSample (c, i));
            check (fin, "a block larger than the announced maximum is split safely");
        }
    }

    //--------------------------------------------------------------------------
    if (section ("Torture"))
    {
        {
            auto p = makeProcessor (44100.0, 1024);
            juce::Random rng (7);
            const auto sig = makeGuitar (44100.0, -6.0, 20.0);
            auto params = p->getParameters();
            const auto r = render (*p, sig, 44100.0, 0.5, 1024, true, [&] (int64_t)
            {
                for (int k = 0; k < 3; ++k)
                {
                    auto* param = params[rng.nextInt (params.size())];
                    if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (param))
                        if (rp->getParameterID() != pid::hq)
                            rp->setValueNotifyingHost (rng.nextFloat());
                }
            });
            check (r.finite && r.peak < 32.0 && p->getEngine().getRecoveries() == 0,
                   "20 s of random automation on every block: finite, never needed a restart, peak " + fmt (toDb (r.peak))
                       + " dBFS (ceiling with both trims up is about +20 dBFS)");

            p->setCurrentProgram (0);
            setParam (*p, pid::bypass, 0.0f);
            const auto music = makeGuitar (44100.0, -12.0, 4.0);
            const auto after = render (*p, music, 44100.0, 1.0);
            auto fresh = makeProcessor (44100.0, 1024);
            const auto ref = render (*fresh, music, 44100.0, 1.0);
            const double dA = ampRmsDb (after.out[0], 44100.0, 1.0), dR = ampRmsDb (ref.out[0], 44100.0, 1.0);
            check (after.finite && std::abs (dA - dR) < 0.3, "back on Init afterwards, it sounds like new (" + fmt (dA) + " dB vs " + fmt (dR) + " dB)");

            const auto tail = render (*p, std::vector<float> ((size_t) (3.0 * 44100.0), 0.0f), 44100.0, 2.0);
            check (tail.finite && toDb (tail.peak) < -100.0, "and it decays to silence (" + fmt (toDb (tail.peak)) + " dBFS)");
        }
        {
            // Worst case on purpose: everything at maximum, a full-scale square wave in.
            const Settings maxed { { pid::gain, 10.0f }, { pid::tone, 10.0f }, { pid::level, 10.0f }, { pid::mode, 1.0f }, { pid::inTrim, 18.0f } };
            auto p = makeProcessor (sr, 512, 2, 2, maxed);
            std::vector<float> sq ((size_t) (5.0 * sr));
            for (size_t i = 0; i < sq.size(); ++i)
                sq[i] = std::fmod ((double) i * 55.0 / sr, 1.0) < 0.5 ? 1.0f : -1.0f;
            const auto r = render (*p, sq, sr);
            check (r.finite && r.peak > 1.0 && r.peak < 8.0 && p->getEngine().getRecoveries() == 0,
                   "everything maxed with a full-scale square (16 V at the jack): finite, loud and never restarted, peak " + fmt (toDb (r.peak))
                       + " dBFS, CPU " + fmt (r.cpuPercent(), 1) + "%");
            std::vector<float> nasty ((size_t) sr, 0.0f);
            nasty[100] = std::numeric_limits<float>::quiet_NaN();
            nasty[2000] = std::numeric_limits<float>::infinity();
            nasty[3000] = 1.0e30f;
            const auto rn = render (*p, nasty, sr, 0.0);
            const auto tone = makeSine (sr, 440.0, -20.0, 1.5);
            const auto after = render (*p, tone, sr, 1.0);
            auto fresh = makeProcessor (sr, 512, 2, 2, maxed);
            const auto ref = render (*fresh, tone, sr, 1.0);
            const double dA = ampRmsDb (after.out[0], sr, 1.0), dR = ampRmsDb (ref.out[0], sr, 1.0);
            check (rn.finite && after.finite && std::abs (dA - dR) < 0.3,
                   "NaN, infinity and 1e30 in the input do not break it (output " + juce::String (rn.finite ? "stays finite" : "NOT FINITE")
                       + ", then plays as new: " + fmt (dA) + " dB vs " + fmt (dR) + " dB)");
        }
    }

    //--------------------------------------------------------------------------
    if (section ("State"))
    {
        {
            auto a = makeProcessor();
            a->setCurrentProgram (5);
            setParam (*a, pid::gain, 6.3f);
            setParam (*a, pid::mode, 1.0f);
            setParam (*a, pid::outTrim, -4.5f);
            setParam (*a, pid::hq, 1.0f);

            juce::MemoryBlock blob;
            a->getStateInformation (blob);

            auto b = makeProcessor();
            b->setStateInformation (blob.getData(), (int) blob.getSize());

            bool same = true;
            juce::String firstDiff;
            for (auto* param : a->getParameters())
                if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (param))
                {
                    auto* other = b->apvts.getParameter (rp->getParameterID());
                    if (other == nullptr || std::abs (other->getValue() - rp->getValue()) > 1.0e-5f)
                    {
                        same = false;
                        if (firstDiff.isEmpty()) firstDiff = rp->getParameterID();
                    }
                }
            check (same, "every parameter survives a save/load round trip" + (firstDiff.isEmpty() ? juce::String() : " (first diff: " + firstDiff + ")"));
            check (b->getCurrentProgram() == 5, "selected preset survives the round trip");

            b->setStateInformation ("garbage", 7);
            check (std::abs (b->apvts.getRawParameterValue (pid::gain)->load() - 6.3f) < 0.01f, "garbage state data is ignored");
        }
        {
            auto p = makeProcessor();
            p->setCurrentProgram (5);
            setParam (*p, pid::gain, 1.0f);
            p->setCurrentProgram (0);
            bool defaults = true;
            for (auto* param : p->getParameters())
                if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (param))
                    defaults &= std::abs (rp->getValue() - rp->getDefaultValue()) < 1.0e-5f;
            check (defaults, "the Init preset restores every default");
        }
    }

    //--------------------------------------------------------------------------
    if (section ("Factory presets (guitar peaking at -12 dBFS, 48 kHz)"))
    {
        std::cout << "  (the guitar on its own: loudness " << ampRmsDb (guitar, sr, 0.2) << " dB)" << std::endl;
        double worstCpu = 0.0, initLoud = 0.0;
        for (int i = 0; i < (int) factoryPresets().size(); ++i)
        {
            auto p = std::make_unique<BruiseProcessor>();
            setLayout (*p, 1, 2);
            p->setCurrentProgram (i);
            p->setRateAndBufferSizeDetails (sr, 512);
            p->prepareToPlay (sr, 512);
            const auto r = render (*p, guitar, sr, 0.2);
            const double loud = ampRmsDb (r.out[0], sr, 0.2);
            worstCpu = std::max (worstCpu, r.cpuPercent());
            if (i == 0)
                initLoud = loud;
            // Presets stay within 6 dB of Init, so browsing them does not ambush anyone.
            check (r.finite && r.peak < 1.0 && std::abs (loud - initLoud) < 6.0 && p->getEngine().getRecoveries() == 0,
                   juce::String (factoryPresets()[(size_t) i].name).paddedRight (' ', 18) + " peak " + fmt (toDb (r.peak)).paddedLeft (' ', 6)
                       + " dBFS, loudness " + fmt (loud).paddedLeft (' ', 6) + " dB, cpu " + fmt (r.cpuPercent(), 1) + "%");
        }
        std::cout << "  (worst preset CPU: " << worstCpu << "% of one core, mono in, real time = 100%)" << std::endl;

        auto stereo = makeProcessor (sr, 512, 2, 2);
        const auto rs = render (*stereo, guitar, sr, 0.2, 512, true, {}, &guitar);
        auto p = makeProcessor (sr, 512, 1, 2, { { pid::hq, 1.0f } });
        const auto r = render (*p, guitar, sr, 0.2);
        check (rs.finite && r.finite, "stereo guitar in (two circuits): cpu " + fmt (rs.cpuPercent(), 1) + "%; mono in HQ mode "
                                          + juce::String ((int) std::lround (p->getEngine().getOversampledRate() / sr)) + "x, latency "
                                          + juce::String (p->getLatencySamples()) + " samples, cpu " + fmt (r.cpuPercent(), 1) + "%");
    }

    //--------------------------------------------------------------------------
    if (section ("Quality levels: the LV2 build's Low and Medium, for a Raspberry Pi (engine alone, 48 kHz)"))
    {
        const Quality all[] = { Quality::low, Quality::medium, Quality::high, Quality::ultra };

        // Rates and latency.
        for (double rate : { 44100.0, 48000.0, 96000.0 })
        {
            juce::String line;
            bool ok = true;
            for (auto q : all)
            {
                const auto r = throughEngine (q, std::vector<float> (2048, 0.0f), {}, rate);
                // The smallest power of two that reaches the quality's minimum rate.
                ok &= r.circuitRate >= minCircuitRate[(int) q] && (r.circuitRate < 1.5 * rate || r.circuitRate * 0.5 < minCircuitRate[(int) q]);
                line << (line.isEmpty() ? "" : ", ") << qualityName (q) << " " << fmt (r.circuitRate / 1000.0, 1) << " kHz ("
                     << juce::String (r.latency) << " samples)";
            }
            check (ok, "at " + fmt (rate / 1000.0, 1) + " kHz the circuit runs at: " + line);
        }

        // The VST3 is the engine at High (HQ off) or Ultra (HQ on).
        {
            const auto sig = makeGuitar (sr, -12.0, 2.0);
            auto p = makeProcessor (sr, 128, 1, 1);
            const auto viaPlugin = render (*p, sig, sr, 0.0, 128, false);
            const auto viaEngine = throughEngine (Quality::high, sig, engineParams (3.0, 5.0, 3.0, false), sr, 128);
            double d = 0.0;
            for (size_t i = 0; i < sig.size(); ++i)
                d = std::max (d, (double) std::abs (viaPlugin.out[0][i] - viaEngine.y[i]));
            check (! (d > 0.0), "High is exactly what the VST3 plays (max difference " + juce::String (d) + ")");
        }

        // Small signals against the analog circuit.
        juce::String resp;
        double worstTo4k[4] {}, worstAt8k[4] {};
        for (auto q : all)
        {
            for (int k : { 0, 1, 2, 7 })
            {
                const auto& cs = ref::acCases[k];
                const auto ep = engineParams (cs.gain * 10.0, cs.tone * 10.0, cs.level * 10.0, cs.mode == 'C');
                for (int i : { 3, 5, 7, 8 })
                {
                    const auto t = toneThroughEngine (q, ep, ref::acFreqs[i], -80.0);
                    const double d = std::abs ((t.fundDb + 80.0) - cs.dbAnalog[i]);
                    (i == 8 ? worstAt8k : worstTo4k)[(int) q] = std::max ((i == 8 ? worstAt8k : worstTo4k)[(int) q], d);
                }
            }
            resp << (resp.isEmpty() ? "" : "; ") << qualityName (q) << " " << fmt (worstTo4k[(int) q], 2) << " / "
                 << fmt (worstAt8k[(int) q], 2);
        }
        check (worstTo4k[0] < 0.25 && worstTo4k[1] < 0.05 && worstTo4k[2] < 0.01 && worstAt8k[0] < 2.0 && worstAt8k[1] < 0.25,
               "small signals vs the analog circuit, worst dB up to 4 kHz / at 8 kHz: " + resp);

        // Distortion against High.
        juce::String thd;
        double worstThd[4] {};
        for (auto q : all)
        {
            juce::String row;
            for (double g : { 0.0, 3.0, 6.0, 10.0 })
            {
                const auto t = toneThroughEngine (q, engineParams (g, 5.0, 3.0, false), 220.0, -26.0);
                const auto h = toneThroughEngine (Quality::high, engineParams (g, 5.0, 3.0, false), 220.0, -26.0);
                worstThd[(int) q] = std::max (worstThd[(int) q], std::abs (t.thd - h.thd) / std::max (h.thd, 1.0e-3));
                row << (row.isEmpty() ? "" : " ") << fmt (100.0 * t.thd, 2);
            }
            thd << (thd.isEmpty() ? "" : "; ") << qualityName (q) << " " << row;
        }
        check (worstThd[0] < 0.05 && worstThd[1] < 0.02, "THD % at Gain 0 / 3 / 6 / 10 (220 Hz, -26 dBFS): " + thd);

        // Loudness of a guitar part against High. Every knob on 10 drives the output stage's
        // input hard, where stage 2 and the output stage are solved together (see Kernel.h).
        juce::String loud;
        double worstLoud[4] {};
        const auto g48 = makeGuitar (sr, -12.0);
        for (const auto& [name, ep] : { std::pair<const char*, EngineParams> { "Init", engineParams (3.0, 5.0, 3.0, false) },
                                        { "Black and Blue", engineParams (6.0, 4.5, 2.5, true) },
                                        { "Knuckle Sandwich", engineParams (10.0, 5.5, 2.1, false) },
                                        { "every knob on 10", engineParams (10.0, 10.0, 10.0, false) },
                                        { "the same in Custom", engineParams (10.0, 10.0, 10.0, true) } })
        {
            const double ref = ampRmsDb (throughEngine (Quality::high, g48, ep).y, sr, 0.2);
            juce::String row;
            for (auto q : all)
            {
                const auto r = throughEngine (q, g48, ep);
                const double d = ampRmsDb (r.y, sr, 0.2) - ref;
                worstLoud[(int) q] = std::max (worstLoud[(int) q], std::abs (d));
                row << (row.isEmpty() ? "" : " ") << signedDb (d, 2);
            }
            loud << (loud.isEmpty() ? "" : "; ") << name << " " << row;
        }
        check (worstLoud[0] < 0.1 && worstLoud[1] < 0.1 && worstLoud[3] < 0.1,
               "guitar loudness vs High, Low / Medium / High / Ultra: " + loud + " dB");

        // The hardest case for that: every knob on 10 and a square wave, whose edges move the
        // output stage's input by volts within one sample at the lower rates.
        {
            std::vector<float> square ((size_t) (2.0 * sr));
            for (size_t i = 0; i < square.size(); ++i)
                square[i] = (float) (fromDb (-12.0) * (std::fmod ((double) i * 220.0 / sr, 1.0) < 0.5 ? 1.0 : -1.0)
                                     * std::min (1.0, (double) i / 480.0));
            const auto ep = engineParams (10.0, 10.0, 10.0, false);
            const double ref = ampRmsDb (speakerBand (throughEngine (Quality::ultra, square, ep).y, sr), sr, 0.2);
            juce::String row;
            double worst = 0.0;
            for (auto q : { Quality::low, Quality::medium, Quality::high })
            {
                const double d = ampRmsDb (speakerBand (throughEngine (q, square, ep).y, sr), sr, 0.2) - ref;
                worst = std::max (worst, std::abs (d));
                row << (row.isEmpty() ? "" : " / ") << signedDb (d, 2);
            }
            check (worst < 0.1, "every knob on 10, a 220 Hz square wave at -12 dBFS, through a speaker-like band: Low / Medium / High "
                                    + row + " dB from Ultra");
        }

        // Aliasing: a high note played hard, and a mid one, in full and as a speaker would pass it.
        juce::String alias, heard;
        double inh[4][2] {};
        for (auto q : all)
        {
            int col = 0;
            juce::String row;
            for (double g : { 5.0, 10.0 })
            {
                const auto r = throughEngine (q, makeSine (sr, 1318.5, -12.0, 1.4), engineParams (g, 5.0, 3.0, false));
                inh[(int) q][col++] = inharmonicDb (r.y, sr, 1318.5, 0.6);
                for (double hz : { 1318.5, 329.6 })
                {
                    const auto rr = hz > 1000.0 ? r : throughEngine (q, makeSine (sr, hz, -12.0, 1.4), engineParams (g, 5.0, 3.0, false));
                    row << (row.isEmpty() ? "" : " ") << fmt (inharmonicDb (speakerBand (rr.y, sr), sr, hz, 0.6), 1);
                }
            }
            alias << (alias.isEmpty() ? "" : "; ") << qualityName (q) << " " << fmt (inh[(int) q][0], 1) << " / " << fmt (inh[(int) q][1], 1);
            heard << (heard.isEmpty() ? "" : "; ") << qualityName (q) << " " << row;
        }
        check (inh[0][0] > inh[1][0] && inh[1][0] > inh[2][0] && inh[0][1] > inh[1][1] && inh[1][1] > inh[2][1] && inh[2][1] > inh[3][1],
               "aliasing of a high E (1318.5 Hz, -12 dBFS) at Gain 5 / 10, dB against the harmonics: " + alias);
        std::cout << "  INFO  the same through a speaker-like 80 Hz - 5 kHz band, high E / open-string E (329.6 Hz) at Gain 5, then 10: "
                  << heard << std::endl;

        // Abuse at the cheapest rate.
        {
            std::vector<float> square ((size_t) (2.0 * sr));
            for (size_t i = 0; i < square.size(); ++i)
                square[i] = std::fmod ((double) i * 100.0 / sr, 1.0) < 0.5 ? 1.0f : -1.0f;
            const auto r = throughEngine (Quality::low, square, engineParams (10.0, 10.0, 10.0, true, 18.0));
            juce::Random rnd (5);
            const auto g = throughEngine (Quality::low, makeGuitar (sr, -6.0, 4.0), engineParams (5.0, 5.0, 3.0, false), sr, 64,
                                          [&] (int64_t, EngineParams& ep)
                                          {
                                              ep.gain = rnd.nextDouble(); ep.tone = rnd.nextDouble(); ep.level = rnd.nextDouble();
                                              ep.custom = rnd.nextBool();
                                          });
            check (r.finite && r.recoveries == 0 && g.finite && g.recoveries == 0 && g.peak < 4.0,
                   "Low survives a full-scale square wave with everything maxed (peak " + fmt (toDb (r.peak), 1)
                       + " dBFS) and random knobs and mode on every 64-sample block (peak " + fmt (toDb (g.peak), 1) + " dBFS)");
        }

        // Switching quality while playing ducks for a moment, never clicks or allocates.
        {
            const auto sig = makeSine (sr, 220.0, -20.0, 3.0);
            const auto r = throughEngine (Quality::high, sig, engineParams (3.0, 5.0, 3.0, false), sr, 128,
                                          [&] (int64_t at, EngineParams& ep)
                                          {
                                              const int step = (int) (at / (int64_t) (0.25 * sr));
                                              ep.quality = (Quality) (step % 4);
                                          });
            const double steady = largestStep (throughEngine (Quality::high, sig, engineParams (3.0, 5.0, 3.0, false)).y, sr, 0.3);
            check (r.finite && largestStep (r.y, sr, 0.3) < 1.5 * steady,
                   "switching Low / Medium / High / Ultra every 0.25 s while playing: largest step " + fmt (largestStep (r.y, sr, 0.3), 4)
                       + " vs " + fmt (steady, 4) + " steady");
        }

        // Knobs at the low rates: smoothed as at the desktop rates, with fewer recompiles.
        {
            const auto sig = makeGuitar (sr, -12.0, 3.0);
            juce::String steps;
            bool smooth = true;
            for (auto q : { Quality::low, Quality::medium })
            {
                const auto steady = throughEngine (q, sig, engineParams (2.0, 5.0, 3.0, false));
                const auto jump = throughEngine (q, sig, engineParams (2.0, 5.0, 3.0, false), sr, 128, [] (int64_t at, EngineParams& ep)
                {
                    if (at >= 96000) { ep.gain = 1.0; ep.level = 0.15; }   // Gain 2 -> 10 in one block, Level down to match
                });
                const auto flips = throughEngine (q, sig, engineParams (5.0, 5.0, 3.0, false), sr, 128, [] (int64_t at, EngineParams& ep)
                {
                    ep.custom = (at / 14400) % 2 == 1;   // every 300 ms
                });
                const double s0 = largestStep (steady.y, sr, 0.3), s1 = largestStep (jump.y, sr, 0.3), s2 = largestStep (flips.y, sr, 0.3);
                smooth &= jump.finite && flips.finite && s1 < 1.5 * std::max (s0, largestStep (throughEngine (q, sig, engineParams (10.0, 5.0, 1.5, false)).y, sr, 0.3))
                          && s2 < 1.5 * s0;
                steps << (steps.isEmpty() ? "" : "; ") << qualityName (q) << " " << fmt (s1, 4) << " and " << fmt (s2, 4) << " (steady " << fmt (s0, 4) << ")";
            }
            check (smooth, "at Low and Medium a sudden Gain jump and a mode flip every 300 ms glide without clicks: largest steps " + steps);
        }

        // What each costs here, playing and while all three knobs turn.
        {
            juce::String cpu, turning;
            double c[4] {}, t[4] {};
            const auto g10 = makeGuitar (sr, -12.0, 6.0);
            for (auto q : all)
            {
                c[(int) q] = throughEngine (q, g10, engineParams (6.0, 4.5, 2.5, true)).cpuPercent;
                t[(int) q] = throughEngine (q, g10, engineParams (6.0, 4.5, 2.5, true), sr, 128, [&] (int64_t at, EngineParams& ep)
                {
                    const double ph = (double) at / sr;
                    ep.gain = 0.5 + 0.5 * std::sin (ph * 2.1);
                    ep.tone = 0.5 + 0.5 * std::sin (ph * 3.3);
                    ep.level = 0.3 + 0.2 * std::sin (ph * 1.7);
                }).cpuPercent;
                cpu << (cpu.isEmpty() ? "" : ", ") << qualityName (q) << " " << fmt (c[(int) q], 1) << "%";
                turning << (turning.isEmpty() ? "" : ", ") << qualityName (q) << " " << fmt (t[(int) q], 1) << "%";
            }
            check (c[0] < c[1] && c[1] < c[2] && c[2] < c[3], "CPU on this machine, mono, Black and Blue: " + cpu);
            check (t[0] < 2.5 * c[0] && t[1] < 2.5 * c[1], "and with all three knobs turning: " + turning);
        }
    }

    //--------------------------------------------------------------------------
    if (section ("Auto quality: what the LV2 build picks on each computer"))
    {
        using lv2::pickQuality;
        using lv2::Machine;
        const std::string pi4cpu = "processor\t: 0\nBogoMIPS\t: 108.00\nFeatures\t: fp asimd evtstrm crc32 cpuid\n"
                                   "CPU implementer\t: 0x41\nCPU architecture: 8\nCPU variant\t: 0x0\nCPU part\t: 0xd08\n"
                                   "CPU revision\t: 3\n\nHardware\t: BCM2835\nRevision\t: c03114\nModel\t\t: Raspberry Pi 4 Model B Rev 1.4\n";
        const std::string a76 = "processor\t: 0\nCPU implementer\t: 0x41\nCPU part\t: 0xd0b\n\nprocessor\t: 1\nCPU implementer\t: 0x41\nCPU part\t: 0xd0b\n";
        const std::string rk3588 = "processor\t: 0\nCPU implementer\t: 0x41\nCPU part\t: 0xd05\n\nprocessor\t: 4\nCPU implementer\t: 0x41\nCPU part\t: 0xd0b\n";
        const std::string a53 = "processor\t: 0\nCPU implementer\t: 0x41\nCPU part\t: 0xd03\n";
        const std::string n2 = "processor\t: 0\nCPU implementer\t: 0x41\nCPU part\t: 0xd49\n";
        const std::string apple = "processor\t: 0\nCPU implementer\t: 0x61\nCPU part\t: 0x23\n";

        struct Case { Machine m; const char* model; std::string cpuinfo; Quality expected; const char* what; };
        const Case cases[] = {
            { Machine::x86, "", "", Quality::high, "a PC (x86-64)" },
            { Machine::other, "Raspberry Pi 4 Model B Rev 1.4", pi4cpu, Quality::low, "Raspberry Pi 4" },
            { Machine::other, "Raspberry Pi 400 Rev 1.0", pi4cpu, Quality::low, "Raspberry Pi 400" },
            { Machine::other, "Raspberry Pi Compute Module 4 Rev 1.0", pi4cpu, Quality::low, "Compute Module 4" },
            { Machine::other, "Raspberry Pi 3 Model B Plus Rev 1.3", a53, Quality::low, "Raspberry Pi 3 B+" },
            { Machine::other, "Raspberry Pi 5 Model B Rev 1.0", a76, Quality::medium, "Raspberry Pi 5" },
            { Machine::other, "Raspberry Pi 500 Rev 1.0", a76, Quality::medium, "Raspberry Pi 500" },
            { Machine::other, "Raspberry Pi Compute Module 5 Rev 1.0", a76, Quality::medium, "Compute Module 5" },
            { Machine::other, "", pi4cpu, Quality::low, "a Pi 4 without a readable device tree (cpuinfo names it)" },
            { Machine::other, "Radxa ROCK 5B", rk3588, Quality::medium, "a board with Cortex-A55 and A76 cores" },
            { Machine::other, "", a53, Quality::low, "a board with only Cortex-A53 cores" },
            { Machine::other, "", n2, Quality::high, "an Arm server (Neoverse N2)" },
            { Machine::other, "Apple Mac mini (M2, 2023)", apple, Quality::high, "an Apple M-series Mac on Linux" },
            { Machine::other, "", "", Quality::medium, "nothing to go on" },
        };
        juce::String wrong, list;
        for (const auto& c : cases)
        {
            const auto got = pickQuality (c.m, c.model, c.cpuinfo);
            if (got != c.expected)
                wrong << " " << c.what << " (" << qualityName (got) << ")";
        }
        check (wrong.isEmpty(), "Auto is Low on a Pi 4, 400, CM4 or 3, Medium on a Pi 5, 500 or CM5 and High on a PC; "
                                "other ARM boards go by their fastest cores" + (wrong.isEmpty() ? juce::String() : ", WRONG for" + wrong));
        check (lv2::autoQuality() == (lv2::thisMachine == Machine::x86 ? Quality::high : lv2::autoQuality()),
               juce::String ("on this computer Auto means ") + qualityName (lv2::autoQuality()));
    }

    //--------------------------------------------------------------------------
    if (section ("LV2 version (for PiPedal): the same controls and presets as the VST3"))
    {
        auto p = makeProcessor();
        juce::String mismatch;
        for (const auto& c : lv2::controls)
        {
            if (c.port == lv2::quality)
                continue;
            auto* rp = p->apvts.getParameter (c.symbol);
            const bool same = rp != nullptr && std::abs (rp->getNormalisableRange().start - c.minimum) < 1.0e-6f
                              && std::abs (rp->getNormalisableRange().end - c.maximum) < 1.0e-6f
                              && std::abs (rp->convertFrom0to1 (rp->getDefaultValue()) - c.defaultValue) < 1.0e-5f;
            if (! same)
                mismatch << " " << c.symbol;
        }
        // Every parameter but the footswitch, which LV2 hosts provide themselves, with Quality for HQ.
        check (mismatch.isEmpty() && lv2::numControls == p->getParameters().size() - 1 && p->apvts.getParameter ("quality") == nullptr,
               "the LV2 ports are the VST3 parameters, with the same IDs, ranges and defaults, and Quality in place of HQ"
                   + (mismatch.isEmpty() ? juce::String() : " (differs:" + mismatch + ")"));
        const auto& qc = lv2::controls[lv2::numControls - 1];
        check (qc.port == lv2::quality && (int) qc.maximum == numQualities && std::abs (qc.defaultValue) < 1.0e-6f
                   && (int) (sizeof (lv2::qualityLabels) / sizeof (lv2::qualityLabels[0])) == numQualities + 1,
               "Quality offers Auto and the engine's " + juce::String (numQualities) + " levels, and starts on Auto");

       #ifdef BRUISE_SOURCE_DIR
        namespace mt = miniturtle;
        const auto dir = juce::File (BRUISE_SOURCE_DIR).getChildFile ("lv2");
        mt::Graph g;
        bool parsed = true;
        try
        {
            g.parse (dir.getChildFile ("bruise.ttl.in").loadFileAsString()
                         .replace ("@PROJECT_VERSION_MINOR@", "1").replace ("@PROJECT_VERSION_PATCH@", "0").toStdString());
            g.parse (dir.getChildFile ("presets.ttl").loadFileAsString().toStdString());
        }
        catch (const std::exception& e)
        {
            parsed = false;
            check (false, juce::String ("lv2/bruise.ttl.in and lv2/presets.ttl parse: ") + e.what());
        }

        if (parsed)
        {
            const auto plugin = mt::iri (lv2::pluginUri);
            juce::String ttlDiff;
            int found = 0;
            auto labelsOf = [&] (const mt::Node& port)
            {
                std::map<int, std::string> labels;
                for (const auto& sp : g.objects (port, mt::ns::lv2 + "scalePoint"))
                    labels[std::stoi (g.value (sp, mt::ns::rdf + "value", "-1"))] = g.value (sp, mt::ns::rdfs + "label");
                return labels;
            };
            for (const auto& port : g.objects (plugin, mt::ns::lv2 + "port"))
            {
                const auto symbol = g.value (port, mt::ns::lv2 + "symbol");
                for (const auto& c : lv2::controls)
                    if (symbol == c.symbol)
                    {
                        ++found;
                        auto num = [&] (const char* what) { return std::stod (g.value (port, mt::ns::lv2 + what, "nan")); };
                        bool integer = false, enumeration = false;
                        for (const auto& pp : g.objects (port, mt::ns::lv2 + "portProperty"))
                        {
                            integer |= pp.value == mt::ns::lv2 + "integer";
                            enumeration |= pp.value == mt::ns::lv2 + "enumeration";
                        }
                        if (std::stoi (g.value (port, mt::ns::lv2 + "index", "-1")) != (int) c.port || std::abs (num ("minimum") - c.minimum) > 1.0e-6
                            || std::abs (num ("maximum") - c.maximum) > 1.0e-6 || std::abs (num ("default") - c.defaultValue) > 1.0e-6
                            || integer != c.integer)
                            ttlDiff << " " << symbol;

                        // The choices: the mode's names as the VST3 shows them, and the quality levels.
                        if (c.port == lv2::mode)
                        {
                            const auto labels = labelsOf (port);
                            auto* mp = p->apvts.getParameter (pid::mode);
                            if (! enumeration || labels.size() != 2 || juce::String (labels.at (0)) != mp->getText (0.0f, 32)
                                || juce::String (labels.at (1)) != mp->getText (1.0f, 32))
                                ttlDiff << " mode(choices)";
                        }
                        if (c.port == lv2::quality)
                        {
                            const auto labels = labelsOf (port);
                            bool same = enumeration && labels.size() == (size_t) numQualities + 1;
                            for (int i = 0; same && i <= numQualities; ++i)
                                same = labels.count (i) > 0 && labels.at (i) == lv2::qualityLabels[i];
                            if (! same)
                                ttlDiff << " quality(choices)";
                        }
                    }
            }
            check (ttlDiff.isEmpty() && found == lv2::numControls, "lv2/bruise.ttl.in describes those ports, with Standard / Custom and "
                                                                    "Auto / Low / Medium / High / Ultra as named choices"
                                                                    + (ttlDiff.isEmpty() ? juce::String() : " (differs:" + ttlDiff + ")"));

            // presets.ttl is generated from Presets.cpp (lv2/make_presets.py): it must not go stale.
            juce::String presetDiff;
            int matched = 0;
            const auto ttlPresets = g.subjects (mt::ns::rdf + "type", mt::iri (mt::ns::pset + "Preset"));
            for (const auto& preset : factoryPresets())
                for (const auto& node : ttlPresets)
                {
                    if (g.value (node, mt::ns::rdfs + "label") != preset.name)
                        continue;
                    ++matched;
                    std::map<std::string, double> values;
                    for (const auto& port : g.objects (node, mt::ns::lv2 + "port"))
                        values[g.value (port, mt::ns::lv2 + "symbol")] = std::stod (g.value (port, mt::ns::pset + "value", "nan"));
                    if (values.count ("quality") > 0)
                        presetDiff << " " << preset.name << "/quality";
                    for (const auto& c : lv2::controls)
                    {
                        if (c.port == lv2::quality)
                            continue;
                        float expected = c.defaultValue;
                        for (const auto& [id, v] : preset.values)
                            if (std::string (id) == c.symbol)
                                expected = v;
                        if (values.count (c.symbol) == 0 || std::abs (values[c.symbol] - expected) > 1.0e-4)
                            presetDiff << " " << preset.name << "/" << c.symbol;
                    }
                }
            check (presetDiff.isEmpty() && matched == (int) factoryPresets().size() && ttlPresets.size() == factoryPresets().size(),
                   "lv2/presets.ttl has all " + juce::String ((int) ttlPresets.size()) + " factory presets with the VST3's values, leaving Quality alone"
                       + (presetDiff.isEmpty() ? juce::String() : " (differs:" + presetDiff + "; rerun lv2/make_presets.py)"));
        }
       #endif
    }

    //--------------------------------------------------------------------------
    if (section ("Editor"))
    {
        auto p = makeProcessor();
        const juce::String snapshotPreset = argc > 2 ? juce::String (argv[2]) : juce::String ("Black and Blue");
        for (int i = 0; i < p->getNumPrograms(); ++i)
            if (p->getProgramName (i) == snapshotPreset)
                p->setCurrentProgram (i);

        std::unique_ptr<juce::AudioProcessorEditor> editor (p->createEditorAndMakeActive());
        check (editor != nullptr, "editor opens");

        if (editor != nullptr)
        {
            const int w0 = juce::roundToInt (BruiseEditor::designWidth * BruiseEditor::defaultScale);
            check (std::abs (editor->getWidth() - w0) <= 1, "editor opens at its default size (" + juce::String (editor->getWidth()) + "x"
                                                               + juce::String (editor->getHeight()) + ")");

            const auto loud = makeGuitar (sr, -6.0, 3.0);
            juce::AudioBuffer<float> buffer (2, 1600);
            juce::MidiBuffer midi;
            for (int frame = 0; frame < 30; ++frame)
            {
                for (int i = 0; i < 1600; ++i)
                    for (int c = 0; c < 2; ++c)
                        buffer.setSample (c, i, loud[(size_t) (frame * 1600 + i) % loud.size()]);
                p->processBlock (buffer, midi);
               #if JUCE_MODAL_LOOPS_PERMITTED
                juce::MessageManager::getInstance()->runDispatchLoopUntil (33);
               #endif
            }

            editor->setSize (BruiseEditor::designWidth * 3 / 2, BruiseEditor::designHeight * 3 / 2);
            check (std::abs (editor->getWidth() * BruiseEditor::designHeight - editor->getHeight() * BruiseEditor::designWidth) < 2000,
                   "editor resizes with a fixed aspect ratio (" + juce::String (editor->getWidth()) + "x" + juce::String (editor->getHeight()) + ")");
            editor->setSize (BruiseEditor::designWidth, BruiseEditor::designHeight);

            // The first paint renders the board, cables, enclosure and printing for this pixel
            // density; later ones reuse them.
            const float snapshotScale = argc > 3 ? juce::jlimit (0.5f, 4.0f, (float) juce::String (argv[3]).getDoubleValue()) : 1.5f;
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            const auto image = editor->createComponentSnapshot (editor->getLocalBounds(), true, snapshotScale);
            const auto t1 = juce::Time::getMillisecondCounterHiRes();
            const auto again = editor->createComponentSnapshot (editor->getLocalBounds(), true, snapshotScale);
            const auto t2 = juce::Time::getMillisecondCounterHiRes();
            check (image.isValid() && again.isValid(), "editor paints to an image at " + fmt (snapshotScale, 1) + "x (first paint "
                       + juce::String (juce::roundToInt (t1 - t0)) + " ms, then " + juce::String (juce::roundToInt (t2 - t1)) + " ms)");

            if (argc > 1)
            {
                juce::File out = juce::File::getCurrentWorkingDirectory().getChildFile (argv[1]);
                out.deleteFile();
                juce::FileOutputStream stream (out);
                juce::PNGImageFormat png;
                check (stream.openedOk() && png.writeImageToStream (image, stream), "snapshot written to " + out.getFullPathName());
            }

            p->editorBeingDeleted (editor.get());
            editor.reset();
        }
    }

    std::cout << "\n" << passes << " passed, " << failures << " failed" << std::endl;
    return failures;
}
