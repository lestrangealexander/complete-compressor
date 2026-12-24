// Complete Compressor — the 33609
#include "N33609.h"

namespace cc
{
namespace
{
    inline double softplus (double x) noexcept
    {
        return x > 30.0 ? x : (x < -30.0 ? std::exp (x) : std::log1p (std::exp (x)));
    }
    double softLimit (double z, double k) noexcept
    {
        return z / std::pow (1.0 + std::pow (std::abs (z), k), 1.0 / k);
    }

    constexpr double kFluxRef = 0.05;
    constexpr double kFluxVolts = 10.0;
    inline double hysteresis (double h, double d) noexcept
    {
        const double a = std::abs (d);
        const double target = d >= 0.0 ? 1.0 : -1.0;
        const double k = a < 0.05 ? a * (1.0 - 0.5 * a) : 1.0 - std::exp (-a);
        return h + (target - h) * k;
    }
    inline double dbuPeak (double dbu) noexcept { return 0.7746 * std::sqrt (2.0) * std::pow (10.0, dbu / 20.0); }

    constexpr int kLawPoints = 3001;   // control volts 0 .. 30
} // namespace

N33609::N33609() { computeConstants(); }

void N33609::Chan::reset()
{
    inHp.reset(); couple.reset(); ampResHp.reset(); scHp.reset(); outFir.reset();
    padOut.reset();
    p = pPrev = 0.0;
    inFlux = outFlux = inHyst = outHyst = inHystLp = outHystLp = 0.0;
    compSig = limSig = 0.0;
    for (int k = 0; k < 6; ++k) compHist[k] = limHist[k] = 0.0;
    limPrev = 0.0;
    amp = {};
}

void N33609::setTuning (const N33609Tuning& t)
{
    tune = t;
    curvesBuilt = false;
    for (auto& d : firCache) d.rate = 0.0;
    computeConstants();
    prepare (rate, factor, quality, maxBlock);
}

void N33609::prepareAll (double sessionRate, int maxSessionBlock)
{
    for (int q = kNumQualities - 1; q >= 0; --q)
    {
        const int ri = factorIndexFor (ModelId::N33609, q, sessionRate);
        prepare (sessionRate * (double) (1 << ri), 1 << ri, q, maxSessionBlock << ri);
    }
}

double N33609::reductionFor (double amps) const noexcept
{
    // small signal: the bridge is 2 n Vt / I (plus the diodes' bulk resistance) across R11
    if (amps <= 1.0e-12) return 0.0;
    const double rb = 2.0 * tune.nVt / amps + tune.rBulk;
    const double rp = rb * tune.rShunt / (rb + tune.rShunt);
    const double a = rp / (tune.rSeries + rp);
    return 20.0 * std::log10 (padRest / a);
}

double N33609::currentFor (double gr) const noexcept
{
    if (gr <= 0.0) return 0.0;
    const double a = padRest * std::pow (10.0, -gr / 20.0);
    const double rp = a * tune.rSeries / (1.0 - a);
    if (rp >= tune.rShunt) return 0.0;
    const double rb = 1.0 / (1.0 / rp - 1.0 / tune.rShunt);
    if (rb <= tune.rBulk * 1.05) return tune.iMax;
    return std::min (tune.iMax, 2.0 * tune.nVt / (rb - tune.rBulk));
}

double N33609::softplusFast (double x) const noexcept
{
    if (x >= 40.0) return x;
    if (x <= kSpX0) return 0.0;
    const double pos = (x - kSpX0) * (1.0 / kSpDx);
    const int i = (int) pos;
    return spTab[(size_t) i] + (pos - i) * (spTab[(size_t) i + 1] - spTab[(size_t) i]);
}

double N33609::softplusInt (double x) const noexcept
{
    if (x <= kSiX0) return 0.0;
    if (x >= kSiX1) return spIntTab.back() + 0.5 * (x * x - kSiX1 * kSiX1);
    const double pos = (x - kSiX0) * (1.0 / kSiDx);
    const int i = (int) pos;
    return spIntTab[(size_t) i] + (pos - i) * (spIntTab[(size_t) i + 1] - spIntTab[(size_t) i]);
}

void N33609::computeConstants()
{
    {
        const int n = (int) std::lround ((40.0 - kSpX0) / kSpDx) + 2;
        spTab.resize ((size_t) n);
        for (int i = 0; i < n; ++i) spTab[(size_t) i] = softplus (kSpX0 + i * kSpDx);
        const int m = (int) std::lround ((kSiX1 - kSiX0) / kSiDx) + 1;
        spIntTab.assign ((size_t) m, 0.0);
        double acc = softplus (kSiX0);
        spIntTab[0] = acc;
        for (int i = 1; i < m; ++i)
        {
            const double a = kSiX0 + (i - 1) * kSiDx, b = a + kSiDx;
            acc += kSiDx / 6.0 * (softplus (a) + 4.0 * softplus (0.5 * (a + b)) + softplus (b));
            spIntTab[(size_t) i] = acc;
        }
    }
    padRest = tune.rShunt / (tune.rSeries + tune.rShunt);
    postGain = 1.0 / (tune.inRatio * padRest);
    // the law network: close to a constant number of dB per control volt, up to what the buffer can drive
    lawTable.assign ((size_t) kLawPoints, 0.0);
    for (int i = 0; i < kLawPoints; ++i)
    {
        const double v = i * lawDv;
        const double gr = tune.lawDbPerV * v;
        lawTable[(size_t) i] = currentFor (gr);
    }
}

double N33609::currentAt (double v) const noexcept
{
    const double pos = std::max (0.0, v) / lawDv;
    const int i = (int) pos;
    if (i + 1 >= kLawPoints) return lawTable[(size_t) kLawPoints - 1];
    return lawTable[(size_t) i] + (pos - i) * (lawTable[(size_t) i + 1] - lawTable[(size_t) i]);
}

void N33609::prepare (double r, int f, int q, int block)
{
    rate = r;
    dt = 1.0 / rate;
    if (block > 0) maxBlock = block;
    factor = std::max (1, f);
    quality = q;
    glideK = 1.0 - std::exp (-1.0 / (rate * 0.005));
    constexpr int byQuality[3] = { 2, 4, 6 };
    subSteps = byQuality[std::clamp (quality, 0, 2)];
    // Lagrange weights on nodes -5 .. 0 (samples ago, negated) at -3 + j / subSteps
    for (int j = 1; j <= subSteps; ++j)
    {
        const double x = -3.0 + (double) j / subSteps;
        for (int k = 0; k < 6; ++k)
        {
            double w = 1.0;
            for (int m = 0; m < 6; ++m)
                if (m != k) w *= (x - (m - 5)) / (double) (k - m);
            interpW[j - 1][k] = w;
        }
    }
    for (int j = 1; j <= subSteps; ++j)
        for (int m = 1; m < kFine; ++m)
        {
            const double x = -3.0 + ((double) (j - 1) + (double) m / kFine) / subSteps;
            for (int k = 0; k < 6; ++k)
            {
                double w = 1.0;
                for (int q = 0; q < 6; ++q)
                    if (q != k) w *= (x - (q - 5)) / (double) (k - q);
                interpWF[(j - 1) * kFine + m - 1][k] = w;
            }
        }
    ctlLp = Biquad::lowPass (8000.0, rate * subSteps, 0.7071);
    drvLp = Biquad::lowPass (10000.0, rate * subSteps, 0.7071);
    if (! curvesBuilt)
    {
        // the BA440 meets its rails (a class A/B output on 24 V: a little sooner on one side); a residual, so
        // the linear part passes exactly
        const double k = tune.ampKnee, asym = tune.ampAsym;
        ampCurve.build ([k, asym] (double u)
        {
            const double neg = 1.0 - asym;
            return (u >= 0.0 ? softLimit (u, k) : neg * softLimit (u / neg, k)) - u;
        }, -8.0, 8.0, 4097);
        curvesBuilt = true;
    }
    rebuildFilters();
    reset();
}

void N33609::rebuildFilters()
{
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
        c.couple.setHighPass (tune.couplingHz, rate);
        c.ampResHp.setHighPass (5.0, rate);
        c.scHp.prepare (rate, rate);
        if (maxBlock > capBlock) c.traj.assign ((size_t) maxBlock, 0.0f);
        c.outFir.setTaps (hit->out, std::max (maxBlock, capBlock));
        c.padOut.setLength (std::max (0, modelDelayFor (rate / factor) * factor - outDelay));
        c.trajDelay.setLength (std::max (0, modelDelayFor (rate / factor) * factor));
    }
    capBlock = std::max (capBlock, maxBlock);
}

