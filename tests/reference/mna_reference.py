#!/usr/bin/env python3
"""
Independent reference analysis for Bruise.

The whole pedal at transistor level, solved the plain SPICE way: one modified-nodal-analysis
system over every node of the circuit, Newton-Raphson with junction limiting, the DC operating
point by source stepping, small-signal AC from the circuit linearised at that point, and
transient analysis with the third-order backward differentiation formula (BDF3), like the
plugin: it is as accurate as the trapezoidal rule across the audio band at these rates, and it
damps the circuit's very fast modes (the discrete op-amps' MHz poles) instead of letting them
ring at the Nyquist frequency the way the trapezoidal rule does. It shares nothing with the
plugin's solver (Source/dsp/Dk.h and Pedal.h, which split the circuit into blocks and reduce
each to a DK state-space model) except the part values and the device equations, which are the
model itself.

    python3 mna_reference.py            # operating point, stage responses, published figures
    python3 mna_reference.py --header   # also writes tests/ReferenceData.h for the C++ tests

numpy only.
"""

import math
import os
import sys

import numpy as np

VT = 0.025852   # thermal voltage at 27 C

# ------------------------------------------------------------------------------------------
# Device models. These equations are mirrored exactly in Source/dsp/Devices.h.

JFET = dict(beta=20.0e-3, vto=-0.45, lam=0.004, vsm=0.02)          # 2SK880-GR (2SK117-GR class)
BJT = dict(Is=1.0e-14, bf=300.0, br=5.0, vaf=100.0)                # 2SC4117-GR / 2SA1587-GR
DIODE = dict(Is=2.52e-9, n=1.752)                                   # 1SS387 / 1SS362 (1N4148 class)
GATE = dict(Is=2.0e-14, n=1.0)       # JFET gate junctions, source and drain side lumped (see Circuit.J)

RON_ANALOG = 50.0      # TC7W66 analog switch, on
ROFF_ANALOG = 100.0e6  # ... and off
RON_JFET = 100.0       # 2SK879 JFET switches of the electronic bypass, on

EXP_LIM = 40.0


def limexp(x):
    """exp() continued linearly above EXP_LIM, so no iterate can overflow."""
    if x < EXP_LIM:
        e = math.exp(x)
        return e, e
    e = math.exp(EXP_LIM)
    return e * (1.0 + x - EXP_LIM), e


def softplus(x):
    """ln(1 + e^x) and its derivative, the logistic function."""
    if x > 30.0:
        return x + math.log1p(math.exp(-x)), 1.0 / (1.0 + math.exp(-x))
    e = math.exp(x)
    return math.log1p(e), e / (1.0 + e)


def jfet_id(vgs, vds, m=JFET):
    """n-channel JFET drain current (into the drain), Shichman-Hodges with a softplus-rounded
    pinch-off and channel-length modulation; symmetric in drain and source.
    Returns (id, d id / d vgs, d id / d vds)."""
    beta, vto, lam, vsm = m['beta'], m['vto'], m['lam'], m['vsm']
    if vds >= 0.0:
        vg, v, sgn = vgs, vds, 1.0
    else:
        vg, v, sgn = vgs - vds, -vds, -1.0
    sp, sig = softplus((vg - vto) / vsm)
    vov, dvov = vsm * sp, sig
    cl = 1.0 + lam * v
    if v < vov:
        i = beta * (2.0 * vov * v - v * v) * cl
        di_dvov = 2.0 * beta * v * cl
        di_dv = beta * ((2.0 * vov - 2.0 * v) * cl + (2.0 * vov * v - v * v) * lam)
    else:
        i = beta * vov * vov * cl
        di_dvov = 2.0 * beta * vov * cl
        di_dv = beta * vov * vov * lam
    di_dvg = di_dvov * dvov
    if sgn > 0.0:
        return i, di_dvg, di_dv
    return -i, -di_dvg, di_dvg + di_dv


def bjt_currents(vbe, vbc, m=BJT):
    """Ebers-Moll injection model with the Early effect on the forward transport current, NPN
    sense: z1 = Is (e^(vbe/Vt) - 1)(1 - vbc/Vaf), z2 = Is (e^(vbc/Vt) - 1),
    ic = z1 - z2 (1 + 1/br), ib = z1/bf + z2/br.
    Returns terminal currents into (c, b) and their derivatives wrt (vbe, vbc)."""
    Is, bf, br, vaf = m['Is'], m['bf'], m['br'], m['vaf']
    ef, def_ = limexp(vbe / VT)
    er, der = limexp(vbc / VT)
    early = 1.0 - vbc / vaf
    i_f, gf = Is * (ef - 1.0), Is * def_ / VT
    z1 = i_f * early
    dz1_dvbe, dz1_dvbc = gf * early, -i_f / vaf
    z2, dz2_dvbc = Is * (er - 1.0), Is * der / VT
    ic = z1 - z2 * (1.0 + 1.0 / br)
    ib = z1 / bf + z2 / br
    return (ic, ib,
            dz1_dvbe, dz1_dvbc - dz2_dvbc * (1.0 + 1.0 / br),   # d ic / d (vbe, vbc)
            dz1_dvbe / bf, dz1_dvbc / bf + dz2_dvbc / br)       # d ib / d (vbe, vbc)


def diode_string(v, nser, m=DIODE):
    """nser identical diodes in series, anode to cathode. Returns (i, di/dv)."""
    nvt = nser * m['n'] * VT
    e, de = limexp(v / nvt)
    return m['Is'] * (e - 1.0), m['Is'] * de / nvt


