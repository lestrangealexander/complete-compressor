// Complete Compressor — the LA3A
#include "La3a.h"
#include "../engine/OsFilters.h"

#include <complex>

namespace cc
{
namespace
{
    /** Smooth limiter: z / (1 + |z|^k)^(1/k). Flat at small signals, a knee as sharp as k asks. */
    double softLimit (double z, double k) noexcept
    {
        return z / std::pow (1.0 + std::pow (std::abs (z), k), 1.0 / k);
    }
    /** The same with a different limit below zero (neg, as a fraction of the limit above). */
    double softLimitAsym (double z, double k, double neg) noexcept
    {
        return z >= 0.0 ? softLimit (z, k) : neg * softLimit (z / neg, k);
    }

    constexpr double kFluxRef = 0.05;    // V-s: about +15 dBu at 20 Hz
    constexpr double kFluxVolts = 10.0;  // volts of error at the reference flux, per unit of `sat`
    constexpr double kLightRef = 1.0e4;  // 100 V RMS on the panel, squared

    /** A core's hysteresis state (-1 .. 1) after the flux moves by d (in switching widths). */
    inline double hysteresis (double h, double d) noexcept
    {
        const double a = std::abs (d);
        const double target = d >= 0.0 ? 1.0 : -1.0;
        const double k = a < 0.05 ? a * (1.0 - 0.5 * a) : 1.0 - std::exp (-a);
        return h + (target - h) * k;
    }

