#pragma once

// The circuit of the pedal, transistor by transistor, solved with the nodal DK method.
//
//   input jack -> input buffer: JFET source follower with a transistor current sink
//              -> gain stage 1: discrete op-amp (JFET long-tailed pair, PNP voltage amp)
//                 with gang A of the gain pot in its feedback
//              -> interstage network into two pairs of silicon diodes to ground
//              -> gain stage 2: the same discrete op-amp, gang B of the gain pot
//              -> tone filter, tone pot, level pot
//              -> output stage: discrete op-amp with a PNP output and a current-sink pull-down,
//                 a gyrator (simulated inductor) to ground in its feedback for the bass bump
//              -> electronic-bypass switch, emitter follower, output network, 1 Mohm load
//
// The Custom mode closes analog switches that add a resistor across the interstage network,
// widen the coupling into stage 2, add capacitance to the tone filter, and swap the gyrator
// for one tuned a little higher. The switches are modelled with their on resistance; switched-
// out parts stay in the circuit behind the switch's off resistance and keep their charge, like
// the real ones. The real switches flip in nanoseconds and can pop; here the engine moves them
// over a few milliseconds instead (their resistance slides between off and on, and the gyrator
// between its two tunings), so a flip never clicks. At either end the values are exact.
//
// Every JFET, transistor and diode on the signal path is a nonlinear device solved every
// sample. The circuit is split where a signal drives a JFET gate so each block can be solved on
// its own: buffer -> A (stage 1 and clipper) -> B (stage 2, tone, level) -> C (output stage).
// A gate only draws current when it is overdriven; that junction is solved with the block that
// drives the gate (see processSamples() in Kernel.h). Absolute voltages throughout: the 8 V
// supply and 4 V bias rails are part of the netlists, and the operating point is solved at
// start-up.
//
// This class builds and compiles the netlists (Dk.h) and keeps the operating point; the
// per-sample work is done by the kernel (Kernel.h), in its AVX2 build when the processor has it.

#include "Dk.h"
#include "DspUtil.h"
#include "Kernel.h"

#include <array>
#include <memory>

#if BRU_HAS_AVX2_KERNEL && defined (_MSC_VER)
 #include <intrin.h>
 #include <immintrin.h>
#endif

namespace bru
{
/** Part values, from the reverse-engineered schematics of the original circuit. */
namespace parts
{
    constexpr double supply = 8.0, bias = 4.0;   // regulated supply, the two bias rails
    // Input buffer (C8 + C40 in parallel)
    constexpr double R7 = 10.0e3, C8 = 2.0e-6, R8 = 1.0e6, C5 = 150.0e-12, R60 = 33.0e3, R63 = 470.0;
    constexpr double C9 = 10.0e-6, R10 = 100.0e3, R11 = 100.0e3, C10 = 100.0e-9, R12 = 220.0e3;
    // Gain stage 1
    constexpr double R13 = 2.2e3, R14 = 4.7e3, R15 = 1.5e3, R16 = 22.0e3, R17 = 2.2e3;
    constexpr double C2 = 150.0e-9, C11 = 47.0e-12, C12 = 47.0e-12;
    // Interstage network and clipper
    constexpr double C13 = 220.0e-12, R19 = 330.0e3, R18 = 100.0e3, C14 = 100.0e-9, C15 = 47.0e-9;
    constexpr double R20 = 1.0e6, R21 = 15.0e3, C7 = 1.0e-6, R42 = 10.0e3, R43 = 1.0e6, C29 = 1.0e-6;
    constexpr double C16 = 2.2e-9, C41 = 100.0e-9, R22 = 1.0e6;
    // Gain stage 2
    constexpr double R23 = 2.2e3, R24 = 4.7e3, R25 = 2.2e3, R26 = 33.0e3, R27 = 2.2e3;
    constexpr double C42 = 1.0e-6, C17 = 100.0e-12, C18 = 47.0e-12;
    // Tone filter and level
    constexpr double R28 = 5.6e3, C19 = 6.8e-9, C20 = 5.6e-9, C43 = 4.7e-9, C21 = 18.0e-9, C44 = 22.0e-9;
    constexpr double C22 = 18.0e-9, C23 = 47.0e-9, R29 = 470.0e3;
    // Output stage
    constexpr double R30 = 2.7e3, R31 = 5.6e3, R69 = 100.0, C25 = 220.0e-12, R68 = 1.0e3;
    constexpr double R66 = 15.0e3, R67 = 330.0, R33 = 6.8e3, C24 = 2.2e-9;
    // Gyrators. Standard: C27, R35, C45 (R58, R59). Custom: C26, R34, C46 (R37, R36).
    constexpr double gyrCx = 56.0e-9, gyrRb = 470.0e3, gyrRe = 10.0e3;
    constexpr double gyrRStandard = 1.2e3, gyrCyStandard = 56.0e-9;
    constexpr double gyrRCustom = 820.0, gyrCyCustom = 68.0e-9;
    // Output
    constexpr double C28 = 10.0e-6, R38 = 100.0e3, R65 = 100.0e3, C31 = 10.0e-6, R39 = 220.0e3;
    constexpr double R44 = 10.0e3, C32 = 10.0e-6, R45 = 100.0e3, R46 = 1.0e3;
    // Switches: analog switch (TC7W66) on and off, JFET bypass switches on
    constexpr double analogOn = 50.0, analogOff = 100.0e6, jfetOn = 100.0;
    // Pots and their residual end resistance
    constexpr double gainPot = 250.0e3, tonePot = 10.0e3, levelPot = 100.0e3;
    constexpr double potEnd250k = 100.0, potEnd100k = 10.0, potEnd10k = 10.0;
    // What the output drives: a typical amp or pedal input.
    constexpr double load = 1.0e6;
}

/** Audio-taper pot: an exponential track, 15 % of the resistance at mid-rotation. (A two-
    segment track kinks at the middle, where the level would jump 6 dB in a tenth of a turn.) */
inline double audioTaper (double x) noexcept
{
    constexpr double base = (1.0 / 0.15 - 1.0) * (1.0 / 0.15 - 1.0);
    x = clampv (x, 0.0, 1.0);
    return (std::pow (base, x) - 1.0) / (base - 1.0);
}

class Pedal
{
public:
    static constexpr int maxChannels = 2;

