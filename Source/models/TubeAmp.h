// Complete Compressor — a tube line amplifier solved from its circuit
//
// The LA2A's audio amplifier: a 12AX7 gain stage with the overall feedback returned to its cathode, a
// second 12AX7 voltage amplifier, a 12BH7 cathode follower, the output transformer. Each triode is the
// Koren model (published plate curves), with grid current once the grid goes positive; the operating
// points come from the plate and cathode resistors and the supply. The whole loop is solved offline, point
// by point, into a table of output against input (the feedback makes it one memoryless curve): that table
// is what the plugin plays, through first-order antiderivative anti-aliasing.
//
// What moves at run time, as in the circuit:
//  - bias shift: when the second stage's grid is driven positive, grid current charges its coupling
//    capacitor, biasing the stage colder until the charge leaks away through the grid resistor (tens of
//    ms). The curve is solved for a range of these shifts and blended.
//  - supply sag: the stages share one supply with the sidechain's 6AQ5; extra current drawn while the
//    amplifier is driven hard, or while the panel is driven hard, pulls the supply down through its
//    filter, and the amplifier's swing shrinks with it, then recovers (bloom).
//
// The design is solved once per process (every instance shares the tables).
#pragma once

#include "../engine/Dsp.h"

#include <array>
#include <memory>

namespace cc
{
struct Triode
{
    double mu, ex, kg1, kp, kvb;
    /** Plate current (A) for plate and grid voltages relative to the cathode. */
    double plateCurrent (double vpk, double vgk) const noexcept
    {
        if (vpk <= 0.0) return 0.0;
        const double e1 = vpk / kp * std::log1p (std::exp (std::min (60.0, kp * (1.0 / mu + vgk / std::sqrt (kvb + vpk * vpk)))));
        return e1 > 0.0 ? 2.0 * std::pow (e1, ex) / kg1 : 0.0;
    }
    /** Grid current (A) when the grid is driven positive of the cathode. */
    /** Grid current (A): the 3/2-power law above conduction, with the onset rounded the way a real grid's
        is (electrons leave the cathode with a spread of energies, so conduction fades in exponentially
        over a tenth of a volt or so rather than starting at a corner). */
    static double gridCurrent (double vgk) noexcept
    {
        constexpr double vt = 0.1;
        const double v = (vgk + 0.2) / vt;   // conduction starts a little before 0 V
        const double e = v > 30.0 ? v : (v < -40.0 ? 0.0 : std::log1p (std::exp (v)));
        const double s = vt * e;
        return 4.0e-4 * s * std::sqrt (s);
    }
};

struct TubeAmpDesign
{
    Triode v1 { 100.0, 1.4, 1060.0, 600.0, 300.0 };    // 12AX7 (Koren)
    Triode v2 { 100.0, 1.4, 1060.0, 600.0, 300.0 };    // 12AX7
    Triode v3 { 16.5, 1.35, 650.0, 120.0, 300.0 };     // 12BH7, both sections in parallel
    double supply = 280.0;              // V, at the plate loads
    double rp1 = 220.0e3, rk1 = 1.5e3;  // first stage: plate load, cathode (unbypassed: the feedback enters here)
    double rp2 = 220.0e3, rk2 = 1.5e3;  // second stage, cathode bypassed
    double rg2 = 470.0e3, cc2 = 0.1e-6; // second stage's grid resistor and coupling capacitor
    double rk3 = 18.0e3;                // cathode follower's cathode resistor (DC-coupled from the second plate)
    double rLoad = 22.0e3;              // the output transformer's primary as the follower sees it
    double turns = 0.2;                 // output transformer, primary to secondary
    double rSource1 = 25.0e3;           // what drives the first grid (the GAIN pot at its worst)
    double closedLoopGain = 171.0;      // the feedback is set for this (40 dB through the unit)
    double supplyR = 1.2e3, supplyTau = 0.06;   // sag: the supply's effective resistance (ohm) and filter (s)
};

class TubeAmp
{
public:
    static constexpr int kSlices = 7;          // bias shifts solved for, 0 .. kMaxShift
    static constexpr double kMaxShift = -9.0;  // V at the second grid
    static constexpr double kRange = 8.0;      // the table covers +-8 x the reference output

    /** Builds (or takes from the shared cache) the tables for a design. */
    void build (const TubeAmpDesign& d);

    double referenceVolts() const noexcept { return y0; }   // output volts the normalised curve is scaled by
    double smallSignalGain() const noexcept { return g0; }  // output volts per volt at the first grid

    struct State
    {
        double x = 0.0;            // the last input
        bool primed = false;
        int slice = 0;             // operating point: slices slice and slice + 1, blended by t; supply s
        double t = 0.0, s = 1.0, invS = 1.0;
        // the last input's integrals under the two slices, and the operating point they were read at:
        // while slice and s stay put, a moving blend t needs no second lookup
        double Fa = 0.0, Fb = 0.0, iga = 0.0, igb = 0.0;
        int cSlice = -1, gSlice = -1;
        bool cHasB = false;
        double igLo = -1.0e9, igHi = 1.0e9;   // inputs between these draw no grid current at this supply
        double cS = 0.0, gS = 0.0;
    };

