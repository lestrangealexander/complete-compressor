// Complete Compressor — the TG
#include "Tg.h"

#include <complex>

namespace cc
{
namespace
{
    /** Smooth limiter: z / (1 + |z|^k)^(1/k). */
    double softLimit (double z, double k) noexcept
    {
        return z / std::pow (1.0 + std::pow (std::abs (z), k), 1.0 / k);
    }
    double softLimitAsym (double z, double k, double neg) noexcept
    {
        return z >= 0.0 ? softLimit (z, k) : neg * softLimit (z / neg, k);
    }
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

    // what the output FIR follows besides the transformer: C8 100 pF on VT11's base against R25 7k5, and C21
    // 33 pF across the line amplifier's R65 51k (first-order poles)
    constexpr double kC8Hz = 1.0 / (2.0 * kPi * 7500.0 * 100.0e-12);
    constexpr double kC21Hz = 1.0 / (2.0 * kPi * 51000.0 * 33.0e-12);
} // namespace

Tg::Tg() { computeConstants(); }

void Tg::Chan::reset()
{
    inHp.reset(); scDc.reset(); ampResHp.reset(); scHp.reset();
    inFir.reset(); outFir.reset();
    padOut.reset();
    t = tSc = vbSub = 0.0;
    vbHist[0] = vbHist[1] = vbHist[2] = 0.0;
    inFlux = outFlux = inHyst = outHyst = inHystLp = outHystLp = 0.0;
    amp = {}; ltp = {};
}

void Tg::setTuning (const TgTuning& t)
{
    tune = t;
    curvesBuilt = false;
    for (auto& d : firCache) d.rate = 0.0;
    computeConstants();
    prepare (rate, factor, quality, maxBlock);
}

void Tg::prepareAll (double sessionRate, int maxSessionBlock)
{
    for (int q = kNumQualities - 1; q >= 0; --q)
    {
        const int ri = factorIndexFor (ModelId::TG, q, sessionRate);
        prepare (sessionRate * (double) (1 << ri), 1 << ri, q, maxSessionBlock << ri);
    }
}

double Tg::cellGain (double amps) const noexcept
{
    // one collector's output over VT6's base, small signal: (dV1/du) / (dVb/du) at u = 0
    const double h = 0.5 * std::max (amps, 1.0e-9);
    return (2.0 * tune.nVt * h / (tune.zIs + h) + 2.0 * tune.zRs * h) / (2.0 * tune.rE * h + 2.0 * tune.vt);
}

double Tg::controlCurrent (double vcNow) const noexcept
{
    // VT24 follows the control voltage (VT20 / VT21, VT23): its emitter load gives 0.21 mA per volt, plus R69
    // once VT27 conducts; it saturates against the tail
    const double ve = tune.vCtl + v0 + vcNow;
    const double lin = (v0 + vcNow) / tune.rCtl;
    const double ovl = tune.kneeV * softplus ((ve - tune.vKnee) / tune.kneeV) / tune.r69;
    return iSat * softLimit ((lin + ovl) / iSat, 10.0);
}

void Tg::computeConstants()
{
    // EMI's pad at DC (C24 and C25 open), and VT1
    const double zSh = tune.r79 * tune.rShunt / (tune.r79 + tune.rShunt);
    padGain = zSh / (tune.r78 + zSh) * tune.follower;

    // the rest current: restRangeDb more gain than at the knee (VT27's turn-on), the meter's +10
    const double iKnee = (tune.vKnee - tune.vCtl) / tune.rCtl;
    const double target = cellGain (iKnee) * std::pow (10.0, tune.restRangeDb / 20.0);
    double lo = 1.0e-7, hi = iKnee;
    for (int k = 0; k < 80; ++k)
    {
        const double m = std::sqrt (lo * hi);
        (cellGain (m) > target ? lo : hi) = m;
    }
    iRest = std::sqrt (lo * hi);
    v0 = iRest * tune.rCtl;
    gRest = cellGain (iRest);

    // VT24's saturation: where the current its emitter asks for meets what the tail can give
    iSat = 1.0;   // (no cap while it is found)
    {
        auto excess = [this] (double vcNow)
        {
            const double ve = tune.vCtl + v0 + vcNow;
            const double raw = (v0 + vcNow) / tune.rCtl + tune.kneeV * softplus ((ve - tune.vKnee) / tune.kneeV) / tune.r69;
            const double avail = (tune.vTail - tune.vMeter - tune.vSat - ve) / tune.rTail;
            return raw - avail;
        };
        double a = 0.0, b = 40.0;
        for (int k = 0; k < 80; ++k)
        {
            const double m = 0.5 * (a + b);
            (excess (m) < 0.0 ? a : b) = m;
        }
        const double vcs = 0.5 * (a + b), ve = tune.vCtl + v0 + vcs;
        iSat = (tune.vTail - tune.vMeter - tune.vSat - ve) / tune.rTail;
    }

    // the three diodes with R39: e = R39 I + 3 nVt ln(1 + I / Is), tabulated
    stringDe = 0.01;
    stringTable.assign (3001, 0.0);
    for (size_t k = 1; k < stringTable.size(); ++k)
    {
        const double e = stringDe * (double) k;
        double l = 0.0, h = e / tune.r39;
        for (int it = 0; it < 70; ++it)
        {
            const double m = 0.5 * (l + h);
            (tune.r39 * m + 3.0 * tune.dNVt * std::log1p (m / tune.dIs) < e ? l : h) = m;
        }
        stringTable[k] = 0.5 * (l + h);
    }
    restConstDb = 20.0 * std::log10 (padGain * gRest * tune.ltpGain);
    buildDetector();
    // the control voltage never passes VT17's top swing (less D11)
    ctlDv = 0.005;
    invCtlDv = 1.0 / ctlDv;
    ctlTable.assign ((size_t) std::lround ((tune.veNode + tune.veMax) / ctlDv) + 2, 0.0);
    for (size_t k = 0; k < ctlTable.size(); ++k) ctlTable[k] = controlCurrent (ctlDv * (double) k);
}

double Tg::detectorK (double a, bool lim) const noexcept
{
    // VT13 / VT14: the collector that swings down, up to what the pair's tail allows; VT15 conducts past the
    // back-off; R38 (and in LIMIT R39 with the three diodes) into the virtual earth; VT17 up to its swing; D11
    const double sMax = lim ? tune.sMaxLimit : tune.sMaxComp;
    const double sw = sMax * softLimit (tune.scGain2 * a / sMax, 6.0);
    const double e = sw - (lim ? tune.backOffLimit : tune.backOffComp);
    if (e <= 0.0) return 0.0;
    double iIn = e / tune.r38;
    if (lim)
    {
        const double pos = e / stringDe;
        const int k = (int) pos, ns = (int) stringTable.size();
        iIn += k + 1 < ns ? stringTable[(size_t) k] + (pos - k) * (stringTable[(size_t) k + 1] - stringTable[(size_t) k])
                          : stringTable[(size_t) ns - 1] + (e - stringDe * (ns - 1)) / tune.r39;
    }
    const double vOut = tune.veNode + tune.veMax * softLimit (tune.r41 * iIn / tune.veMax, 8.0);
    return std::max (0.0, vOut - tune.d11);
}

void Tg::buildDetector()
{
    for (int lim = 0; lim < 2; ++lim)
    {
        auto& d = det[lim];
        d.n = 8193;
        d.da = 6.0 / (d.n - 1);       // VT13 / 14's bases, 0..6 V: the swing is at its limit well before
        d.invDa = 1.0 / d.da;
        d.k.assign ((size_t) d.n, 0.0);
        d.kInt.assign ((size_t) d.n, 0.0);
        for (int i = 0; i < d.n; ++i) d.k[(size_t) i] = detectorK (d.da * i, lim == 1);
        for (int i = 1; i < d.n; ++i) d.kInt[(size_t) i] = d.kInt[(size_t) i - 1] + 0.5 * d.da * (d.k[(size_t) i - 1] + d.k[(size_t) i]);
    }
}

double Tg::DetTable::kAt (double a) const noexcept
{
    const double pos = a * invDa;
    if (pos >= n - 1) return k[(size_t) n - 1];
    const int i = (int) pos;
    return k[(size_t) i] + (pos - i) * (k[(size_t) i + 1] - k[(size_t) i]);
}

double Tg::DetTable::kIntAt (double a) const noexcept
{
    const double pos = a * invDa;
    if (pos >= n - 1) return kInt[(size_t) n - 1] + (a - da * (n - 1)) * k[(size_t) n - 1];
    const int i = (int) pos;
    const double u = (pos - i) * da, sl = (k[(size_t) i + 1] - k[(size_t) i]) * invDa;
    return kInt[(size_t) i] + u * (k[(size_t) i] + 0.5 * sl * u);
}

double Tg::DetTable::reach (double vcNow) const noexcept
{
    if (vcNow <= 0.0)
    {
        // K is zero up to the back-off: the first point past it
        int lo = 0, hi = n - 1;
        while (hi - lo > 1) { const int m = (lo + hi) / 2; (k[(size_t) m] > 0.0 ? hi : lo) = m; }
        return da * lo;
    }
    if (vcNow >= k[(size_t) n - 1]) return 1.0e9;
    int lo = 0, hi = n - 1;
    while (hi - lo > 1) { const int m = (lo + hi) / 2; (k[(size_t) m] >= vcNow ? hi : lo) = m; }
    const double k0 = k[(size_t) lo], k1 = k[(size_t) hi];
    return da * (lo + (k1 > k0 ? (vcNow - k0) / (k1 - k0) : 1.0));
}

double Tg::DetTable::g (double v, double vcNow, double aStar) const noexcept
{
    const double a = std::abs (v);
    if (a <= aStar) return 0.0;
    const double gp = kIntAt (a) - kIntAt (aStar) - vcNow * (a - aStar);
    return v >= 0.0 ? gp : -gp;
}

double Tg::padMagnitude (double fHz) const noexcept
{
    using C = std::complex<double>;
    const C s (0.0, 2.0 * kPi * std::max (fHz, 1.0e-3));
    const C zSh0 (tune.r79 * tune.rShunt / (tune.r79 + tune.rShunt), 0.0);
    const C zSh = zSh0 / (1.0 + zSh0 * s * tune.c25);
    const C z80 = tune.r80 + 1.0 / (s * tune.c24);
    const C zSer = tune.r78 * z80 / (tune.r78 + z80);
    const double dc = zSh0.real() / (tune.r78 + zSh0.real());
    return std::abs (zSh / (zSer + zSh)) / dc;
}

void Tg::prepare (double r, int f, int q, int block)
{
    rate = r;
    dt = 1.0 / rate;
    if (block > 0) maxBlock = block;
    factor = std::max (1, f);
    quality = q;
    glideK = 1.0 - std::exp (-1.0 / (rate * 0.005));
    constexpr int byQuality[3] = { 2, 3, 3 };
    subSteps = byQuality[std::clamp (quality, 0, 2)];
    ctlLp = Biquad::lowPass (20000.0, rate * subSteps, 0.7071);
    if (! curvesBuilt)
    {
        // the line amplifier meets its swing (a class-A output: a little sooner one way); VT8 / VT10 run out of
        // tail current. Both as residuals, so the linear part passes exactly.
        const double k = tune.ampKnee, neg = tune.ampClipNeg / tune.ampClipPos;
        ampCurve.build ([k, neg] (double u) { return softLimitAsym (u, k, neg) - u; }, -8.0, 8.0, 4097);
        ltpCurve.build ([] (double u) { return softLimit (u, 6.0) - u; }, -8.0, 8.0, 4097);
        curvesBuilt = true;
    }
    rebuildFilters();
    reset();
}

void Tg::rebuildFilters()
{
    // EMI's pad lift ahead of the cell, and the output's roll-off, both linear-phase, in the model's delay
    // budget; the rest is a plain delay
    inDelay = 2 * factor;
    outDelay = 8 * factor;
    FirDesign* hit = nullptr;
    for (auto& d : firCache)
        if (d.rate == rate && d.inDelay == inDelay && d.outDelay == outDelay) { hit = &d; break; }
    if (hit == nullptr)
    {
        for (auto& d : firCache)
            if (d.rate == 0.0) { hit = &d; break; }
        if (hit == nullptr) hit = &firCache[0];
        hit->rate = rate;
        hit->inDelay = inDelay;
        hit->outDelay = outDelay;
        hit->in = linearPhaseFir ([this] (double fHz) { return padMagnitude (fHz); }, inDelay, rate);
        const double fc = tune.outLpHz, qq = tune.outLpQ;
        hit->out = linearPhaseFir ([fc, qq] (double fHz)
        {
            const double rr = fHz / fc;
            const double xf = 1.0 / std::sqrt ((1.0 - rr * rr) * (1.0 - rr * rr) + (rr / qq) * (rr / qq));
            const double p8 = 1.0 / std::sqrt (1.0 + (fHz / kC8Hz) * (fHz / kC8Hz));
            const double p21 = 1.0 / std::sqrt (1.0 + (fHz / kC21Hz) * (fHz / kC21Hz));
            return xf * p8 * p21;
        }, outDelay, rate);
    }
    for (auto& c : ch)
    {
        c.inHp.setHighPass (tune.inHpHz, rate);
        c.scDc.setHighPass (tune.scHpHz, rate);
        c.ampResHp.setHighPass (5.0, rate);
        c.scHp.prepare (rate, rate);
        if (maxBlock > capBlock) c.traj.assign ((size_t) maxBlock, 0.0f);
        c.inFir.setTaps (hit->in, std::max (maxBlock, capBlock));
        c.outFir.setTaps (hit->out, std::max (maxBlock, capBlock));
        c.padOut.setLength (std::max (0, modelDelayFor (rate / factor) * factor - inDelay - outDelay));
        c.trajDelay.setLength (std::max (0, modelDelayFor (rate / factor) * factor - inDelay));
    }
    capBlock = std::max (capBlock, maxBlock);
}

void Tg::reset()
{
    for (auto& c : ch) c.reset();
    hiDb = hiDb1 = hiDbTarget;
    for (int c = 0; c < 2; ++c)
    {
        inDb[c] = inDb1[c] = inDbTarget[c];
        outDb[c] = outDb1[c] = outDbTarget[c];
        vc[c] = 0.0;
        kNode[c] = 0.0;
        iCtl[c] = controlCurrent (0.0);
        // the low-pass starts at rest (its state for a steady input: z1 = (1 - b0) x, z2 = (b2 - a2) x)
        ctlZ[c][0] = (1.0 - ctlLp.b0) * iCtl[c];
        ctlZ[c][1] = (ctlLp.b2 - ctlLp.a2) * iCtl[c];
        grDb[c] = 0.0f;
        const float st = staticGainDb (c);
        ch[c].trajDelay.fill (st);
        std::fill (ch[c].traj.begin(), ch[c].traj.end(), st);
        ch[c].gOutPrev = std::pow (10.0, (tune.lineDb + outDb[c]) / 20.0);
        inLin[c] = std::pow (10.0, (tune.lowDb + hiDb + inDb[c]) / 20.0) * padGain;
        lineLin[c] = ch[c].gOutPrev;
    }
}

double Tg::inputLinear (int c) const noexcept
{
    return std::pow (10.0, (tune.lowDb + hiDbTarget + inDbTarget[c & 1]) / 20.0) * padGain;
}

float Tg::staticGainDb (int c) const noexcept
{
    c &= 1;
    return (float) (20.0 * std::log10 (inputLinear (c) * gRest * tune.ltpGain) + tune.lineDb + outDbTarget[c]);
}

void Tg::setParams (const StereoParams& sp, const SharedParams& s)
{
    high = sp.ch[0][tg::InputGain] > 0.5f;
    hiDbTarget = high ? tune.highDb : 0.0;
    for (int c = 0; c < 2; ++c)
    {
        const auto& q = sp.ch[c];
        const int pin = std::clamp ((int) std::lround (q[tg::Input]), 1, tg::kInputSteps);
        inDbTarget[c] = tg::kInputDb[pin - 1];
        outDbTarget[c] = std::clamp ((double) std::lround (q[tg::Output]), -10.0, 10.0);
        attackPos[c] = std::clamp ((int) std::lround (q[tg::Attack]), 1, tg::kAttackSteps);
        releasePos[c] = std::clamp ((int) std::lround (q[tg::Release]), 1, tg::kReleaseSteps);
        mode[c] = std::clamp ((int) std::lround (q[tg::Mode]), 0, 2);
        thd[c] = q[tg::Thd] > 0.5f;
    }
    linked = s.linked;
    extKey = s.extKey;
    scHpfHz = s.scHpfHz;
    for (auto& c : ch) c.scHp.setCutoff (scHpfHz);
}

double Tg::cellSolve (double v, double h, double& t, bool withMismatch) const noexcept
{
    // VT6's base: v = R19 i + R21 i + the pair's junctions = 2 rE h u + 2 Vt atanh u, u = tanh t. F(t) = A tanh t +
    // B t - v rises everywhere (slope at least B), so the root is bracketed by where the tanh is taken at its
    // limits: (v - A) / B and (v + A) / B. Newton inside the bracket, bisecting when a step would leave it (past
    // the bend the slope is only B, and a plain Newton step from one side overshoots far onto the other).
    // Starts from the last sample's root, or from the root of the bend's two asymptotes if that is closer.
    const double A = 2.0 * tune.rE * h, B = 2.0 * tune.vt;
    double lo = (v - A) / B - 1.0e-9, hi = (v + A) / B + 1.0e-9;
    t = std::clamp (t, lo, hi);
    double u = std::tanh (t), F = A * u + B * t - v;
    if (std::abs (F) > 0.05 * (A + B))
    {
        const double w = std::clamp (v / (A + B), -0.999999, 0.999999);
        const double guess = std::clamp (std::abs (v) < A ? std::atanh (w) : (v > 0.0 ? (v - A) / B : (v + A) / B), lo, hi);
        const double ug = std::tanh (guess), fg = A * ug + B * guess - v;
        if (std::abs (fg) < std::abs (F)) { t = guess; u = ug; F = fg; }
    }
    for (int k = 0; k < 40; ++k)
    {
        if (F > 0.0) hi = t; else lo = t;
        double tn = t - F / (A * (1.0 - u * u) + B);
        if (! (tn > lo && tn < hi)) tn = 0.5 * (lo + hi);
        const double step = tn - t;
        t = tn;
        u = std::tanh (t);
        if (std::abs (step) < 1.0e-10 * (1.0 + std::abs (t))) break;
        F = A * u + B * t - v;
    }
    // the zeners: one collector's output is V(h (1 + u)) - V(h (1 - u)), V = nVt ln(1 + I / Is) + rs I; the
    // matched pairs a fraction apart in slope give a little even-order (the push-push part is cancelled at rest
    // by EMI's trims)
    const double nv = tune.nVt, d = withMismatch ? tune.zMismatch : 0.0;
    const double at = std::abs (t);
    double out;
    if (at < 5.0)
    {
        const double lncosh = at + std::log1p (std::exp (-2.0 * at)) - 0.6931471805599453;
        out = 2.0 * nv * t + d * nv * lncosh;
    }
    else
    {
        const double em = std::exp (-2.0 * at);
        const double lo = 2.0 * em / (1.0 + em), hiF = 2.0 - lo;     // 1 - |u|, 1 + |u|
        const double la = std::log (tune.zIs + h * (t > 0.0 ? hiF : lo));
        const double lb = std::log (tune.zIs + h * (t > 0.0 ? lo : hiF));
        const double lh = std::log (tune.zIs + h);
        out = nv * (la - lb) - 0.5 * d * nv * (la + lb - 2.0 * lh);
    }
    return out + 2.0 * tune.zRs * h * u;
}

void Tg::process (float* const* io, const float* const* key, int numCh, int n) noexcept
{
    numCh = std::clamp (numCh, 1, 2);
    const double fluxLeak = 1.0 - 2.0 * kPi * 2.0 / rate, fluxStep = 1.0 / (rate * kFluxRef);
    const double inSatV = tune.inSat * kFluxVolts, outSatV = tune.outSat * kFluxVolts;
    const double inHw = 1.0 / tune.inHystW, outHw = 1.0 / tune.outHystW;
    const double hystLpK = 2.0 * kPi * 2.0 / rate;
    const bool useHp = ch[0].scHp.isActive() || ch[1].scHp.isActive(), useKey = extKey && key != nullptr;
    const bool link = linked && numCh == 2;
    const double invLtp = 1.0 / tune.ltpLimit, clipP = tune.ampClipPos, invClipP = 1.0 / clipP;
    const double scLin = tune.ltpGain * tune.scGain1;
    double tauA[2], tauR[2];
    for (int c = 0; c < 2; ++c)
    {
        tauA[c] = 0.001 * tg::kAttackMs[mode[c]][attackPos[c] - 1];
        tauR[c] = 0.001 * tg::kReleaseMs[mode[c]][releasePos[c] - 1];
    }

    for (int c = 0; c < numCh; ++c) ch[c].inFir.process (io[c], n);

    for (int i = 0; i < n; ++i)
    {
        // the level switches, moved through two one-pole stages in dB so they never click
        if (std::abs (hiDbTarget - hiDb) > 1.0e-6 || std::abs (hiDbTarget - hiDb1) > 1.0e-6)
        {
            hiDb1 += glideK * (hiDbTarget - hiDb1);
            hiDb += glideK * (hiDb1 - hiDb);
        }
        const bool hiMoving = std::abs (hiDbTarget - hiDb) > 1.0e-6 || std::abs (hiDbTarget - hiDb1) > 1.0e-6;
        for (int c = 0; c < numCh; ++c)
        {
            bool moved = hiMoving;
            if (std::abs (inDbTarget[c] - inDb[c]) > 1.0e-6 || std::abs (inDbTarget[c] - inDb1[c]) > 1.0e-6)
            {
                inDb1[c] += glideK * (inDbTarget[c] - inDb1[c]);
                inDb[c] += glideK * (inDb1[c] - inDb[c]);
                moved = true;
            }
            if (moved) inLin[c] = std::pow (10.0, (tune.lowDb + hiDb + inDb[c]) / 20.0) * padGain;
            if (std::abs (outDbTarget[c] - outDb[c]) > 1.0e-6 || std::abs (outDbTarget[c] - outDb1[c]) > 1.0e-6)
            {
                outDb1[c] += glideK * (outDbTarget[c] - outDb1[c]);
                outDb[c] += glideK * (outDb1[c] - outDb[c]);
                lineLin[c] = std::pow (10.0, (tune.lineDb + outDb[c]) / 20.0);
            }
        }

        double v1[2] = {};
        for (int c = 0; c < numCh; ++c)
        {
            auto& s = ch[c];
            // the input transformer at the terminals (flux: saturation and hysteresis; its error passes no DC)
            double x = s.inHp.processD (io[c][i]);
            const double dIn = x * fluxStep;
            s.inFlux = s.inFlux * fluxLeak + dIn;
            s.inHyst = hysteresis (s.inHyst, dIn * inHw);
            const double fi = std::clamp (s.inFlux, -3.0, 3.0);
            const double ei = inSatV * fi * fi * fi + tune.inHystV * s.inHyst;
            s.inHystLp += hystLpK * (ei - s.inHystLp);
            x -= ei - s.inHystLp;

            // the drive, INPUT, the pad and VT1, then the cell at the control current
            const double vb = x * inLin[c];
            const double h = 0.5 * iCtl[c];
            v1[c] = cellSolve (vb, h, s.t, true);

            // the sidechain: VT8 / VT10's collectors -> VT2 / VT3 -> C2 / C6 -> VT13 / VT14. The plug-in's
            // high-pass works ahead of the cell (as in the other models): the detector hears the cell's output
            // for the filtered input
            double scv;
            if (useKey)
            {
                double k = key[c][i] * inLin[c];
                if (useHp) { s.scHp.step(); k = s.scHp.process (k); }
                scv = k * gRest;
            }
            else if (useHp)
            {
                s.scHp.step();
                scv = cellSolve (s.scHp.process (vb), h, s.tSc, false);
            }
            else
                scv = v1[c];
            scv = tune.ltpLimit * (scv * invLtp + ltpCurve.value (scv * invLtp));
            s.vbHist[0] = s.vbHist[1];
            s.vbHist[1] = s.vbHist[2];
            s.vbHist[2] = s.scDc.processD (scv * scLin);
        }

        // the detector, in sub-steps between the last sample and this one: the collector that swings down (up
        // to what the pair's tail allows) past the back-off, VT15, the virtual earth, D11; C18 charges through
        // the attack resistor (each sub-step's charge averaged over it: the detector's table holds the
        // integral) and discharges through the release resistor to the HOLD slider (at the bottom: Chandler has
        // none). Ganged, both charge from the higher. THD mode takes VT15 away. The cell takes the control
        // current from the low-pass at the last sub-step
        {
            const int nCalc = link ? 1 : numCh;
            double aStar[2] = {}, iNow[2] = {};
            for (int c = 0; c < nCalc; ++c) aStar[c] = det[mode[c] == 2 ? 1 : 0].reach (vc[c]);
            const double hSub = dt / subSteps;
            for (int j = 1; j <= subSteps; ++j)
            {
                const double xq = (double) j / subSteps - 1.0;
                const double q0 = 0.5 * (xq + 1.0) * xq, q1 = -(xq + 2.0) * xq, q2 = 0.5 * (xq + 2.0) * (xq + 1.0);
                for (int c = 0; c < numCh; ++c)
                {
                    auto& s = ch[c];
                    const double vNew = q0 * s.vbHist[0] + q1 * s.vbHist[1] + q2 * s.vbHist[2];
                    const int cc = link ? 0 : c;
                    if (thd[c]) kNode[c] = 0.0;
                    else
                    {
                        const DetTable& d = det[mode[cc] == 2 ? 1 : 0];
                        const double dv = vNew - s.vbSub;
                        kNode[c] = std::abs (dv) > 1.0e-9 ? (d.g (vNew, vc[cc], aStar[cc]) - d.g (s.vbSub, vc[cc], aStar[cc])) / dv
                                                          : std::max (0.0, d.kAt (std::abs (0.5 * (vNew + s.vbSub))) - vc[cc]);
                    }
                    s.vbSub = vNew;
                }
                for (int c = 0; c < nCalc; ++c)
                {
                    const double kc = link ? std::max (kNode[0], kNode[1]) : kNode[c];
                    vc[c] += hSub * (kc / tauA[c] - vc[c] / tauR[c]);
                    // the 20 kHz low-pass (transposed direct form II)
                    const double x = controlCurrentFast (vc[c]);
                    const double y = ctlLp.b0 * x + ctlZ[c][0];
                    ctlZ[c][0] = ctlLp.b1 * x - ctlLp.a1 * y + ctlZ[c][1];
                    ctlZ[c][1] = ctlLp.b2 * x - ctlLp.a2 * y;
                    iNow[c] = y;
                }
            }
            for (int c = 0; c < nCalc; ++c) iCtl[c] = iNow[c];
            if (link) { vc[1] = vc[0]; iCtl[1] = iCtl[0]; }
        }

        for (int c = 0; c < numCh; ++c)
        {
            auto& s = ch[c];
            // VT8 / VT10 (their tail current is the limit), C9, OUTPUT and the line amplifier
            const double lt = tune.ltpLimit * (v1[c] * invLtp + ltpCurve.process ((float) (v1[c] * invLtp), s.ltp));
            const double u = lt * tune.ltpGain * lineLin[c] * invClipP;
            const double res = ampCurve.process ((float) u, s.amp);
            double y = clipP * (u + s.ampResHp.processD (res));

            // the output transformer (its memory follows OUTPUT down, as the other models' do)
            const double g = lineLin[c];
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
            // (the cubic is the core's law at the levels the unit can make; held past three times the
            // reference flux, so nothing can run it away)
            const double fo = std::clamp (s.outFlux, -3.0, 3.0);
            const double eo = outSatV * fo * fo * fo + tune.outHystV * s.outHyst;
            s.outHystLp += hystLpK * (eo - s.outHystLp);
            y -= eo - s.outHystLp;
            io[c][i] = (float) y;

            s.traj[(size_t) i] = s.trajDelay.process ((float) (tune.lowDb + hiDb + inDb[c] + restConstDb + tune.lineDb + outDb[c]));
        }
    }

    for (int c = 0; c < numCh; ++c)
    {
        ch[c].outFir.process (io[c], n);
        ch[c].padOut.process (io[c], n);
        grDb[c] = std::max (0.0f, (float) (20.0 * std::log10 (gRest / cellGain (iCtl[c]))));
    }
    if (numCh == 1) grDb[1] = grDb[0];
}

} // namespace cc