    /** Pot rotations, 0 = fully counter-clockwise, 1 = fully clockwise. 'custom' is the mode
        switch: 0 = Standard, 1 = Custom, and in between only while it moves. */
    struct Controls { double gain = 0.5, tone = 0.5, level = 0.5, custom = 0.0; };

    /** Which build of the per-sample kernel runs. */
    enum class Kernel { automatic, generic, avx2 };

    Pedal()
    {
        buildBuffer();
        buildA();
        buildB();
        buildC();
        setTolerance (1.0e-3);
        applyControls (controls, true, false);
        dcOk = solveOperatingPoint();
        setKernel (Kernel::automatic);
        prepare (fs);
    }

    void prepare (double sampleRate) noexcept
    {
        fs = sampleRate;
        applyControls (controls, true, true);
        reset();
    }

    /** Every channel back to the operating point. */
    void reset() noexcept
    {
        for (auto& st : state)
        {
            setRest (st.buf, dcBuf);
            setRest (st.a, dcA);
            setRest (st.b, dcB);
            setRest (st.c, dcC);
            st.source1[0] = st.source1[1] = restSource1;
            st.source3[0] = st.source3[1] = restSource3;
            st.probes = restProbes;
        }
    }

    /** Recompiles the blocks a control moved. Cheap enough to run at control rate. */
    void setControls (const Controls& cn, bool force = false) noexcept { applyControls (cn, force, true); }

    const Controls& getControls() const noexcept { return controls; }
    bool isValid() const noexcept { return dcOk && compiledOk; }

    /** One sample: volts at the input jack in, volts at the output jack out. */
    double process (int ch, double vin) noexcept
    {
        const int it = kernelFn (mats, state[(size_t) ch], &vin, 1);
        maxIterations = std::max (maxIterations, it);
        return vin;
    }

    /** n samples of one channel, in place. */
    void process (int ch, double* io, int n) noexcept
    {
        const int it = kernelFn (mats, state[(size_t) ch], io, n);
        maxIterations = std::max (maxIterations, it);
    }

    const Probes& probes (int ch = 0) const noexcept { return state[(size_t) ch].probes; }

    /** The largest current through the clipping diodes on a channel since the last call, amps. */
    double takeDiodePeak (int ch) noexcept
    {
        auto& p = state[(size_t) ch].probes;
        const double v = p.diodePeak;
        p.diodePeak = 0.0;
        return v;
    }

    /** The operating point (no signal), for tests. */
    const Probes& restingProbes() const noexcept { return restProbes; }

    /** Most Newton iterations any block needed for one sample since the last call. */
    int takeMaxIterations() noexcept { const int m = maxIterations; maxIterations = 0; return m; }

    /** Tolerance of every block's Newton iteration, in volts. */
    void setTolerance (double volts) noexcept
    {
        mats.buf.tol = mats.a.tol = mats.b.tol = mats.c.tol = volts;
        mats.buf.maxIterations = mats.a.maxIterations = mats.b.maxIterations = mats.c.maxIterations = 30;
    }

