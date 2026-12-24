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
    constexpr double kPanelDriverA = 4.0e-3;   // the 6AQ5's extra average current at full panel drive (A)

    /** A core's hysteresis state (-1 .. 1) after the flux moves by d (in switching widths): it runs toward
        the direction of travel and saturates there, whatever the speed (rate-independent, Duhem). */
    inline double hysteresis (double h, double d) noexcept
    {
        const double a = std::abs (d);
        const double target = d >= 0.0 ? 1.0 : -1.0;
        const double k = a < 0.05 ? a * (1.0 - 0.5 * a) : 1.0 - std::exp (-a);   // 1 - e^-a
        return h + (target - h) * k;
    }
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
        t.outLpHz = 28000.0;   // older output transformer: less of a lift, a little more roll-off
        t.outLpQ = 0.8;
        t.inSat *= 1.8;
        t.outSat *= 1.8;
        t.ampH2 *= 1.5;
        t.inHystV *= 2.0;     // older iron: more hysteresis
        t.outHystV *= 2.0;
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
    inHp.reset(); scHp.reset(); hf.reset(); outLp.reset(); resHp.reset();
    for (auto& u : up) u.reset();
    for (auto& d : dn) d.reset();
    pad.reset(); padOut.reset();
    std::fill (w.begin(), w.end(), 0.0f);
    inFlux = outFlux = light = 0.0;
    inHyst = outHyst = inHystLp = outHystLp = shift = sagI = sagI1 = 0.0;
    tube = {}; tubeOld = {};
    fadeLeft = fadeLen = 0;
    lightLp.reset();
    amp = {}; drv = {};
    zHist[0] = zHist[1] = zHist[2] = zHist[3] = 0.0;
    scState = 0.0f;
}

void La2a::setTuning (const La2aTuning& t)
{
    tunes[0] = tunes[1] = tune = t;
    tuningLocked = true;
    curvesBuilt = false;
    for (auto& d : firCache) d.rate = 0.0;   // the output filter's design depends on the constants too
    prepare (rate, factor, quality, maxBlock);
}

void La2a::prepareAll (double sessionRate, int maxSessionBlock)
{
    // the largest block (the highest factor) first, so every buffer is allocated at its biggest
    for (int q = kNumQualities - 1; q >= 0; --q)
    {
        const int ri = factorIndexFor (ModelId::LA2A, q, sessionRate);
        prepare (sessionRate * (double) (1 << ri), 1 << ri, q, maxSessionBlock << ri);
    }
}

void La2a::prepare (double r, int f, int q, int block)
{
    rate = r;
    if (block > 0) maxBlock = block;
    factor = std::max (1, f);
    quality = q;
    tune = tunes[voice];
    // the photoresistor is updated at 24 kHz (48 kHz at HQ), linearly interpolated in between
    ctrlEvery = std::max (1, (int) std::lround (rate / (quality == 2 ? 48000.0 : 24000.0)));
    smoothK = 1.0 - std::exp (-1.0 / (rate * 0.02));
    if (! curvesBuilt)   // the curves don't depend on the rate: built once, so a quality change computes nothing here
    {
        // the two amplifiers, solved from the circuit (shared by every instance)
        TubeAmpDesign reissue;
        reissue.rLoad = 11.0e3;
        TubeAmpDesign vintage = reissue;
        vintage.v1.kg1 = vintage.v2.kg1 = 1350.0;   // older, lower-emission 12AX7s
        vintage.v1.mu = vintage.v2.mu = 88.0;
        vintage.supply = 260.0;
        vintage.rk1 = 5.6e3;
        vintage.supplyR = 1.8e3;
        tubes[0].build (vintage);
        tubes[1].build (reissue);
        const double kd = tune.drvKnee;
        // the panel's drive power: the 6AQ5's soft limit, squared (read with ADAA: sampled plainly, its
        // high harmonics fold back to low frequencies the panel follows, and modulate the gain)
        drvPower.build ([kd] (double z) { const double v = softLimit (z, kd); return v * v; }, -8.0, 8.0, 2049);
        curvesBuilt = true;
    }
    rebuildFilters (true);
    glideK = 1.0 - std::exp (-1.0 / (rate * 0.005));
    reset();
}