def pnjlim(vnew, vold, vt, vcrit):
    """SPICE junction voltage limiting."""
    if vnew > vcrit and abs(vnew - vold) > 2.0 * vt:
        if vold > 0.0:
            arg = 1.0 + (vnew - vold) / vt
            vnew = vold + vt * math.log(arg) if arg > 0.0 else vcrit
        else:
            vnew = vt * math.log(vnew / vt)
    return vnew


VCRIT_BJT = VT * math.log(VT / (math.sqrt(2.0) * BJT['Is']))

# ------------------------------------------------------------------------------------------
# Controls


TAPER_BASE = (1.0 / 0.15 - 1.0) ** 2   # makes the curve pass 15 % at mid-rotation


def taper_a(x):
    """Audio-taper pot: an exponential track, 15 % of the resistance at mid-rotation."""
    x = min(max(x, 0.0), 1.0)
    return (TAPER_BASE ** x - 1.0) / (TAPER_BASE - 1.0)


POT_END = {250e3: 100.0, 100e3: 10.0, 10e3: 10.0}   # residual track resistance at the ends


def pot_part(total, frac):
    return max(POT_END[total], frac * total)


# ------------------------------------------------------------------------------------------
# Circuit


class Circuit:
    def __init__(self):
        self.idx = {}
        self.res = []   # (a, b, ohms, name)
        self.caps = []  # (a, b, farads, name)
        self.vsrc = []  # (node, volts, name)
        self.jfets = []  # (d, g, s, name)
        self.bjts = []   # (c, b, e, pol, name)
        self.dstr = []   # (a, k, nser, name, model)

    def n(self, name):
        if name == '0':
            return -1
        if name not in self.idx:
            self.idx[name] = len(self.idx)
        return self.idx[name]

    def R(self, name, a, b, ohms):
        self.res.append((self.n(a), self.n(b), float(ohms), name))

    def C(self, name, a, b, farads):
        self.caps.append((self.n(a), self.n(b), float(farads), name))

    def V(self, name, a, volts):
        self.vsrc.append([self.n(a), float(volts), name])

    def J(self, name, d, g, s):
        """A JFET with its gate junctions: the source and drain sides lumped into one diode from
        gate to source. They only conduct when the gate is driven past the channel, which is then
        fully on, so both sides sit within millivolts of each other."""
        self.jfets.append((self.n(d), self.n(g), self.n(s), name))
        self.D(name + 'g', g, s, 1, GATE)

    def Q(self, name, c, b, e, pol):
        self.bjts.append((self.n(c), self.n(b), self.n(e), 1.0 if pol == 'npn' else -1.0, name))

    def D(self, name, a, k, nser, model=DIODE):
        self.dstr.append((self.n(a), self.n(k), nser, name, model))

    @property
    def size(self):
        return len(self.idx) + len(self.vsrc)