    /** Residual of the normalised curve (u -> y / y0 - u), blended for the bias shift and scaled for sag,
        through ADAA. The operating point may move every sample. */
    float process (float u, State& st) const noexcept
    {
        const double x = u;
        const auto& a = tables->slices[(size_t) st.slice].r;
        const auto& b = tables->slices[(size_t) st.slice + 1].r;
        const auto p = a.locate (x * st.invS);
        const double Fa = a.integralAt (p), Fb = st.t > 0.0 ? b.integralAt (p) : 0.0;   // no shift: one slice
        const double s2 = st.s * st.s, wa = 1.0 - st.t, wb = st.t;
        double y;
        if (! st.primed)
        {
            y = st.s * (wa * a.valueAt (p) + wb * b.valueAt (p));
            st.primed = true;
        }
        else
        {
            if (st.cSlice != st.slice || st.cS != st.s || (st.t > 0.0 && ! st.cHasB))   // the previous input, read at the new point
            {
                const auto q = a.locate (st.x * st.invS);
                st.Fa = a.integralAt (q);
                st.Fb = b.integralAt (q);
            }
            const double d = x - st.x;
            if (std::abs (d) > 1.0e-6) y = s2 * (wa * (Fa - st.Fa) + wb * (Fb - st.Fb)) / d;
            else
            {
                const auto m = a.locate (0.5 * (x + st.x) * st.invS);
                y = st.s * (wa * a.valueAt (m) + wb * b.valueAt (m));
            }
        }
        st.x = x;
        st.Fa = Fa;
        st.Fb = Fb;
        st.cSlice = st.slice;
        st.cS = st.s;
        st.cHasB = st.t > 0.0;
        return (float) y;
    }

    /** Moves the bias shift (V at the second grid) and the supply (fraction of nominal) the curve is read at.
        Continuous: a stepped operating point would put its steps into the audio. */
    void setOperatingPoint (double shiftV, double supplyScale, State& st) const noexcept
    {
        const double q = std::clamp (shiftV / kMaxShift, 0.0, 1.0) * (kSlices - 1);
        const int i = std::min (kSlices - 2, (int) q);
        st.slice = i;
        st.t = q - i;
        const double s = std::clamp (supplyScale, 0.8, 1.05);
        if (s != st.s || st.igHi > 1.0e8)
        {
            st.s = s;
            st.invS = 1.0 / s;
            st.igLo = tables->igOnLo * s;
            st.igHi = tables->igOnHi * s;
        }
    }

    /** Grid current (A) averaged over the step from the state's last input to u: the pulse's charge is
        then the same wherever the samples fall on it (sampled at points, it would beat with the sample
        rate). Call before process() for the same input. */
    double gridCurrentAvg (double u, State& st) const noexcept
    {
        const double lo = st.igLo, hi = st.igHi, uPrev = st.x;
        if (u > lo && u < hi && uPrev > lo && uPrev < hi) { st.gSlice = -1; return 0.0; }
        const auto& a = tables->slices[(size_t) st.slice].ig;
        const auto& b = tables->slices[(size_t) st.slice + 1].ig;
        const auto p = a.locate (u * st.invS);
        const double ia = a.integralAt (p), ib = b.integralAt (p);
        if (st.gSlice != st.slice || st.gS != st.s)
        {
            const auto q = a.locate (uPrev * st.invS);
            st.iga = a.integralAt (q);
            st.igb = b.integralAt (q);
        }
        const double d = u - uPrev, wa = 1.0 - st.t, wb = st.t;
        double ig;
        if (std::abs (d) > 1.0e-5) ig = st.s * (wa * (ia - st.iga) + wb * (ib - st.igb)) / d;
        else
        {
            const auto m = a.locate (0.5 * (u + uPrev) * st.invS);
            ig = wa * a.valueAt (m) + wb * b.valueAt (m);
        }
        st.iga = ia;
        st.igb = ib;
        st.gSlice = st.slice;
        st.gS = st.s;
        return ig;
    }

    /** After switching to this amplifier (other tables): forget the cached integrals. */
    void reprime (State& st) const noexcept { st.cSlice = -1; st.gSlice = -1; }

    /** Grid current (A) into the second stage's coupling capacitor, for normalised input u. */
    double gridCurrent (double u, const State& st) const noexcept
    {
        if (u > tables->igOnLo * st.s && u < tables->igOnHi * st.s) return 0.0;   // no grid current this side of clipping
        const auto& a = tables->slices[(size_t) st.slice];
        const auto& b = tables->slices[(size_t) st.slice + 1];
        const double us = u / st.s;
        return (1.0 - st.t) * a.ig.value (us) + st.t * b.ig.value (us);
    }

    /** Supply current drawn above idle (A), for normalised input u (the cathode follower's class-A draw). */
    double extraCurrent (double u) const noexcept { return tables->slices[0].iSupply.value (u); }

    const TubeAmpDesign& design() const noexcept { return tables->d; }

private:

    struct Slice
    {
        AdaaCurve r;        // y / y0 - u
        AdaaCurve ig;       // second-stage grid current (A)
        AdaaCurve iSupply;  // supply current above idle (A)
    };
    struct Tables
    {
        TubeAmpDesign d;
        std::array<Slice, kSlices> slices;
        double y0 = 10.0, g0 = 171.0;
        double igOnLo = -kRange, igOnHi = kRange;   // inputs between these draw no grid current at any shift
    };
    static std::shared_ptr<const Tables> solve (const TubeAmpDesign& d);

    std::shared_ptr<const Tables> tables;
    double y0 = 10.0, g0 = 171.0;
};

} // namespace cc