void La2a::rebuildFilters (bool full)
{
    // the amplifier's own oversampling, once the model runs at 88.2 kHz or more (the signal is then
    // band-limited enough for half-bands): 4x more at ECO, 8x more at STD and HQ. Its delay in model
    // samples: 17 + 6.5 (padded to 24) for two stages, 17 + 6.5 + 2.75 (padded to 27) for three
    ampStages = rate < 88000.0 ? 0 : (quality == 0 ? 2 : 3);
    const int localDelay = ampStages == 0 ? 0 : (ampStages == 2 ? 24 : 27);
    const int padInner = ampStages == 2 ? 2 : 6;   // at the innermost rate
    // the output transformer's high-frequency roll-off: the magnitude of a two-pole low-pass, made
    // linear-phase; the rest of the model's delay budget is a plain delay. Both voices' filters are
    // designed here, so a voice change on the audio thread only swaps coefficients.
    const int firDelay = factor == 1 ? 8 : (factor == 2 ? 16 : 32);
    if (full)
    {
        // from the cache when prepareAll has designed it (no allocation on the audio thread)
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
            for (int v = 0; v < 2; ++v)
            {
                const double fc = tunes[v].outLpHz, q = tunes[v].outLpQ;
                hit->taps[v] = linearPhaseFir ([fc, q] (double f)
                {
                    const double r = f / fc;
                    return 1.0 / std::sqrt ((1.0 - r * r) * (1.0 - r * r) + (r / q) * (r / q));
                }, firDelay, rate);
            }
        }
        for (int v = 0; v < 2; ++v) outTaps[v].assign (hit->taps[v].begin(), hit->taps[v].end());
    }
    const auto& taps = outTaps[voice];
    const int rest = modelDelayFor (rate / factor) * factor - localDelay - firDelay;
    for (auto& c : ch)
    {
        c.inHp.setHighPass (tune.inHpHz, rate);
        c.scHp.prepare (rate, rate);
        c.resHp.setHighPass (5.0, rate * (double) (1 << ampStages));
        if (! full) { c.outLp.updateTaps (taps); continue; }   // a voice change: the filters keep their state
        // buffers and half-bands are set up once, at the largest block; later only cleared
        if (maxBlock > capBlock)
        {
            const int cb = maxBlock;
            opSupply.assign ((size_t) cb, 1.0f);
            c.traj.assign ((size_t) cb, 0.0f);
            c.gOut.assign ((size_t) cb, 1.0f);
            c.gAmp.assign ((size_t) cb, 1.0f);
            opSupply2.assign ((size_t) cb, 1.0f);
            c.w.assign ((size_t) cb, 0.0f);
            for (int k = 0; k < 3; ++k) c.stage[k].assign ((size_t) (cb << (k + 1)), 0.0f);
            const double* hb[3] = { osf::kHalfBand0, osf::kHalfBand1, osf::kHalfBand2 };
            for (int k = 0; k < 3; ++k)
            {
                c.up[k].setTaps (hb[k], osf::kHalfBandTaps[k], cb << k);
                c.dn[k].setTaps (hb[k], osf::kHalfBandTaps[k], cb << k);
            }
        }
        c.outLp.setTaps (taps, std::max (maxBlock, capBlock));
        c.pad.setLength (padInner);
        c.padOut.setLength (std::max (0, rest));
        c.trajDelay.setLength (modelDelayFor (rate / factor) * factor);   // GAIN acts at the input's sample; the output is this much later
        c.gainAtOut.setLength (localDelay);              // ... and reaches the output transformer after the amplifier
        c.gainAtAmp.setLength (ampStages == 0 ? 0 : (ampStages == 2 ? 12 : 13));   // ... and the curve, half way
    }
    if (full) capBlock = std::max (capBlock, maxBlock);
    hfBuilt = -1.0;
    const double dt = 1.0 / rate;   // the cell's step: every sample
    aEl = 1.0 - std::exp (-1.0 / (rate * tune.elTau));
    for (auto& c : ch) c.lightLp.set (Biquad::lowPass (1000.0, rate, 0.7071));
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
    for (auto& c : ch) { c.reset(); c.zFa = curvesBuilt ? drvPower.integral (0.0) : 0.0; }
    for (auto& c : cell) c.reset();
    for (auto& c : cellRun) c.reset();
    for (int c = 0; c < 2; ++c)
    {
        Cell dark;
        limitAmt[c] = limitTarget[c];
        dividerGains (dark, limitAmt[c], gOut[c], gTap[c]);
        dOut[c] = dTap[c] = dNom[c] = 0.0;
        nomNow[c] = nominalOut[c];
        grDb[c] = 0.0f;
    }
    ctrlCount = ctrlEvery;
    condAcc[0][0] = condAcc[0][1] = condAcc[1][0] = condAcc[1][1] = 0.0;
    for (int c = 0; c < 2; ++c)
    {
        prGain[c] = prTarget[c];
        gainDb[c] = gainDb1[c] = gainDbTarget[c] = 20.0 * std::log10 (std::max (gainTarget[c], 1.0e-6));
        ampGain[c] = std::max (gainTarget[c], 1.0e-6);
        const float st = gainToDb ((float) (nominalOut[c] * ampGain[c]));
        ch[c].trajDelay.fill (st);
        const float g = (float) std::max (ampGain[c], 1.0e-6);
        ch[c].gainAtOut.fill (g);
        ch[c].gainAtAmp.fill (g);
        ch[c].gAmpPrev = ch[c].gOutPrev = ch[c].gInPrev = g;
        std::fill (ch[c].traj.begin(), ch[c].traj.end(), st);
    }
}