def build(mode='S', gain=0.5, tone=0.5, level=1.0, v8=8.0):
    """The pedal with the effect on, from the input jack to the output jack into a 1 Mohm load.
    mode 'S' = Standard, 'C' = Custom. Knobs are rotations 0..1."""
    cm = mode == 'C'
    sw = lambda on: RON_ANALOG if on else ROFF_ANALOG
    rg = pot_part(250e3, taper_a(gain))
    t = min(max(tone, 0.0), 1.0)
    a = taper_a(level)

    c = Circuit()
    c.V('V8', 'v8', v8)
    c.V('VB', 'vb', v8 / 2.0)       # R2 / R3 10k / 10k + C4 47u
    c.V('VBI', 'vbi', v8 / 2.0)     # R61 / R62 33k / 33k + C6 47u
    c.V('VIN', 'in', 0.0)

    # Input buffer: JFET follower with a transistor current sink
    c.R('R7', 'in', 'n1', 10e3)
    c.C('C8', 'n1', 'g5', 1e-6)
    c.C('C40', 'n1', 'g5', 1e-6)
    c.R('R8', 'g5', 'vbi', 1e6)
    c.C('C5', 'g5', '0', 150e-12)
    c.J('Q5', 'v8', 'g5', 's5')
    c.Q('Q23', 's5', 'b23', 'e23', 'npn')
    c.R('R63', 'e23', '0', 470.0)
    c.R('R60', 'v8', 'b23', 33e3)
    c.D('D13', 'b23', '0', 2)
    c.C('C9', 's5', 'n4', 10e-6)
    c.R('R10', 'n4', 'vb', 100e3)
    c.R('Q6', 'n4', 'n5', RON_JFET)
    c.R('R11', 'n5', 'vb', 100e3)
    c.C('C10', 'n5', 'g7', 100e-9)
    c.R('R12', 'g7', 'vb', 220e3)

    # Gain stage 1: discrete op-amp (JFET pair, PNP voltage amp), non-inverting
    c.J('Q7', 'd7', 'g7', 't1')
    c.J('Q8', 'v8', 'fb1', 't1')
    c.R('R14', 't1', '0', 4.7e3)
    c.R('R13', 'v8', 'd7', 2.2e3)
    c.Q('Q9', 'o1', 'd7', 'v8', 'pnp')
    c.C('C12', 'd7', 'o1', 47e-12)
    c.R('R17', 'o1', '0', 2.2e3)
    c.C('C11', 'o1', 'fb1', 47e-12)
    c.R('VR1A', 'o1', 'r16', rg)
    c.R('R16', 'r16', 'fb1', 22e3)
    c.R('R15', 'fb1', 'f1', 1.5e3)
    c.C('C2', 'f1', '0', 150e-9)

    # Interstage network and the clipping diodes
    c.C('C13', 'o1', 'x1', 220e-12)
    c.R('R19', 'x1', 'T', 330e3)
    c.R('R18', 'o1', 'y', 100e3)
    c.C('C14', 'y', 'T', 100e-9)
    c.C('C15', 'y', 'Z', 47e-9)
    c.R('R20', 'T', 'Z', 1e6)
    c.R('R21', 'Z', '0', 15e3)
    c.C('C7', 'T', 's2b', 1e-6)
    c.R('SW2B', 's2b', 's2bp', sw(cm))
    c.R('R42', 's2bp', 'w', 10e3)
    c.R('R43', 'w', 'vb', 1e6)
    c.R('SW2A', 'w', 's2a', sw(cm))
    c.C('C29', 's2a', 'Z', 1e-6)
    c.D('D6D7', 'T', '0', 2)
    c.D('D5D4', '0', 'T', 2)
    c.C('C16', 'T', 'g10', 2.2e-9)
    c.C('C41', 'T', 's3b', 100e-9)
    c.R('SW3B', 's3b', 'g10', sw(cm))
    c.R('R22', 'g10', 'vb', 1e6)

    # Gain stage 2
    c.J('Q10', 'd10', 'g10', 't2')
    c.J('Q11', 'v8', 'fb2', 't2')
    c.R('R24', 't2', '0', 4.7e3)
    c.R('R23', 'v8', 'd10', 2.2e3)
    c.Q('Q12', 'o2', 'd10', 'v8', 'pnp')
    c.C('C18', 'd10', 'o2', 47e-12)
    c.R('R27', 'o2', '0', 2.2e3)
    c.C('C17', 'o2', 'fb2', 100e-12)
    c.R('VR1B', 'o2', 'r26', rg)
    c.R('R26', 'r26', 'fb2', 33e3)
    c.R('R25', 'fb2', 'f2', 2.2e3)
    c.C('C42', 'f2', '0', 1e-6)

    # Tone filter, tone and level pots
    c.R('R28', 'o2', 'P', 5.6e3)
    c.C('C19', 'o2', 'P', 6.8e-9)
    c.C('C20', 'P', '0', 5.6e-9)
    c.R('SW4A', 'P', 's4a', sw(cm))
    c.C('C43', 's4a', '0', 4.7e-9)
    c.C('C21', 'P', 'Q', 18e-9)
    c.R('SW4B', 'P', 's4b', sw(cm))
    c.C('C44', 's4b', 'Q', 22e-9)
    c.R('VR3a', 'Q', 'tw', pot_part(10e3, 1.0 - t))
    c.R('VR3b', 'tw', 'q1', pot_part(10e3, t))
    c.C('C22', 'q1', '0', 18e-9)
    c.R('VR2a', 'tw', 'lw', pot_part(100e3, 1.0 - a))
    c.R('VR2b', 'lw', '0', pot_part(100e3, a))
    c.C('C23', 'lw', 'g13', 47e-9)
    c.R('R29', 'g13', 'vb', 470e3)

    # Output stage: discrete op-amp with a current-sink output, gyrator bass boost
    c.J('Q13', 'd13', 'g13', 't3')
    c.J('Q14', 'v8', 'fb3', 't3')
    c.R('R31', 't3', '0', 5.6e3)
    c.R('R30', 'v8', 'd13', 2.7e3)
    c.Q('Q15', 'o3', 'd13', 'e15', 'pnp')
    c.R('R69', 'v8', 'e15', 100.0)
    c.C('C25', 'd13', 'c25', 220e-12)
    c.R('R68', 'c25', 'o3', 1e3)
    c.Q('Q25', 'o3', 'b25', 'e25', 'npn')
    c.R('R67', 'e25', '0', 330.0)
    c.R('R66', 'v8', 'b25', 15e3)
    c.D('D8', 'b25', '0', 2)
    c.R('R33', 'o3', 'fb3', 6.8e3)
    c.C('C24', 'o3', 'fb3', 2.2e-9)
    # Standard gyrator
    c.R('SW5B', 'fb3', 's5b', sw(not cm))
    c.C('C27', 's5b', 'S1', 56e-9)
    c.R('R35', 'S1', 'e24', 1.2e3)
    c.C('C45', 'S1', 'b24', 56e-9)
    c.R('R58', 'b24', 'vb', 470e3)
    c.Q('Q24', 'v8', 'b24', 'e24', 'npn')
    c.R('R59', 'e24', '0', 10e3)
    # Custom gyrator
    c.R('SW5A', 'fb3', 's5a', sw(cm))
    c.C('C26', 's5a', 'S2', 56e-9)
    c.R('R34', 'S2', 'e16', 820.0)
    c.C('C46', 'S2', 'b16', 68e-9)
    c.R('R37', 'b16', 'vb', 470e3)
    c.Q('Q16', 'v8', 'b16', 'e16', 'npn')
    c.R('R36', 'e16', '0', 10e3)

    # Output: bypass switch, emitter follower, output network, load
    c.C('C28', 'o3', 'n38', 10e-6)
    c.R('R38', 'n38', 'vb', 100e3)
    c.R('Q17', 'n38', 'n65', RON_JFET)
    c.R('R65', 'n65', 'vb', 100e3)
    c.C('C31', 'n65', 'b20', 10e-6)
    c.R('R39', 'b20', 'vb', 220e3)
    c.Q('Q20', 'v8', 'b20', 'e20', 'npn')
    c.R('R44', 'e20', '0', 10e3)
    c.C('C32', 'e20', 'n45', 10e-6)
    c.R('R45', 'n45', '0', 100e3)
    c.R('R46', 'n45', 'out', 1e3)
    c.R('RL', 'out', '0', 1e6)
    return c