void N33609::reset()
{
    for (int c = 0; c < 2; ++c)
    {
        ch[c].reset();
        lim[c].reset();
        comp[c].reset();
        ctlZ[c][0] = ctlZ[c][1] = 0.0;
        limDrvZ[c][0] = limDrvZ[c][1] = compDrvZ[c][0] = compDrvZ[c][1] = 0.0;
        vBridge[c] = 0.0;
        gainDb[c] = gainDb1[c] = gainDbTarget[c];
        cThrG[c][0] = cThrG[c][1] = compThr[c];
        lThrG[c][0] = lThrG[c][1] = limThr[c];
        ratioG[c][0] = ratioG[c][1] = n33609::kRatioEffective[ratioPos[c] - 1];
        compOnG[c][0] = compOnG[c][1] = compIn[c] ? 1.0 : 0.0;
        limOnG[c][0] = limOnG[c][1] = limIn[c] ? 1.0 : 0.0;
        gainLin[c] = std::pow (10.0, gainDb[c] / 20.0);
        ch[c].gOutPrev = gainLin[c];
        grDb[c] = 0.0f;
        const float st = staticGainDb (c);
        ch[c].trajDelay.fill (st);
        std::fill (ch[c].traj.begin(), ch[c].traj.end(), st);
    }
}

