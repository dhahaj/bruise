#pragma once

// A small netlist compiler for the nodal DK method (after Yeh, and Holters & Zölzer), with
// nonlinear devices of any shape.
//
// A circuit is described once as resistors, capacitors, ideal voltage sources (a signal input or
// a constant supply) and nonlinear devices. A device is a set of currents z, each one a function
// of a few controlling voltages s ("senses", each the difference of two node voltages), and
// each one flowing through the device along fixed paths: a junction transistor's forward current
// enters at the collector and at the base and leaves at the emitter, for example.
//
// compile() discretises every capacitor with the third-order backward differentiation formula
// (BDF3): its current is C fs (11/6 v[n] - 3 v[n-1] + 3/2 v[n-2] - 1/3 v[n-3]), a conductance
// 11/6 C fs beside a history current x = C fs (3 v[n-1] - 3/2 v[n-2] + 1/3 v[n-3]). Unlike the
// trapezoidal rule it damps the stiff modes of the circuit (a saturated output transistor driving a
// capacitor, say) instead of letting them ring at half the sample rate, which matters to a
// Newton solver in a hard-clipping stage; at the oversampled rates used here its error in the
// audio band stays within about 0.1 dB. The modified nodal analysis (MNA) of the whole block
// is then reduced to the state-space form
//
//     s  = Dx x + Du u + K z + s0       the controlling voltages of the devices
//     y  = Ex x + Eu u + F z + y0       probed voltages
//     vc = A x + B u + C z + x0         the capacitor voltages, for the next history currents
//
// where u are the signal inputs and the constant supplies are folded into s0, y0 and x0.
// compileDc() reduces the same circuit with every capacitor open, for the operating point:
//
//     s  = Du u + K z + s0,   y = Eu u + F z + y0,   vc = Wu u + Wz z + w0  (capacitor voltages)
//
// A node that has no resistive path to a source at DC (it is held only by device currents and
// capacitors, like a node between two coupling capacitors) gets a 1 nS leak to ground in compileDc(), so the
// reduced system exists; it changes the operating point by nanoamps.
//
// Pots are resistors whose value is changed with setResistance() before compiling again.
// finalise() reserves every buffer, so recompiling at control rate never allocates.
//
// Conventions: node -1 is ground. A flow {a, b, k} of a device current z draws k * z out of
// node a into the device and returns it into node b.

#include <algorithm>
#include <cassert>
#include <cmath>
#include <initializer_list>
#include <vector>

namespace bru::dk
{
constexpr int gnd = -1;

/** BDF3: a capacitor C is the conductance lead * C * fs beside the history current
    C * fs * (history[0] v[n-1] + history[1] v[n-2] + history[2] v[n-3]). */
constexpr double bdf3Lead = 11.0 / 6.0;
constexpr double bdf3History[3] = { 3.0, -1.5, 1.0 / 3.0 };

struct Flow { int a, b; double k; };

class Circuit
{
public:
    // ------------------------------------------------------------------ building (setup time)
    int addNode() { assert (! finalised); return numNodes++; }

    /** Returns an index for setResistance(). */
    int resistor (int a, int b, double ohms)
    {
        assert (! finalised && ohms > 0.0);
        res.push_back ({ a, b, ohms });
        return (int) res.size() - 1;
    }

    /** Returns the state index of this capacitor (and an index for setCapacitance()). */
    int capacitor (int a, int b, double farads)
    {
        assert (! finalised && farads > 0.0);
        caps.push_back ({ a, b, farads });
        return (int) caps.size() - 1;
    }

    /** Ideal voltage source from 'node' to ground whose value is input u[k]. Returns k. */
    int input (int node)
    {
        assert (! finalised);
        inputs.push_back (node);
        return (int) inputs.size() - 1;
    }

    /** Ideal constant voltage source from 'node' to ground. Returns an index for setSupply(). */
    int supply (int node, double volts)
    {
        assert (! finalised);
        supplies.push_back ({ node, volts });
        return (int) supplies.size() - 1;
    }