    /** Picks the kernel build; automatic takes AVX2 when it was compiled in and the processor
        has it. Returns false (and keeps the generic one) if the choice is not available. */
    bool setKernel (Kernel k) noexcept
    {
        const bool avx2 = k == Kernel::avx2 || (k == Kernel::automatic && avx2Available());
        if (avx2 && ! avx2Available())
        {
            kernelFn = &processGeneric;
            usingAvx2 = false;
            return false;
        }
       #if BRU_HAS_AVX2_KERNEL
        kernelFn = avx2 ? &processSamplesAvx2 : &processGeneric;
       #else
        kernelFn = &processGeneric;
       #endif
        usingAvx2 = avx2;
        return true;
    }

    bool isUsingAvx2() const noexcept { return usingAvx2; }

    /** True when the AVX2 kernel was compiled in and this processor and system support it. */
    static bool avx2Available() noexcept
    {
       #if BRU_HAS_AVX2_KERNEL
        #if defined (_MSC_VER)
        int r[4] {};
        __cpuid (r, 0);
        if (r[0] < 7)
            return false;
        __cpuid (r, 1);
        const bool fma = (r[2] & (1 << 12)) != 0, osxsave = (r[2] & (1 << 27)) != 0, avx = (r[2] & (1 << 28)) != 0;
        if (! (fma && osxsave && avx) || (_xgetbv (0) & 6) != 6)
            return false;
        __cpuidex (r, 7, 0);
        return (r[1] & (1 << 5)) != 0;
        #else
        __builtin_cpu_init();
        return __builtin_cpu_supports ("avx2") && __builtin_cpu_supports ("fma");
        #endif
       #else
        return false;
       #endif
    }

    /** The compiled matrices and the states, for tests. */
    const PedalMatrices& matrices() const noexcept { return mats; }
    ChannelState& channelState (int ch) noexcept { return state[(size_t) ch]; }

private:
    static int processGeneric (const PedalMatrices& m, ChannelState& st, double* io, int n) noexcept
    {
        return processSamples (m, st, io, n);
    }

    /** Junction data for the Newton limits: n Vt, and the voltage at a current typical for the
        part here (see dev::junctionLimit). */
    template <typename Mats>
    static void setJunction (Mats& m, int sense, double nvt, double is, double typicalAmps) noexcept
    {
        m.jNvt[sense] = nvt;
        m.jOn[sense] = dev::junctionVoltage (nvt, is, typicalAmps);
    }

    static constexpr double bjtTypicalAmps = 100.0e-6, clipperTypicalAmps = 3.0e-6, gateTypicalAmps = 10.0e-6;
    static constexpr double biasTypicalAmps = 300.0e-6;

    // ------------------------------------------------------------------ netlists
    void pnp (dk::Circuit& ck, int cN, int bN, int eN)
    {
        ck.sense (eN, bN);   // veb
        ck.sense (cN, bN);   // vcb
        ck.current ({ { eN, cN, 1.0 }, { eN, bN, 1.0 / dev::bjtModel.bf } });
        ck.current ({ { cN, eN, 1.0 }, { cN, bN, 1.0 / dev::bjtModel.br } });
    }

    void npn (dk::Circuit& ck, int cN, int bN, int eN, bool withReverse)
    {
        ck.sense (bN, eN);   // vbe
        ck.sense (bN, cN);   // vbc
        ck.current ({ { cN, eN, 1.0 }, { bN, eN, 1.0 / dev::bjtModel.bf } });
        if (withReverse)
            ck.current ({ { eN, cN, 1.0 }, { bN, cN, 1.0 / dev::bjtModel.br } });
    }

    void njf (dk::Circuit& ck, int dN, int gN, int sN)
    {
        ck.sense (gN, sN);   // vgs
        ck.sense (dN, sN);   // vds
        ck.current ({ { dN, sN, 1.0 } });
    }

