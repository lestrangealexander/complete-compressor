// Complete Compressor — the 670
#include "M670.h"

namespace cc
{
namespace
{
    /** log(1 + e^x), without overflow. */
    inline double softplus (double x) noexcept
    {
        return x > 30.0 ? x : (x < -30.0 ? std::exp (x) : std::log1p (std::exp (x)));
    }

    constexpr double kFluxRef = 0.05;    // V-s: about +15 dBu at 20 Hz
    constexpr double kFluxVolts = 10.0;  // volts of error at the reference flux, per unit of `sat`

    /** A core's hysteresis state (-1 .. 1) after the flux moves by d (in switching widths). */
    inline double hysteresis (double h, double d) noexcept
    {
        const double a = std::abs (d);
        const double target = d >= 0.0 ? 1.0 : -1.0;
        const double k = a < 0.05 ? a * (1.0 - 0.5 * a) : 1.0 - std::exp (-a);
        return h + (target - h) * k;
    }

    constexpr int kGainPoints = 801;     // the gain table: control volts 0 .. 200
} // namespace

M670::M670() { computeConstants(); }

void M670::Chan::reset()
{
    inHp.reset(); scHp.reset(); outFir.reset();
    padOut.reset();
    vd = vkc = vdk = iLm = 0.0;
    inFlux = outFlux = inHyst = outHyst = inHystLp = outHystLp = 0.0;
    scDrive = vsSub = drivePrev = vdPrev = vkcPrev = 0.0;
    vsHist[0] = vsHist[1] = vsHist[2] = 0.0;
}

void M670::setTuning (const M670Tuning& t)
{
    tune = t;
    for (auto& d : firCache) d.rate = 0.0;
    computeConstants();
    prepare (rate, factor, quality, maxBlock);
}

void M670::prepareAll (double sessionRate, int maxSessionBlock)
{
    for (int q = kNumQualities - 1; q >= 0; --q)
    {
        const int ri = factorIndexFor (ModelId::M670, q, sessionRate);
        prepare (sessionRate * (double) (1 << ri), 1 << ri, q, maxSessionBlock << ri);
    }
}

M670::NetValues M670::netValues (int pos) noexcept
{
    // S102 with C109 (0.1 uF) and R137 (220k) always across the bridge: position 1 adds R141 68k and C113 2 uF,
    // 2 R138 470k and C113, 3 and 5 C111 4 uF, 4 C111 and C110 4 + 4 uF; 5 adds R139 100k + C110 8 uF as a
    // second path, 6 R139 + C110 and R140 100k + C112 20 uF to C113 (Raffensperger's Table 3, read against A-96039)
    switch (std::clamp (pos, 1, 6))
    {
        case 1:  return { 2.1e-6, 51.9e3, 0.0, 0.0, 0.0, 0.0 };
        case 2:  return { 2.1e-6, 149.9e3, 0.0, 0.0, 0.0, 0.0 };
        case 3:  return { 4.1e-6, 220.0e3, 0.0, 0.0, 0.0, 0.0 };
        case 4:  return { 8.1e-6, 220.0e3, 0.0, 0.0, 0.0, 0.0 };
        case 5:  return { 4.1e-6, 220.0e3, 100.0e3, 8.0e-6, 0.0, 0.0 };
        default: return { 2.1e-6, 220.0e3, 100.0e3, 8.0e-6, 100.0e3, 20.0e-6 };
    }
}

void M670::tube (double vgk, double vak, double& ia, double& gm, double& ga) const noexcept
{
    const double* w = tW;
    const double* imu = tImu;
    const int nt = (int) tg.size();
    ia = gm = ga = 0.0;
    for (int k = 0; k < nTube; ++k)
    {
        const double x = vgk + vak * imu[k];
        if (x <= tx0) continue;
        const double pos = (x - tx0) * tinv;
        const int i = (int) pos;
        double v, d;
        if (i >= nt - 1)
        {
            d = tgd[(size_t) nt - 1];
            v = tg[(size_t) nt - 1] + d * (x - (tx0 + (nt - 1) * tdx));
        }
        else
        {
            // cubic Hermite on the value and its slope
            const double t = pos - i, t2 = t * t, t3 = t2 * t;
            const double p0 = tg[(size_t) i], p1 = tg[(size_t) i + 1];
            const double m0 = tgd[(size_t) i] * tdx, m1 = tgd[(size_t) i + 1] * tdx;
            v = (2.0 * t3 - 3.0 * t2 + 1.0) * p0 + (t3 - 2.0 * t2 + t) * m0 + (3.0 * t2 - 2.0 * t3) * p1 + (t3 - t2) * m1;
            d = ((6.0 * t2 - 6.0 * t) * (p0 - p1) + (3.0 * t2 - 4.0 * t + 1.0) * m0 + (3.0 * t2 - 2.0 * t) * m1) * tinv;
        }
        ia += w[k] * v;
        gm += w[k] * d;
        ga += w[k] * d * imu[k];
    }
}

void M670::restPoint (double vControl, double& vk, double& ia, double& gain) const noexcept
{
    // the cathodes settle where R103 / R104 carry what the sections draw (no signal: the sides are equal)
    const double vg = tune.vBias - vControl;
    double x = vk = std::max (tune.vBal, 0.0);
    double gm = 0.0, ga = 0.0;
    for (int it = 0; it < 60; ++it)
    {
        tube (vg - x, tune.bPlus - x, ia, gm, ga);
        const double f = x - tune.vBal - tune.rk * tune.nSec * ia;
        const double df = 1.0 + tune.rk * tune.nSec * (gm + ga);
        const double step = f / df;
        x -= step;
        if (std::abs (step) < 1.0e-12) break;
    }
    vk = x;
    tube (vg - vk, tune.bPlus - vk, ia, gm, ga);
    // a small swing: each side's current moves by gm vg - ga vd / 2 (the cathodes held by C101), and T102's
    // primary turns the difference into vd
    const double gms = tune.nSec * gm, gas = tune.nSec * ga;
    const double vd = raa * gms / (1.0 + 0.5 * raa * gas);
    gain = vd / tune.outRatio;
}

double M670::softplusFast (double x) const noexcept
{
    if (x >= 40.0) return x;
    if (x <= spX0) return 0.0;
    const double pos = (x - spX0) * spInv;
    const int i = (int) pos;
    return spTab[(size_t) i] + (pos - i) * (spTab[(size_t) i + 1] - spTab[(size_t) i]);
}

double M670::softplusInt (double x) const noexcept
{
    if (x <= siX0) return 0.0;
    if (x >= siX1) return spIntTab.back() + 0.5 * (x * x - siX1 * siX1);
    const double pos = (x - siX0) * siInv;
    const int i = (int) pos;
    return spIntTab[(size_t) i] + (pos - i) * (spIntTab[(size_t) i + 1] - spIntTab[(size_t) i]);
}

void M670::computeConstants()
{
    {
        const double w[6] = { tune.tw1, tune.tw2, tune.tw3, tune.tw4, tune.tw5, tune.tw6 };
        const double mu[6] = { tune.tmu1, tune.tmu2, tune.tmu3, tune.tmu4, tune.tmu5, tune.tmu6 };
        nTube = 0;
        for (int k = 0; k < 6; ++k)
            if (w[k] > 0.0) { tW[nTube] = w[k]; tImu[nTube] = 1.0 / mu[k]; ++nTube; }
    }
    // softplus on a fine grid, and its integral (by Simpson on a finer one)
    {
        const int n = (int) std::lround ((40.0 - spX0) / spDx) + 2;
        spTab.resize ((size_t) n);
        for (int i = 0; i < n; ++i) spTab[(size_t) i] = softplus (spX0 + i * spDx);
        const int m = (int) std::lround ((siX1 - siX0) / siDx) + 1;
        spIntTab.assign ((size_t) m, 0.0);
        double acc = softplus (siX0);     // the tail below: e^x integrates to itself
        spIntTab[0] = acc;
        for (int i = 1; i < m; ++i)
        {
            const double a = siX0 + (i - 1) * siDx, b = a + siDx;
            acc += siDx / 6.0 * (softplus (a) + 4.0 * softplus (0.5 * (a + b)) + softplus (b));
            spIntTab[(size_t) i] = acc;
        }
    }

    // the tube's law on a grid (its slope exactly, for the Hermite pieces)
    const double s = tune.ts, ex = tune.tex;
    const double x1 = 160.0;
    const int nt = (int) std::lround ((x1 - tx0) / tdx) + 1;
    tinv = 1.0 / tdx;
    tg.assign ((size_t) nt, 0.0);
    tgd.assign ((size_t) nt, 0.0);
    for (int i = 0; i < nt; ++i)
    {
        const double x = tx0 + i * tdx;
        const double sp = s * softplus (x / s);
        const double sig = 1.0 / (1.0 + std::exp (-x / s));
        tg[(size_t) i] = std::pow (sp, ex);
        tgd[(size_t) i] = ex * std::pow (sp, ex - 1.0) * sig;
    }

    const double rl = tune.rLoad * tune.rSc / (tune.rLoad + tune.rSc);
    const double reflected = tune.outRatio * tune.outRatio * rl;
    raa = reflected * tune.rCore / (reflected + tune.rCore);

    gainTable.assign ((size_t) kGainPoints, 0.0);
    double vk = 0.0, ia = 0.0, g = 0.0;
    for (int i = 0; i < kGainPoints; ++i)
    {
        restPoint (i * gainDv, vk, ia, g);
        gainTable[(size_t) i] = g;
    }
    restPoint (0.0, vkRest, iRest, gRest);
    restDb = 20.0 * std::log10 (tune.inRatio * gRest);
}

double M670::gainAt (double v) const noexcept
{
    const double pos = std::max (0.0, v) / gainDv;
    const int i = (int) pos;
    if (i + 1 >= kGainPoints) return gainTable[(size_t) kGainPoints - 1];
    return gainTable[(size_t) i] + (pos - i) * (gainTable[(size_t) i + 1] - gainTable[(size_t) i]);
}

double M670::terminalGainDb (int inputPos) const noexcept
{
    return m670::inputDb (inputPos) + 20.0 * std::log10 (tune.inRatio * gRest);
}

double M670::phiAc (double knob) const noexcept
{
    // R115: a linear 100k per side, with R113 / R114 (24k) from its centre to ground: the lower half is the
    // two in parallel, so the first half of the rotation reaches only a quarter of the voltage
    const double th = std::clamp (knob / 10.0, 0.0, 1.0);
    const double half = 0.5 * tune.acPotR;
    const double lower = half * tune.acTapR / (half + tune.acTapR);
    const double vct = lower / (lower + half);
    return th <= 0.5 ? vct * th / 0.5 : vct + (1.0 - vct) * (th - 0.5) / 0.5;
}

double M670::phiDc (double knob) const noexcept
{
    const double t = std::clamp (knob / 10.0, 0.0, 1.0);
    return tune.phiCcw + (tune.phiCw - tune.phiCcw) * t;
}

void M670::prepare (double r, int f, int q, int block)
{
    rate = r;
    dt = 1.0 / rate;
    if (block > 0) maxBlock = block;
    factor = std::max (1, f);
    quality = q;
    glideK = 1.0 - std::exp (-1.0 / (rate * 0.005));
    constexpr int byQuality[3] = { 2, 3, 4 };
    subSteps = byQuality[std::clamp (quality, 0, 2)];
    ctlLp = Biquad::lowPass (20000.0, rate * subSteps, 0.7071);
    rebuildFilters();
    reset();
}

void M670::rebuildFilters()
{
    // T102 and what follows it roll the top off: linear-phase, in the model's delay budget
    outDelay = 8 * factor;
    FirDesign* hit = nullptr;
    for (auto& d : firCache)
        if (d.rate == rate && d.outDelay == outDelay) { hit = &d; break; }
    if (hit == nullptr)
    {
        for (auto& d : firCache)
            if (d.rate == 0.0) { hit = &d; break; }
        if (hit == nullptr) hit = &firCache[0];
        hit->rate = rate;
        hit->outDelay = outDelay;
        const double fc = tune.outLpHz, qq = tune.outLpQ;
        hit->out = linearPhaseFir ([fc, qq] (double fHz)
        {
            const double rr = fHz / fc;
            return 1.0 / std::sqrt ((1.0 - rr * rr) * (1.0 - rr * rr) + (rr / qq) * (rr / qq));
        }, outDelay, rate);
    }
    for (auto& c : ch)
    {
        c.inHp.setHighPass (tune.inHpHz, rate);
        c.scHp.prepare (rate, rate);
        if (maxBlock > capBlock) c.traj.assign ((size_t) maxBlock, 0.0f);
        c.outFir.setTaps (hit->out, std::max (maxBlock, capBlock));
        c.padOut.setLength (std::max (0, modelDelayFor (rate / factor) * factor - outDelay));
        c.trajDelay.setLength (std::max (0, modelDelayFor (rate / factor) * factor));
    }
    capBlock = std::max (capBlock, maxBlock);
}

void M670::reset()
{
    for (int c = 0; c < 2; ++c)
    {
        auto& s = ch[c];
        s.reset();
        // at rest: the cathodes where the standing current puts them, and the sides' difference in current
        // through T102's inductance (it passes no DC to the load)
        // at rest: the cathodes where the standing current puts them, C101 holding the sides' small difference,
        // and that difference through T102's inductance (it passes no DC to the load); solved, so nothing moves
        // when the audio starts
        {
            const M670Tuning& t = tune;
            const double up = t.nSec * (1.0 + t.imbalance), un = t.nSec * (1.0 - t.imbalance);
            double vkc = vkRest, vdk = 0.0, iP = 0.0, iN = 0.0;
            for (int it = 0; it < 60; ++it)
            {
                double gmP, gaP, gmN, gaN;
                const double kp = vkc + 0.5 * vdk, kn = vkc - 0.5 * vdk;
                tube (t.vBias - kp, t.bPlus - kp, iP, gmP, gaP);
                tube (t.vBias - kn, t.bPlus - kn, iN, gmN, gaN);
                iP *= up; gmP *= up; gaP *= up;
                iN *= un; gmN *= un; gaN *= un;
                const double f1 = vkc - t.vBal - 0.5 * t.rk * (iP + iN);
                const double f2 = vdk - t.rk * (iP - iN);
                const double j11 = 1.0 + 0.5 * t.rk * (gmP + gaP + gmN + gaN), j12 = 0.25 * t.rk * ((gmP + gaP) - (gmN + gaN));
                const double j21 = t.rk * ((gmP + gaP) - (gmN + gaN)), j22 = 1.0 + 0.5 * t.rk * (gmP + gaP + gmN + gaN);
                const double det = j11 * j22 - j12 * j21;
                const double d1 = (f1 * j22 - f2 * j12) / det, d2 = (j11 * f2 - j21 * f1) / det;
                vkc -= d1; vdk -= d2;
                if (std::abs (d1) + std::abs (d2) < 1.0e-12) break;
            }
            s.vkc = s.vkcPrev = vkc;
            s.vdk = vdk;
            s.iLm = 0.5 * (iP - iN);
        }
        net[c].reset();
        ctlZ[c][0] = ctlZ[c][1] = 0.0;
        vGrid[c] = 0.0;
        inDb[c] = inDb1[c] = inDbTarget[c];
        inLin[c] = std::pow (10.0, inDb[c] / 20.0) * tune.inRatio;
        phiA[c] = phiA1[c] = phiATarget[c];
        phiD[c] = phiD1[c] = phiDTarget[c];
        grDb[c] = 0.0f;
        const float st = staticGainDb (c);
        s.trajDelay.fill (st);
        std::fill (s.traj.begin(), s.traj.end(), st);
    }
}

float M670::staticGainDb (int c) const noexcept
{
    return (float) (inDbTarget[c & 1] + restDb);
}

void M670::setParams (const StereoParams& sp, const SharedParams& s)
{
    for (int c = 0; c < 2; ++c)
    {
        const auto& q = sp.ch[c];
        inDbTarget[c] = m670::inputDb ((int) std::lround (q[m670::Input]));
        acKnob[c] = std::clamp ((double) q[m670::Threshold], 0.0, 10.0);
        dcKnob[c] = std::clamp ((double) q[m670::DcThreshold], 0.0, 10.0);
        phiATarget[c] = phiAc (acKnob[c]);
        phiDTarget[c] = phiDc (dcKnob[c]);
        const int tp = std::clamp ((int) std::lround (q[m670::TimeConst]), 1, m670::kTimeSteps);
        if (tp != timePos[c])
        {
            // S102 puts its capacitors in with the control voltage on them (no jump in the gain)
            net[c].vu = net[c].vv = net[c].v;
            timePos[c] = tp;
        }
    }
    linked = s.linked;
    extKey = s.extKey;
    scHpfHz = s.scHpfHz;
    for (auto& c : ch) c.scHp.setCutoff (scHpfHz);
}

double M670::stageStep (Chan& s, double vg, double vControl) noexcept
{
    const M670Tuning& t = tune;
    // the grids: bias and control through T101's centre tap, the signal on each half of its secondary; a grid
    // that swings past its cathode draws current, which the secondary's resistance drops
    const double g0 = t.vBias - vControl;
    const double kp0 = s.vkc + 0.5 * s.vdk, km0 = s.vkc - 0.5 * s.vdk;
    const double igw = 1.0 / t.gridW;
    auto gridLimit = [this, &t, igw] (double u) { return u - t.gridDrop * t.gridW * softplusFast ((u - t.gridV0) * igw); };
    const double gp = kp0 + gridLimit (g0 + vg - kp0);
    const double gn = km0 + gridLimit (g0 - vg - km0);
    const double up = t.nSec * (1.0 + t.imbalance), un = t.nSec * (1.0 - t.imbalance);

    // the plate-to-plate voltage and the cathodes' mean, solved together (Newton): the cathodes carry the
    // sum of the sides' currents, T102's primary their difference (less its magnetizing current)
    // (starting from the last two samples' solutions, carried on)
    double vd = 2.0 * s.vd - s.vdPrev, vkc = 2.0 * s.vkc - s.vkcPrev, iP = 0.0, iN = 0.0;
    s.vdPrev = s.vd;
    s.vkcPrev = s.vkc;
    for (int it = 0; it < 12; ++it)
    {
        const double kp = vkc + 0.5 * s.vdk, kn = vkc - 0.5 * s.vdk;
        double gmP, gaP, gmN, gaN;
        tube (gp - kp, t.bPlus - 0.5 * vd - kp, iP, gmP, gaP);
        tube (gn - kn, t.bPlus + 0.5 * vd - kn, iN, gmN, gaN);
        iP *= up; gmP *= up; gaP *= up;
        iN *= un; gmN *= un; gaN *= un;
        const double f1 = vkc - t.vBal - 0.5 * t.rk * (iP + iN);
        const double f2 = vd - 0.5 * raa * (iP - iN) + raa * s.iLm;
        const double j11 = 1.0 + 0.5 * t.rk * (gmP + gaP + gmN + gaN);
        const double j12 = 0.25 * t.rk * (gaP - gaN);
        const double j21 = 0.5 * raa * ((gmP + gaP) - (gmN + gaN));
        const double j22 = 1.0 + 0.25 * raa * (gaP + gaN);
        const double det = j11 * j22 - j12 * j21;
        const double dk = (f1 * j22 - f2 * j12) / det;
        const double dd = (j11 * f2 - j21 * f1) / det;
        vkc = std::clamp (vkc - dk, t.vBal - 10.0, t.bPlus);
        vd = std::clamp (vd - dd, -2.0 * t.bPlus, 2.0 * t.bPlus);
        // (Newton converges quadratically: after a step this small what is left is of the order of its square)
        if (std::abs (dd) < 1.0e-4 && std::abs (dk) < 1.0e-5) break;
    }
    // C101 between the cathodes, and T102's inductance
    s.vdk += dt / t.cByp * (0.5 * (iP - iN) - s.vdk / (2.0 * t.rk));
    s.iLm += dt * vd / t.lm;
    s.vd = vd;
    s.vkc = vkc;
    return vd / t.outRatio;
}

double M670::bridgeDrive (double vs, double pA, double pD) const noexcept
{
    const M670Tuning& t = tune;
    // V105: a pair biased past cutoff by the DC THRESHOLD; what passes is the signal beyond it, either way
    const double vp = t.scK * pA * vs, iw = 1.0 / t.scW;
    const double s1 = t.scW * (softplusFast ((vp - pD) * iw) - softplusFast ((-vp - pD) * iw));
    // V106 and the 6973s into T104, which swing only so far
    double s2 = t.scAv * s1;
    const double z = s2 / t.scClip, z2 = z * z;
    s2 = s2 / std::sqrt (std::sqrt (1.0 + z2 * z2));
    return std::abs (s2);
}

double M670::bridgeCurrent (double d0, double d1, double vNet) const noexcept
{
    const M670Tuning& t = tune;
    // the germanium bridge into the network, through the driver's output resistance
    const double k = t.dLambda / (2.0 * t.dVd);
    const double u0 = k * (d0 - vNet) - t.dLambda, u1 = k * (d1 - vNet) - t.dLambda;
    if (u0 < -40.0 && u1 < -40.0) return 0.0;
    const double du = u1 - u0;
    const double sp = std::abs (du) > 1.0e-3 ? (softplusInt (u1) - softplusInt (u0)) / du : softplusFast (0.5 * (u0 + u1));
    const double iNom = 2.0 * t.dVd / (t.dLambda * t.rOut) * sp;
    return iNom < 1.0e-4 * t.iMax ? iNom : t.iMax * std::tanh (iNom / t.iMax);
}

void M670::process (float* const* io, const float* const* key, int numCh, int n) noexcept
{
    numCh = std::clamp (numCh, 1, 2);
    const double fluxLeak = 1.0 - 2.0 * kPi * 2.0 / rate, fluxStep = 1.0 / (rate * kFluxRef);
    const double inSatV = tune.inSat * kFluxVolts, outSatV = tune.outSat * kFluxVolts;
    const double inHw = 1.0 / tune.inHystW, outHw = 1.0 / tune.outHystW;
    const double hystLpK = 2.0 * kPi * 2.0 / rate;
    const bool useHp = ch[0].scHp.isActive() || ch[1].scHp.isActive(), useKey = extKey && key != nullptr;
    const bool link = linked && numCh == 2;
    NetValues nv[2] = { netValues (timePos[0]), netValues (timePos[1]) };

    for (int i = 0; i < n; ++i)
    {
        for (int c = 0; c < numCh; ++c)
        {
            if (std::abs (inDbTarget[c] - inDb[c]) > 1.0e-6 || std::abs (inDbTarget[c] - inDb1[c]) > 1.0e-6)
            {
                inDb1[c] += glideK * (inDbTarget[c] - inDb1[c]);
                inDb[c] += glideK * (inDb1[c] - inDb[c]);
                inLin[c] = std::pow (10.0, inDb[c] / 20.0) * tune.inRatio;
            }
            // the THRESHOLDs move as a knob turned briskly would (5 ms, two stages)
            phiA1[c] += glideK * (phiATarget[c] - phiA1[c]);
            phiA[c] += glideK * (phiA1[c] - phiA[c]);
            phiD1[c] += glideK * (phiDTarget[c] - phiD1[c]);
            phiD[c] += glideK * (phiD1[c] - phiD[c]);
        }

        for (int c = 0; c < numCh; ++c)
        {
            auto& s = ch[c];
            const int cc = link ? 0 : c;
            // T101 (flux: saturation and hysteresis; its error passes no DC), INPUT GAIN ahead of it
            double x = s.inHp.processD (io[c][i]);
            const double dIn = x * fluxStep;
            s.inFlux = s.inFlux * fluxLeak + dIn;
            s.inHyst = hysteresis (s.inHyst, dIn * inHw);
            const double fi = std::clamp (s.inFlux, -3.0, 3.0);
            const double ei = inSatV * fi * fi * fi + tune.inHystV * s.inHyst;
            s.inHystLp += hystLpK * (ei - s.inHystLp);
            x -= ei - s.inHystLp;
            const double vg = x * inLin[c];

            const double vc = forced >= 0.0 ? forced : vGrid[cc];
            double y = stageStep (s, vg, vc);

            // T102's core
            const double dOutF = y * fluxStep;
            s.outFlux = s.outFlux * fluxLeak + dOutF;
            s.outHyst = hysteresis (s.outHyst, dOutF * outHw);
            const double fo = std::clamp (s.outFlux, -3.0, 3.0);
            const double eo = outSatV * fo * fo * fo + tune.outHystV * s.outHyst;
            s.outHystLp += hystLpK * (eo - s.outHystLp);
            y -= eo - s.outHystLp;
            io[c][i] = (float) y;

            // the sidechain hears T102's secondary. The plug-in's high-pass works ahead of the stage (as in the
            // other models): the detector hears the stage's gain now on the filtered input
            double vs;
            if (useKey)
            {
                double k = key[c][i] * inLin[c];
                if (useHp) { s.scHp.step(); k = s.scHp.process (k); }
                vs = k * gRest;
            }
            else if (useHp)
            {
                s.scHp.step();
                vs = s.scHp.process (vg) * gainAt (vc);
            }
            else
                vs = y;
            s.vsHist[0] = s.vsHist[1];
            s.vsHist[1] = s.vsHist[2];
            s.vsHist[2] = vs;

            s.traj[(size_t) i] = s.trajDelay.process ((float) (inDb[c] + restDb));
        }

        // the bridges and the TIME CONSTANT networks, in sub-steps (linked: both bridges into one network, the two
        // networks in parallel); the grids get the network's voltage through the low-pass
        const int nNet = link ? 1 : numCh;
        const double hSub = dt / subSteps;
        for (int j = 1; j <= subSteps; ++j)
        {
            const double xq = (double) j / subSteps - 1.0;
            const double q0 = 0.5 * (xq + 1.0) * xq, q1 = -(xq + 2.0) * xq, q2 = 0.5 * (xq + 2.0) * (xq + 1.0);
            for (int c = 0; c < numCh; ++c)
            {
                auto& s = ch[c];
                const double vNew = q0 * s.vsHist[0] + q1 * s.vsHist[1] + q2 * s.vsHist[2];
                const double d = bridgeDrive (vNew, phiA[c], phiD[c]);
                s.scDrive = bridgeCurrent (s.drivePrev, d, net[link ? 0 : c].v);
                s.drivePrev = d;
            }
            for (int k = 0; k < nNet; ++k)
            {
                const NetValues& v = nv[k];
                Net& m = net[k];
                const double iIn = link ? 0.5 * (ch[0].scDrive + ch[1].scDrive) : ch[k].scDrive;
                const double iu = v.ru > 0.0 ? (m.v - m.vu) / v.ru : 0.0;
                const double iv = v.rv > 0.0 ? (m.v - m.vv) / v.rv : 0.0;
                m.v += hSub / v.ct * (iIn - m.v / v.rt - iu - iv);
                if (v.ru > 0.0) m.vu += hSub / v.cu * iu; else m.vu = m.v;
                if (v.rv > 0.0) m.vv += hSub / v.cv * iv; else m.vv = m.v;
                m.v = std::max (0.0, m.v);
                const double y = ctlLp.b0 * m.v + ctlZ[k][0];
                ctlZ[k][0] = ctlLp.b1 * m.v - ctlLp.a1 * y + ctlZ[k][1];
                ctlZ[k][1] = ctlLp.b2 * m.v - ctlLp.a2 * y;
                vGrid[k] = y;
            }
        }
        if (link) { net[1] = net[0]; vGrid[1] = vGrid[0]; }
    }

    for (int c = 0; c < numCh; ++c)
    {
        ch[c].outFir.process (io[c], n);
        ch[c].padOut.process (io[c], n);
        grDb[c] = std::max (0.0f, (float) (20.0 * std::log10 (gRest / std::max (1.0e-9, gainAt (vGrid[link ? 0 : c])))));
    }
    if (numCh == 1) grDb[1] = grDb[0];
}

} // namespace cc