    /** A controlling voltage v(p) - v(n). Returns its index in s. */
    int sense (int p, int n)
    {
        assert (! finalised);
        senses.push_back ({ p, n });
        return (int) senses.size() - 1;
    }

    /** A device current and the paths it takes. Returns its index in z. */
    int current (std::initializer_list<Flow> flows)
    {
        assert (! finalised);
        currents.emplace_back (flows);
        return (int) currents.size() - 1;
    }

    /** Probed voltage v(a) - v(b). Returns its index in y. */
    int probe (int a, int b = gnd)
    {
        assert (! finalised);
        probes.push_back ({ a, b });
        return (int) probes.size() - 1;
    }

    /** Reserves every working buffer. Call once after building, before compiling. */
    void finalise()
    {
        M = (int) caps.size();
        P = (int) inputs.size();
        S = (int) senses.size();
        Q = (int) currents.size();
        O = (int) probes.size();
        NS = (int) supplies.size();
        W = numNodes + P + NS;
        R = M + P + Q + 1;   // the last column carries every supply at its value

        g.assign ((size_t) (W * W), 0.0);
        rhs.assign ((size_t) (W * R), 0.0);

        A.assign ((size_t) (M * M), 0.0);  B.assign ((size_t) (M * P), 0.0);
        C.assign ((size_t) (M * Q), 0.0);  x0.assign ((size_t) M, 0.0);
        Dx.assign ((size_t) (S * M), 0.0); Du.assign ((size_t) (S * P), 0.0);
        K.assign ((size_t) (S * Q), 0.0);  s0.assign ((size_t) S, 0.0);
        Ex.assign ((size_t) (O * M), 0.0); Eu.assign ((size_t) (O * P), 0.0);
        F.assign ((size_t) (O * Q), 0.0);  y0.assign ((size_t) O, 0.0);
        Wu.assign ((size_t) (M * P), 0.0); Wz.assign ((size_t) (M * Q), 0.0);
        w0.assign ((size_t) M, 0.0);

        findFloatingIslands();
        finalised = true;
    }

    // ------------------------------------------------------------------ real-time
    void setResistance (int index, double ohms) noexcept { res[(size_t) index].ohms = std::max (1.0e-3, ohms); }
    void setCapacitance (int index, double farads) noexcept { caps[(size_t) index].farads = std::max (1.0e-18, farads); }
    void setSupply (int index, double volts) noexcept { supplies[(size_t) index].volts = volts; }
    double capacitance (int index) const noexcept { return caps[(size_t) index].farads; }

    /** Rebuilds the runtime matrices for this sample rate. Returns false if singular. */
    bool compile (double sampleRate) noexcept { return build (sampleRate, false); }

    /** Rebuilds the operating-point matrices (capacitors open). Returns false if singular. */
    bool compileDc() noexcept { return build (0.0, true); }

    int numStates() const noexcept   { return M; }
    int numInputs() const noexcept   { return P; }
    int numSenses() const noexcept   { return S; }
    int numCurrents() const noexcept { return Q; }
    int numProbes() const noexcept   { return O; }
    int numUnknowns() const noexcept { return W; }

    /** Row-major results. After compile(): every matrix but Wu, Wz, w0. After compileDc():
        Du, K, s0, Eu, F, y0, Wu, Wz, w0 (A, B, C, x0, Dx and Ex are zero). */
    std::vector<double> A, B, C, x0, Dx, Du, K, s0, Ex, Eu, F, y0, Wu, Wz, w0;

private:
    struct Res    { int a, b; double ohms; };
    struct Cap    { int a, b; double farads; };
    struct Supply { int node; double volts; };
    struct Pair   { int p, n; };

    double& gAt (int r, int c) noexcept { return g[(size_t) (r * W + c)]; }
    double& rAt (int r, int c) noexcept { return rhs[(size_t) (r * R + c)]; }
    double rAt (int r, int c) const noexcept { return rhs[(size_t) (r * R + c)]; }

    double diffRow (int a, int b, int col) const noexcept
    {
        return (a >= 0 ? rAt (a, col) : 0.0) - (b >= 0 ? rAt (b, col) : 0.0);
    }