float N33609::staticGainDb (int c) const noexcept
{
    return (float) gainDbTarget[c & 1];
}

void N33609::setParams (const StereoParams& sp, const SharedParams& s)
{
    for (int c = 0; c < 2; ++c)
    {
        const auto& q = sp.ch[c];
        limThr[c] = n33609::limThresholdDbu ((int) std::lround (q[n33609::LimThreshold]));
        limRec[c] = std::clamp ((int) std::lround (q[n33609::LimRecovery]), 1, n33609::kRecoverySteps);
        limFast[c] = q[n33609::LimFast] > 0.5f;
        limIn[c] = q[n33609::LimIn] > 0.5f;
        compThr[c] = n33609::compThresholdDbu ((int) std::lround (q[n33609::CompThreshold]));
        ratioPos[c] = std::clamp ((int) std::lround (q[n33609::CompRatio]), 1, n33609::kRatioSteps);
        compRec[c] = std::clamp ((int) std::lround (q[n33609::CompRecovery]), 1, n33609::kRecoverySteps);
        compIn[c] = q[n33609::CompIn] > 0.5f;
        // GAIN MAKE-UP alters the amplifier's feedback only while the compressor is in
        const int g = std::clamp ((int) std::lround (q[n33609::CompGain]), 0, n33609::kGainSteps - 1);
        gainDbTarget[c] = compIn[c] ? 2.0 * g : 0.0;
    }
    linked = s.linked;
    extKey = s.extKey;
    scHpfHz = s.scHpfHz;
    for (auto& c : ch) c.scHp.setCutoff (scHpfHz);
}

double N33609::bridgeSolve (double v, double i, double& p) const noexcept
{
    const N33609Tuning& t = tune;
    const double g = 1.0 / t.rSeries + 1.0 / t.rShunt;
    if (i < 1.0e-10)
    {
        p = 0.0;
        return v * padRest;
    }
    // the bridge carries i p between its signal nodes when vd = 2 n Vt atanh p + rBulk i p (+ D14 / D15's small
    // difference, which shifts with the current and bends the two half-cycles apart); the pad and R11 settle
    // where what flows in through R48 / R49 is what R11 and the bridge take
    const double mm = 0.5 * t.mismatch * t.nVt, lnI = 2.0 * std::log (i / (2.0 * t.isSat));
    auto vdOf = [&] (double q, double& dq)
    {
        const double om = 1.0 - q * q, lp = std::log1p (q), lm = std::log1p (-q);
        dq = (2.0 * t.nVt - mm * 2.0 * q) / om + t.rBulk * i;
        return t.nVt * (lp - lm) + t.rBulk * i * q + mm * (lnI + lp + lm);
    };
    double lo = -1.0 + 1.0e-12, hi = 1.0 - 1.0e-12;
    double q = std::clamp (p, -0.999999, 0.999999);
    double vd = 0.0;
    for (int it = 0; it < 40; ++it)
    {
        double dvd;
        vd = vdOf (q, dvd);
        const double f = v / t.rSeries - g * vd - i * q;     // falls as q rises
        if (f > 0.0) lo = q; else hi = q;
        const double df = -g * dvd - i;
        double qn = q - f / df;
        if (! (qn > lo && qn < hi)) qn = 0.5 * (lo + hi);
        const bool done = std::abs (qn - q) < 1.0e-9;
        q = qn;
        // (Newton: what is left after a step this small is of the order of its square)
        if (done) break;
    }
    p = q;
    double dvd;
    return vdOf (q, dvd);
}