# ------------------------------------------------------------------------------------------
# Solver


class Solver:
    def __init__(self, ckt):
        self.c = ckt
        self.N = len(ckt.idx)
        self.S = ckt.size
        self.G0 = np.zeros((self.S, self.S))
        for a, b, r, _ in ckt.res:
            self._stamp_g(self.G0, a, b, 1.0 / r)
        for k, (nd, _, _) in enumerate(ckt.vsrc):
            row = self.N + k
            self.G0[nd, row] += 1.0
            self.G0[row, nd] += 1.0
        self.Cm = np.zeros((self.S, self.S))
        for a, b, cap, _ in ckt.caps:
            self._stamp_g(self.Cm, a, b, cap)
        # junction memories for limiting
        self.jb = [[0.0, 0.0] for _ in ckt.bjts]
        self.jd = [0.0 for _ in ckt.dstr]

    @staticmethod
    def _stamp_g(M, a, b, g):
        if a >= 0:
            M[a, a] += g
        if b >= 0:
            M[b, b] += g
        if a >= 0 and b >= 0:
            M[a, b] -= g
            M[b, a] -= g

    @staticmethod
    def _v(x, n):
        return x[n] if n >= 0 else 0.0

    def _stamp_devices(self, x, J, rhs, limit=True, gmin=0.0):
        """Adds the linearised devices at iterate x to J and rhs (J x = rhs)."""
        v = self._v

        def add(r, col, g):
            if r >= 0 and col >= 0:
                J[r, col] += g

        def inj(r, i):
            if r >= 0:
                rhs[r] -= i

        # JFETs: current id into the drain, out of the source
        for d, g, s, _ in self.c.jfets:
            vgs = v(x, g) - v(x, s)
            vds = v(x, d) - v(x, s)
            i, gm, gds = jfet_id(vgs, vds)
            ieq = i - gm * vgs - gds * vds
            for r, sgn in ((d, 1.0), (s, -1.0)):
                add(r, g, sgn * gm)
                add(r, s, -sgn * (gm + gds))
                add(r, d, sgn * gds)
                inj(r, sgn * ieq)
        # BJTs
        for k, (cn, bn, en, pol, _) in enumerate(self.c.bjts):
            vbe = pol * (v(x, bn) - v(x, en))
            vbc = pol * (v(x, bn) - v(x, cn))
            if limit:
                vbe = pnjlim(vbe, self.jb[k][0], VT, VCRIT_BJT)
                vbc = pnjlim(vbc, self.jb[k][1], VT, VCRIT_BJT)
            self.jb[k] = [vbe, vbc]
            ic, ib, gcbe, gcbc, gbbe, gbbc = bjt_currents(vbe, vbc)
            # currents into terminals (NPN sense) times pol; linearised in the true node
            # voltages: vbe = pol (vb - ve), so d(pol * i)/d vb = pol * pol * g = g
            ie = -(ic + ib)
            gebe, gebc = -(gcbe + gbbe), -(gcbc + gbbc)
            for node, i0, g_be, g_bc in ((cn, ic, gcbe, gcbc), (bn, ib, gbbe, gbbc), (en, ie, gebe, gebc)):
                if node < 0:
                    continue
                # current INTO the device at this terminal = pol * i(vbe, vbc); it leaves the node
                ieq = pol * (i0 - g_be * vbe - g_bc * vbc)
                add(node, bn, g_be + g_bc)
                add(node, en, -g_be)
                add(node, cn, -g_bc)
                inj(node, ieq)
            if gmin > 0.0:
                self._stamp_g(J, bn, en, gmin)
                self._stamp_g(J, bn, cn, gmin)
        # diode strings
        for k, (an, kn, nser, _, model) in enumerate(self.c.dstr):
            vd = v(x, an) - v(x, kn)
            nvt = nser * model['n'] * VT
            if limit:
                vcrit = nvt * math.log(nvt / (math.sqrt(2.0) * model['Is']))
                vd = pnjlim(vd, self.jd[k], nvt, vcrit)
            self.jd[k] = vd
            i, gd = diode_string(vd, nser, model)
            gd += gmin
            ieq = i - gd * vd
            add(an, an, gd); add(an, kn, -gd); add(kn, an, -gd); add(kn, kn, gd)
            inj(an, ieq)
            inj(kn, -ieq)

    def device_report(self, x):
        out = {}
        v = self._v
        for d, g, s, name in self.c.jfets:
            out[name] = jfet_id(v(x, g) - v(x, s), v(x, d) - v(x, s))[0]
        for cn, bn, en, pol, name in self.c.bjts:
            r = bjt_currents(pol * (v(x, bn) - v(x, en)), pol * (v(x, bn) - v(x, cn)))
            out[name] = (pol * r[0], pol * r[1])
        for an, kn, nser, name, model in self.c.dstr:
            out[name] = diode_string(v(x, an) - v(x, kn), nser, model)[0]
        return out

    def newton(self, Gbase, rhs_base, x0, tol=1e-10, maxit=200, gmin=0.0):
        x = x0.copy()
        for it in range(maxit):
            J = Gbase.copy()
            rhs = rhs_base.copy()
            self._stamp_devices(x, J, rhs, limit=True, gmin=gmin)
            xn = np.linalg.solve(J, rhs)
            dx = np.max(np.abs(xn[:self.N] - x[:self.N]))
            x = xn
            if dx < tol and it > 0:
                return x, it + 1
        raise RuntimeError('Newton did not converge (last step %.3g V)' % dx)

    def dc(self):
        """Operating point by source stepping from all-zero, in steps of 5 % of the supplies,
        halved where Newton does not converge."""
        N, S = self.N, self.S
        x = np.zeros(S)
        G = self.G0.copy()
        for a, b, cap, _ in self.c.caps:          # tiny leak so floating cap nodes stay defined
            self._stamp_g(G, a, b, 1e-15)
        vfull = [vs[1] for vs in self.c.vsrc]
        lam, h = 0.0, 0.05
        while lam < 1.0:
            target = min(1.0, lam + h)
            rhs = np.zeros(S)
            for k, val in enumerate(vfull):
                rhs[N + k] = target * val
            memory = ([list(j) for j in self.jb], list(self.jd))
            try:
                x, _ = self.newton(G, rhs, x, tol=1e-10, maxit=300)
                lam = target
            except RuntimeError:
                self.jb, self.jd = memory
                h *= 0.5
                if h < 1e-4:
                    raise
        self.xdc = x
        return x

    def node(self, x, name):
        n = self.c.idx[name]
        return x[n]

    # -------------------------------------------------------------------- small signal
    def linearised(self, x):
        J = self.G0.copy()
        rhs = np.zeros(self.S)
        self._stamp_devices(x, J, rhs, limit=False)
        return J

    def ac(self, freqs, probes, x=None, fs=None, method='bdf3'):
        """Small-signal transfer from the input jack to each probe (complex). With fs set, the
        exact response of the discretisation at that rate: every capacitor's admittance s C
        becomes C fs (11/6 - 3/z + 3/2 z^-2 - 1/3 z^-3) for 'bdf3', C fs (3/2 - 2/z + 1/2 z^-2)
        for 'bdf2', or the bilinear map for 'trap'."""
        x = self.xdc if x is None else x
        J = self.linearised(x)
        kin = [k for k, vs in enumerate(self.c.vsrc) if vs[2] == 'VIN'][0]
        b = np.zeros(self.S, dtype=complex)
        b[self.N + kin] = 1.0
        out = {p: [] for p in probes}
        for f in freqs:
            w = 2 * math.pi * f
            if fs is None:
                s = 1j * w
            elif method == 'trap':
                s = 1j * 2.0 * fs * math.tan(w / (2.0 * fs))
            elif method == 'bdf2':
                zi = np.exp(-1j * w / fs)
                s = fs * (1.5 - 2.0 * zi + 0.5 * zi * zi)
            else:
                zi = np.exp(-1j * w / fs)
                s = fs * (11.0 / 6.0 - 3.0 * zi + 1.5 * zi * zi - zi ** 3 / 3.0)
            sol = np.linalg.solve(J + s * self.Cm, b)
            for p in probes:
                if isinstance(p, tuple):
                    out[p].append(sol[self.c.idx[p[0]]] / sol[self.c.idx[p[1]]])
                else:
                    out[p].append(sol[self.c.idx[p]])
        return {p: np.array(v) for p, v in out.items()}

    # -------------------------------------------------------------------- transient
    def transient(self, vin, fs, probes, x0=None, method='bdf3'):
        """Integration from the operating point: 'bdf3' (the plugin's method), 'bdf2' or the
        trapezoidal rule ('trap'). vin: input samples (volts at the jack, AC).
        Returns {probe: samples}."""
        N, S = self.N, self.S
        x = (self.xdc if x0 is None else x0).copy()
        T = 1.0 / fs
        caps = self.c.caps
        capv = np.array([cap for _, _, cap, _ in caps])
        lead = {'bdf3': 11.0 / 6.0, 'bdf2': 1.5, 'trap': 2.0}[method]
        G = self.G0.copy()
        for a, b, cap, _ in caps:
            self._stamp_g(G, a, b, lead * cap / T)
        gc = lead * capv / T
        v = self._v
        v1 = np.array([v(x, a) - v(x, b) for a, b, _, _ in caps])   # capacitor voltages, last sample
        v2 = v1.copy()                                                 # ... the one before
        v3 = v1.copy()                                                 # ... and the one before that
        ic = np.zeros(len(caps))                                       # capacitor currents (trap)
        kin = [k for k, vs in enumerate(self.c.vsrc) if vs[2] == 'VIN'][0]
        rhs0 = np.zeros(S)
        for k, vs in enumerate(self.c.vsrc):
            rhs0[N + k] = vs[1]
        pidx = {p: self.c.idx[p] for p in probes}
        out = {p: np.zeros(len(vin)) for p in probes}
        iters = 0
        for n, u in enumerate(vin):
            rhs = rhs0.copy()
            rhs[N + kin] = u
            if method == 'bdf3':
                hist = capv / T * (3.0 * v1 - 1.5 * v2 + v3 / 3.0)
            elif method == 'bdf2':
                hist = capv / T * (2.0 * v1 - 0.5 * v2)
            else:
                hist = gc * v1 + ic
            for k, (a, b, _, _) in enumerate(caps):
                if a >= 0:
                    rhs[a] += hist[k]
                if b >= 0:
                    rhs[b] -= hist[k]
            x, it = self.newton(G, rhs, x, tol=1e-9, maxit=100)
            iters += it
            vn = np.array([v(x, a) - v(x, b) for a, b, _, _ in caps])
            if method == 'trap':
                ic = gc * (vn - v1) - ic
            v3 = v2
            v2 = v1
            v1 = vn
            for p, i in pidx.items():
                out[p][n] = x[i]
        self.last_iters = iters / max(1, len(vin))
        return out