    void findFloatingIslands()
    {
        // Union-find over the resistors; an island is anchored if it holds a source node.
        std::vector<int> parent ((size_t) numNodes + 1);
        for (size_t i = 0; i < parent.size(); ++i)
            parent[i] = (int) i;
        auto id = [this] (int n) { return n < 0 ? numNodes : n; };
        auto find = [&parent] (int i)
        {
            while (parent[(size_t) i] != i)
                i = parent[(size_t) i] = parent[(size_t) parent[(size_t) i]];
            return i;
        };
        for (const auto& r : res)
            parent[(size_t) find (id (r.a))] = find (id (r.b));
        std::vector<bool> anchored ((size_t) numNodes + 1, false);
        anchored[(size_t) find (numNodes)] = true;
        for (int n : inputs)
            anchored[(size_t) find (id (n))] = true;
        for (const auto& s : supplies)
            anchored[(size_t) find (id (s.node))] = true;
        dcLeaks.clear();
        std::vector<bool> done ((size_t) numNodes + 1, false);
        for (int n = 0; n < numNodes; ++n)
        {
            const int root = find (n);
            if (! anchored[(size_t) root] && ! done[(size_t) root])
            {
                done[(size_t) root] = true;
                dcLeaks.push_back (n);
            }
        }
    }

    bool build (double sampleRate, bool dc) noexcept
    {
        assert (finalised);
        std::fill (g.begin(), g.end(), 0.0);
        std::fill (rhs.begin(), rhs.end(), 0.0);

        auto stamp = [this] (int a, int b, double y) noexcept
        {
            if (a >= 0) gAt (a, a) += y;
            if (b >= 0) gAt (b, b) += y;
            if (a >= 0 && b >= 0) { gAt (a, b) -= y; gAt (b, a) -= y; }
        };

        for (const auto& r : res)
            stamp (r.a, r.b, 1.0 / r.ohms);
        if (! dc)
            for (const auto& c : caps)
                stamp (c.a, c.b, bdf3Lead * c.farads * sampleRate);
        else
            for (int n : dcLeaks)
                stamp (n, gnd, 1.0e-9);

        // Voltage sources: the inputs, then the supplies.
        for (int k = 0; k < P; ++k)
        {
            const int row = numNodes + k, n = inputs[(size_t) k];
            gAt (n, row) += 1.0;
            gAt (row, n) += 1.0;
            rAt (row, M + k) = 1.0;
        }
        for (int k = 0; k < NS; ++k)
        {
            const int row = numNodes + P + k, n = supplies[(size_t) k].node;
            gAt (n, row) += 1.0;
            gAt (row, n) += 1.0;
            rAt (row, R - 1) = supplies[(size_t) k].volts;
        }

        // Right-hand sides: capacitor history currents and the device currents.
        if (! dc)
            for (int k = 0; k < M; ++k)
            {
                const auto& c = caps[(size_t) k];
                if (c.a >= 0) rAt (c.a, k) += 1.0;
                if (c.b >= 0) rAt (c.b, k) -= 1.0;
            }
        for (int j = 0; j < Q; ++j)
            for (const auto& f : currents[(size_t) j])
            {
                if (f.a >= 0) rAt (f.a, M + P + j) -= f.k;
                if (f.b >= 0) rAt (f.b, M + P + j) += f.k;
            }

        if (! factorAndSolve())
            return false;

        const int cu = M, cz = M + P, c1 = R - 1;
        for (int k = 0; k < M; ++k)
        {
            const auto& c = caps[(size_t) k];
            if (dc)
            {
                for (int j = 0; j < P; ++j) Wu[(size_t) (k * P + j)] = diffRow (c.a, c.b, cu + j);
                for (int j = 0; j < Q; ++j) Wz[(size_t) (k * Q + j)] = diffRow (c.a, c.b, cz + j);
                w0[(size_t) k] = diffRow (c.a, c.b, c1);
                for (int j = 0; j < M; ++j) A[(size_t) (k * M + j)] = 0.0;
                for (int j = 0; j < P; ++j) B[(size_t) (k * P + j)] = 0.0;
                for (int j = 0; j < Q; ++j) C[(size_t) (k * Q + j)] = 0.0;
                x0[(size_t) k] = 0.0;
                continue;
            }
            for (int j = 0; j < M; ++j) A[(size_t) (k * M + j)] = diffRow (c.a, c.b, j);
            for (int j = 0; j < P; ++j) B[(size_t) (k * P + j)] = diffRow (c.a, c.b, cu + j);
            for (int j = 0; j < Q; ++j) C[(size_t) (k * Q + j)] = diffRow (c.a, c.b, cz + j);
            x0[(size_t) k] = diffRow (c.a, c.b, c1);
        }
        for (int i = 0; i < S; ++i)
        {
            const auto& p = senses[(size_t) i];
            for (int j = 0; j < M; ++j) Dx[(size_t) (i * M + j)] = dc ? 0.0 : diffRow (p.p, p.n, j);
            for (int j = 0; j < P; ++j) Du[(size_t) (i * P + j)] = diffRow (p.p, p.n, cu + j);
            for (int j = 0; j < Q; ++j) K[(size_t) (i * Q + j)]  = diffRow (p.p, p.n, cz + j);
            s0[(size_t) i] = diffRow (p.p, p.n, c1);
        }
        for (int i = 0; i < O; ++i)
        {
            const auto& p = probes[(size_t) i];
            for (int j = 0; j < M; ++j) Ex[(size_t) (i * M + j)] = dc ? 0.0 : diffRow (p.p, p.n, j);
            for (int j = 0; j < P; ++j) Eu[(size_t) (i * P + j)] = diffRow (p.p, p.n, cu + j);
            for (int j = 0; j < Q; ++j) F[(size_t) (i * Q + j)]  = diffRow (p.p, p.n, cz + j);
            y0[(size_t) i] = diffRow (p.p, p.n, c1);
        }
        return true;
    }

