#pragma once

// The per-sample part of the circuit model: each block's DK state-space update with its
// devices solved by Newton-Raphson, and the four blocks of the pedal run in a row.
//
// The device currents z are found on the controlling voltages s the way SPICE does it: at each
// iterate the devices are replaced by their tangent (companion) models, the linear block is
// solved for the currents, and the controlling voltages are limited before the next iterate
// (see Devices.h). The linear solve is done in the space of the device currents, the smaller one here.
// Sizes and the device wiring are compile-time constants, and the small dense loops are written
// out with unroll<>(), so every compiler turns them into straight-line code.
//
// This file is compiled once per instruction set (see KernelApi.h). It must not use anything
// inline from the standard library, whose single copy the linker would share between builds.

#include "Devices.h"
#include "KernelApi.h"

#include <utility>

namespace bru
{
inline namespace BRU_ARCH
{
namespace detail
{
    template <typename F, int... I>
    inline void unrollImpl (F& f, std::integer_sequence<int, I...>) noexcept
    {
        (f (std::integral_constant<int, I> {}), ...);
    }
}

/** Calls f (std::integral_constant<int, i>) for i = 0 .. N - 1, written out. */
template <int N, typename F>
inline void unroll (F&& f) noexcept
{
    if constexpr (N > 0)
        detail::unrollImpl (f, std::make_integer_sequence<int, N> {});
}

// ---------------------------------------------------------------------------------- devices
// Each functor lists, per current, the senses it depends on (the block's sense count means
// "none"), and per sense how its Newton steps are limited, so the whole Newton step is laid
// out at compile time. The sense and current numbering matches the netlists in Pedal.h.

/** How a sense is limited between Newton iterates. */
enum SenseKind : int
{
    gateSense,       // JFET gate-source: FET limiting around pinch-off
    gateDiodeSense,  // the same, of a JFET whose gate junction is in the block: then as a junction
    channelSense,    // JFET drain-source: at most 2 V per iterate, no sudden change of sign
    junctionSense,   // pn junction: moves in current while conducting (dev::junctionLimit)
    pairSense        // two junction strings in anti-parallel: the same, both ways
};

/** Input buffer: Q5 JFET follower and its gate junction (senses 0, 1), Q23 current sink
    (senses 2, 3), the gate junction of stage 1's Q7 (sense 4, gate to its source) and the
    sink's bias diodes D13 (sense 5). */
struct EvalBuffer
{
    static constexpr int dep0[6] = { 0, 0, 2, 3, 4, 5 }, dep1[6] = { 1, 6, 3, 6, 6, 6 };
    static constexpr int kinds[6] = { gateDiodeSense, channelSense, junctionSense, junctionSense, junctionSense,
                                      junctionSense };
    static void eval (const double* s, double* f, double* d0, double* d1) noexcept
    {
        using namespace dev;
        f[0] = jfet (jfetModel, s[0], s[1], d0[0], d1[0]);
        f[1] = diodeString (gateModel, 1.0, s[0], d0[1]);
        f[2] = bjtForward (bjtModel, s[2], s[3], d0[2], d1[2]);
        f[3] = bjtReverse (bjtModel, s[3], d0[3]);
        f[4] = diodeString (gateModel, 1.0, s[4], d0[4]);
        f[5] = diodeString (diodeModel, 2.0, s[5], d0[5]);
        d1[1] = d1[3] = d1[4] = d1[5] = 0.0;
    }
};

/** Stage 1 and the clipper: Q7, Q8 (JFET pair), Q9 (PNP), D4-D7 (two strings, both ways). */
struct EvalA
{
    static constexpr int dep0[5] = { 0, 2, 4, 5, 6 }, dep1[5] = { 1, 3, 5, 7, 7 };
    static constexpr int kinds[7] = { gateSense, channelSense, gateSense, channelSense, junctionSense, junctionSense, pairSense };
    static void eval (const double* s, double* f, double* d0, double* d1) noexcept
    {
        using namespace dev;
        f[0] = jfet (jfetModel, s[0], s[1], d0[0], d1[0]);
        f[1] = jfet (jfetModel, s[2], s[3], d0[1], d1[1]);
        f[2] = bjtForward (bjtModel, s[4], s[5], d0[2], d1[2]);
        f[3] = bjtReverse (bjtModel, s[5], d0[3]);
        f[4] = diodePair (diodeModel, 2.0, s[6], d0[4]);
        d1[3] = d1[4] = 0.0;
    }
};

/** Stage 2: Q10, Q11 (JFET pair), Q12 (PNP), and the gate junction of the output stage's
    Q13 (sense 6, gate to its source). */
struct EvalB
{
    static constexpr int dep0[5] = { 0, 2, 4, 5, 6 }, dep1[5] = { 1, 3, 5, 7, 7 };
    static constexpr int kinds[7] = { gateSense, channelSense, gateSense, channelSense, junctionSense, junctionSense,
                                      junctionSense };
    static void eval (const double* s, double* f, double* d0, double* d1) noexcept
    {
        using namespace dev;
        f[0] = jfet (jfetModel, s[0], s[1], d0[0], d1[0]);
        f[1] = jfet (jfetModel, s[2], s[3], d0[1], d1[1]);
        f[2] = bjtForward (bjtModel, s[4], s[5], d0[2], d1[2]);
        f[3] = bjtReverse (bjtModel, s[5], d0[3]);
        f[4] = diodeString (gateModel, 1.0, s[6], d0[4]);
        d1[3] = d1[4] = 0.0;
    }
};

/** Output stage: Q13, Q14 (JFET pair), Q15 (PNP), Q25 (sink), Q24 (gyrator), Q20 (output),
    D8 (the sink's bias diodes, sense 12). */
struct EvalC
{
    static constexpr int dep0[10] = { 0, 2, 4, 5, 6, 7, 8, 9, 10, 12 }, dep1[10] = { 1, 3, 5, 13, 7, 13, 9, 13, 11, 13 };
    static constexpr int kinds[13] = { gateSense, channelSense, gateSense, channelSense, junctionSense, junctionSense,
                                       junctionSense, junctionSense, junctionSense, junctionSense, junctionSense, junctionSense,
                                       junctionSense };
    static void eval (const double* s, double* f, double* d0, double* d1) noexcept
    {
        using namespace dev;
        f[0] = jfet (jfetModel, s[0], s[1], d0[0], d1[0]);
        f[1] = jfet (jfetModel, s[2], s[3], d0[1], d1[1]);
        f[2] = bjtForward (bjtModel, s[4], s[5], d0[2], d1[2]);
        f[3] = bjtReverse (bjtModel, s[5], d0[3]);
        f[4] = bjtForward (bjtModel, s[6], s[7], d0[4], d1[4]);
        f[5] = bjtReverse (bjtModel, s[7], d0[5]);
        f[6] = bjtForward (bjtModel, s[8], s[9], d0[6], d1[6]);
        f[7] = bjtReverse (bjtModel, s[9], d0[7]);
        f[8] = bjtForward (bjtModel, s[10], s[11], d0[8], d1[8]);
        f[9] = diodeString (diodeModel, 2.0, s[12], d0[9]);
        d1[3] = d1[5] = d1[7] = d1[9] = 0.0;
    }
};

// ---------------------------------------------------------------------------------- solver
template <int M, int P, int S, int Q, int O>
struct BlockKernel
{
    using Matrices = BlockMatrices<M, P, S, Q, O>;
    using State = BlockState<M, S, Q>;
    static constexpr int R = Matrices::rows, N = Matrices::cols;

    /** One solve of a sample, kept apart from the state so that the sample can be solved again
        with better inputs before the state moves on (see processSamples()). */
    struct Solution
    {
        double vc[ext (M)], s[ext (S)], z[ext (Q)];   // the capacitor voltages, senses and currents
    };

    /** One sample. u: the inputs, y receives every probe. Returns the Newton iterations used
        (maxIterations if it did not converge, which it always should). */
    template <typename Eval>
    static int step (const Matrices& m, State& st, const double* u, double* y) noexcept
    {
        return advance<Eval, true> (m, st, u, y, nullptr, false);
    }

    /** Solves one sample into sol and y without moving the state on. warm: Newton starts from
        the senses already in sol, the solution of this sample for slightly different inputs,
        instead of from the prediction. Returns the Newton iterations used. */
    template <typename Eval>
    static int solve (const Matrices& m, State& st, const double* u, double* y, Solution& sol, bool warm) noexcept
    {
        return advance<Eval, false> (m, st, u, y, &sol, warm);
    }

    /** step() (commitNow) or solve(): one body, so that step() compiles to straight code that
        moves the state on in place. */
    template <typename Eval, bool commitNow>
    static int advance (const Matrices& m, State& st, const double* u, double* y, Solution* sol, bool warm) noexcept
    {
        // Everything that does not depend on the device currents, in one product. The inputs
        // come last, so only one multiply-add per row waits for the block before this one.
        double v[ext (R)];
        unroll<R> ([&] (auto rc) { v[decltype (rc)::value] = m.pre0[decltype (rc)::value]; });
        unroll<N> ([&] (auto jc)
        {
            constexpr int j = decltype (jc)::value;
            double xj;
            if constexpr (j < M)
                xj = 3.0 * st.vc[0][j] - 1.5 * st.vc[1][j] + (1.0 / 3.0) * st.vc[2][j];   // BDF3 history
            else
                xj = u[j - M];
            unroll<R> ([&] (auto rc) { v[decltype (rc)::value] += m.Pre[decltype (jc)::value][decltype (rc)::value] * xj; });
        });

        // Start from the last solutions extrapolated one sample ahead: a straight line, bent by
        // their curvature where that is small. A trajectory turning a corner (a stage hitting
        // a rail) has a large curvature that would throw a quadratic far off, so there the
        // line is used as it is. The same limits as a Newton step then hold the guess back.
        // Newton gets a short budget from there; if that runs out, recover() takes over.
        double s[ext (S)], z[ext (Q)];
        if (! commitNow && warm)
        {
            unroll<S> ([&] (auto rc) { s[decltype (rc)::value] = sol->s[decltype (rc)::value]; });
        }
        else
        {
            unroll<S> ([&] (auto rc)
            {
                constexpr int r = decltype (rc)::value;
                constexpr double maxBend = 0.02;   // volts
                double bend = st.s[r] - 2.0 * st.sPrev[r] + st.sPrev2[r];
                bend = bend > maxBend ? maxBend : (bend < -maxBend ? -maxBend : bend);
                s[r] = 2.0 * st.s[r] - st.sPrev[r] + bend;
            });
            bool predictionLimited = false;
            limit<Eval> (m, s, st.s, predictionLimited);
        }
        double lastStep;
        constexpr int budget = 12;
        int it = newton<Eval> (m, v, s, z, budget, m.tol, lastStep);
        if (it >= budget)
            it += recover<Eval> (m, st, v, s, z);

        unroll<Q> ([&] (auto qc)
        {
            const double zq = z[decltype (qc)::value];
            unroll<O + M> ([&] (auto rc) { v[S + decltype (rc)::value] += m.Post[decltype (qc)::value][decltype (rc)::value] * zq; });
        });
        unroll<O> ([&] (auto rc) { y[decltype (rc)::value] = v[S + decltype (rc)::value]; });
        if constexpr (commitNow)
        {
            unroll<M> ([&] (auto ic)
            {
                constexpr int i = decltype (ic)::value;
                st.vc[2][i] = st.vc[1][i];
                st.vc[1][i] = st.vc[0][i];
                st.vc[0][i] = v[S + O + i];
            });
            unroll<S> ([&] (auto rc)
            {
                constexpr int r = decltype (rc)::value;
                st.sPrev2[r] = st.sPrev[r];
                st.sPrev[r] = st.s[r];
                st.s[r] = s[r];
            });
            unroll<Q> ([&] (auto qc) { st.z[decltype (qc)::value] = z[decltype (qc)::value]; });
        }
        else
        {
            unroll<M> ([&] (auto ic) { sol->vc[decltype (ic)::value] = v[S + O + decltype (ic)::value]; });
            unroll<S> ([&] (auto rc) { sol->s[decltype (rc)::value] = s[decltype (rc)::value]; });
            unroll<Q> ([&] (auto qc) { sol->z[decltype (qc)::value] = z[decltype (qc)::value]; });
        }
        return it;
    }

    /** Moves the state on by the sample solved into sol. */
    static void commit (State& st, const Solution& sol) noexcept
    {
        unroll<M> ([&] (auto ic)
        {
            constexpr int i = decltype (ic)::value;
            st.vc[2][i] = st.vc[1][i];
            st.vc[1][i] = st.vc[0][i];
            st.vc[0][i] = sol.vc[i];
        });
        unroll<S> ([&] (auto rc)
        {
            constexpr int r = decltype (rc)::value;
            st.sPrev2[r] = st.sPrev[r];
            st.sPrev[r] = st.s[r];
            st.s[r] = sol.s[r];
        });
        unroll<Q> ([&] (auto qc) { st.z[decltype (qc)::value] = sol.z[decltype (qc)::value]; });
    }

    /** For when Newton from the predicted point fails, which takes a violent transient: tries
        again from the last solution, then walks the linear part p over from its value at the
        last sample in eight steps (a continuation), each starting from the solution before.
        If even that fails the block holds its last solution for this sample. Returns the
        iterations used. */
    template <typename Eval>
    static int recover (const Matrices& m, const State& st, const double* p, double* s, double* z) noexcept
    {
        double lastStep;
        for (int r = 0; r < S; ++r)
            s[r] = st.s[r];
        int used = newton<Eval> (m, p, s, z, m.maxIterations, m.tol, lastStep);
        if (used < m.maxIterations)
            return used;

        double pPrev[ext (S)], sk[ext (S)];
        for (int r = 0; r < S; ++r)
        {
            double acc = st.s[r];
            for (int q = 0; q < Q; ++q)
                acc -= m.K[r][q] * st.z[q];
            pPrev[r] = acc;
            sk[r] = st.s[r];
        }
        constexpr int steps = 8;
        bool ok = true;
        for (int k = 1; k <= steps; ++k)
        {
            double pk[ext (S)];
            const double t = (double) k / steps;
            for (int r = 0; r < S; ++r)
                pk[r] = pPrev[r] + (p[r] - pPrev[r]) * t;
            const int n = newton<Eval> (m, pk, sk, z, 2 * m.maxIterations, m.tol, lastStep);
            used += n;
            ok = n < 2 * m.maxIterations || lastStep < 0.01;
        }
        for (int r = 0; r < S; ++r)
            ok = ok && dev::absd (sk[r] - sk[r]) < 1.0;   // false for a NaN or an infinity
        for (int q = 0; q < Q; ++q)
            ok = ok && dev::absd (z[q] - z[q]) < 1.0;
        for (int r = 0; r < S; ++r)
            s[r] = ok ? sk[r] : st.s[r];
        if (! ok)
            for (int q = 0; q < Q; ++q)
                z[q] = st.z[q];
        return used;
    }

    /** Solves s = p + K f(s) and z = f(s), in place from the value in s. Each iterate replaces
        the devices by their tangents, solves the linear block for the currents and limits the
        junction voltages. Returns the iterations used, or maxIt if it did not converge.
        lastStep receives the size of the last step (huge if it was limited). */
    template <typename Eval>
    static int newton (const Matrices& m, const double* pIn, double* sIo, double* zOut, int maxIt, double tol,
                       double& lastStep) noexcept
    {
        double p[ext (S)], s[ext (S)], f[ext (Q)], d0[ext (Q)], d1[ext (Q)];
        unroll<S> ([&] (auto jc)
        {
            p[decltype (jc)::value] = pIn[decltype (jc)::value];
            s[decltype (jc)::value] = sIo[decltype (jc)::value];
        });
        int result = maxIt;
        lastStep = 1.0e30;
        for (int it = 0; it < maxIt; ++it)
        {
            Eval::eval (s, f, d0, d1);
            // (I - Jf K) z = f + Jf (p - s)
            double a[ext (Q)][ext (Q)], r[ext (Q)];
            jacobian<Eval> (m, p, s, f, d0, d1, a, r);
            if (! eliminate (a, r))
            {
                jacobian<Eval> (m, p, s, f, d0, d1, a, r);
                if (! solvePivoting (a, r))
                    break;
            }
            // New senses s = p + K z, then the junction limits.
            double sn[ext (S)];
            unroll<S> ([&] (auto jc) { sn[decltype (jc)::value] = p[decltype (jc)::value]; });
            unroll<Q> ([&] (auto cc)
            {
                const double zc = r[decltype (cc)::value];
                unroll<S> ([&] (auto jc) { sn[decltype (jc)::value] += m.Kt[decltype (cc)::value][decltype (jc)::value] * zc; });
            });
            bool limited = false;
            limit<Eval> (m, sn, s, limited);
            // Largest step, with four running maxima so the comparisons do not queue up.
            double mx[4] = {};
            unroll<S> ([&] (auto jc)
            {
                constexpr int j = decltype (jc)::value;
                mx[j & 3] = dev::maxd (mx[j & 3], dev::absd (sn[j] - s[j]));
                s[j] = sn[j];
            });
            const double maxStep = dev::maxd (dev::maxd (mx[0], mx[1]), dev::maxd (mx[2], mx[3]));
            unroll<Q> ([&] (auto qc) { zOut[decltype (qc)::value] = r[decltype (qc)::value]; });
            lastStep = limited ? 1.0e30 : maxStep;
            if (! limited && maxStep < tol)
            {
                result = it + 1;
                break;
            }
            if (! (maxStep < 1.0e6))   // NaN or runaway: give up on this sample
                break;
        }
        unroll<S> ([&] (auto jc) { sIo[decltype (jc)::value] = s[decltype (jc)::value]; });
        return result;
    }

    /** Limits every sense's move from sOld to sNew by its kind (see SenseKind). */
    template <typename Eval>
    static void limit (const Matrices& m, double* sNew, const double* sOld, bool& limited) noexcept
    {
        unroll<S> ([&] (auto jc)
        {
            constexpr int j = decltype (jc)::value;
            constexpr int kind = Eval::kinds[j];
            if constexpr (kind == gateSense)
                sNew[j] = dev::gateLimit (sNew[j], sOld[j], dev::jfetModel.vto, limited);
            else if constexpr (kind == gateDiodeSense)
                sNew[j] = dev::junctionLimit (dev::gateLimit (sNew[j], sOld[j], dev::jfetModel.vto, limited), sOld[j],
                                              m.jNvt[j], m.jOn[j], limited);
            else if constexpr (kind == channelSense)
                sNew[j] = dev::channelLimit (sNew[j], sOld[j], limited);
            else if constexpr (kind == pairSense)
            {
                if (sNew[j] < 0.0)
                    sNew[j] = -dev::junctionLimit (-sNew[j], -sOld[j], m.jNvt[j], m.jOn[j], limited);
                else
                    sNew[j] = dev::junctionLimit (sNew[j], sOld[j], m.jNvt[j], m.jOn[j], limited);
            }
            else
                sNew[j] = dev::junctionLimit (sNew[j], sOld[j], m.jNvt[j], m.jOn[j], limited);
        });
    }

    /** The Newton system (I - Jf K) z = f + Jf (p - s), row by row: each current depends on
        one or two senses, known at compile time. */
    template <typename Eval>
    static void jacobian (const Matrices& m, const double* p, const double* s, const double* f, const double* d0,
                          const double* d1, double (&a)[ext (Q)][ext (Q)], double (&r)[ext (Q)]) noexcept
    {
        unroll<Q> ([&] (auto qc)
        {
            constexpr int q = decltype (qc)::value;
            constexpr int j0 = Eval::dep0[q], j1 = Eval::dep1[q];
            const double g0 = d0[q];
            if constexpr (j1 < S)
            {
                const double g1 = d1[q];
                r[q] = f[q] + g0 * (p[j0] - s[j0]) + g1 * (p[j1] - s[j1]);
                unroll<Q> ([&] (auto cc)
                {
                    constexpr int c = decltype (cc)::value;
                    a[decltype (qc)::value][c] = (c == decltype (qc)::value ? 1.0 : 0.0)
                        - (g0 * m.K[Eval::dep0[decltype (qc)::value]][c] + g1 * m.K[Eval::dep1[decltype (qc)::value]][c]);
                });
            }
            else
            {
                r[q] = f[q] + g0 * (p[j0] - s[j0]);
                unroll<Q> ([&] (auto cc)
                {
                    constexpr int c = decltype (cc)::value;
                    a[decltype (qc)::value][c] = (c == decltype (qc)::value ? 1.0 : 0.0)
                        - g0 * m.K[Eval::dep0[decltype (qc)::value]][c];
                });
            }
        });
    }

    /** Solves a x = b in place (b becomes x) by Gaussian elimination in the natural order,
        written out. These tangent systems are benign: a pivot near zero sends the caller to
        solvePivoting() instead. */
    static bool eliminate (double (&a)[ext (Q)][ext (Q)], double (&b)[ext (Q)]) noexcept
    {
        bool ok = true;
        unroll<Q> ([&] (auto kc)
        {
            constexpr int k = decltype (kc)::value;
            const double piv = a[k][k];
            ok = ok && dev::absd (piv) > 1.0e-9;
            const double inv = 1.0 / piv;
            a[k][k] = inv;
            unroll<Q - 1 - k> ([&] (auto ic)
            {
                constexpr int i = decltype (kc)::value + 1 + decltype (ic)::value;
                const double mul = a[i][decltype (kc)::value] * inv;
                unroll<Q - 1 - decltype (kc)::value> ([&] (auto jc)
                {
                    constexpr int j = decltype (kc)::value + 1 + decltype (jc)::value;
                    a[decltype (kc)::value + 1 + decltype (ic)::value][j] -= mul * a[decltype (kc)::value][j];
                });
                b[i] -= mul * b[decltype (kc)::value];
            });
        });
        unroll<Q> ([&] (auto ic)
        {
            constexpr int i = Q - 1 - decltype (ic)::value;
            double acc = b[i];
            unroll<Q - 1 - i> ([&] (auto jc)
            {
                constexpr int j = Q - decltype (ic)::value + decltype (jc)::value;
                acc -= a[Q - 1 - decltype (ic)::value][j] * b[j];
            });
            b[i] = acc * a[i][i];
        });
        return ok && dev::absd (b[0] - b[0]) < 1.0;   // false for a NaN or an infinity (x - x is NaN then)
    }

    /** The careful version: partial pivoting on every column. */
    static bool solvePivoting (double (&a)[ext (Q)][ext (Q)], double (&b)[ext (Q)]) noexcept
    {
        for (int k = 0; k < Q; ++k)
        {
            int best = k;
            for (int i = k + 1; i < Q; ++i)
                if (dev::absd (a[i][k]) > dev::absd (a[best][k]))
                    best = i;
            if (! (dev::absd (a[best][k]) > 1.0e-300))
                return false;
            if (best != k)
            {
                for (int j = 0; j < Q; ++j)
                {
                    const double t = a[k][j];
                    a[k][j] = a[best][j];
                    a[best][j] = t;
                }
                const double t = b[k];
                b[k] = b[best];
                b[best] = t;
            }
            const double inv = 1.0 / a[k][k];
            for (int i = k + 1; i < Q; ++i)
            {
                const double mul = a[i][k] * inv;
                for (int j = k + 1; j < Q; ++j)
                    a[i][j] -= mul * a[k][j];
                b[i] -= mul * b[k];
            }
            a[k][k] = inv;
        }
        for (int i = Q - 1; i >= 0; --i)
        {
            double acc = b[i];
            for (int j = i + 1; j < Q; ++j)
                acc -= a[i][j] * b[j];
            b[i] = acc * a[i][i];
        }
        return true;
    }
};

using BufferKernel = BlockKernel<4, 2, 6, 6, 1>;
using StageAKernel = BlockKernel<10, 1, 7, 5, 3>;
using StageBKernel = BlockKernel<10, 2, 7, 5, 2>;
using StageCKernel = BlockKernel<7, 1, 13, 10, 2>;

/** The whole pedal, n samples of one channel in place (see KernelFn).

    The circuit is split where a signal drives a JFET gate, so the blocks run one after the
    other. A gate draws no current unless it is driven past the channel, which takes a cranked
    output stage or a very hot input; then the gate junction conducts and clamps the gate and
    the coupling capacitor in front of it charges. That junction is solved with the block that
    drives the gate, against the JFET's source voltage extrapolated from the last two samples
    of the block that follows; its current into the source, a fraction of the tail current,
    is left out there. Below that point the split is exact.

    At the output stage's gate (Q13) that was not good enough. Its source follows the gate
    within a fraction of a volt, but with Level and Tone near full and the gain up, a hard-
    played note can move the gate by volts within one sample at the lower circuit rates. The
    extrapolated source then lags far enough behind for the gate to seem to conduct, and the
    charge it puts on its coupling capacitor took a few dB off the loudness, more the lower
    the rate (up to 11 dB at 48 kHz with a square wave in). So whenever that gate counts as
    conducting, stage 2 and the output stage are solved again against the source voltage the
    output stage just found, until the two agree: a Gauss-Seidel iteration, one or two passes
    as a rule and never more than eight, which leaves every rate within a few hundredths of a
    dB of the others. The input stage's gate (Q7) shows no such effect even with In Trim at
    +18 dB, so it keeps the extrapolation. */
inline int processSamples (const PedalMatrices& m, ChannelState& st, double* io, int n) noexcept
{
    // When Q13's gate counts as conducting: 1 nA, or 0.3 V forward, a little before 1 nA.
    constexpr double gateOnAmps = 1.0e-9, gateOnVolts = 0.3;
    constexpr double couplingTolerance = 1.0e-5;   // volts on Q13's source
    constexpr int maxCouplingPasses = 8;
    int worst = 0;
    for (int i = 0; i < n; ++i)
    {
        double yf[1], ya[3], yb[2], yc[2];
        const double uf[2] = { io[i], 2.0 * st.source1[0] - st.source1[1] };
        int it = BufferKernel::step<EvalBuffer> (m.buf, st.buf, uf, yf);
        it = it > 0 ? it : 0;
        const int ia = StageAKernel::step<EvalA> (m.a, st.a, yf, ya);
        st.source1[1] = st.source1[0];
        st.source1[0] = yf[0] - st.a.s[0];
        double ub[2] = { ya[0], 2.0 * st.source3[0] - st.source3[1] };
        StageBKernel::Solution sb;
        StageCKernel::Solution sc;
        int ib = StageBKernel::solve<EvalB> (m.b, st.b, ub, yb, sb, false);
        int ic = StageCKernel::solve<EvalC> (m.c, st.c, yb, yc, sc, false);
        double source3 = yb[0] - sc.s[0];   // Q13's source: its gate (stage 2's probe) less its vgs
        for (int pass = 0; pass < maxCouplingPasses; ++pass)
        {
            // Stage 2 sees the source only through the gate junction (its current 4): while that
            // is off, or the source voltage it was solved against was right, the pair is done.
            const bool conducting = sb.z[4] > gateOnAmps || sc.s[0] > gateOnVolts;
            const double miss = source3 - ub[1];
            if (! conducting || (miss < couplingTolerance && miss > -couplingTolerance))
                break;
            ub[1] = source3;
            const int jb = StageBKernel::solve<EvalB> (m.b, st.b, ub, yb, sb, true);
            const int jc = StageCKernel::solve<EvalC> (m.c, st.c, yb, yc, sc, true);
            ib = ib > jb ? ib : jb;
            ic = ic > jc ? ic : jc;
            source3 = yb[0] - sc.s[0];
        }
        StageBKernel::commit (st.b, sb);
        StageCKernel::commit (st.c, sc);
        st.source3[1] = st.source3[0];
        st.source3[0] = source3;
        it = it > ia ? it : ia;
        it = it > ib ? it : ib;
        it = it > ic ? it : ic;
        worst = worst > it ? worst : it;
        auto& pr = st.probes;
        pr.gate1 = yf[0];
        pr.stage1 = ya[1];
        pr.diode = ya[2];
        pr.diodeCurrent = st.a.z[4];
        const double ad = st.a.z[4] < 0.0 ? -st.a.z[4] : st.a.z[4];
        pr.diodePeak = pr.diodePeak > ad ? pr.diodePeak : ad;
        pr.stage2 = yb[1];
        pr.gate3 = yb[0];
        pr.stage3 = yc[1];
        pr.out = yc[0];
        io[i] = yc[0];
    }
    return worst;
}
} // namespace BRU_ARCH
} // namespace bru