void N33609::bridgeAt (double q, double i, double& vd, double& v, double& integral) const noexcept
{
    const N33609Tuning& t = tune;
    const double g = 1.0 / t.rSeries + 1.0 / t.rShunt;
    const double mm = 0.5 * t.mismatch * t.nVt, lnI = 2.0 * std::log (i / (2.0 * t.isSat));
    const double lp = std::log1p (q), lm = std::log1p (-q);
    const double at = 0.5 * (lp - lm), lom = lp + lm;
    vd = 2.0 * t.nVt * at + t.rBulk * i * q + mm * (lnI + lom);
    v = t.rSeries * (g * vd + i * q);
    const double qInt = 2.0 * t.nVt * (q * at + 0.5 * lom) + 0.5 * t.rBulk * i * q * q + mm * (lnI * q + q * lom - 2.0 * q + 2.0 * at);
    integral = t.rSeries * (0.5 * g * vd * vd + i * qInt);
}

void N33609::stepStore (Store& s, double drive, double rCharge, double cMain, double tauRelease, double tauFast, bool autoMode) noexcept
{
    const double h = dt / subSteps;
    // charging: the emitter follower lifts the capacitor through its resistor, never pulls it down. Over the
    // sub-step the drive moves from dPrev to drive: the charge is the average of what it exceeds the capacitor by,
    // in closed form (first-order antiderivative anti-aliasing of the one-way charge, which happens in slivers at
    // the peaks)
    {
        const double a = s.dPrev - s.v, b = drive - s.v;
        double over;
        if (a >= 0.0 && b >= 0.0) over = 0.5 * (a + b);
        else if (a <= 0.0 && b <= 0.0) over = 0.0;
        else { const double m = std::max (a, b); over = 0.5 * m * m / std::abs (b - a); }
        s.dPrev = drive;
        s.v += over * std::min (1.0, h / (rCharge * cMain));
    }
    if (! autoMode)
    {
        s.v -= s.v * h / tauRelease;
        s.vb = s.v;
        return;
    }
    // auto: the store shares its charge with a second, larger capacitor (fast), which drains slowly; a peak
    // that has not lasted long has not charged it and goes quickly, sustained limiting has and goes slowly
    const double k = tune.autoCapRatio;
    const double share = (s.v - s.vb) * h / tauFast;
    s.v -= share;
    s.vb += share / k - s.vb * h / tauRelease;
    s.v = std::max (0.0, s.v);
    s.vb = std::max (0.0, s.vb);
}