    void buildBuffer()
    {
        using namespace parts;
        auto& k = ckBuf;
        const int g = dk::gnd;
        const int v8 = k.addNode(), vbi = k.addNode(), vb = k.addNode(), in = k.addNode(), n1 = k.addNode();
        const int g5 = k.addNode(), s5 = k.addNode(), b23 = k.addNode(), e23 = k.addNode();
        const int n4 = k.addNode(), n5 = k.addNode(), g7 = k.addNode(), t1 = k.addNode();
        k.supply (v8, supply);
        k.supply (vbi, bias);
        k.supply (vb, bias);
        k.input (in);
        k.input (t1);                             // stage 1's JFET source, from block A
        k.resistor (in, n1, R7);
        k.capacitor (n1, g5, C8);
        k.resistor (g5, vbi, R8);
        k.capacitor (g5, g, C5);
        k.resistor (v8, b23, R60);
        k.resistor (e23, g, R63);
        k.capacitor (s5, n4, C9);
        k.resistor (n4, vb, R10);
        k.resistor (n4, n5, jfetOn);              // Q6, the effect-on switch
        k.resistor (n5, vb, R11);
        k.capacitor (n5, g7, C10);
        k.resistor (g7, vb, R12);
        njf (k, v8, g5, s5);                      // Q5 follower: senses 0, 1; current 0
        k.current ({ { g5, s5, 1.0 } });          // ... its gate junction: current 1
        npn (k, s5, b23, e23, true);              // Q23 sink: senses 2, 3; currents 2, 3
        k.sense (g7, t1);                         // Q7's gate junction: sense 4, current 4
        k.current ({ { g7, t1, 1.0 } });
        k.sense (b23, g);                         // D13, the sink's bias diodes: sense 5, current 5
        k.current ({ { b23, g, 1.0 } });
        k.probe (g7);
        k.finalise();
        setJunction (mats.buf, 0, dev::vt, dev::gateModel.is, gateTypicalAmps);
        setJunction (mats.buf, 2, dev::vt, dev::bjtModel.is, bjtTypicalAmps);
        setJunction (mats.buf, 3, dev::vt, dev::bjtModel.is, bjtTypicalAmps);
        setJunction (mats.buf, 4, dev::vt, dev::gateModel.is, gateTypicalAmps);
        setJunction (mats.buf, 5, 2.0 * dev::diodeModel.n * dev::vt, dev::diodeModel.is, biasTypicalAmps);
    }

    void buildA()
    {
        using namespace parts;
        auto& k = ckA;
        const int g = dk::gnd;
        const int v8 = k.addNode(), vb = k.addNode(), g7 = k.addNode(), d7 = k.addNode(), t1 = k.addNode();
        const int o1 = k.addNode(), fb1 = k.addNode(), r16 = k.addNode(), f1 = k.addNode(), x1 = k.addNode();
        const int tn = k.addNode(), yn = k.addNode(), zn = k.addNode(), s2b = k.addNode(), s2bp = k.addNode();
        const int w = k.addNode(), s2a = k.addNode(), s3b = k.addNode(), g10 = k.addNode();
        k.supply (v8, supply);
        k.supply (vb, bias);
        k.input (g7);
        // Stage 1
        k.resistor (t1, g, R14);
        k.resistor (v8, d7, R13);
        k.capacitor (d7, o1, C12);
        k.resistor (o1, g, R17);
        k.capacitor (o1, fb1, C11);
        aGain = k.resistor (o1, r16, 0.15 * gainPot);
        k.resistor (r16, fb1, R16);
        k.resistor (fb1, f1, R15);
        k.capacitor (f1, g, C2);
        // Interstage network, the Custom-mode resistor, coupling into stage 2
        k.capacitor (o1, x1, C13);
        k.resistor (x1, tn, R19);
        k.resistor (o1, yn, R18);
        k.capacitor (yn, tn, C14);
        k.capacitor (yn, zn, C15);
        k.resistor (tn, zn, R20);
        k.resistor (zn, g, R21);
        k.capacitor (tn, s2b, C7);
        aSw2b = k.resistor (s2b, s2bp, analogOff);
        k.resistor (s2bp, w, R42);
        k.resistor (w, vb, R43);
        aSw2a = k.resistor (w, s2a, analogOff);
        k.capacitor (s2a, zn, C29);
        k.capacitor (tn, g10, C16);
        k.capacitor (tn, s3b, C41);
        aSw3b = k.resistor (s3b, g10, analogOff);
        k.resistor (g10, vb, R22);
        njf (k, d7, g7, t1);                      // Q7: senses 0, 1; current 0
        njf (k, v8, fb1, t1);                     // Q8: senses 2, 3; current 1
        pnp (k, o1, d7, v8);                      // Q9: senses 4, 5; currents 2, 3
        k.sense (tn, g);                          // D4-D7: sense 6; current 4
        k.current ({ { tn, g, 1.0 } });
        k.probe (g10);
        k.probe (o1);
        k.probe (tn);
        k.finalise();
        setJunction (mats.a, 4, dev::vt, dev::bjtModel.is, bjtTypicalAmps);
        setJunction (mats.a, 5, dev::vt, dev::bjtModel.is, bjtTypicalAmps);
        setJunction (mats.a, 6, 2.0 * dev::diodeModel.n * dev::vt, dev::diodeModel.is, clipperTypicalAmps);
    }