# ------------------------------------------------------------------------------------------
# Reports


def db(x):
    return 20.0 * np.log10(np.maximum(np.abs(x), 1e-30))


def operating_point(mode='S'):
    s = Solver(build(mode))
    x = s.dc()
    names = ['s5', 'b23', 'e23', 'g7', 't1', 'd7', 'o1', 'fb1', 'T', 'g10', 't2', 'd10', 'o2', 'fb2',
             'P', 'Q', 'g13', 't3', 'd13', 'e15', 'o3', 'fb3', 'b25', 'e25', 'S1', 'b24', 'e24',
             'b20', 'e20', 'out']
    return s, x, {nm: s.node(x, nm) for nm in names}


# Figures read off the reverse-engineered analyses of the circuit (kanengomibako.github.io,
# pages on the original two-knob pedal and on its two-mode reissue) and from his measurement of
# a real unit. (description, published dB, tolerance dB)
PUBLISHED = [
    ('stage 1 gain, gain knob min (plateau)', 23.8, 1.0),
    ('stage 1 gain, gain knob noon (plateau)', 31.5, 1.0),
    ('stage 1 gain, gain knob max (plateau)', 43.0, 1.0),
    ('stage 2 gain, gain knob min (plateau)', 24.0, 1.0),
    ('stage 2 gain, gain knob noon (plateau)', 30.0, 1.0),
    ('stage 2 gain, gain knob max (plateau)', 40.8, 1.0),
    ('output stage bass peak, Standard', 5.5, 1.0),
    ('output stage bass peak frequency, Standard (Hz)', 120.0, 15.0),
    ('output stage bass peak frequency, Custom (Hz)', 130.0, 15.0),
    ('diode node vs stage 1, Standard, 20 Hz', -2.0, 1.0),
    ('diode node vs stage 1, Standard, 100 Hz', -10.0, 1.0),
    ('diode node vs stage 1, Standard, 1 kHz', -17.0, 1.0),
    ('diode node vs stage 1, Standard, 10 kHz', -16.0, 1.0),
    ('diode node vs stage 1, Custom, 100 Hz', -15.0, 1.0),
    ('diode node vs stage 1, Custom, 1 kHz', -16.5, 1.0),
    ('overall, Standard, gain/tone noon, 125 Hz vs 1 kHz', 31.8 - 35.6, 1.0),
    ('overall, Standard, gain/tone noon, 10 kHz vs 1 kHz', 34.3 - 35.6, 1.0),
    ('overall, Standard, gain/tone noon, 20 kHz vs 1 kHz', 31.6 - 35.6, 1.0),
    ('overall, Custom, gain/tone noon, 140 Hz vs 700 Hz', 33.4 - 37.3, 1.0),
    ('overall, Custom, gain/tone noon, 10 kHz vs 700 Hz', 32.0 - 37.3, 1.0),
    ('overall, Custom, gain/tone noon, 20 kHz vs 700 Hz', 29.0 - 37.3, 1.0),
    ('overall, Custom minus Standard at 700 Hz', 37.3 - 35.2, 1.0),
    ('measured unit: gain knob min to max at 1 kHz', 35.0, 2.0),
    ('measured unit: 10 kHz vs 1 kHz at max gain', -9.0, 1.5),
    ('measured unit: 10 kHz vs 1 kHz at min gain', -0.7, 1.0),
]


