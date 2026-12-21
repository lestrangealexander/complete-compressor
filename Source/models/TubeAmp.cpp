// Complete Compressor — a tube line amplifier solved from its circuit
#include "TubeAmp.h"

#include <cstring>
#include <mutex>
#include <vector>

namespace cc
{
namespace
{
/** Root of an increasing function on [lo, hi] (Illinois false position, bisection-safe). */
template <typename Fn>
double solveIncreasing (Fn&& f, double lo, double hi, double tol = 1.0e-9, int maxIter = 80)
{
    double flo = f (lo), fhi = f (hi);
    for (int k = 0; k < 40 && flo > 0.0; ++k) { lo -= (hi - lo); flo = f (lo); }
    for (int k = 0; k < 40 && fhi < 0.0; ++k) { hi += (hi - lo); fhi = f (hi); }
    int side = 0;
    double x = 0.5 * (lo + hi);
    for (int it = 0; it < maxIter; ++it)
    {
        x = (lo * fhi - hi * flo) / (fhi - flo);
        if (! (x > lo && x < hi)) x = 0.5 * (lo + hi);
        const double fx = f (x);
        if (std::abs (fx) < tol || (hi - lo) < tol) break;
        if (fx > 0.0)
        {
            hi = x; fhi = fx;
            if (side == 1) flo *= 0.5;
            side = 1;
        }
        else
        {
            lo = x; flo = fx;
            if (side == -1) fhi *= 0.5;
            side = -1;
        }
    }
    return x;
}

/** The grid-to-cathode voltage once grid current flows through the source resistance: v + rs Ig(v) = raw. */
double clampedGrid (double raw, double rs)
{
    if (raw < -2.0) return raw;   // grid current below 1e-13 A here: nothing to solve
    return solveIncreasing ([raw, rs] (double v) { return v + rs * Triode::gridCurrent (v) - raw; }, raw - 2.0, raw + 0.01, 1.0e-12, 80);
}

struct Circuit
{
    const TubeAmpDesign& d;
    double beta = 0.0;
    // quiescent values
    double vpAq = 0.0, vkBq = 0.0, vpBq = 0.0, vk3q = 0.0, iq = 0.0;

    struct Point { double y, igB, iTotal; };

    /** First stage plate voltage for grid input x and feedback voltage fb at its cathode. */
    double stageA (double x, double fb, double& ia) const
    {
        const double rs = d.rSource1;
        ia = solveIncreasing ([&] (double i)
        {
            const double vk = i * d.rk1 + fb;
            const double vgk = clampedGrid (x - vk, rs);
            return i - d.v1.plateCurrent (d.supply - i * d.rp1 - vk, vgk);
        }, 0.0, d.supply / (d.rp1 + d.rk1), 1.0e-12);
        return d.supply - ia * d.rp1;
    }

    /** Second stage: grid at vAc (the first plate's swing) plus the bias shift; returns its plate voltage. */
    double stageB (double vAc, double shift, double& ib, double& igB) const
    {
        const double rs = d.rp1 * 62.0e3 / (d.rp1 + 62.0e3);   // first plate's output resistance
        const double vgk = clampedGrid (vAc + shift - vkBq, rs);
        igB = Triode::gridCurrent (vgk);
        ib = solveIncreasing ([&] (double i) { return i - d.v2.plateCurrent (d.supply - i * d.rp2 - vkBq, vgk); },
                              0.0, d.supply / d.rp2, 1.0e-12);
        return d.supply - ib * d.rp2;
    }

    /** Cathode follower, DC-coupled from the second plate: its cathode voltage. */
    double stageC (double vg3, double& i3) const
    {
        const double vk = solveIncreasing ([&] (double v)
        {
            const double iLoad = v / d.rk3 + (v - vk3q) / d.rLoad;
            return iLoad - d.v3.plateCurrent (d.supply - v, vg3 - v);
        }, 0.0, vg3 + 5.0, 1.0e-9);
        i3 = vk / d.rk3 + (vk - vk3q) / d.rLoad;
        return vk;
    }

    /** Output (secondary volts, AC) for input x with feedback fb, and the currents. */
    Point open (double x, double fb, double shift) const
    {
        double ia, ib, igB, i3;
        const double vA = stageA (x, fb, ia);
        const double vB = stageB (vA - vpAq, shift, ib, igB);
        const double vk = stageC (vB, i3);
        return { d.turns * (vk - vk3q), igB, ia + ib + i3 };
    }