    void buildB()
    {
        using namespace parts;
        auto& k = ckB;
        const int g = dk::gnd;
        const int v8 = k.addNode(), vb = k.addNode(), g10 = k.addNode(), d10 = k.addNode(), t2 = k.addNode();
        const int o2 = k.addNode(), fb2 = k.addNode(), r26 = k.addNode(), f2 = k.addNode(), pn = k.addNode();
        const int s4a = k.addNode(), qn = k.addNode(), s4b = k.addNode(), tw = k.addNode(), q1 = k.addNode();
        const int lw = k.addNode(), g13 = k.addNode(), t3 = k.addNode();
        k.supply (v8, supply);
        k.supply (vb, bias);
        k.input (g10);
        k.input (t3);                             // the output stage's JFET source, from block C
        // Stage 2
        k.resistor (t2, g, R24);
        k.resistor (v8, d10, R23);
        k.capacitor (d10, o2, C18);
        k.resistor (o2, g, R27);
        k.capacitor (o2, fb2, C17);
        bGain = k.resistor (o2, r26, 0.15 * gainPot);
        k.resistor (r26, fb2, R26);
        k.resistor (fb2, f2, R25);
        k.capacitor (f2, g, C42);
        // Tone filter, tone pot (wiper tw), level pot (wiper lw)
        k.resistor (o2, pn, R28);
        k.capacitor (o2, pn, C19);
        k.capacitor (pn, g, C20);
        bSw4a = k.resistor (pn, s4a, analogOff);
        k.capacitor (s4a, g, C43);
        k.capacitor (pn, qn, C21);
        bSw4b = k.resistor (pn, s4b, analogOff);
        k.capacitor (s4b, qn, C44);
        bToneA = k.resistor (qn, tw, 0.5 * tonePot);
        bToneB = k.resistor (tw, q1, 0.5 * tonePot);
        k.capacitor (q1, g, C22);
        bLevelA = k.resistor (tw, lw, 0.85 * levelPot);
        bLevelB = k.resistor (lw, g, 0.15 * levelPot);
        k.capacitor (lw, g13, C23);
        k.resistor (g13, vb, R29);
        njf (k, d10, g10, t2);                    // Q10: senses 0, 1; current 0
        njf (k, v8, fb2, t2);                     // Q11: senses 2, 3; current 1
        pnp (k, o2, d10, v8);                     // Q12: senses 4, 5; currents 2, 3
        k.sense (g13, t3);                        // Q13's gate junction: sense 6, current 4
        k.current ({ { g13, t3, 1.0 } });
        k.probe (g13);
        k.probe (o2);
        k.finalise();
        setJunction (mats.b, 4, dev::vt, dev::bjtModel.is, bjtTypicalAmps);
        setJunction (mats.b, 5, dev::vt, dev::bjtModel.is, bjtTypicalAmps);
        setJunction (mats.b, 6, dev::vt, dev::gateModel.is, gateTypicalAmps);
    }

    void buildC()
    {
        using namespace parts;
        auto& k = ckC;
        const int g = dk::gnd;
        const int v8 = k.addNode(), vb = k.addNode(), g13 = k.addNode(), d13 = k.addNode(), t3 = k.addNode();
        const int e15 = k.addNode(), o3 = k.addNode(), c25 = k.addNode(), b25 = k.addNode();
        const int e25 = k.addNode(), fb3 = k.addNode(), sg = k.addNode(), s1 = k.addNode(), b24 = k.addNode();
        const int e24 = k.addNode(), n38 = k.addNode(), n65 = k.addNode(), b20 = k.addNode(), e20 = k.addNode();
        const int n45 = k.addNode(), out = k.addNode();
        k.supply (v8, supply);
        k.supply (vb, bias);
        k.input (g13);
        // Output stage
        k.resistor (t3, g, R31);
        k.resistor (v8, d13, R30);
        k.resistor (v8, e15, R69);
        k.capacitor (d13, c25, C25);
        k.resistor (c25, o3, R68);
        k.resistor (v8, b25, R66);
        k.resistor (e25, g, R67);
        k.resistor (o3, fb3, R33);
        k.capacitor (o3, fb3, C24);
        // The gyrator in use (both modes share the topology; the mode sets its values)
        k.resistor (fb3, sg, analogOn);
        k.capacitor (sg, s1, gyrCx);
        cGyrR = k.resistor (s1, e24, gyrRStandard);
        cGyrCy = k.capacitor (s1, b24, gyrCyStandard);
        k.resistor (b24, vb, gyrRb);
        k.resistor (e24, g, gyrRe);
        // Bypass switch, output follower, output network, load
        k.capacitor (o3, n38, C28);
        k.resistor (n38, vb, R38);
        k.resistor (n38, n65, jfetOn);            // Q17
        k.resistor (n65, vb, R65);
        k.capacitor (n65, b20, C31);
        k.resistor (b20, vb, R39);
        k.resistor (e20, g, R44);
        k.capacitor (e20, n45, C32);
        k.resistor (n45, g, R45);
        k.resistor (n45, out, R46);
        k.resistor (out, g, load);
        njf (k, d13, g13, t3);                    // Q13: senses 0, 1; current 0
        njf (k, v8, fb3, t3);                     // Q14: senses 2, 3; current 1
        pnp (k, o3, d13, e15);                    // Q15: senses 4, 5; currents 2, 3
        npn (k, o3, b25, e25, true);              // Q25: senses 6, 7; currents 4, 5
        npn (k, v8, b24, e24, true);              // Q24: senses 8, 9; currents 6, 7
        npn (k, v8, b20, e20, false);             // Q20: senses 10, 11; current 8
        k.sense (b25, g);                         // D8, the sink's bias diodes: sense 12, current 9
        k.current ({ { b25, g, 1.0 } });
        k.probe (out);
        k.probe (o3);
        k.finalise();
        for (int sIdx : { 4, 5, 6, 7, 8, 9, 10, 11 })
            setJunction (mats.c, sIdx, dev::vt, dev::bjtModel.is, bjtTypicalAmps);
        setJunction (mats.c, 12, 2.0 * dev::diodeModel.n * dev::vt, dev::diodeModel.is, biasTypicalAmps);
    }