def response(mode, gain, tone, level, freqs, probes, fs=None):
    s = Solver(build(mode, gain=gain, tone=tone, level=level))
    s.dc()
    return s.ac(freqs, probes, fs=fs)


def published_values():
    """The model's value for every PUBLISHED row, in the same order."""
    fine = list(np.logspace(np.log10(20), np.log10(20000), 241))
    vals = []
    st1 = [np.max(db(response('S', g, 0.5, 1.0, fine, [('o1', 'g7')])[('o1', 'g7')])) for g in (0, 0.5, 1)]
    st2 = [np.max(db(response('S', g, 0.5, 1.0, fine, [('o2', 'g10')])[('o2', 'g10')])) for g in (0, 0.5, 1)]
    vals += st1 + st2
    lowf = list(np.linspace(60, 300, 241))
    fs_ = db(response('S', 0.5, 0.5, 1.0, lowf, [('o3', 'g13')])[('o3', 'g13')])
    fc_ = db(response('C', 0.5, 0.5, 1.0, lowf, [('o3', 'g13')])[('o3', 'g13')])
    vals += [float(np.max(fs_)), lowf[int(np.argmax(fs_))], lowf[int(np.argmax(fc_))]]
    ts = db(response('S', 0.5, 0.5, 1.0, [20, 100, 1000, 10000], [('T', 'o1')])[('T', 'o1')])
    tc = db(response('C', 0.5, 0.5, 1.0, [100, 1000], [('T', 'o1')])[('T', 'o1')])
    vals += list(ts) + list(tc)
    os_ = db(response('S', 0.5, 0.5, 1.0, [125, 700, 1000, 10000, 20000], ['out'])['out'])
    oc_ = db(response('C', 0.5, 0.5, 1.0, [140, 700, 10000, 20000], ['out'])['out'])
    vals += [os_[0] - os_[2], os_[3] - os_[2], os_[4] - os_[2],
             oc_[0] - oc_[1], oc_[2] - oc_[1], oc_[3] - oc_[1], oc_[1] - os_[1]]
    g0 = db(response('S', 0.0, 0.5, 1.0, [1000, 10000], ['out'])['out'])
    g1 = db(response('S', 1.0, 0.5, 1.0, [1000, 10000], ['out'])['out'])
    vals += [g1[0] - g0[0], g1[1] - g1[0], g0[1] - g0[0]]
    return [float(v) for v in vals]


