#pragma once

// What the per-sample kernel of the circuit model works on, as plain data.
//
// The kernel (Kernel.h) is compiled more than once: for the baseline instruction set, and on
// x86-64 a second time with AVX2 and fused multiply-add in KernelAvx2.cpp, picked at run time
// when the processor has them. FMA shortens the long chains of dependent arithmetic in the
// Newton solver and makes it about 30 % quicker. Everything here is shared by those builds, so
// it is kept to plain structs with no code of their own.

#include <cstddef>

namespace bru
{
/** An array extent from one of the signed dimensions below (extents are unsigned). */
constexpr std::size_t ext (int dim) noexcept { return (std::size_t) dim; }

/** Compiled matrices of one block with M capacitors, P inputs, S device senses, Q device currents
    and O probes, in the layout the kernel uses (column-major, so products run down columns):

        v = Pre [h ; u] + pre0, where v = [ s - K z ; y - F z ; vc - C z ]
        [ y ; vc ] = v[S..] + Post z
        s = v[..S] + K z

    h holds each capacitor's voltages at the last three samples in the BDF3 combination
    3 v[n-1] - 3/2 v[n-2] + 1/3 v[n-3]; the capacitance times the sample rate that turns it
    into a history current (see Dk.h) is folded into the first M columns of Pre. */
template <int M, int P, int S, int Q, int O>
struct BlockMatrices
{
    static constexpr int numStates = M, numInputs = P, numSenses = S, numCurrents = Q, numProbes = O;
    static constexpr int rows = S + O + M, cols = M + P;

    double Pre[ext (cols)][ext (rows)];
    double pre0[ext (rows)];
    double Post[ext (Q)][ext (O + M)];
    double K[ext (S)][ext (Q)];      // row-major for the Jacobian
    double Kt[ext (Q)][ext (S)];     // column-major for s = p + K z

    // Junction limiting per sense: n Vt and the voltage at a typical current (see dev::junctionLimit).
    double jNvt[ext (S)], jOn[ext (S)];

    double tol;          // accept a Newton step this small, volts
    int maxIterations;
};

/** One block's running state: the capacitor voltages at the last three samples (vc[0] the
    latest), the last three solutions of the senses (for the predictor) and the last device
    currents. */
template <int M, int S, int Q>
struct BlockState
{
    double vc[3][ext (M)];
    double s[ext (S)], sPrev[ext (S)], sPrev2[ext (S)];
    double z[ext (Q)];
};

using BufferMatrices = BlockMatrices<4, 2, 6, 6, 1>;
using StageAMatrices = BlockMatrices<10, 1, 7, 5, 3>;
using StageBMatrices = BlockMatrices<10, 2, 7, 5, 2>;
using StageCMatrices = BlockMatrices<7, 1, 13, 10, 2>;

struct PedalMatrices
{
    BufferMatrices buf;
    StageAMatrices a;
    StageBMatrices b;
    StageCMatrices c;
};

/** Internal voltages after the last sample (absolute, volts), for tests and meters, and the
    largest clipping-diode current since whoever reads it last set diodePeak back to zero. */
struct Probes
{
    double gate1, stage1, diode, diodeCurrent, stage2, gate3, stage3, out;
    double diodePeak;
};

struct ChannelState
{
    BlockState<4, 6, 6> buf;
    BlockState<10, 7, 5> a;
    BlockState<10, 7, 5> b;
    BlockState<7, 13, 10> c;
    // The sources of the stage 1 and output stage input JFETs at the last two samples: their
    // gate junctions are solved with the block that drives the gate (see Kernel.h).
    double source1[2], source3[2];
    Probes probes;
};

/** Runs n samples through one channel in place: volts at the input jack in, volts at the
    output jack out. Returns the most Newton iterations any block needed for a sample. */
using KernelFn = int (*) (const PedalMatrices&, ChannelState&, double* io, int n) noexcept;

#if BRU_HAS_AVX2_KERNEL
int processSamplesAvx2 (const PedalMatrices& m, ChannelState& st, double* io, int n) noexcept;
#endif
} // namespace bru