    // ------------------------------------------------------------------ compiled matrices
    template <typename Mats>
    static void loadK (Mats& m, const dk::Circuit& c) noexcept
    {
        constexpr int S = Mats::numSenses, Q = Mats::numCurrents;
        for (int r = 0; r < S; ++r)
            for (int j = 0; j < Q; ++j)
                m.Kt[j][r] = m.K[r][j] = c.K[(size_t) (r * Q + j)];
    }

    /** Copies a compiled block into the kernel's layout (see BlockMatrices), with each
        capacitor's C fs folded into its column. */
    template <typename Mats>
    static void loadMatrices (Mats& m, const dk::Circuit& c, double sampleRate) noexcept
    {
        constexpr int M = Mats::numStates, P = Mats::numInputs, S = Mats::numSenses;
        constexpr int Q = Mats::numCurrents, O = Mats::numProbes;
        for (int j = 0; j < M + P; ++j)
        {
            const bool isState = j < M;
            const int k = isState ? j : j - M;
            const double w = isState ? c.capacitance (k) * sampleRate : 1.0;
            for (int r = 0; r < S; ++r)
                m.Pre[j][r] = w * (isState ? c.Dx[(size_t) (r * M + k)] : c.Du[(size_t) (r * P + k)]);
            for (int r = 0; r < O; ++r)
                m.Pre[j][S + r] = w * (isState ? c.Ex[(size_t) (r * M + k)] : c.Eu[(size_t) (r * P + k)]);
            for (int i = 0; i < M; ++i)
                m.Pre[j][S + O + i] = w * (isState ? c.A[(size_t) (i * M + k)] : c.B[(size_t) (i * P + k)]);
        }
        for (int r = 0; r < S; ++r) m.pre0[r] = c.s0[(size_t) r];
        for (int r = 0; r < O; ++r) m.pre0[S + r] = c.y0[(size_t) r];
        for (int i = 0; i < M; ++i) m.pre0[S + O + i] = c.x0[(size_t) i];
        for (int q = 0; q < Q; ++q)
        {
            for (int r = 0; r < O; ++r) m.Post[q][r] = c.F[(size_t) (r * Q + q)];
            for (int i = 0; i < M; ++i) m.Post[q][O + i] = c.C[(size_t) (i * Q + q)];
        }
        loadK (m, c);
    }

    template <typename Mats>
    static bool compileBlock (dk::Circuit& c, Mats& m, double sampleRate) noexcept
    {
        if (! c.compile (sampleRate))
            return false;
        loadMatrices (m, c, sampleRate);
        return true;
    }

    // ------------------------------------------------------------------ operating point
    template <int M, int S, int Q, int O>
    struct Rest
    {
        std::array<double, (size_t) M> vc {};
        std::array<double, (size_t) S> s {};
        std::array<double, (size_t) Q> z {};
        std::array<double, (size_t) O> y {};
    };

    using RestBuf = Rest<4, 6, 6, 1>;
    using RestA = Rest<10, 7, 5, 3>;
    using RestB = Rest<10, 7, 5, 2>;
    using RestC = Rest<7, 13, 10, 2>;