# Small-signal table for the plugin tests: response from the input jack to the output jack of
# the BDF3 discretisation at 192 kHz, and of the analog circuit at the same frequencies.
AC_FS = 192000.0
AC_FREQS = [30, 60, 120, 250, 500, 1000, 2000, 4000, 8000, 16000]
AC_CASES = [('S', 0.0, 0.5, 1.0), ('S', 0.5, 0.5, 1.0), ('S', 1.0, 0.5, 1.0), ('S', 0.5, 0.0, 1.0),
            ('S', 0.5, 1.0, 1.0), ('S', 0.5, 0.5, 0.25), ('C', 0.0, 0.5, 1.0), ('C', 0.5, 0.5, 1.0),
            ('C', 1.0, 0.5, 1.0), ('C', 0.5, 0.0, 1.0), ('C', 0.5, 1.0, 1.0)]

# Large-signal cases: (mode, gain, tone, level, kind, f1, a1, f2, a2, tau, seconds)
# kind 0: a1 sin(2 pi f1 t) + a2 sin(2 pi f2 t) with a 2 ms raised-cosine fade-in
# kind 1: pluck, a1 * sum_h sin(2 pi h f1 t) / h for h = 1..6, decaying with tau, 1 ms fade-in
TRAN_FS = 192000.0
TRAN_CASES = [
    ('S', 0.5, 0.5, 0.5, 0, 1000.0, 0.05, 0.0, 0.0, 0.0, 0.020),
    ('S', 1.0, 0.7, 0.4, 0, 220.0, 0.3, 0.0, 0.0, 0.0, 0.030),
    ('C', 0.5, 0.3, 0.7, 0, 110.0, 0.2, 165.0, 0.14, 0.0, 0.040),
    ('S', 0.0, 0.5, 1.0, 0, 1000.0, 1.0, 0.0, 0.0, 0.0, 0.020),
    ('C', 1.0, 1.0, 1.0, 0, 82.41, 1.0, 0.0, 0.0, 0.0, 0.040),
    ('S', 0.3, 0.5, 0.8, 1, 196.0, 0.5, 0.0, 0.0, 0.1, 0.040),
    ('C', 0.2, 0.6, 0.6, 0, 2000.0, 0.02, 0.0, 0.0, 0.0, 0.010),
    ('S', 0.7, 0.4, 0.6, 0, 440.0, 2.0, 0.0, 0.0, 0.0, 0.020),
    ('S', 0.5, 0.5, 0.7, 0, 110.0, 6.0, 0.0, 0.0, 0.0, 0.040),
]
TRAN_KEEP_SECONDS = 0.005   # the last 5 ms of each case are stored
TRAN_STEP = 4               # every 4th sample


def raised_cosine(t, length):
    return np.where(t < length, 0.5 - 0.5 * np.cos(np.pi * np.minimum(t, length) / length), 1.0)


def input_signal(case, fs):
    mode, g, t_, l, kind, f1, a1, f2, a2, tau, secs = case
    n = int(round(secs * fs))
    t = np.arange(n) / fs
    if kind == 0:
        return (a1 * np.sin(2 * np.pi * f1 * t) + a2 * np.sin(2 * np.pi * f2 * t)) * raised_cosine(t, 0.002)
    x = sum(np.sin(2 * np.pi * h * f1 * t) / h for h in range(1, 7))
    return a1 * x * np.exp(-t / tau) * raised_cosine(t, 0.001)


def run_case(case, fs=TRAN_FS, probes=('out',), method='bdf3'):
    mode, g, t_, l = case[:4]
    s = Solver(build(mode, gain=g, tone=t_, level=l))
    s.dc()
    vin = input_signal(case, fs)
    return s.transient(vin, fs, list(probes), method=method), s