    /** LU with partial pivoting, then solves every right-hand side in place. */
    bool factorAndSolve() noexcept
    {
        for (int k = 0; k < W; ++k)
        {
            int best = k;
            double bestAbs = std::abs (gAt (k, k));
            for (int i = k + 1; i < W; ++i)
                if (std::abs (gAt (i, k)) > bestAbs)
                {
                    bestAbs = std::abs (gAt (i, k));
                    best = i;
                }
            if (! (bestAbs > 1.0e-300))
                return false;
            if (best != k)
            {
                for (int j = 0; j < W; ++j) std::swap (gAt (k, j), gAt (best, j));
                for (int j = 0; j < R; ++j) std::swap (rAt (k, j), rAt (best, j));
            }
            const double inv = 1.0 / gAt (k, k);
            for (int i = k + 1; i < W; ++i)
            {
                const double f = gAt (i, k) * inv;
                if (! (f < 0.0 || f > 0.0))
                    continue;   // nothing to eliminate in this row
                gAt (i, k) = f;
                for (int j = k + 1; j < W; ++j) gAt (i, j) -= f * gAt (k, j);
                for (int j = 0; j < R; ++j)     rAt (i, j) -= f * rAt (k, j);
            }
        }
        for (int i = W - 1; i >= 0; --i)
        {
            const double inv = 1.0 / gAt (i, i);
            for (int j = 0; j < R; ++j)
            {
                double acc = rAt (i, j);
                for (int k = i + 1; k < W; ++k)
                    acc -= gAt (i, k) * rAt (k, j);
                rAt (i, j) = acc * inv;
            }
        }
        for (double v : rhs)
            if (! std::isfinite (v))
                return false;
        return true;
    }

    std::vector<Res> res;
    std::vector<Cap> caps;
    std::vector<int> inputs;
    std::vector<Supply> supplies;
    std::vector<Pair> senses, probes;
    std::vector<std::vector<Flow>> currents;
    std::vector<int> dcLeaks;

    int numNodes = 0;
    int M = 0, P = 0, S = 0, Q = 0, O = 0, NS = 0, W = 0, R = 0;
    bool finalised = false;

    std::vector<double> g, rhs;
};
} // namespace bru::dk