    /** The operating point of a block for the DC inputs u, by source stepping: every
        capacitor open, the supplies ramped up from zero in steps of 1/40, each halved (down to
        a thousandth of that) where Newton does not converge. */
    template <typename Eval, typename Mats, typename R>
    static bool solveDc (dk::Circuit& c, const Mats& runtime, const double* u, R& rest)
    {
        constexpr int M = Mats::numStates, P = Mats::numInputs, S = Mats::numSenses;
        constexpr int Q = Mats::numCurrents, O = Mats::numProbes;
        using Kern = BlockKernel<M, P, S, Q, O>;
        if (! c.compileDc())
            return false;
        auto dc = std::make_unique<Mats> (runtime);   // junction data
        loadK (*dc, c);
        double pFull[ext (S)], p[ext (S)], s[ext (S)] = {}, z[ext (Q)] = {};
        for (int r = 0; r < S; ++r)
        {
            pFull[r] = c.s0[(size_t) r];
            for (int j = 0; j < P; ++j)
                pFull[r] += c.Du[(size_t) (r * P + j)] * u[j];
        }
        constexpr double firstStep = 1.0 / 40.0, smallestStep = firstStep / 1024.0;
        double lambda = 0.0, h = firstStep;
        bool ok = true;
        while (lambda < 1.0 && ok)
        {
            const double target = std::min (1.0, lambda + h);
            for (int r = 0; r < S; ++r)
                p[r] = target * pFull[r];
            double sTry[ext (S)], zTry[ext (Q)], lastStep = 0.0;
            std::copy (s, s + S, sTry);
            const int it = Kern::template newton<Eval> (*dc, p, sTry, zTry, 400, 1.0e-10, lastStep);
            // Rounding can keep the last steps from getting under 0.1 nV; a micro-volt is plenty.
            if (it > 0 && (it < 400 || lastStep < 1.0e-6))
            {
                std::copy (sTry, sTry + S, s);
                std::copy (zTry, zTry + Q, z);
                lambda = target;
                h = std::min (firstStep, h * 2.0);
            }
            else
            {
                h *= 0.5;
                ok = h >= smallestStep;
            }
        }
        if (! ok)
            return false;
        for (int k = 0; k < M; ++k)
        {
            double v = c.w0[(size_t) k];
            for (int j = 0; j < P; ++j) v += c.Wu[(size_t) (k * P + j)] * u[j];
            for (int j = 0; j < Q; ++j) v += c.Wz[(size_t) (k * Q + j)] * z[j];
            rest.vc[(size_t) k] = v;
        }
        for (int r = 0; r < O; ++r)
        {
            double v = c.y0[(size_t) r];
            for (int j = 0; j < P; ++j) v += c.Eu[(size_t) (r * P + j)] * u[j];
            for (int j = 0; j < Q; ++j) v += c.F[(size_t) (r * Q + j)] * z[j];
            rest.y[(size_t) r] = v;
        }
        for (int r = 0; r < S; ++r) rest.s[(size_t) r] = s[r];
        for (int j = 0; j < Q; ++j) rest.z[(size_t) j] = z[j];
        return true;
    }

    bool solveOperatingPoint()
    {
        bool ok = true;
        // The gate junctions modelled upstream need the JFET sources from downstream: start
        // them half a volt above the gates (off, as they are at rest) and go round twice.
        double g7 = parts::bias, g13 = parts::bias;
        restSource1 = g7 + 0.5;
        restSource3 = g13 + 0.5;
        for (int round = 0; round < 2 && ok; ++round)
        {
            const double uBuf[2] = { 0.0, restSource1 };
            ok = solveDc<EvalBuffer> (ckBuf, mats.buf, uBuf, dcBuf);
            g7 = dcBuf.y[0];
            ok = ok && solveDc<EvalA> (ckA, mats.a, &g7, dcA);
            const double uB[2] = { dcA.y[0], restSource3 };
            ok = ok && solveDc<EvalB> (ckB, mats.b, uB, dcB);
            g13 = dcB.y[0];
            ok = ok && solveDc<EvalC> (ckC, mats.c, &g13, dcC);
            restSource1 = g7 - dcA.s[0];
            restSource3 = g13 - dcC.s[0];
        }
        restProbes.gate1 = g7;
        restProbes.stage1 = dcA.y[1];
        restProbes.diode = dcA.y[2];
        restProbes.diodeCurrent = dcA.z[4];
        restProbes.stage2 = dcB.y[1];
        restProbes.gate3 = g13;
        restProbes.stage3 = dcC.y[1];
        restProbes.out = dcC.y[0];
        return ok;
    }