void N33609::process (float* const* io, const float* const* key, int numCh, int n) noexcept
{
    numCh = std::clamp (numCh, 1, 2);
    const N33609Tuning& t = tune;
    const double fluxLeak = 1.0 - 2.0 * kPi * 2.0 / rate, fluxStep = 1.0 / (rate * kFluxRef);
    const double inSatV = t.inSat * kFluxVolts, outSatV = t.outSat * kFluxVolts;
    const double inHw = 1.0 / t.inHystW, outHw = 1.0 / t.outHystW;
    const double hystLpK = 2.0 * kPi * 2.0 / rate;
    const bool useHp = ch[0].scHp.isActive() || ch[1].scHp.isActive(), useKey = extKey && key != nullptr;
    const bool link = linked && numCh == 2;
    const double clip = t.ampClip, invClip = 1.0 / clip;

    // per channel: the thresholds as peak volts, the times
    double limPk[2], compPk[2], ratio[2], tauLimRel[2], tauLimFast[2], tauCompRel[2], tauCompFast[2], rLim[2];
    bool limAuto[2], compAuto[2];
    for (int c = 0; c < 2; ++c)
    {
        limPk[c] = dbuPeak (lThrG[c][0]);
        compPk[c] = dbuPeak (cThrG[c][0]);
        ratio[c] = ratioG[c][0];
        limAuto[c] = limRec[c] > 4;
        compAuto[c] = compRec[c] > 4;
        const double kk = t.autoCapRatio;
        if (limAuto[c])
        {
            const auto& a = n33609::kLimAutoMs[limRec[c] - 5];
            tauLimFast[c] = 0.001 * a[0] * (1.0 + kk) / kk;
            tauLimRel[c] = 0.001 * a[1] * kk / (1.0 + kk);
        }
        else { tauLimRel[c] = 0.001 * n33609::kLimRecoveryMs[limRec[c] - 1]; tauLimFast[c] = tauLimRel[c]; }
        if (compAuto[c])
        {
            const auto& a = n33609::kCompAutoMs[compRec[c] - 5];
            tauCompFast[c] = 0.001 * a[0] * (1.0 + kk) / kk;
            tauCompRel[c] = 0.001 * a[1] * kk / (1.0 + kk);
        }
        else { tauCompRel[c] = 0.001 * n33609::kCompRecoveryMs[compRec[c] - 1]; tauCompFast[c] = tauCompRel[c]; }
        rLim[c] = limFast[c] ? t.r28 * t.r30 / (t.r28 + t.r30) : t.r28;
    }

    for (int i = 0; i < n; ++i)
    {
        // the bridge current from the larger control voltage (linked: both channels' tied together), through the
        // low-pass
        double vc[2] = { vBridge[0], vBridge[1] };

        for (int c = 0; c < numCh; ++c)
        {
            auto& s = ch[c];
            {
                auto glide = [this] (double (&g)[2], double target)
                {
                    g[1] += glideK * (target - g[1]);
                    g[0] += glideK * (g[1] - g[0]);
                };
                const double cOld = cThrG[c][0], lOld = lThrG[c][0];
                glide (cThrG[c], compThr[c]);
                glide (lThrG[c], limThr[c]);
                glide (ratioG[c], n33609::kRatioEffective[ratioPos[c] - 1]);
                glide (compOnG[c], compIn[c] ? 1.0 : 0.0);
                glide (limOnG[c], limIn[c] ? 1.0 : 0.0);
                if (cThrG[c][0] != cOld) compPk[c] = dbuPeak (cThrG[c][0]);
                if (lThrG[c][0] != lOld) limPk[c] = dbuPeak (lThrG[c][0]);
                ratio[c] = ratioG[c][0];
            }
            if (std::abs (gainDbTarget[c] - gainDb[c]) > 1.0e-6 || std::abs (gainDbTarget[c] - gainDb1[c]) > 1.0e-6)
            {
                gainDb1[c] += glideK * (gainDbTarget[c] - gainDb1[c]);
                gainDb[c] += glideK * (gainDb1[c] - gainDb[c]);
                gainLin[c] = std::pow (10.0, gainDb[c] / 20.0);
            }
            // the input transformer
            double x = s.inHp.processD (io[c][i]);
            const double dIn = x * fluxStep;
            s.inFlux = s.inFlux * fluxLeak + dIn;
            s.inHyst = hysteresis (s.inHyst, dIn * inHw);
            const double fi = std::clamp (s.inFlux, -3.0, 3.0);
            const double ei = inSatV * fi * fi * fi + t.inHystV * s.inHyst;
            s.inHystLp += hystLpK * (ei - s.inHystLp);
            x -= ei - s.inHystLp;

            // the pad and the bridge, then the followers, C1 / C2 into the bridge-driver transformer, RV1
            const double iCtl = currentAt (vc[c]);
            const double vIn = x * t.inRatio, p0 = s.p;
            // (Newton starts from the last two samples' solutions, carried on)
            s.p = std::clamp (2.0 * s.p - s.pPrev, -0.999, 0.999);
            s.pPrev = p0;
            double vd = bridgeSolve (vIn, iCtl, s.p);
            if (iCtl >= 1.0e-10)
            {
                // the bridge's bend read with first-order ADAA (its residual over the linear part only, so the
                // signal itself passes undelayed): averaged between last sample's split, taken at this current,
                // and this one
                double vd1, v1, f1, vd0, v0, f0;
                bridgeAt (s.p, iCtl, vd1, v1, f1);
                bridgeAt (std::clamp (p0, -0.999999, 0.999999), iCtl, vd0, v0, f0);
                const double a = 1.0 / (t.rSeries * (1.0 / t.rSeries + 1.0 / t.rShunt + iCtl / (2.0 * t.nVt + t.rBulk * iCtl)));
                const double dv = v1 - v0;
                const double res = std::abs (dv) > 1.0e-6 * (std::abs (v1) + 1.0e-3)
                                       ? (f1 - f0) / dv - a * 0.5 * (v0 + v1)
                                       : 0.5 * ((vd0 - a * v0) + (vd1 - a * v1));
                vd = a * vIn + res;
            }
            const double post = s.couple.processD (vd * postGain);

            // the BA440 (GAIN MAKE-UP) to its rails
            const double u = post * gainLin[c] * invClip;
            const double res = ampCurve.process ((float) u, s.amp);
            double y = clip * (u + s.ampResHp.processD (res));

            // the output transformer (its memory follows the make-up down, as the other models' do)
            const double g = gainLin[c];
            if (g < s.gOutPrev)
            {
                const double rr = g / s.gOutPrev;
                s.outFlux *= rr; s.outHyst *= rr; s.outHystLp *= rr;
                s.ampResHp.scaleState (rr);
            }
            s.gOutPrev = g;
            const double dOut = y * fluxStep;
            s.outFlux = s.outFlux * fluxLeak + dOut;
            s.outHyst = hysteresis (s.outHyst, dOut * outHw);
            const double fo = std::clamp (s.outFlux, -3.0, 3.0);
            const double eo = outSatV * fo * fo * fo + t.outHystV * s.outHyst;
            s.outHystLp += hystLpK * (eo - s.outHystLp);
            y -= eo - s.outHystLp;
            io[c][i] = (float) y;

            // what the sidechains hear: the compressor RV1's wiper (after the bridge, before the make-up), the
            // limiter the amplifier's output. The plug-in's high-pass works ahead of the bridge (as in the other
            // models): the detectors hear the gain now on the filtered input
            if (useKey)
            {
                double k = key[c][i];
                if (useHp) { s.scHp.step(); k = s.scHp.process (k); }
                s.compSig = k;
                s.limSig = k * gainLin[c];
            }
            else if (useHp)
            {
                s.scHp.step();
                const double h = s.scHp.process (x) * std::pow (10.0, -reductionFor (iCtl) / 20.0);
                s.compSig = h;
                s.limSig = h * gainLin[c];
            }
            else
            {
                s.compSig = post;
                s.limSig = y;
            }
            s.traj[(size_t) i] = s.trajDelay.process ((float) gainDb[c]);
            for (int k = 0; k < 5; ++k) { s.compHist[k] = s.compHist[k + 1]; s.limHist[k] = s.limHist[k + 1]; }
            s.compHist[5] = s.compSig;
            s.limHist[5] = s.limSig;
        }

        // the sidechains, in sub-steps
        for (int j = 1; j <= subSteps; ++j)
        {
        const double* iw = interpW[j - 1];
        for (int c = 0; c < numCh; ++c)
        {
            auto& s = ch[c];
            double compSig = 0.0, limSig = 0.0;
            for (int k = 0; k < 6; ++k) { compSig += iw[k] * s.compHist[k]; limSig += iw[k] * s.limHist[k]; }
            // the compressor: TR5 on one half-cycle past its reference, the ratio network's logarithmic law
            // (its knee rounded by the diodes), TR8 charging C13 through R31
            const double e = std::max (0.0, -compSig);
            double driveC = 0.0;
            if (compIn[c] && e > 1.0e-3 * compPk[c])      // (60 dB under the threshold the law gives nothing)
            {
                const double over = 20.0 * std::log10 (e / compPk[c]);
                const double w = t.compKneeDb;
                driveC = std::min (t.compSwing, (ratio[c] - 1.0) * w * softplusFast (over / w) / t.lawDbPerV);
            }
            auto lp = [this] (double x, double* z)
            {
                const double y = drvLp.b0 * x + z[0];
                z[0] = drvLp.b1 * x - drvLp.a1 * y + z[1];
                z[1] = drvLp.b2 * x - drvLp.a2 * y;
                return y;
            };
            driveC = lp (driveC, compDrvZ[c]);
            stepStore (comp[c], compIn[c] ? driveC : 0.0, t.r31, t.c13, tauCompRel[c], tauCompFast[c], compAuto[c]);

            // the limiter: both half-cycles, the threshold detector and DC amplifier (to TR12's swing), C14
            // through R28 (and R30 on FAST)
            // (its output, L G u / (L + G u) with u the input's excess over the threshold, read with first-order
            // antiderivative anti-aliasing: the detector switches hard at every peak)
            const double pkL = limPk[c], L = t.limSwing, G = t.limGain;
            auto drv = [pkL, L, G] (double x)
            {
                const double u = std::abs (x) / pkL - 1.0;
                return u > 0.0 ? L * G * u / (L + G * u) : 0.0;
            };
            auto drvInt = [pkL, L, G] (double x)
            {
                const double u = std::abs (x) / pkL - 1.0;
                if (u <= 0.0) return 0.0;
                const double F = pkL * (L * u - L * L / G * std::log1p (G * u / L));
                return x >= 0.0 ? F : -F;
            };
            const double dx = limSig - s.limPrev;
            double driveL = 0.0;
            if (limIn[c] && std::max (std::abs (limSig), std::abs (s.limPrev)) > 0.98 * pkL)
            {
                // conducting (or about to): the detector switches hard near the peak, where a straight line
                // between sub-steps misplaces the moment it crosses the threshold; read it over kFine pieces
                // of the quintic instead (those errors, repeating with the signal against the sub-step rate,
                // folded into a low-frequency wobble of the gain)
                const double* fw = interpWF[(j - 1) * kFine];
                double a = s.limPrev, sum = 0.0;
                for (int m = 1; m <= kFine; ++m)
                {
                    double b = limSig;
                    if (m < kFine)
                    {
                        b = 0.0;
                        for (int k = 0; k < 6; ++k) b += fw[(m - 1) * 6 + k] * s.limHist[k];
                    }
                    const double d = b - a;
                    sum += std::abs (d) > 1.0e-7 * pkL ? (drvInt (b) - drvInt (a)) / d : drv (0.5 * (a + b));
                    a = b;
                }
                driveL = sum / kFine;
            }
            else if (limIn[c])
                driveL = std::abs (dx) > 1.0e-7 * pkL ? (drvInt (limSig) - drvInt (s.limPrev)) / dx : drv (0.5 * (limSig + s.limPrev));
            s.limPrev = limSig;
            driveL = lp (driveL, limDrvZ[c]);
            stepStore (lim[c], limIn[c] ? driveL : 0.0, rLim[c], t.c14, tauLimRel[c], tauLimFast[c], limAuto[c]);
        }
        if (link)
        {
            // RL3 ties the two channels' control voltages: each store holds the higher
            lim[0].v = lim[1].v = std::max (lim[0].v, lim[1].v);
            comp[0].v = comp[1].v = std::max (comp[0].v, comp[1].v);
        }
        for (int c = 0; c < numCh; ++c)
        {
            const double x = std::max (limOnG[c][0] * lim[c].v, compOnG[c][0] * comp[c].v);
            const double y = ctlLp.b0 * x + ctlZ[c][0];
            ctlZ[c][0] = ctlLp.b1 * x - ctlLp.a1 * y + ctlZ[c][1];
            ctlZ[c][1] = ctlLp.b2 * x - ctlLp.a2 * y;
            vBridge[c] = y;
        }
        }
        if (link) vBridge[0] = vBridge[1] = std::max (vBridge[0], vBridge[1]);
    }

    for (int c = 0; c < numCh; ++c)
    {
        ch[c].outFir.process (io[c], n);
        ch[c].padOut.process (io[c], n);
        grDb[c] = (float) std::max (0.0, reductionFor (currentAt (vBridge[c])));
    }
    if (numCh == 1) grDb[1] = grDb[0];
}

} // namespace cc
