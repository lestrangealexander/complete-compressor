// Complete Compressor — the LA2A
#include "La2a.h"
#include "../engine/OsFilters.h"

namespace cc
{
namespace
{
    /** Smooth limiter: z / (1 + |z|^k)^(1/k). Flat (no 3rd-harmonic bend) at small signals, a soft knee. */
    double softLimit (double z, double k) noexcept
    {
        return z / std::pow (1.0 + std::pow (std::abs (z), k), 1.0 / k);
    }

    constexpr double kFluxRef = 0.05;    // V-s: about +15 dBu at 20 Hz
    constexpr double kFluxVolts = 10.0;  // volts of error at the reference flux, per unit of `sat`
    constexpr double kLightRef = 1.0e4;  // 100 V RMS on the panel, squared
} // namespace

La2aTuning La2a::tuningFor (int v)
{
    La2aTuning t;    // reissue: the fitted unit
    if (v == 0)
    {
        // Vintage voice: the same circuit with period parts. Set from the known differences (older
        // transformers roll off earlier and saturate sooner, aged tubes add a little more second harmonic,
        // older T4 cells release more slowly), not measured.
        t.outLpHz = 32000.0;
        t.outLpQ = 0.68;
        t.inSat *= 1.8;
        t.outSat *= 1.8;
        t.ampH2 *= 1.5;
        t.tauSlow *= 1.35;
        t.memShare *= 1.1;
        t.tauAttack *= 1.15;
    }
    return t;
}

La2a::La2a()
{
    tunes[0] = tuningFor (0);
    tunes[1] = tuningFor (1);
    tune = tunes[0];
}

void La2a::Chan::reset()
{
    inHp.reset(); outHp.reset(); hpSc1.reset(); hpSc2.reset(); hf.reset(); outLp.reset();
    up1.reset(); up2.reset(); dn1.reset(); dn2.reset(); pad4.reset(); padOut.reset();
    inFlux = outFlux = light = 0.0;
    amp = {}; drv = {};
    scState = 0.0f;
}

void La2a::setTuning (const La2aTuning& t)
{
    tunes[0] = tunes[1] = tune = t;
    tuningLocked = true;
    curvesBuilt = false;
    prepare (rate, factor, quality, 0);
}

void La2a::prepare (double r, int f, int q, int)
{
    rate = r;
    factor = std::max (1, f);
    quality = q;
    tune = tunes[voice];
    ctrlEvery = std::max (1, (int) std::lround (rate / 24000.0));
    smoothK = 1.0 - std::exp (-1.0 / (rate * 0.02));
    if (! curvesBuilt)   // the curves don't depend on the rate: built once, so a quality change computes nothing here
    {
        for (int v = 0; v < 2; ++v)
        {
            const double k = tunes[v].ampKnee, h2 = tunes[v].ampH2;
            ampCurves[v].build ([k, h2] (double w) { return softLimit (w + h2 * w * w, k) - w; }, -8.0, 8.0, 4097);
        }
        const double kd = tune.drvKnee;
        drvCurve.build ([kd] (double z) { return softLimit (z, kd) - z; }, -8.0, 8.0, 2049);
        curvesBuilt = true;
    }
    rebuildFilters (true);
    gainSteps = std::max (1, (int) std::lround (rate * 0.02));
    reset();
}

void La2a::rebuildFilters (bool full)
{
    // the amplifier's own oversampling, once the model runs at 88.2 kHz or more (the signal is then
    // band-limited enough for half-bands): 2x at ECO, 4x at STD and HQ. Its delay: 17 samples for one
    // stage, 17 + 6.5 padded to 24 for two
    ampStages = rate < 88000.0 ? 0 : (quality == 0 ? 1 : 2);
    const int localDelay = ampStages == 0 ? 0 : (ampStages == 1 ? 17 : 24);
    // the output transformer's high-frequency roll-off: the magnitude of a two-pole low-pass, made
    // linear-phase; the rest of the model's delay budget is a plain delay
    const int firDelay = factor == 1 ? 8 : 16;
    const double fc = tune.outLpHz, q = tune.outLpQ;
    const auto taps = linearPhaseFir ([fc, q] (double f)
    {
        const double r = f / fc;
        return 1.0 / std::sqrt ((1.0 - r * r) * (1.0 - r * r) + (r / q) * (r / q));
    }, firDelay, rate);
    const int rest = kModelDelay * factor - localDelay - firDelay;
    for (auto& c : ch)
    {
        c.inHp.setHighPass (tune.inHpHz, rate);
        c.outHp.setHighPass (tune.outHpHz, rate);
        if (! full) { c.outLp.updateTaps (taps); continue; }   // a voice change: the filters keep their state
        c.outLp.setTaps (taps);
        c.up1.setTaps (osf::kHalfBand0, osf::kHalfBandTaps[0]);
        c.dn1.setTaps (osf::kHalfBand0, osf::kHalfBandTaps[0]);
        c.up2.setTaps (osf::kHalfBand1, osf::kHalfBandTaps[1]);
        c.dn2.setTaps (osf::kHalfBand1, osf::kHalfBandTaps[1]);
        c.pad4.setLength (2);
        c.padOut.setLength (std::max (0, rest));
    }
    scHpfBuilt = -1.0f;
    hfBuilt = -1.0;
    const double dt = ctrlEvery / rate;
    aEl = 1.0 - std::exp (-1.0 / (rate * tune.elTau));
    aAtt = 1.0 - std::exp (-dt / tune.tauAttack);
    aFast = 1.0 - std::exp (-dt / tune.tauFast);
    aCharge = 1.0 - std::exp (-dt / tune.tauCharge);
    slowPerStep = dt;
    updateNominal();
}

void La2a::updateNominal() noexcept
{
    // the attenuator's loss with the cell dark: the level reference for gain reduction and auto gain
    Cell dark;
    double o, t;
    dividerGains (dark, 0.0, o, t);
    nominalTap = t;
    for (int c = 0; c < 2; ++c)
    {
        dividerGains (dark, limit[c] ? 1.0 : 0.0, o, t);
        nominalOut[c] = o;
    }
}

void La2a::reset()
{
    for (auto& c : ch) c.reset();
    for (auto& c : cell) c.reset();
    for (int c = 0; c < 2; ++c)
    {
        Cell dark;
        limitAmt[c] = limitTarget[c];
        dividerGains (dark, limitAmt[c], gOut[c], gTap[c]);
        dOut[c] = dTap[c] = 0.0;
        grDb[c] = 0.0f;
    }
    ctrlCount = 0;
    for (int c = 0; c < 2; ++c)
    {
        prGain[c] = prTarget[c];
        gainDb[c] = 20.0 * std::log10 (std::max (gainTarget[c], 1.0e-6));
        ampGain[c] = gainTarget[c];
        gainLeft[c] = 0;
    }
}

void La2a::setParams (const StereoParams& sp, const SharedParams& s)
{
    const auto& p = sp.ch[0];
    const int v = std::clamp ((int) std::lround (p[la2a::Voice]), 0, 1);
    if (v != voice)
    {
        voice = v;
        tune = tunes[v];
        rebuildFilters (false);   // coefficients only: the circuit keeps its state, so a voice change doesn't click
        for (auto& c : ch)        // the amplifier curve's running integral now belongs to the new curve
            if (c.amp.primed) c.amp.Fx = ampCurves[v].integral (c.amp.x);
        const double dt = ctrlEvery / rate;
        aAtt = 1.0 - std::exp (-dt / tune.tauAttack);
        aFast = 1.0 - std::exp (-dt / tune.tauFast);
        aCharge = 1.0 - std::exp (-dt / tune.tauCharge);
    }
    bool limitChanged = false;
    for (int c = 0; c < 2; ++c)
    {
        const auto& q = sp.ch[c];
        const bool lim = q[la2a::Mode] > 0.5f;
        limitChanged |= lim != limit[c];
        limit[c] = lim;
        limitTarget[c] = lim ? 1.0 : 0.0;
        prTarget[c] = taper (q[la2a::PeakReduction] * 0.01, tune.prTaper) * std::pow (10.0, tune.scGainDb / 20.0);
        const double g = taper (q[la2a::Gain] * 0.01, tune.gainTaper) * tune.ampMaxGain;
        if (g != gainTarget[c])
        {
            gainTarget[c] = g;
            gainLeft[c] = gainSteps;
            gainDbStep[c] = (20.0 * std::log10 (std::max (g, 1.0e-6)) - gainDb[c]) / gainSteps;
        }
    }
    if (limitChanged) updateNominal();
    hfTarget = std::clamp (p[la2a::HfEmphasis] * 0.01, 0.0, 1.0);
    linked = s.linked;
    extKey = s.extKey;
    scHpfHz = s.scHpfHz;

    if (std::abs (scHpfHz - scHpfBuilt) > 0.01f)
    {
        scHpfBuilt = scHpfHz;
        for (auto& c : ch)
        {
            if (scHpfHz > 0.0f) { c.hpSc1.setHighPass (scHpfHz, rate); c.hpSc2.setHighPass (scHpfHz, rate); }
        }
    }
    if (std::abs (hfTarget - hfBuilt) > 1.0e-4)
    {
        hfBuilt = hfTarget;
        for (auto& c : ch) c.hf.setHighShelf (tune.hfEmphasisHz, rate, tune.hfEmphasisDb * 2.0 * hfTarget);
    }
}

void La2a::dividerGains (const Cell& c, double limitAmount, double& out, double& tap) const noexcept
{
    // 68k in series, then (in LIMIT) the 2.7k, then the cell's shunt to ground; the sidechain taps above
    // the 2.7k. limitAmount blends the two positions so the switch moves smoothly.
    const double gl = 1.0 / tune.rDark + c.gFast + c.gMem;
    const double rsh = 1.0 / (gl + 1.0 / tune.rParallel);
    const double rl = limitAmount * tune.rLimit;
    const double d = tune.rSeries + rl + rsh;
    out = rsh / d;
    tap = (rl + rsh) / d;
}

void La2a::updateCell (Cell& c, double light) noexcept
{
    const double target = tune.kCell * std::pow (std::max (light, 0.0) / kLightRef, tune.q);
    c.gFast += (target - c.gFast) * (target > c.gFast ? aAtt : aFast);
    const double mem = tune.memShare * c.gFast;
    if (mem > c.gMem)
        c.gMem += (mem - c.gMem) * aCharge;
    else
    {
        // the slow part releases more slowly the more the cell has been lit (the T4's memory)
        const double fill = std::min (1.0, c.gMem * 20000.0);
        const double tau = tune.tauSlow * (1.0 + tune.history * fill);
        c.gMem += (mem - c.gMem) * (1.0 - std::exp (-slowPerStep / tau));
    }
}

float La2a::staticGainDb (int c) const noexcept
{
    c &= 1;
    return gainToDb ((float) (nominalOut[c] * gainTarget[c]));
}

void La2a::process (float* const* io, const float* const* key, int numCh, int n) noexcept
{
    numCh = std::clamp (numCh, 1, 2);
    const double fluxLeak = 1.0 - 2.0 * kPi * 2.0 / rate, fluxStep = 1.0 / (rate * kFluxRef);
    const double inSatV = tune.inSat * kFluxVolts, outSatV = tune.outSat * kFluxVolts;
    const double clip = tune.ampClipV, invClip = 1.0 / clip, drvV = tune.drvClipV, invDrv = 1.0 / drvV;
    const bool useHp = scHpfHz > 0.0f, useKey = extKey && key != nullptr;
    const bool link = linked && numCh == 2;
    const double limitStep = (double) ctrlEvery / (rate * 0.02);

    for (int i = 0; i < n; ++i)
    {
        if (--ctrlCount <= 0)
        {
            ctrlCount = ctrlEvery;
            if (link)
            {
                updateCell (cell[0], std::max (ch[0].light, ch[1].light));
                cell[1] = cell[0];
            }
            else
                for (int c = 0; c < numCh; ++c) updateCell (cell[c], ch[c].light);
            for (int c = 0; c < numCh; ++c)
            {
                limitAmt[c] += std::clamp (limitTarget[c] - limitAmt[c], -limitStep, limitStep);
                double o, t;
                dividerGains (cell[c], limitAmt[c], o, t);
                dOut[c] = (o - gOut[c]) / ctrlEvery;
                dTap[c] = (t - gTap[c]) / ctrlEvery;
            }
        }
        for (int c = 0; c < numCh; ++c)
        {
            prGain[c] += (prTarget[c] - prGain[c]) * smoothK;
            if (gainLeft[c] > 0)
            {
                gainDb[c] += gainDbStep[c];
                if (--gainLeft[c] == 0) gainDb[c] = 20.0 * std::log10 (std::max (gainTarget[c], 1.0e-6));
                ampGain[c] = std::pow (10.0, gainDb[c] / 20.0);
            }
        }

        for (int c = 0; c < numCh; ++c)
        {
            auto& s = ch[c];
            double x = s.inHp.process (io[c][i]);
            // input transformer: flux (the integral of the voltage) bends the magnetising current
            s.inFlux = s.inFlux * fluxLeak + x * fluxStep;
            x -= inSatV * s.inFlux * s.inFlux * s.inFlux;

            gOut[c] += dOut[c];
            gTap[c] += dTap[c];
            const double vo = x * gOut[c];
            double sc = useKey ? (double) key[c][i] * nominalTap : x * gTap[c];
            if (useHp) sc = s.hpSc2.process (s.hpSc1.process ((float) sc));
            sc = s.hf.process ((float) (sc * prGain[c]));
            const double z = sc * invDrv;
            sc = drvV * (z + drvCurve.value (z));
            s.light += aEl * (sc * sc - s.light);

            // GAIN pot, 12AX7 / 12BH7 amplifier with overall feedback: nearly linear, a little second
            // harmonic, a soft limit near +20 dBu
            const float w = (float) (vo * ampGain[c] * invClip);
            double y;
            if (ampStages == 2)
            {
                const auto& curve = ampCurves[voice];
                float a[2], b[4];
                s.up1.process (w, a);
                s.up2.process (a[0], b);
                s.up2.process (a[1], b + 2);
                for (auto& v : b) v = s.pad4.process (v + curve.process (v, s.amp));
                const float lo0 = s.dn2.process (b[0], b[1]), lo1 = s.dn2.process (b[2], b[3]);
                y = clip * (double) s.dn1.process (lo0, lo1);
            }
            else if (ampStages == 1)
            {
                const auto& curve = ampCurves[voice];
                float a[2];
                s.up1.process (w, a);
                for (auto& v : a) v += curve.process (v, s.amp);
                y = clip * (double) s.dn1.process (a[0], a[1]);
            }
            else
                y = clip * (w + ampCurves[voice].process (w, s.amp));

            // output transformer
            y = s.outHp.process ((float) y);
            s.outFlux = s.outFlux * fluxLeak + y * fluxStep;
            y -= outSatV * s.outFlux * s.outFlux * s.outFlux;
            io[c][i] = s.padOut.process (s.outLp.process ((float) y));
        }
    }
    for (int c = 0; c < numCh; ++c)
        grDb[c] = std::max (0.0f, gainToDb ((float) (nominalOut[c] / std::max (gOut[c], 1.0e-9))));
    if (numCh == 1) grDb[1] = grDb[0];
}

} // namespace cc