def harmonics(y, fs, f0, count=7):
    """Amplitudes of the first harmonics over a whole number of periods at the end of y."""
    per = fs / f0
    nper = max(1, int((len(y) * 0.25) // per))
    n = int(round(nper * per))
    seg = y[-n:]
    t = np.arange(n) / fs
    return [abs(2.0 / n * np.sum(seg * np.exp(-2j * np.pi * h * f0 * t))) for h in range(1, count + 1)]


def fmt(v):
    return repr(float(v))


def write_header(path, dc, pub, ac, tran):
    L = []
    L.append('#pragma once')
    L.append('')
    L.append('// Generated by tests/reference/mna_reference.py --header from the independent transistor-level')
    L.append('// analysis of the whole circuit. Do not edit by hand.')
    L.append('')
    L.append('namespace bru::ref')
    L.append('{')
    L.append('struct DcPoint { const char* node; double volts; };')
    L.append('inline constexpr DcPoint dcStandard[] = {')
    for k, v in dc.items():
        L.append('    { "%s", %s },' % (k, fmt(v)))
    L.append('};')
    L.append('')
    L.append('struct Published { const char* what; double published, tolerance, model; };')
    L.append('inline constexpr Published published[] = {')
    for (what, p, tol), m in zip(PUBLISHED, pub):
        L.append('    { "%s", %s, %s, %s },' % (what, fmt(p), fmt(tol), fmt(m)))
    L.append('};')
    L.append('')
    L.append('inline constexpr double acSampleRate = %s;' % fmt(AC_FS))
    L.append('inline constexpr double acFreqs[] = { %s };' % ', '.join(fmt(f) for f in AC_FREQS))
    L.append('struct AcCase { char mode; double gain, tone, level; double db[%d], dbAnalog[%d]; };'
             % (len(AC_FREQS), len(AC_FREQS)))
    L.append('inline constexpr AcCase acCases[] = {')
    for case, (row, analog) in zip(AC_CASES, ac):
        L.append("    { '%s', %s, %s, %s," % (case[0], fmt(case[1]), fmt(case[2]), fmt(case[3])))
        L.append('      { %s },' % ', '.join('%.6f' % v for v in row))
        L.append('      { %s } },' % ', '.join('%.6f' % v for v in analog))
    L.append('};')
    L.append('')
    L.append('inline constexpr double tranSampleRate = %s;' % fmt(TRAN_FS))
    L.append('inline constexpr int tranStep = %d;' % TRAN_STEP)
    for i, (case, (first, ys)) in enumerate(zip(TRAN_CASES, tran)):
        L.append('inline constexpr double tranOut%d[] = {' % i)
        for k in range(0, len(ys), 6):
            L.append('    ' + ', '.join('%.9e' % v for v in ys[k:k + 6]) + ',')
        L.append('};')
    L.append('struct TranCase { char mode; double gain, tone, level; int kind; double f1, a1, f2, a2, tau, seconds;')
    L.append('                  int firstSample, count; const double* out; };')
    L.append('inline constexpr TranCase tranCases[] = {')
    for i, (case, (first, ys)) in enumerate(zip(TRAN_CASES, tran)):
        mode, g, t_, l, kind, f1, a1, f2, a2, tau, secs = case
        L.append("    { '%s', %s, %s, %s, %d, %s, %s, %s, %s, %s, %s, %d, %d, tranOut%d }," % (
            mode, fmt(g), fmt(t_), fmt(l), kind, fmt(f1), fmt(a1), fmt(f2), fmt(a2), fmt(tau), fmt(secs),
            first, len(ys), i))
    L.append('};')
    L.append('} // namespace bru::ref')
    L.append('')
    open(path, 'w').write('\n'.join(L))


def main():
    np.set_printoptions(linewidth=140)
    header = '--header' in sys.argv
    print('== DC operating point (Standard) ==')
    s, x, op = operating_point('S')
    for k, val in op.items():
        print('  %-5s %8.4f V' % (k, val))
    dev = s.device_report(x)
    for k in ('Q5', 'Q7', 'Q8', 'Q13', 'Q14'):
        print('  %-4s Id = %.4f mA' % (k, dev[k] * 1e3))
    for k in ('Q9', 'Q15', 'Q23', 'Q25', 'Q24', 'Q20'):
        print('  %-4s Ic = %.4f mA  Ib = %.3f uA' % (k, dev[k][0] * 1e3, dev[k][1] * 1e6))

    freqs = [20, 50, 100, 120, 130, 150, 200, 300, 500, 700, 1000, 2000, 3000, 5000, 10000, 20000]
    for mode in 'SC':
        print('\n== Stage responses, %s, tone noon, level max ==' % ('Standard' if mode == 'S' else 'Custom'))
        print('   f         ' + ' '.join('%7d' % f for f in freqs))
        for g in (0.0, 0.5, 1.0):
            r = response(mode, g, 0.5, 1.0, freqs,
                         [('o1', 'g7'), ('T', 'o1'), ('o2', 'g10'), ('o3', 'g13'), 'out'])
            for p, lab in ((('o1', 'g7'), 'stage1'), (('T', 'o1'), 'diodes'), (('o2', 'g10'), 'stage2'),
                           (('o3', 'g13'), 'output'), ('out', 'total')):
                print('   g%.1f %-6s ' % (g, lab) + ' '.join('%7.2f' % v for v in db(r[p])))

    print('\n== Against the published figures ==')
    pub = published_values()
    worst = 0.0
    for (what, p, tol), m in zip(PUBLISHED, pub):
        ok = abs(m - p) <= tol
        worst = max(worst, abs(m - p) / tol)
        print('  %-52s published %7.1f  model %7.2f  %s' % (what, p, m, 'ok' if ok else 'OFF'))
    print('  worst deviation: %.2f of the tolerance' % worst)

    ac = None
    tran = None
    if header:
        print('\n== Small-signal table at %.0f Hz ==' % AC_FS)
        ac = []
        for case in AC_CASES:
            r = response(case[0], case[1], case[2], case[3], AC_FREQS, ['out'], fs=AC_FS)
            row = list(db(r['out']))
            analog = list(db(response(case[0], case[1], case[2], case[3], AC_FREQS, ['out'])['out']))
            ac.append((row, analog))
            print('  %s g%.2f t%.2f l%.2f: ' % case + ' '.join('%7.2f' % v for v in row)
                  + '   (analog differs by at most %.3f dB)' % max(abs(a - b) for a, b in zip(row, analog)))
        print('\n== Large-signal cases at %.0f Hz ==' % TRAN_FS)
        tran = []
        for case in TRAN_CASES:
            out, sv = run_case(case)
            y = out['out']
            keep = int(round(TRAN_KEEP_SECONDS * TRAN_FS))
            first = len(y) - keep
            ys = y[first::TRAN_STEP]
            tran.append((first, ys))
            h = harmonics(y, TRAN_FS, case[5]) if case[4] == 0 and case[7] == 0.0 else None
            desc = ''
            if h:
                desc = 'H1 %.3f V, H2..H5 %s dBc' % (h[0], ' '.join('%.1f' % (20 * np.log10(max(v, 1e-12) / h[0])) for v in h[1:5]))
            print('  %s g%.1f t%.1f l%.1f in %.2f V: out peak %.3f V rms %.3f V %s (%.1f iterations/sample)' % (
                case[0], case[1], case[2], case[3], case[6], np.max(np.abs(y[first:])),
                np.sqrt(np.mean(y[first:] ** 2)), desc, sv.last_iters))
        path = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'ReferenceData.h')
        write_header(path, op, pub, ac, tran)
        print('\nwrote', os.path.normpath(path))


if __name__ == '__main__':
    main()