    void quiescent()
    {
        double ia, ib, igB, i3;
        vpAq = stageA (0.0, 0.0, ia);
        // the second stage's cathode bias: solve with its own current
        vkBq = solveIncreasing ([&] (double vk)
        {
            const double i = vk / d.rk2;
            return i - d.v2.plateCurrent (d.supply - i * d.rp2 - vk, -vk);
        }, 0.0, 5.0, 1.0e-10);
        vpBq = stageB (0.0, 0.0, ib, igB);
        vk3q = 0.0;
        vk3q = solveIncreasing ([&] (double v) { return v / d.rk3 - d.v3.plateCurrent (d.supply - v, vpBq - v); }, 0.0, vpBq + 5.0, 1.0e-9);
        stageC (vpBq, i3);
        iq = ia + ib + i3;
    }

    /** The closed loop: output y with y = open (x, beta y). */
    Point closed (double x, double shift, double guess) const
    {
        Point p {};
        const double y = solveIncreasing ([&] (double yy)
        {
            p = open (x, beta * yy, shift);
            return yy - p.y;
        }, guess - 2.0, guess + 2.0, 1.0e-9);
        p = open (x, beta * y, shift);
        p.y = y;
        return p;
    }
};
} // namespace

std::shared_ptr<const TubeAmp::Tables> TubeAmp::solve (const TubeAmpDesign& d)
{
    auto t = std::make_shared<Tables>();
    t->d = d;
    Circuit c { t->d };
    c.quiescent();

    // feedback for the closed-loop gain asked for
    const double h = 1.0e-4;
    const double aOl = (c.open (h, 0.0, 0.0).y - c.open (-h, 0.0, 0.0).y) / (2.0 * h);
    c.beta = aOl > d.closedLoopGain ? (aOl / d.closedLoopGain - 1.0) / aOl : 0.0;
    const double g0 = (c.closed (h, 0.0, 0.0).y - c.closed (-h, 0.0, 0.0).y) / (2.0 * h);
    t->g0 = g0;
    t->y0 = 11.0;

    constexpr int n = 1025;
    std::vector<double> us ((size_t) n), ys ((size_t) n), igs ((size_t) n), its ((size_t) n);
    for (int k = 0; k < kSlices; ++k)
    {
        const double shift = kMaxShift * k / (kSlices - 1);
        const double yDc = c.closed (0.0, shift, 0.0).y;   // the transformer passes no DC
        // from the middle outwards, each point starting from its neighbour
        const int mid = n / 2;
        auto solveAt = [&] (int i, double guess)
        {
            const double u = -kRange + 2.0 * kRange * i / (n - 1);
            const auto p = c.closed (u * t->y0 / g0, shift, guess);
            us[(size_t) i] = u;
            ys[(size_t) i] = p.y;
            igs[(size_t) i] = p.igB;
            its[(size_t) i] = p.iTotal - c.iq;
        };
        solveAt (mid, yDc);
        for (int i = mid + 1; i < n; ++i) solveAt (i, ys[(size_t) i - 1]);
        for (int i = mid - 1; i >= 0; --i) solveAt (i, ys[(size_t) i + 1]);
        auto interp = [&] (const std::vector<double>& v, double u)
        {
            const double p = (u + kRange) / (2.0 * kRange) * (n - 1);
            const int i = std::clamp ((int) p, 0, n - 2);
            const double f = std::clamp (p - i, 0.0, 1.0);
            return v[(size_t) i] + f * (v[(size_t) i + 1] - v[(size_t) i]);
        };
        if (k == 0)
        {
            // where grid current passes 10 nA (below that, at most 5 mV of shift could build up: inaudible)
            for (int i = mid; i < n; ++i) if (igs[(size_t) i] > 1.0e-8) { t->igOnHi = us[(size_t) i] - 2.0 * kRange / (n - 1); break; }
            for (int i = mid; i >= 0; --i) if (igs[(size_t) i] > 1.0e-8) { t->igOnLo = us[(size_t) i] + 2.0 * kRange / (n - 1); break; }
        }
        auto& s = t->slices[(size_t) k];
        const double y0 = t->y0;
        s.r.build ([&] (double u) { return (interp (ys, u) - yDc) / y0 - u; }, -kRange, kRange, n);
        s.ig.build ([&] (double u) { return interp (igs, u); }, -kRange, kRange, n);
        s.iSupply.build ([&] (double u) { return interp (its, u); }, -kRange, kRange, n);
    }
    return t;
}

void TubeAmp::build (const TubeAmpDesign& d)
{
    // every instance (and both slots) share the solved tables of a design
    static std::mutex m;
    static std::vector<std::shared_ptr<const Tables>> cache;
    std::lock_guard<std::mutex> lock (m);
    for (const auto& c : cache)
        if (std::memcmp (&c->d, &d, sizeof (TubeAmpDesign)) == 0) { tables = c; break; }
    if (tables == nullptr || std::memcmp (&tables->d, &d, sizeof (TubeAmpDesign)) != 0)
    {
        tables = solve (d);
        cache.push_back (tables);
    }
    y0 = tables->y0;
    g0 = tables->g0;
}

} // namespace cc