void La2a::setParams (const StereoParams& sp, const SharedParams& s)
{
    const auto& p = sp.ch[0];
    const int v = std::clamp ((int) std::lround (p[la2a::Voice]), 0, 1);
    if (v != voice)
    {
        oldVoice = voice;
        voice = v;
        tune = tunes[v];
        rebuildFilters (false);   // coefficients only: the circuit keeps its state, so a voice change doesn't click
        // the two amplifiers differ (tubes, supply), so the old one fades out over 10 ms while the new one
        // takes over from the same state
        const int len = std::max (1, (int) (0.01 * rate)) << ampStages;
        for (auto& c : ch)
        {
            c.tubeOld = c.tube;
            tubes[v].reprime (c.tube);
            c.fadeLeft = c.fadeLen = len;
        }
        const double dt = 1.0 / rate;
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
        const double g = taper (q[la2a::Gain] * 0.01, tune.gainTaper) * tubes[voice].smallSignalGain();
        gainTarget[c] = g;
        gainDbTarget[c] = 20.0 * std::log10 (std::max (g, 1.0e-6));
    }
    if (limitChanged) updateNominal();
    hfTarget = std::clamp (p[la2a::HfEmphasis] * 0.01, 0.0, 1.0);
    linked = s.linked;
    extKey = s.extKey;
    scHpfHz = s.scHpfHz;
    for (auto& c : ch) c.scHp.setCutoff (scHpfHz);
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
    constexpr double kSwitchW = 0.02;   // (the fit to the SignalTrain recordings is unchanged: 0.951 dB rms either way)
    const double target = tune.kCell * std::pow (std::max (light, 0.0) / kLightRef, tune.q);
    {
        // attack or release by the sign of the difference, blended over a few per cent of the level rather than
        // switched (stepped every sample on the light's ripple, a hard switch makes harmonics that fold back)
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
    const auto& tubeAmp = tubes[voice];
    const auto& oldAmp = tubes[oldVoice];
    const auto& dsn = tubeAmp.design();
    const double clip = tubeAmp.referenceVolts(), invClip = 1.0 / clip, drvV = tune.drvClipV, invDrv = 1.0 / drvV;
    // bias shift: grid current charges the coupling capacitor, the grid resistor drains it
    const double dtS = 1.0 / rate, shiftLeak = std::exp (-dtS / (dsn.rg2 * dsn.cc2)), shiftPerAmp = dtS / dsn.cc2;
    const double dtTop = dtS / (1 << ampStages);
    const double shiftLeakTop = std::exp (-dtTop / (dsn.rg2 * dsn.cc2)), shiftPerAmpTop = dtTop / dsn.cc2;
    // supply sag: the amplifier's and the 6AQ5's extra current through the supply's resistance and filter
    const double sagA = 1.0 - std::exp (-2.0 * dtS / dsn.supplyTau), sagPerAmp = dsn.supplyR / dsn.supply;
    // hysteresis: how far the core's state moves per unit of flux (rate-independent)
    const double inHw = 1.0 / tune.inHystW, outHw = 1.0 / tune.outHystW;
    const double hystLpK = 2.0 * kPi * 2.0 / rate;
    const bool useHp = ch[0].scHp.isActive() || ch[1].scHp.isActive(), useKey = extKey && key != nullptr;
    const bool link = linked && numCh == 2;
    const double limitStep = (double) ctrlEvery / (rate * 0.02);
    double lightNow[2] = {};

    for (int i = 0; i < n; ++i)
    {
        if (--ctrlCount <= 0)
        {
            ctrlCount = ctrlEvery;
            // the divider takes the cell's conductance averaged over the step (not a single sample of it), so
            // its ripple can't alias into the gain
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
                double o, t;
                dividerGains (cell[c], limitAmt[c], o, t);
                dOut[c] = (o - gOut[c]) / ctrlEvery;
                dTap[c] = (t - gTap[c]) / ctrlEvery;
                // the static gain follows the switch as the audio does (the divider with the cell dark)
                Cell dark;
                dividerGains (dark, limitAmt[c], o, t);
                dNom[c] = (o - nomNow[c]) / ctrlEvery;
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
            double x = s.inHp.process (io[c][i]);
            // input transformer: flux (the integral of the voltage) bends the magnetising current (saturation),
            // and the core's hysteresis adds a step each time the flux turns round
            const double dIn = x * fluxStep;
            s.inFlux = s.inFlux * fluxLeak + dIn;
            s.inHyst = hysteresis (s.inHyst, dIn * inHw);
            // the core's error (its magnetising current through the source) passes no DC: a transformer's
            // output is the change in its flux
            const double ei = inSatV * s.inFlux * s.inFlux * s.inFlux + tune.inHystV * s.inHyst;
            s.inHystLp += hystLpK * (ei - s.inHystLp);
            x -= ei - s.inHystLp;

            gOut[c] += dOut[c];
            gTap[c] += dTap[c];
            nomNow[c] += dNom[c];
            const double vo = x * gOut[c];
            // the sidechain high-pass works on the signal ahead of the cell (the LA2A detects after it): a
            // filter after the cell would see every move of the cell's gain on a big low note as an edge
            double sc = useKey ? (double) key[c][i] : x;
            if (useHp) { s.scHp.step(); sc = s.scHp.process (sc); }
            sc *= useKey ? nominalTap : gTap[c];
            sc = s.hf.process ((float) (sc * prGain[c]));
            const double z = sc * invDrv;
            // (6AQ5 output / its limit)^2, read with ADAA over two half-sample steps (the midpoint from a cubic
            // through four samples), a sample behind: over one step the squared limit's harmonics near the
            // model's rate folded down to a few hundred Hz, which the panel and cell follow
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

            // GAIN pot into the 12AX7 / 12BH7 amplifier: the amplifier itself runs below, a block at a time
            const double w = vo * ampGain[c] * invClip;
            s.w[(size_t) i] = (float) w;
            s.traj[(size_t) i] = s.trajDelay.process (gainToDb ((float) (nomNow[c] * ampGain[c])));
            const float gNow = (float) std::max (ampGain[c], 1.0e-6);
            s.gOut[(size_t) i] = s.gainAtOut.process (gNow);
            s.gAmp[(size_t) i] = s.gainAtAmp.process (gNow);
            // Turning GAIN down: everything after the pot that remembers the level (the bias shift, the supply
            // sag, the coupling and the output core) comes down with it, as if the lower setting had always
            // been there. A hardware pot turns slowly enough that these follow it; a plug-in control can jump
            // 100 dB in a moment, and those memories would then be left over, far above the new level, where
            // auto gain (which follows the pot) would bring them up to the old one.
            if (gNow < s.gInPrev)
            {
                const double r = gNow / s.gInPrev;
                s.sagI1 *= r;
                s.sagI *= r;
            }
            s.gInPrev = gNow;

            // supply sag: the amplifier's and the panel driver's extra draw (the 6AQ5 draws more as the panel
            // is driven) through the supply's resistance and its two filter sections
            const double extra = tubeAmp.extraCurrent (w) + kPanelDriverA * std::min (1.0, pw);
            s.sagI1 += sagA * (extra - s.sagI1);
            s.sagI += sagA * (s.sagI1 - s.sagI);
            (c == 0 ? opSupply : opSupply2)[(size_t) i] = (float) (1.0 - sagPerAmp * s.sagI);
        }
        // the cell, every sample (linked: one cell lit by the brighter panel)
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

    // the amplifier with overall feedback: nearly linear, a little second harmonic, a soft limit near
    // +20 dBu. Up through the stages, the curve at the top rate, back down.
    for (int c = 0; c < numCh; ++c)
    {
        auto& s = ch[c];
        float* y = io[c];
        const float* opV = c == 0 ? opSupply.data() : opSupply2.data();
        // one amplifier sample: the bias shift from grid current, the curve at the operating point, and
        // after a voice change the old amplifier faded out
        auto amp = [&] (double u, double supply, double leak, double perAmp, double gNow)
        {
            if (gNow < s.gAmpPrev)
            {
                const double r = gNow / s.gAmpPrev;
                s.shift *= r;
                s.resHp.scaleState (r);
            }
            s.gAmpPrev = gNow;
            s.shift = s.shift * leak - tubeAmp.gridCurrentAvg (u, s.tube) * perAmp;
            if (s.shift > -1.0e-4) s.shift = 0.0;   // 0.1 mV: far below anything audible
            tubeAmp.setOperatingPoint (s.shift, supply, s.tube);
            double r = tubeAmp.process ((float) u, s.tube);
            if (s.fadeLeft > 0)
            {
                oldAmp.setOperatingPoint (s.shift, supply, s.tubeOld);
                const double ro = oldAmp.process ((float) u, s.tubeOld);
                const double a = 1.0 - (double) --s.fadeLeft / s.fadeLen;
                r = ro + (r - ro) * a;
            }
            // the output transformer blocks the DC and the slow drift of the amplifier's (asymmetric)
            // distortion; the signal itself stays flat (phase-free) down to the model's 0.2 Hz
            return u + s.resHp.processD (r);
        };
        if (ampStages > 0)
        {
            const float* src = s.w.data();
            int m = n;
            for (int k = 0; k < ampStages; ++k)
            {
                s.up[k].process (src, m, s.stage[k].data());
                src = s.stage[k].data();
                m *= 2;
            }
            float* top = s.stage[ampStages - 1].data();
            // the bias shift runs at the top rate with the curve (grid current comes in sharp pulses near
            // clipping); the supply, which moves slowly, is read once per model-rate sample
            const int sh = ampStages;
            const double leak = shiftLeakTop, perAmp = shiftPerAmpTop;
            double supply = 1.0;
            for (int j = 0; j < m; ++j)
            {
                if ((j & ((1 << sh) - 1)) == 0) supply = opV[j >> sh];
                top[j] = (float) amp (top[j], supply, leak, perAmp, s.gAmp[(size_t) (j >> sh)]);
            }
            s.pad.process (top, m);
            for (int k = ampStages - 1; k >= 0; --k)
            {
                m /= 2;
                s.dn[k].process (s.stage[k].data(), m, k == 0 ? y : s.stage[k - 1].data());
            }
        }
        else
            for (int i = 0; i < n; ++i) y[i] = (float) amp (s.w[(size_t) i], opV[i], shiftLeak, shiftPerAmp, s.gAmp[(size_t) i]);

        // output transformer. Nothing at the output keeps a long memory: the signal has no DC (it was
        // blocked at the input), and the amplifier's distortion and the core's own error are blocked below
        // 5 and 2 Hz where they arise, so turning GAIN (or anything) down leaves no slow tail behind
        for (int i = 0; i < n; ++i)
        {
            const double g = s.gOut[(size_t) i];
            if (g < s.gOutPrev)
            {
                const double r = g / s.gOutPrev;
                s.outFlux *= r;
                s.outHyst *= r;
                s.outHystLp *= r;
            }
            s.gOutPrev = g;
            double v = clip * y[i];
            const double dOutF = v * fluxStep;
            s.outFlux = s.outFlux * fluxLeak + dOutF;
            s.outHyst = hysteresis (s.outHyst, dOutF * outHw);
            const double eo = outSatV * s.outFlux * s.outFlux * s.outFlux + tune.outHystV * s.outHyst;
            s.outHystLp += hystLpK * (eo - s.outHystLp);
            v -= eo - s.outHystLp;
            y[i] = (float) v;
        }
        s.outLp.process (y, n);
        s.padOut.process (y, n);
    }
    for (int c = 0; c < numCh; ++c)
        grDb[c] = std::max (0.0f, gainToDb ((float) (nominalOut[c] / std::max (gOut[c], 1.0e-9))));
    if (numCh == 1) grDb[1] = grDb[0];
}

} // namespace cc