    /** First-order section (1 + s tz) / (1 + s tp), bilinear at fs, as b0, b1, a1 (TDF II). */
    void firstOrder (double tz, double tp, double fs, double& b0, double& b1, double& a1) noexcept
    {
        const double k = 2.0 * fs;
        const double a0 = 1.0 + k * tp;
        b0 = (1.0 + k * tz) / a0;
        b1 = (1.0 - k * tz) / a0;
        a1 = (1.0 - k * tp) / a0;
    }
} // namespace

La3a::La3a() = default;

void La3a::Chan::reset()
{
    inHp.reset(); scHp.reset(); c6.reset(); ampResHp.reset(); outFir.reset(); xsFir.reset();
    hfZ = drvZ = 0.0;
    padOut.reset(); kDelay.reset();
    inFlux = outFlux = light = 0.0;
    inHyst = outHyst = inHystLp = outHystLp = 0.0;
    lightLp.reset();
    amp = {}; drv = {};
    zHist[0] = zHist[1] = zHist[2] = zHist[3] = 0.0;
}

void La3a::setTuning (const La3aTuning& t)
{
    tune = t;
    curvesBuilt = false;
    for (auto& d : firCache) d.rate = 0.0;
    prepare (rate, factor, quality, maxBlock);
}

void La3a::prepareAll (double sessionRate, int maxSessionBlock)
{
    for (int q = kNumQualities - 1; q >= 0; --q)
    {
        const int ri = factorIndexFor (ModelId::LA3A, q, sessionRate);
        prepare (sessionRate * (double) (1 << ri), 1 << ri, q, maxSessionBlock << ri);
    }
}

double La3a::sourceGain() const noexcept
{
    // the source and the primary's winding, stepped up, plus the secondary's winding, against R2
    const double n = tune.t1Ratio;
    const double rs = (tune.rSource + tune.t1Dcr) * n * n + tune.t1DcrSec;
    return n * tune.r2 / (tune.r2 + rs);
}

double La3a::sourceOhms() const noexcept
{
    const double n = tune.t1Ratio;
    const double rs = (tune.rSource + tune.t1Dcr) * n * n + tune.t1DcrSec;
    return rs * tune.r2 / (rs + tune.r2);
}

void La3a::prepare (double r, int f, int q, int block)
{
    rate = r;
    if (block > 0) maxBlock = block;
    factor = std::max (1, f);
    quality = q;
    // the photocell is updated at 12 kHz at ECO, 24 kHz at STD and 48 kHz at HQ, linearly interpolated in between
    ctrlEvery = std::max (1, (int) std::lround (rate / (quality == 2 ? 48000.0 : (quality == 1 ? 24000.0 : 12000.0))));
    smoothK = 1.0 - std::exp (-1.0 / (rate * 0.02));
    glideK = 1.0 - std::exp (-1.0 / (rate * 0.005));
    if (! curvesBuilt)
    {
        // the amplifier: flat, then its output stage meets the rail (a little sooner below the half-supply
        // point than above it). Its residual, so the linear part passes exactly.
        const double k = tune.ampKnee, neg = tune.ampClipNeg / tune.ampClipPos, h2 = tune.ampH2;
        ampCurve.build ([k, neg, h2] (double u) { return softLimitAsym (u + h2 * u * u, k, neg) - u; }, -8.0, 8.0, 4097);
        // the panel's drive power: the lamp driver's swing, squared (read with ADAA, so its harmonics don't
        // fold back into the light)
        const double kd = tune.drvKnee, nd = tune.drvAsym;
        drvPower.build ([kd, nd] (double z) { const double v = softLimitAsym (z, kd, nd); return v * v; }, -8.0, 8.0, 2049);
        curvesBuilt = true;
    }
    rebuildFilters();
    reset();
}

void La3a::rebuildFilters()
{
    // the output transformer's roll-off, and C15's lift (the part that comes and goes with the gain
    // reduction), both linear-phase, in the model's delay budget; the rest is a plain delay
    firDelay = factor == 1 ? 8 : (factor == 2 ? 16 : (factor == 4 ? 32 : 64));
    FirDesign* hit = nullptr;
    for (auto& d : firCache)
        if (d.rate == rate && d.delay == firDelay) { hit = &d; break; }
    if (hit == nullptr)
    {
        for (auto& d : firCache)
            if (d.rate == 0.0) { hit = &d; break; }
        if (hit == nullptr) hit = &firCache[0];
        hit->rate = rate;
        hit->delay = firDelay;
        // dark, C15 lifts the top a little (the cell's node is loaded by the pots alone); the transformer's
        // roll-off is taken as what makes the unit flat with it (UREI: +-0.5 dB, 20 Hz - 20 kHz), then its
        // own gentle second-order fall above the band
        Cell dark;
        double o, t, z;
        dividerGains (dark, 0.0, o, t, z);
        const double rth = sourceOhms(), r1 = tune.rSeries, c15 = tune.c15;
        auto lift = [=] (double fHz, double zl)
        {
            const std::complex<double> z1 = r1 / std::complex<double> (1.0, 2.0 * kPi * fHz * r1 * c15);
            return std::abs (zl / (rth + z1 + zl)) / (zl / (rth + r1 + zl));
        };
        const double fc = tune.outLpHz, qq = tune.outLpQ;
        auto lp = [fc, qq] (double fHz)
        {
            const double rr = fHz / fc;
            return 1.0 / std::sqrt ((1.0 - rr * rr) * (1.0 - rr * rr) + (rr / qq) * (rr / qq));
        };
        (void) z;
        hit->out = linearPhaseFir (lp, firDelay, rate);
        // the GR-dependent part: the lift's shape (normalised to 1 at 15 kHz), weighted per sample by how much
        // more it lifts with the cell lit than dark. Taken for a well-lit cell, where the shape is set by C15
        // and R1 alone. (Designed as 1 + shape, which has a DC to normalise, then the 1 taken off.)
        const double zLit = 3000.0, x15 = lift (15000.0, zLit) - 1.0;
        hit->xs = linearPhaseFir ([=] (double fHz) { return 1.0 + lp (fHz) * (lift (fHz, zLit) - 1.0) / x15; }, firDelay, rate);
        hit->xs[(size_t) firDelay] -= 1.0f;
    }
    for (auto& c : ch)
    {
        c.inHp.setHighPass (tune.inHpHz, rate);
        c.c6.setHighPass (tune.c6Hz, rate);
        c.ampResHp.setHighPass (5.0, rate);
        c.scHp.prepare (rate, rate);
        if (maxBlock > capBlock)
        {
            const int cb = maxBlock;
            c.traj.assign ((size_t) cb, 0.0f);
            c.gOut.assign ((size_t) cb, 1.0f);
            c.xs.assign ((size_t) cb, 0.0f);
            c.kNow.assign ((size_t) cb, 0.0f);
        }
        c.outFir.setTaps (hit->out, std::max (maxBlock, capBlock));
        c.xsFir.setTaps (hit->xs, std::max (maxBlock, capBlock));
        c.padOut.setLength (std::max (0, modelDelayFor (rate / factor) * factor - firDelay));
        c.kDelay.setLength (firDelay);
        c.trajDelay.setLength (modelDelayFor (rate / factor) * factor);
    }
    capBlock = std::max (capBlock, maxBlock);
    hfBuilt = -1.0;
    // C13 with R37 (the lamp driver's feedback): below its corner the loop has less feedback, up to the
    // driver's open-loop gain
    const double w13 = 2.0 * kPi * tune.c13Hz, aol = std::pow (10.0, tune.drvOpenLoopDb / 20.0);
    // H(s) = (s + w13) / (s + w13 / aol) = aol * (1 + s / w13) / (1 + s aol / w13): normalised to 1 at HF
    firstOrder (1.0 / w13, aol / w13, rate, drvB0, drvB1, drvA1);   // DC 1, HF 1/aol ...
    drvB0 *= aol;                                                   // ... so: DC aol, HF 1
    drvB1 *= aol;
    const double dt = 1.0 / rate;   // the cell's step: every sample
    aEl = 1.0 - std::exp (-1.0 / (rate * tune.elTau));
    for (auto& c : ch) c.lightLp.set (Biquad::lowPass (1000.0, rate, 0.7071));
    aAtt = 1.0 - std::exp (-dt / tune.tauAttack);
    aFast = 1.0 - std::exp (-dt / tune.tauFast);
    aCharge = 1.0 - std::exp (-dt / tune.tauCharge);
    slowPerStep = dt;
    padGain = range50 ? 1.0 : std::pow (10.0, -tune.padDb / 20.0);
    updateNominal();
}

void La3a::updateNominal() noexcept
{
    Cell dark;
    double o, t, z;
    dividerGains (dark, 0.0, o, t, z);
    nominalTap = t;
    darkExcess = c15Excess (z);
    for (int c = 0; c < 2; ++c)
    {
        dividerGains (dark, limit[c] ? 1.0 : 0.0, o, t, z);
        nominalOut[c] = o;
    }
}

double La3a::c15Excess (double zl) const noexcept
{
    const double rth = sourceOhms(), r1 = tune.rSeries;
    const std::complex<double> z1 = r1 / std::complex<double> (1.0, 2.0 * kPi * 15000.0 * r1 * tune.c15);
    return std::abs (zl / (rth + z1 + zl)) / (zl / (rth + r1 + zl)) - 1.0;
}

void La3a::reset()
{
    for (auto& c : ch) { c.reset(); c.zFa = curvesBuilt ? drvPower.integral (0.0) : 0.0; }
    for (auto& c : cell) c.reset();
    for (auto& c : cellRun) c.reset();
    for (int c = 0; c < 2; ++c)
    {
        Cell dark;
        double z;
        limitAmt[c] = limitTarget[c];
        dividerGains (dark, limitAmt[c], gOut[c], gTap[c], z);
        dOut[c] = dTap[c] = dNom[c] = dXs[c] = 0.0;
        nomNow[c] = nominalOut[c];
        xsNow[c] = 0.0;
        grDb[c] = 0.0f;
    }
    ctrlCount = ctrlEvery;
    condAcc[0][0] = condAcc[0][1] = condAcc[1][0] = condAcc[1][1] = 0.0;
    padNow = padGain;
    padDb1 = padDbNow = 20.0 * std::log10 (padGain);
    for (int c = 0; c < 2; ++c)
    {
        prGain[c] = prTarget[c];
        gainDb[c] = gainDb1[c] = gainDbTarget[c] = 20.0 * std::log10 (std::max (gainTarget[c], 1.0e-6));
        ampGain[c] = std::max (gainTarget[c], 1.0e-6);
        const float st = staticGainDb (c);
        ch[c].trajDelay.fill (st);
        std::fill (ch[c].traj.begin(), ch[c].traj.end(), st);
        ch[c].gOutPrev = std::max (ampGain[c], 1.0e-6);
    }
}

void La3a::setParams (const StereoParams& sp, const SharedParams& s)
{
    const bool r50 = sp.ch[0][la3a::Range] > 0.5f;
    bool limitChanged = false;
    if (r50 != range50)
    {
        range50 = r50;
        padGain = range50 ? 1.0 : std::pow (10.0, -tune.padDb / 20.0);
    }
    for (int c = 0; c < 2; ++c)
    {
        const auto& q = sp.ch[c];
        const bool lim = q[la3a::Mode] > 0.5f;
        limitChanged |= lim != limit[c];
        limit[c] = lim;
        limitTarget[c] = lim ? 1.0 : 0.0;
        prTarget[c] = taper (q[la3a::PeakReduction] * 0.01, tune.prTaper);
        gainTarget[c] = taper (q[la3a::Gain] * 0.01, tune.gainTaper);
        gainDbTarget[c] = 20.0 * std::log10 (std::max (gainTarget[c], 1.0e-6));
    }
    if (limitChanged) updateNominal();
    hfTarget = std::clamp (sp.ch[0][la3a::HfContour] * 0.01, 0.0, 1.0);
    linked = s.linked;
    extKey = s.extKey;
    scHpfHz = s.scHpfHz;
    for (auto& c : ch) c.scHp.setCutoff (scHpfHz);
    if (std::abs (hfTarget - hfBuilt) > 1.0e-4)
    {
        // R28 from Q7's emitter to ground, its wiper (a of the way up from ground) to R29 and C7:
        // R / Ze(s) = (1 + s C (aR + r)) / (1 + s C N / R), N = (1 - a) R (aR + r) + aR r
        hfBuilt = hfTarget;
        const double a = hfTarget, R = tune.r28, r = tune.r29, C = tune.c7, b = a * R;
        const double nn = (1.0 - a) * R * (b + r) + b * r;
        firstOrder (C * (b + r), C * nn / R, rate, hfB0, hfB1, hfA1);
    }
}

void La3a::dividerGains (const Cell& c, double limitAmount, double& out, double& tap, double& zLoad) const noexcept
{
    // R1 from the transformer's secondary (through its own resistance), then the PEAK REDUCTION pot to
    // ground; in LIMIT R3 on to the cell's node, which has the cell and the GAIN pot to ground
    const double gl = 1.0 / tune.rDark + c.gFast + c.gMem;
    const double z5 = 1.0 / (gl + 1.0 / tune.rGainPot);
    const double rl = limitAmount * tune.rLimit;
    const double z4 = 1.0 / (1.0 / tune.rPrPot + 1.0 / (rl + z5));
    const double d = sourceOhms() + tune.rSeries + z4;
    tap = z4 / d;
    out = tap * z5 / (rl + z5);
    zLoad = z4;
}

void La3a::updateCell (Cell& c, double light) noexcept
{
    const double target = tune.kCell * std::pow (std::max (light, 0.0) / kLightRef, tune.q);
    {
        // attack or release by the sign of the difference, blended over a few per cent of the level rather than
        // switched (stepped every sample on the light's ripple, a hard switch makes harmonics that fold back)
        constexpr double kSwitchW = 0.02;
        const double d = target - c.gFast, wdt = kSwitchW * (target + c.gFast) + 1.0e-12;
        const double u = d / wdt, sgm = 0.5 + 0.5 * u / std::sqrt (1.0 + u * u);
        c.gFast += d * (aFast + (aAtt - aFast) * sgm);
    }
    const double mem = tune.memShare * c.gFast;
    if (mem > c.gMem)
        c.gMem += (mem - c.gMem) * aCharge;
    else
    {
        // the slow part releases more slowly the more the cell has been lit (the T4's memory)
        const double fill = std::min (1.0, c.gMem * 20000.0);
        const double tau = tune.tauSlow * (1.0 + tune.history * fill);
        const double x = slowPerStep / tau;   // (a step is one sample: x is tiny, 1 - e^-x to double precision)
        c.gMem += (mem - c.gMem) * (x * (1.0 - 0.5 * x * (1.0 - x / 3.0)));
    }
}

float La3a::staticGainDb (int c) const noexcept
{
    c &= 1;
    const double out = tune.t2Ratio * tune.rLoad / (tune.rLoad + tune.rOut);
    return gainToDb ((float) (padGain * sourceGain() * nominalOut[c] * gainTarget[c] * tune.ampGain * out));
}

void La3a::process (float* const* io, const float* const* key, int numCh, int n) noexcept
{
    numCh = std::clamp (numCh, 1, 2);
    const double fluxLeak = 1.0 - 2.0 * kPi * 2.0 / rate, fluxStep = 1.0 / (rate * kFluxRef);
    const double inSatV = tune.inSat * kFluxVolts, outSatV = tune.outSat * kFluxVolts;
    const double inHw = 1.0 / tune.inHystW, outHw = 1.0 / tune.outHystW;
    const double hystLpK = 2.0 * kPi * 2.0 / rate;
    const bool useHp = ch[0].scHp.isActive() || ch[1].scHp.isActive(), useKey = extKey && key != nullptr;
    const bool link = linked && numCh == 2;
    const double limitStep = (double) ctrlEvery / (rate * 0.02);
    double lightNow[2] = {};
    const double src = sourceGain(), drvV = tune.drvClipV, invDrv = 1.0 / drvV;
    const double scGain = std::pow (10.0, tune.scGainDb / 20.0);
    const double clipP = tune.ampClipPos, invClipP = 1.0 / clipP;
    const double outScale = tune.t2Ratio * tune.rLoad / (tune.rLoad + tune.rOut);
    const double staticConst = src * tune.ampGain * outScale;
    const double invDarkX = darkExcess > 1.0e-9 ? 1.0 / darkExcess : 0.0;

    for (int i = 0; i < n; ++i)
    {
        if (--ctrlCount <= 0)
        {
            ctrlCount = ctrlEvery;
            // the divider takes the cell's conductance averaged over the step, so its ripple can't alias
            const double inv = 1.0 / (double) ctrlEvery;
            for (int c = 0; c < numCh; ++c)
            {
                cell[c].gFast = condAcc[c][0] * inv;
                cell[c].gMem = condAcc[c][1] * inv;
                condAcc[c][0] = condAcc[c][1] = 0.0;
            }
            if (link) cell[1] = cell[0];
            for (int c = 0; c < numCh; ++c)
            {
                limitAmt[c] += std::clamp (limitTarget[c] - limitAmt[c], -limitStep, limitStep);
                double o, t, z;
                dividerGains (cell[c], limitAmt[c], o, t, z);
                dOut[c] = (o - gOut[c]) / ctrlEvery;
                dTap[c] = (t - gTap[c]) / ctrlEvery;
                // C15: how much more the top is lifted than with the cell dark (in units of the dark lift)
                const double xs = (c15Excess (z) - darkExcess) * invDarkX;
                dXs[c] = (xs - xsNow[c]) / ctrlEvery;
                Cell dark;
                dividerGains (dark, limitAmt[c], o, t, z);
                dNom[c] = (o - nomNow[c]) / ctrlEvery;
            }
        }
        {
            // the rear switch, moved so it doesn't click
            const double padTarget = range50 ? 0.0 : -tune.padDb;
            if (std::abs (padTarget - padDbNow) > 1.0e-5)
            {
                padDb1 += glideK * (padTarget - padDb1);
                padDbNow += glideK * (padDb1 - padDbNow);
                padNow = std::pow (10.0, padDbNow / 20.0);
            }
        }
        for (int c = 0; c < numCh; ++c)
        {
            prGain[c] += (prTarget[c] - prGain[c]) * smoothK;
            if (std::abs (gainDbTarget[c] - gainDb[c]) > 1.0e-5 || std::abs (gainDbTarget[c] - gainDb1[c]) > 1.0e-5)
            {
                gainDb1[c] += glideK * (gainDbTarget[c] - gainDb1[c]);
                gainDb[c] += glideK * (gainDb1[c] - gainDb[c]);
                ampGain[c] = std::pow (10.0, gainDb[c] / 20.0);
            }
        }

        for (int c = 0; c < numCh; ++c)
        {
            auto& s = ch[c];
            // the pad, then the input transformer at the line level (flux: saturation and hysteresis; the
            // core's error passes no DC)
            double x = s.inHp.process (io[c][i]) * padNow;
            const double dIn = x * fluxStep;
            s.inFlux = s.inFlux * fluxLeak + dIn;
            s.inHyst = hysteresis (s.inHyst, dIn * inHw);
            const double ei = inSatV * s.inFlux * s.inFlux * s.inFlux + tune.inHystV * s.inHyst;
            s.inHystLp += hystLpK * (ei - s.inHystLp);
            x -= ei - s.inHystLp;

            gOut[c] += dOut[c];
            gTap[c] += dTap[c];
            nomNow[c] += dNom[c];
            xsNow[c] += dXs[c];
            const double vo = x * src * gOut[c];

            // the sidechain: ahead of the cell for the plug-in's high-pass (see the LA2A), then the tap, PEAK
            // REDUCTION, C6, Q7 with the HF contour, the lamp driver with C13, the step-up to the panel
            double sc = useKey ? (double) key[c][i] : x;
            if (useHp) { s.scHp.step(); sc = s.scHp.process (sc); }
            sc *= src * (useKey ? nominalTap : gTap[c]) * prGain[c];
            sc = s.c6.processD (sc);
            {
                const double y = hfB0 * sc + s.hfZ;
                s.hfZ = hfB1 * sc - hfA1 * y;
                sc = y;
            }
            {
                const double y = drvB0 * sc + s.drvZ;
                s.drvZ = drvB1 * sc - drvA1 * y;
                sc = y;
            }
            const double z = sc * scGain * invDrv;
            // the lamp driver's power, read with ADAA over two half-sample steps (the midpoint from a cubic
            // through four samples), a sample behind: over one step its harmonics near the model's rate folded
            // down to a few hundred Hz, which the lamp and cell follow
            s.zHist[0] = s.zHist[1]; s.zHist[1] = s.zHist[2]; s.zHist[2] = s.zHist[3]; s.zHist[3] = z;
            const double za = s.zHist[1], zb = s.zHist[2];
            const double zm = 0.5625 * (za + zb) - 0.0625 * (s.zHist[0] + s.zHist[3]);
            const double Fa = s.zFa, Fm = drvPower.integral (zm), Fb = drvPower.integral (zb);
            s.zFa = Fb;
            const double d1 = zm - za, d2 = zb - zm;
            const double pw = 0.5 * ((std::abs (d1) > 1.0e-6 ? (Fm - Fa) / d1 : drvPower.value (0.5 * (za + zm)))
                                   + (std::abs (d2) > 1.0e-6 ? (Fb - Fm) / d2 : drvPower.value (0.5 * (zm + zb))));
            s.light += aEl * (drvV * drvV * pw - s.light);
            lightNow[c] = std::max (0.0, s.lightLp.processD (s.light));

            // GAIN, then the amplifier (closed loop; its swing at the half-supply point)
            const double u = vo * ampGain[c] * tune.ampGain * invClipP;
            const double res = ampCurve.process ((float) u, s.amp);
            double y = clipP * (u + s.ampResHp.processD (res)) * outScale;
            s.traj[(size_t) i] = s.trajDelay.process (gainToDb ((float) (padNow * nomNow[c] * ampGain[c] * staticConst)));
            s.gOut[(size_t) i] = (float) std::max (ampGain[c], 1.0e-6);
            s.kNow[(size_t) i] = (float) xsNow[c];

            // output transformer (its memory follows GAIN down: see the LA2A)
            const double g = s.gOut[(size_t) i];
            if (g < s.gOutPrev)
            {
                const double rr = g / s.gOutPrev;
                s.outFlux *= rr;
                s.outHyst *= rr;
                s.outHystLp *= rr;
                s.ampResHp.scaleState (rr);
            }
            s.gOutPrev = g;
            const double dOutF = y * fluxStep;
            s.outFlux = s.outFlux * fluxLeak + dOutF;
            s.outHyst = hysteresis (s.outHyst, dOutF * outHw);
            const double eo = outSatV * s.outFlux * s.outFlux * s.outFlux + tune.outHystV * s.outHyst;
            s.outHystLp += hystLpK * (eo - s.outHystLp);
            y -= eo - s.outHystLp;
            io[c][i] = (float) y;
        }
        // the cell, every sample (linked: one cell lit by the brighter lamp)
        if (link)
        {
            updateCell (cellRun[0], std::max (lightNow[0], lightNow[1]));
            condAcc[0][0] += cellRun[0].gFast;
            condAcc[0][1] += cellRun[0].gMem;
        }
        else
            for (int c = 0; c < numCh; ++c)
            {
                updateCell (cellRun[c], lightNow[c]);
                condAcc[c][0] += cellRun[c].gFast;
                condAcc[c][1] += cellRun[c].gMem;
            }
    }

    // the output roll-off and C15's GR-dependent lift (its weight delayed to line up with the filters)
    for (int c = 0; c < numCh; ++c)
    {
        auto& s = ch[c];
        float* y = io[c];
        std::copy (y, y + n, s.xs.begin());
        s.outFir.process (y, n);
        s.xsFir.process (s.xs.data(), n);
        for (int i = 0; i < n; ++i)
        {
            const float k = s.kDelay.process (s.kNow[(size_t) i]);
            y[i] += k * (float) darkExcess * s.xs[(size_t) i];
        }
        s.padOut.process (y, n);
    }
    for (int c = 0; c < numCh; ++c)
    {
        double o, t, z;
        dividerGains (cell[c], limitAmt[c], o, t, z);
        grDb[c] = std::max (0.0f, gainToDb ((float) (nominalOut[c] / std::max (o, 1.0e-9))));
    }
    if (numCh == 1) grDb[1] = grDb[0];
}

} // namespace cc