    template <typename St, typename R>
    static void setRest (St& st, const R& r) noexcept
    {
        constexpr int M = (int) (sizeof (st.vc[0]) / sizeof (double)), S = (int) (sizeof (st.s) / sizeof (double));
        constexpr int Q = (int) (sizeof (st.z) / sizeof (double));
        for (int k = 0; k < M; ++k)
            st.vc[0][k] = st.vc[1][k] = st.vc[2][k] = r.vc[(size_t) k];
        for (int k = 0; k < S; ++k)
            st.s[k] = st.sPrev[k] = st.sPrev2[k] = r.s[(size_t) k];
        for (int k = 0; k < Q; ++k)
            st.z[k] = r.z[(size_t) k];
    }

    // ------------------------------------------------------------------ controls
    void applyControls (const Controls& cn, bool force, bool doCompile) noexcept
    {
        using namespace parts;
        const double gn = clampv (cn.gain, 0.0, 1.0), tn = clampv (cn.tone, 0.0, 1.0), ln = clampv (cn.level, 0.0, 1.0);
        const double mn = clampv (cn.custom, 0.0, 1.0);
        const bool gainMoved = force || differs (gn, controls.gain);
        const bool toneMoved = force || differs (tn, controls.tone);
        const bool levelMoved = force || differs (ln, controls.level);
        const bool modeMoved = force || differs (mn, controls.custom);
        controls = { gn, tn, ln, mn };

        bool needA = false, needB = false, needC = false;
        if (gainMoved)
        {
            const double r = std::max (potEnd250k, audioTaper (gn) * gainPot);
            ckA.setResistance (aGain, r);
            ckB.setResistance (bGain, r);
            needA = needB = true;
        }
        if (toneMoved)
        {
            // Clockwise moves the wiper towards the bright end (straight from C21).
            ckB.setResistance (bToneA, std::max (potEnd10k, (1.0 - tn) * tonePot));
            ckB.setResistance (bToneB, std::max (potEnd10k, tn * tonePot));
            needB = true;
        }
        if (levelMoved)
        {
            const double t = audioTaper (ln);
            ckB.setResistance (bLevelA, std::max (potEnd100k, (1.0 - t) * levelPot));
            ckB.setResistance (bLevelB, std::max (potEnd100k, t * levelPot));
            needB = true;
        }
        if (modeMoved)
        {
            // Part way through a flip, every switched value sits between its two settings on a
            // log scale, eased in and out (see the note at the top).
            const double e = mn * mn * (3.0 - 2.0 * mn);
            auto slide = [mn, e] (double standard, double custom)
            {
                return mn <= 0.0 ? standard : mn >= 1.0 ? custom : standard * std::pow (custom / standard, e);
            };
            const double sw = slide (analogOff, analogOn);
            ckA.setResistance (aSw2a, sw);
            ckA.setResistance (aSw2b, sw);
            ckA.setResistance (aSw3b, sw);
            ckB.setResistance (bSw4a, sw);
            ckB.setResistance (bSw4b, sw);
            ckC.setResistance (cGyrR, slide (gyrRStandard, gyrRCustom));
            ckC.setCapacitance (cGyrCy, slide (gyrCyStandard, gyrCyCustom));
            needA = needB = needC = true;
        }
        if (! doCompile)
            return;
        bool ok = true;
        if (force) ok = compileBlock (ckBuf, mats.buf, fs) && ok;
        if (needA) ok = compileBlock (ckA, mats.a, fs) && ok;
        if (needB) ok = compileBlock (ckB, mats.b, fs) && ok;
        if (needC) ok = compileBlock (ckC, mats.c, fs) && ok;
        compiledOk = ok;
    }

    dk::Circuit ckBuf, ckA, ckB, ckC;
    PedalMatrices mats {};
    std::array<ChannelState, maxChannels> state {};
    KernelFn kernelFn = &processGeneric;
    bool usingAvx2 = false;

    int aGain = 0, aSw2a = 0, aSw2b = 0, aSw3b = 0;
    int bGain = 0, bSw4a = 0, bSw4b = 0, bToneA = 0, bToneB = 0, bLevelA = 0, bLevelB = 0;
    int cGyrR = 0, cGyrCy = 0;

    RestBuf dcBuf;
    RestA dcA;
    RestB dcB;
    RestC dcC;
    Probes restProbes {};
    double restSource1 = 0.0, restSource3 = 0.0;

    bool dcOk = false, compiledOk = false;
    int maxIterations = 0;
    double fs = 192000.0;
    Controls controls;
};
} // namespace bru
