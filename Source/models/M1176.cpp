// Complete Compressor — Sound Aquarium
#include "M1176.h"
#include <bit>
#include <cstdint>
#include <algorithm>
#include <cmath>
#ifdef CC_TUNE_ENV
 #include <cstdio>
 #include <cstdlib>
 #include <string>
#endif

namespace cc
{
namespace
{
    constexpr double kFluxRef = 0.05;    // V-s: about +15 dBu at 20 Hz
    constexpr double kFluxVolts = 10.0;  // volts of error at the reference flux, per unit of `sat`
    constexpr double kVt = 0.025852;     // thermal voltage at 27 C
    constexpr double kNeg = -10.0;       // the negative rail (CR6, 10 V zener)

    /** A core's hysteresis state (-1 .. 1) after the flux moves by d switching widths (rate-independent). */
    inline double hysteresis (double h, double d) noexcept
    {
        const double a = std::abs (d);
        const double target = d >= 0.0 ? 1.0 : -1.0;
        const double k = a < 0.05 ? a * (1.0 - 0.5 * a) : 1.0 - std::exp (-a);
        return h + (target - h) * k;
    }


    /** Clamp with corners rounded over about w volts (a transistor running out of swing). */
    inline double softClamp (double x, double lo, double hi, double w) noexcept
    {
        const double w2 = w * w;
        const double a = 0.5 * (x + lo + std::sqrt ((x - lo) * (x - lo) + w2));   // smooth max (x, lo)
        return 0.5 * (a + hi - std::sqrt ((a - hi) * (a - hi) + w2));             // smooth min (., hi)
    }

    /** Symmetric limiter with a firm knee: u / (1 + u^8)^(1/8). */
    inline double clip8 (double u) noexcept
    {
        const double u2 = u * u, u4 = u2 * u2;
        return u / std::sqrt (std::sqrt (std::sqrt (1.0 + u4 * u4)));
    }

    /** softplus(z) = log(1 + e^z) and its slope 1 / (1 + e^-z), to ~1e-9, several times quicker than libm
        (the rectifier needs them millions of times a second). */
    inline void softplusAndSlope (double z, double& sp, double& slope) noexcept
    {
        // t = e^-|z| = 2^y, y = -|z| log2(e): split y into an integer and a fraction, 2^fraction by polynomial
        const double y = -std::abs (z) * 1.4426950408889634;   // -49 .. 0 here
        int ni = (int) y;                                         // truncates toward zero
        if ((double) ni > y) --ni;                                // floor
        const double f = y - (double) ni;
        double p = 0.00021690609172859456;
        p = p * f + 0.0012443081507666552;
        p = p * f + 0.0096784725545241996;
        p = p * f + 0.055483524723930838;
        p = p * f + 0.2402297958142561;
        p = p * f + 0.69314698705747313;
        p = p * f + 1.0000000018154938;
        const double t = p * std::bit_cast<double> ((std::uint64_t) (ni + 1023) << 52);   // p * 2^ni
        // log(1 + t) = 2 atanh (t / (2 + t)), t in (0, 1]: s <= 1/3, odd series to s^17
        const double sv = t / (2.0 + t), s2 = sv * sv;
        double q = 1.0 / 17.0;
        q = q * s2 + 1.0 / 15.0;
        q = q * s2 + 1.0 / 13.0;
        q = q * s2 + 1.0 / 11.0;
        q = q * s2 + 1.0 / 9.0;
        q = q * s2 + 1.0 / 7.0;
        q = q * s2 + 1.0 / 5.0;
        q = q * s2 + 1.0 / 3.0;
        q = q * s2 + 1.0;
        const double l1p = 2.0 * sv * q;
        const double inv = 1.0 / (1.0 + t);
        if (z >= 0.0) { sp = z + l1p; slope = inv; }
        else { sp = l1p; slope = t * inv; }
    }

    inline double dbToGain (double db) noexcept { return db <= -119.0 ? 0.0 : std::pow (10.0, db / 20.0); }
} // namespace

namespace m1176
{
    double dialDb (double pos) noexcept
    {
        pos = std::clamp (pos, 0.0, 1.0);
        if (pos <= 0.0) return -120.0;
        if (pos < 0.25) return -40.0 - 80.0 * (0.25 - pos) / 0.25;
        if (pos < 0.5) return -40.0 + 10.0 * (pos - 0.25) / 0.25;
        if (pos < 0.75) return -30.0 + 10.0 * (pos - 0.5) / 0.25;
        return -20.0 + 20.0 * (pos - 0.75) / 0.25;
    }

    double dialPos (double db) noexcept
    {
        if (db <= -120.0) return 0.0;
        if (db < -40.0) return 0.25 - 0.25 * (-40.0 - db) / 80.0;
        if (db < -30.0) return 0.25 + 0.25 * (db + 40.0) / 10.0;
        if (db < -20.0) return 0.5 + 0.25 * (db + 30.0) / 10.0;
        return std::min (1.0, 0.75 + 0.25 * (db + 20.0) / 20.0);
    }

    // both pots are linear (R55 25k, R56 5M), so the times step evenly with the knob
    double attackSeconds (double knob) noexcept { return 20.0e-6 + 780.0e-6 * (7.0 - std::clamp (knob, 1.0, 7.0)) / 6.0; }
    double releaseSeconds (double knob) noexcept { return 0.05 + 1.05 * (7.0 - std::clamp (knob, 1.0, 7.0)) / 6.0; }
} // namespace m1176

#ifdef CC_TUNE_ENV
// experiments only (never in the plug-in): CC76="g8=9.7,g10=8.3,..." overrides the tuning at construction
namespace
{
    void envTuning (M1176Tuning& t)
    {
        const char* e = std::getenv ("CC76");
        if (e == nullptr) return;
        struct F { const char* name; double* v; };
        const F fields[] = {
            { "kIn", &t.kIn }, { "rCell", &t.rCell }, { "beta", &t.beta }, { "vto", &t.vto }, { "smooth", &t.smooth },
            { "kappa", &t.kappa }, { "sourceShare", &t.sourceShare }, { "gateShare", &t.gateShare },
            { "preGain", &t.preGain }, { "preClip", &t.preClip },
            { "tap0", &t.scTap[0] }, { "tap1", &t.scTap[1] }, { "tap2", &t.scTap[2] }, { "tap3", &t.scTap[3] }, { "tap4", &t.scTap[4] },
            { "g8", &t.g8 }, { "g10", &t.g10 }, { "e8Lo", &t.e8Lo }, { "e8Hi", &t.e8Hi }, { "e10Lo", &t.e10Lo }, { "e10Hi", &t.e10Hi },
            { "relTaper", &t.relTaper }, { "r58", &t.r58 }, { "r64", &t.r64 }, { "c22", &t.c22 }, { "r54", &t.r54 }, { "r55", &t.r55 }, { "r56", &t.r56 }, { "r57", &t.r57 }, { "rGate", &t.rGate },
            { "tauGate", &t.tauGate }, { "cCouple", &t.cCouple }, { "r52", &t.r52 }, { "c21", &t.c21 },
            { "anodeOffset", &t.anodeOffset }, { "offsetShare", &t.offsetShare },
            { "gateLpHz", &t.gateLpHz }, { "diodeIs", &t.diodeIs }, { "diodeN", &t.diodeN },
            { "lineGain", &t.lineGain }, { "lineClip", &t.lineClip }, { "lineH2", &t.lineH2 },
            { "inSat", &t.inSat }, { "inHystV", &t.inHystV }, { "outSat", &t.outSat }, { "outHystV", &t.outHystV }, { "hystW", &t.hystW } };
        std::string s (e);
        size_t pos = 0;
        while (pos < s.size())
        {
            size_t end = s.find (',', pos);
            if (end == std::string::npos) end = s.size();
            const std::string kv = s.substr (pos, end - pos);
            const size_t eq = kv.find ('=');
            if (eq != std::string::npos)
            {
                const std::string k = kv.substr (0, eq);
                const double v = std::atof (kv.c_str() + eq + 1);
                bool found = false;
                for (const auto& f : fields) if (k == f.name) { *f.v = v; found = true; }
                if (k == "subSteps") { t.subSteps = (int) v; found = true; }
                if (! found) std::fprintf (stderr, "CC76: unknown field %s\n", k.c_str());
            }
            pos = end + 1;
        }
    }
} // namespace
#endif

M1176::M1176()
{
   #ifdef CC_TUNE_ENV
    envTuning (tune);
   #endif
    calibrate();
}

void M1176::setTuning (const M1176Tuning& t)
{
    tune = t;
    trimSet = qbiasSet = -1.0f;   // the next setParams applies the trims again
    curvesBuilt = false;
    prepare (rate, factor, 1, 0);
}

//==============================================================================
double M1176::h (double v) const noexcept
{
    const double x = v - tune.vto;
    const double sp = 0.5 * (x + std::sqrt (x * x + tune.smooth * tune.smooth));
    return tune.beta * sp * sp * (1.0 + tune.kappa * sp);
}

double M1176::hd (double v) const noexcept
{
    const double x = v - tune.vto;
    const double r = std::sqrt (x * x + tune.smooth * tune.smooth);
    const double sp = 0.5 * (x + r), dsp = 0.5 * (1.0 + x / r);
    return tune.beta * sp * (2.0 + 3.0 * tune.kappa * sp) * dsp;
}

double M1176::restGain (double vg) const noexcept
{
    return 1.0 / (1.0 + tune.rCell * (1.0 - tune.sourceShare) * hd (vg));
}

/** The cell's node voltage: R5 from the input against the FET, whose source carries sourceShare of the node
    and whose gate carries gateShare of it on top of the control voltage vg. */
double M1176::solveCell (double vth, double vg, double) const noexcept
{
    const double a1 = gateNow - tune.sourceShare, a2 = gateNow - 1.0, R = tune.rCell;
    const double s2 = tune.smooth * tune.smooth, vto = tune.vto, beta = tune.beta, kap = tune.kappa;
    auto eval = [&] (double v, double& hv, double& dv)
    {
        const double x = v - vto, r = std::sqrt (x * x + s2);
        const double sp = 0.5 * (x + r), dsp = 0.5 * (1.0 + x / r);
        hv = beta * sp * sp * (1.0 + kap * sp);
        dv = beta * sp * (2.0 + 3.0 * kap * sp) * dsp;
    };
    double h0, d0;
    eval (vg, h0, d0);
    double vd = vth / (1.0 + R * (a1 - a2) * d0);   // the small-signal answer
    for (int it = 0; it < 2; ++it)
    {
        double hs, ds, hgd, dgd;
        eval (vg + a1 * vd, hs, ds);
        eval (vg + a2 * vd, hgd, dgd);
        const double f = vd + R * (hs - hgd) - vth;
        const double fp = 1.0 + R * (a1 * ds - a2 * dgd);
        vd -= f / fp;
    }
    return vd;
}

/** The Q-bias network (R35, R60, R59) loaded by the ratio switch's bias ladder (R58, R61, R62, R63, R64 to
    -10 V): the wiper (C22's rest voltage) and each ratio's rectifier bias with its source resistance.
    ALL BUTTONS shorts R61..R63. */
M1176::Bias M1176::solveBias (double pos, bool allIn) const noexcept
{
    constexpr int N = 6;   // N41, W, C1, C2, C3, C4
    double G[N][N] = {}, I[N] = {};
    auto res = [&] (int a, int b, double r)   // b = -1 ground, -2 the negative rail
    {
        const double g = 1.0 / r;
        G[a][a] += g;
        if (b >= 0) { G[b][b] += g; G[a][b] -= g; G[b][a] -= g; }
        else if (b == -2) I[a] += g * kNeg;
    };
    pos = std::clamp (pos, 1.0e-4, 1.0 - 1.0e-4);
    res (0, -2, 10.0e3);               // R35
    res (0, -1, 3.9e3);                // R60
    res (0, 1, 2.0e3 * (1.0 - pos));   // R59 above the wiper
    res (1, -1, 2.0e3 * pos);          // R59 below
    res (1, 2, tune.r58);              // R58
    const double sh = 1.0e-3;
    res (2, 3, allIn ? sh : 470.0);    // R61
    res (3, 4, allIn ? sh : 560.0);    // R62
    res (4, 5, allIn ? sh : 1.5e3);    // R63
    res (5, -2, tune.r64);             // R64
    // invert G (Gauss-Jordan): node voltages and the source resistance at each node
    double A[N][2 * N] = {};
    for (int r = 0; r < N; ++r) { for (int c = 0; c < N; ++c) A[r][c] = G[r][c]; A[r][N + r] = 1.0; }
    for (int c = 0; c < N; ++c)
    {
        int p = c;
        for (int r = c + 1; r < N; ++r) if (std::abs (A[r][c]) > std::abs (A[p][c])) p = r;
        for (int k = 0; k < 2 * N; ++k) std::swap (A[c][k], A[p][k]);
        const double d = A[c][c];
        for (int k = 0; k < 2 * N; ++k) A[c][k] /= d;
        for (int r = 0; r < N; ++r)
            if (r != c)
            {
                const double f = A[r][c];
                for (int k = 0; k < 2 * N; ++k) A[r][k] -= f * A[c][k];
            }
    }
    double v[N] = {};
    for (int r = 0; r < N; ++r) for (int c = 0; c < N; ++c) v[r] += A[r][N + c] * I[c];
    Bias b;
    b.w = v[1];
    for (int k = 0; k < 4; ++k) { b.tap[(size_t) k] = v[2 + k]; b.rTap[(size_t) k] = A[2 + k][N + 2 + k]; }
    b.tap[4] = v[2];
    b.rTap[4] = A[2][N + 2];
    return b;
}

/** UA's Q-bias procedure: R59 set so the FET, at rest, takes restLossDb off the signal. */
void M1176::calibrate()
{
    const double target = std::pow (10.0, -tune.restLossDb / 20.0);
    double lo = tune.vto - 1.0, hi = tune.vto + 1.0;   // restGain falls as the gate rises
    for (int i = 0; i < 60; ++i)
    {
        const double m = 0.5 * (lo + hi);
        if (restGain (m) > target) lo = m; else hi = m;
    }
    wCal = 0.5 * (lo + hi);
    double plo = 0.0, phi = 1.0;                         // the wiper falls as the pot turns
    for (int i = 0; i < 50; ++i)
    {
        const double m = 0.5 * (plo + phi);
        if (solveBias (m, false).w > wCal) plo = m; else phi = m;
    }
    qbiasPos = 0.5 * (plo + phi);
    bias = solveBias (qbiasPos, false);
    biasAll = solveBias (qbiasPos, true);
    aRestCal = restGain (bias.w);
    // the meter's GR tracking trim (R44): set so that a steady 10 dB of reduction reads 10 dB
    const double target10 = aRestCal * std::pow (10.0, -10.0 / 20.0);
    double vlo = bias.w, vhi = bias.w + 6.0;
    for (int i = 0; i < 60; ++i)
    {
        const double m = 0.5 * (vlo + vhi);
        if (restGain (m) > target10) vlo = m; else vhi = m;
    }
    meterSlope = (1.0 - std::pow (10.0, -10.0 / 20.0)) / std::max (1.0e-3, 0.5 * (vlo + vhi) - bias.w);
}

//==============================================================================
void M1176::prepareAll (double sessionRate, int maxSessionBlock)
{
    int most = 0;   // the padding at the highest quality's factor: a later quality change allocates nothing
    for (int q = 0; q < kNumQualities; ++q) most = std::max (most, factorIndexFor (ModelId::M1176, q, sessionRate));
    for (auto& c : ch) { c.pad.setLength (modelDelayFor (sessionRate) << most); c.trajDelay.setLength (modelDelayFor (sessionRate) << most); }
    ensureBuffers (maxSessionBlock << most);
    if (! curvesBuilt)
    {
        preCurve.build ([] (double u) { return clip8 (u) - u; }, -8.0, 8.0, 4097);
        const double h2 = tune.lineH2 * tune.lineClip;
        lineCurve.build ([h2] (double u) { return clip8 (u + h2 * u * u) - u; }, -8.0, 8.0, 4097);
        curvesBuilt = true;
    }
}

void M1176::ensureBuffers (int maxBlock)
{
    const int need = std::max (1, maxBlock) + 2 * kHalf + 1;
    if (need <= bufCap) return;
    bufCap = need;
    for (auto& c : ch)
    {
        c.xb.assign ((size_t) need, 0.0);
        c.kb.assign ((size_t) need, 0.0);
        c.ab.assign ((size_t) need, -120.0f);
        c.traj.assign ((size_t) need, 0.0f);
    }
}

void M1176::prepare (double r, int f, int quality, int maxBlock)
{
    constexpr int byQuality[3] = { 2, 3, 3 };
    steps = tune.subSteps > 0 ? std::min (tune.subSteps, kMaxSub) : byQuality[std::clamp (quality, 0, 2)];
    ensureBuffers (maxBlock);   // allocates only when called without prepareAll (tests)
    rate = r;
    factor = std::max (1, f);
    rampSteps = std::max (1, (int) std::lround (0.02 * rate));
    glideK = 1.0 - std::exp (-1.0 / (rate * 0.005));
    if (! curvesBuilt)
    {
        preCurve.build ([] (double u) { return clip8 (u) - u; }, -8.0, 8.0, 4097);
        const double h2 = tune.lineH2 * tune.lineClip;
        lineCurve.build ([h2] (double u) { return clip8 (u + h2 * u * u) - u; }, -8.0, 8.0, 4097);
        curvesBuilt = true;
    }
    calibrate();
    {
        // 2nd-order Butterworth low-pass at the sub-step rate (bilinear, prewarped); off: a straight wire
        const double fsub = rate * steps;
        const double fc = tune.gateLpHz;
        if (fc > 0.0 && fc < 0.45 * fsub)
        {
            const double kq = std::tan (kPi * fc / fsub), norm = 1.0 / (1.0 + std::sqrt (2.0) * kq + kq * kq);
            lpB0 = kq * kq * norm; lpB1 = 2.0 * lpB0; lpB2 = lpB0;
            lpA1 = 2.0 * (kq * kq - 1.0) * norm; lpA2 = (1.0 - std::sqrt (2.0) * kq + kq * kq) * norm;
        }
        else { lpB0 = 1.0; lpB1 = lpB2 = lpA1 = lpA2 = 0.0; }
    }
    {
        // the reconstruction between samples: Kaiser-windowed sinc, cut at 0.42 of the model rate (the signal
        // holds nothing above the session's band), weights for each sub-step's point in (p-1, p]
        auto i0 = [] (double x) { double sum = 1.0, t = 1.0; for (int k = 1; k < 40; ++k) { t *= (x / (2.0 * k)) * (x / (2.0 * k)); sum += t; } return sum; };
        constexpr double cut = 0.42, beta = 7.0;
        for (int j = 1; j <= steps; ++j)
        {
            const double pos = (double) j / steps - 1.0;   // relative to p
            double sum = 0.0;
            for (int t = 0; t < 2 * kHalf; ++t)
            {
                const double d = (double) (t - kHalf) - pos;   // sample p - kHalf + t, distance from the point
                const double x = 2.0 * cut * d;
                const double sinc = std::abs (x) < 1e-12 ? 1.0 : std::sin (kPi * x) / (kPi * x);
                const double rr = d / (kHalf + 0.5);
                const double win = std::abs (rr) >= 1.0 ? 0.0 : i0 (beta * std::sqrt (1.0 - rr * rr)) / i0 (beta);
                interpW[j - 1][t] = 2.0 * cut * sinc * win;
                sum += interpW[j - 1][t];
            }
            for (int t = 0; t < 2 * kHalf; ++t) interpW[j - 1][t] /= sum;   // unity at DC
            if (j == steps)
                for (int t = 0; t < 2 * kHalf; ++t) interpW[j - 1][t] = t == kHalf ? 1.0 : 0.0;   // the sample itself
        }
    }
    for (auto& c : ch)
    {
        c.pad.setLength (modelDelayFor (rate / factor) * factor - (kHalf - 1));   // the look-ahead is part of the model's delay
        c.trajDelay.setLength (modelDelayFor (rate / factor) * factor - (kHalf - 1));
        c.inHp.setHighPass (0.1, rate);
        c.lineResHp.setHighPass (5.0, rate);
        c.cellResHp.setHighPass (5.0, rate);
        c.scHp.prepare (rate * steps, rate);
        c.scHpRes.prepare (rate * steps, rate);
    }
    reset();
}

void M1176::reset()
{
    for (auto& c : ch)
    {
        const auto& b = c.ratio == 4 ? biasAll : bias;
        c.v66 = c.v26 = c.v66f = c.vRest = c.v26Rest = b.w;
        c.restDb = 20.0 * std::log10 (restGain (b.w));
        c.lp2 = (lpB2 - lpA2) * b.w;               // the gate filter settled at rest
        c.lp1 = (lpB1 - lpA1) * b.w + c.lp2;
        std::fill (c.xb.begin(), c.xb.end(), 0.0);
        std::fill (c.kb.begin(), c.kb.end(), 0.0);
        for (int k = 0; k < 3; ++k) { c.gHist[k] = aRestCal; c.rHist[k] = 0.0; }
        c.q19 = c.q20 = 0.0;
        c.p21 = b.tap[(size_t) c.ratio];
        c.va1 = c.va2 = c.p21;
        c.vdPrev = 0.0;
        c.inFlux = c.outFlux = c.inHyst = c.outHyst = c.inHystLp = c.outHystLp = 0.0;
        c.inHp.reset(); c.scHp.reset(); c.scHpRes.reset(); c.lineResHp.reset(); c.cellResHp.reset();
        c.pre = {}; c.line = {};
        c.pad.reset();
        c.inDb = c.inDb1 = std::max (c.inTarget, -120.0);
        c.outDb = c.outDb1 = std::max (c.outTarget, -120.0);
        std::fill (c.ab.begin(), c.ab.end(), (float) c.inDb);
        {
            const float st = (float) (c.inDb + c.outDb + 20.0 * std::log10 (tune.kIn * tune.preGain * tune.lineGain * restGain (b.w)));
            c.trajDelay.fill (st);
            std::fill (c.traj.begin(), c.traj.end(), st);
        }
        c.ratioFrom = c.ratio;
        c.ratioMix = 1.0;
    }
    gateNow = tune.gateShare;
    grDb = {}; cellGrDb = {};
}

void M1176::setParams (const StereoParams& sp, const SharedParams& s)
{
    for (int c = 0; c < 2; ++c)
    {
        const auto& q = sp.ch[c];
        auto& st = ch[(size_t) c];
        const double inT = m1176::dialDb (q[m1176::Input]), outT = m1176::dialDb (q[m1176::Output]);
        st.inTarget = inT;
        st.outTarget = outT;
        const int ratio = std::clamp ((int) std::lround (q[m1176::Ratio]), 0, 4);
        if (ratio != st.ratio) { st.ratioFrom = st.ratio; st.ratio = ratio; st.ratioMix = 0.0; }
        st.attackOff = q[m1176::Attack] < 0.5f;
        st.attack = std::clamp ((double) q[m1176::Attack], 1.0, 7.0);
        st.release = std::clamp ((double) q[m1176::Release], 1.0, 7.0);
    }
    // the internal trims belong to the unit; channel 1's are used. A new Q-bias moves the rest voltage C22
    // returns to, so the gain glides there at the release rate (no step); a new R86 changes the distortion only.
    const float trim = std::clamp (sp.ch[0][m1176::DistTrim], 0.0f, 1.0f);
    const float qb = std::clamp (sp.ch[0][m1176::QBias], 0.1f, 4.0f);
    if (trim != trimSet || qb != qbiasSet)
    {
        trimSet = trim;
        qbiasSet = qb;
        tune.gateShare = m1176::gateShareFor (trim);
        tune.restLossDb = qb;
        calibrate();
    }
    linked = s.linked;
    extKey = s.extKey;
    scHpfHz = s.scHpfHz;
    for (auto& c : ch) { c.scHp.setCutoff (scHpfHz); c.scHpRes.setCutoff (scHpfHz); }
}

float M1176::staticGainDb (int c) const noexcept
{
    const auto& st = ch[(size_t) (c & 1)];
    if (st.inTarget <= -119.0 || st.outTarget <= -119.0) return -120.0f;
    const auto& b = st.ratio == 4 ? biasAll : bias;
    const double g = tune.kIn * tune.preGain * tune.lineGain * restGain (b.w);
    return (float) (st.inTarget + st.outTarget + 20.0 * std::log10 (g));
}

//==============================================================================
void M1176::process (float* const* io, const float* const* key, int numCh, int n) noexcept
{
    numCh = std::clamp (numCh, 1, 2);
    const double dt = 1.0 / rate;
    const double fluxLeak = 1.0 - 2.0 * kPi * 2.0 / rate, fluxStep = 1.0 / (rate * kFluxRef);
    const double inSatV = tune.inSat * kFluxVolts, outSatV = tune.outSat * kFluxVolts, hw = 1.0 / tune.hystW;
    const double hystLpK = 2.0 * kPi * 2.0 / rate;   // below 2 Hz the hysteresis term is a core's remanence: no output
    const double sD = tune.diodeN * kVt;
    const double a9 = 1.0 - std::exp (-dt / tune.tauGate);
    const bool link = linked && numCh == 2;
    const bool useHp = ch[0].scHp.isActive() || ch[1].scHp.isActive(), useKey = extKey && key != nullptr;
    const double preClip = tune.preClip, invPre = 1.0 / preClip, lineClip = tune.lineClip, invLine = 1.0 / lineClip;

    // per channel: the control network at the current settings
    struct Ctl { double rAtt, v0, gRel, w, tap, a21, sc; bool off; double aIn, aOut;
                 double w0, tap0, a210, sc0, w1, tap1, a211, sc1; };
    Ctl k[2];
    for (int c = 0; c < numCh; ++c)
    {
        auto& s = ch[(size_t) c];
        const auto& src = link ? ch[0] : s;   // linked: the pair runs on channel 1's settings
        const auto& b = src.ratio == 4 ? biasAll : bias;
        k[c].rAtt = tune.r54 + tune.r55 * (7.0 - src.attack) / 6.0;
        k[c].v0 = sD * std::log (sD / (k[c].rAtt * tune.diodeIs));
        const double rRel = tune.r57 + tune.r56 * std::pow ((7.0 - src.release) / 6.0, tune.relTaper);
        k[c].gRel = 1.0 / rRel;
        const auto& bf = src.ratioFrom == 4 ? biasAll : bias;   // the buttons it glides from
        k[c].w1 = b.w;
        k[c].tap1 = b.tap[(size_t) src.ratio];
        k[c].a211 = 1.0 - std::exp (-dt / (b.rTap[(size_t) src.ratio] * tune.c21));
        k[c].sc1 = tune.scTap[(size_t) src.ratio];
        k[c].w0 = bf.w;
        k[c].tap0 = bf.tap[(size_t) src.ratioFrom];
        k[c].a210 = 1.0 - std::exp (-dt / (bf.rTap[(size_t) src.ratioFrom] * tune.c21));
        k[c].sc0 = tune.scTap[(size_t) src.ratioFrom];
        const double m = src.ratioMix;
        k[c].w = k[c].w0 + (k[c].w1 - k[c].w0) * m;
        k[c].tap = k[c].tap0 + (k[c].tap1 - k[c].tap0) * m;
        k[c].a21 = k[c].a210 + (k[c].a211 - k[c].a210) * m;
        k[c].sc = k[c].sc0 + (k[c].sc1 - k[c].sc0) * m;
        k[c].off = src.attackOff;
        k[c].aIn = dbToGain (s.inDb);
        k[c].aOut = dbToGain (s.outDb);
    }
    const double gGate = 1.0 / tune.rGate;

    // C22 (shared when linked): backward Euler, Newton on the diode current
    double ic[2] = { 0.0, 0.0 };
    // the rectifier diode with R54 + ATTACK in series, as a smooth exponential-to-resistive curve;
    // below about 1e-15 of its resistive current it is simply off
    bool live[2] = { false, false };   // this sub-step, can the channel's rectifier conduct at all?
    auto diode = [&] (int c, double v, double& i, double& slope)
    {
        i = slope = 0.0;
        if (! live[c]) return;
        const auto& s = ch[(size_t) c];
        const double z = (std::max (s.va1, s.va2) - v - k[c].v0) / sD;
        if (z < -34.0) return;
        if (z > 34.0) { i = sD / k[c].rAtt * z; slope = 1.0 / k[c].rAtt; return; }
        double sp, lg;
        softplusAndSlope (z, sp, lg);
        i = sD / k[c].rAtt * sp;
        slope = lg / k[c].rAtt;
    };
    auto solveNode = [&] (double vOld, int c0, int c1, double h)
    {
        const int nn = c1 - c0;
        const double cEff = tune.c22 * nn;
        double gSum = 0.0, b = 0.0;
        for (int c = c0; c < c1; ++c)
        {
            gSum += k[c].gRel + gGate;
            b += k[c].w * k[c].gRel + ch[(size_t) c].v26 * gGate;
        }
        double slopes[2] = { 0.0, 0.0 };
        bool any = false;
        for (int c = c0; c < c1; ++c) any |= live[c];
        if (! any)
        {
            for (int c = c0; c < c1; ++c) ic[c] = 0.0;
            return (cEff / h * vOld + b) / (cEff / h + gSum);   // R56/R57 and R7 only: linear
        }
        double v = vOld;
        for (int it = 0; it < 2; ++it)
        {
            double g = cEff / h * (v - vOld) + gSum * v - b, gp = cEff / h + gSum;
            for (int c = c0; c < c1; ++c)
            {
                double i, slope;
                diode (c, v, i, slope);
                ic[c] = i;
                slopes[c] = slope;
                g -= i;
                gp += slope;
            }
            const double dv = g / gp;
            v -= dv;
            if (it == 1)   // the currents at the final voltage, to first order (no third evaluation)
                for (int c = c0; c < c1; ++c) ic[c] = std::max (0.0, ic[c] + dv * slopes[c]);
        }
        return v;
    };

    // 1) the input side for the whole block (it doesn't depend on the gain reduction), into the look-ahead
    //    buffers after the 2 * kHalf samples kept from the last block
    if (const int cap = bufCap - 2 * kHalf - 1; n > cap)
    {
        // longer than the buffers were made for: in pieces
        for (int off = 0; off < n && cap > 0; off += cap)
        {
            float* part[2] = { io[0] + off, numCh > 1 ? io[1] + off : nullptr };
            const float* keyPart[2] = { key != nullptr ? key[0] + off : nullptr, key != nullptr && numCh > 1 ? key[1] + off : nullptr };
            process (part, key != nullptr ? keyPart : nullptr, numCh, std::min (cap, n - off));
        }
        return;
    }
    for (int c = 0; c < numCh; ++c)
    {
        auto& s = ch[(size_t) c];
        double* xb = s.xb.data() + 2 * kHalf;
        double* kb = s.kb.data() + 2 * kHalf;
        for (int i = 0; i < n; ++i)
        {
            {
                const double tgt = std::max (s.inTarget, -120.0);
                if (std::abs (tgt - s.inDb) > 1.0e-5 || std::abs (tgt - s.inDb1) > 1.0e-5)
                {
                    s.inDb1 += glideK * (tgt - s.inDb1);
                    s.inDb += glideK * (s.inDb1 - s.inDb);
                    k[c].aIn = dbToGain (s.inDb);
                }
            }
            // input transformer at the line level (flux: saturation and hysteresis), then the INPUT control
            // across its secondary
            double x = s.inHp.process (io[c][i]);
            const double dIn = x * fluxStep;
            s.inFlux = s.inFlux * fluxLeak + dIn;
            s.inHyst = hysteresis (s.inHyst, dIn * hw);
            // the core's error (magnetising current through the source) passes no DC
            const double ei = inSatV * s.inFlux * s.inFlux * s.inFlux + tune.inHystV * s.inHyst;
            s.inHystLp += hystLpK * (ei - s.inHystLp);
            x -= ei - s.inHystLp;
            xb[i] = x * k[c].aIn;
            s.ab[(size_t) (2 * kHalf + i)] = (float) s.inDb;
            kb[i] = useKey ? (double) key[c][i] * k[c].aIn : 0.0;
        }
    }

    // 2) the unit, kHalf - 1 samples behind the newest input: the cell and amplifiers per sample, and between
    //    samples the sidechain, rectifier and C22 from the band-limited signal
    const double h = dt / steps, cdt = h / tune.cCouple, gR = 1.0 / tune.r52;
    // the anodes' DC difference: Q8's side raised by dOff1, Q10's lowered by dOff
    const double dOff1 = tune.offsetShare * tune.anodeOffset, dOff = tune.anodeOffset - dOff1;
    const double keyScale = tune.kIn * tune.preGain;
    const double mixStep = 1.0 / (0.02 * rate), gateK = 1.0 - std::exp (-dt / 0.005);
    const double gainConstDb = 20.0 * std::log10 (tune.kIn * tune.preGain * tune.lineGain);
    const double cOverDt = tune.c22 / dt;
    for (int i = 0; i < n; ++i)
    {
        const int p = kHalf + 1 + i;   // this sample's place in the buffers
        gateNow += (tune.gateShare - gateNow) * gateK;
        for (int c = 0; c < numCh; ++c)
        {
            auto& s = ch[(size_t) c];
            if (s.ratioMix < 1.0) s.ratioMix = std::min (1.0, s.ratioMix + mixStep);
            const auto& src = link ? ch[0] : s;
            if (src.ratioMix < 1.0)
            {
                const double m = src.ratioMix;
                k[c].w = k[c].w0 + (k[c].w1 - k[c].w0) * m;
                k[c].tap = k[c].tap0 + (k[c].tap1 - k[c].tap0) * m;
                k[c].a21 = k[c].a210 + (k[c].a211 - k[c].a210) * m;
                k[c].sc = k[c].sc0 + (k[c].sc1 - k[c].sc0) * m;
            }
        }
        for (int c = 0; c < numCh; ++c)
        {
            auto& s = ch[(size_t) c];
            {
                const double tgt = std::max (s.outTarget, -120.0);
                if (std::abs (tgt - s.outDb) > 1.0e-5 || std::abs (tgt - s.outDb1) > 1.0e-5)
                {
                    s.outDb1 += glideK * (tgt - s.outDb1);
                    s.outDb += glideK * (s.outDb1 - s.outDb);
                    k[c].aOut = dbToGain (s.outDb);
                }
            }

            // the FET cell: its gate takes half of C22 at once and the other half through C9
            const double v66 = link ? ch[0].v66f : s.v66f;
            const double vg = 0.5 * (v66 + s.v26);
            const double vth = tune.kIn * s.xb[(size_t) p];
            const double vdRaw = solveCell (vth, vg, s.vdPrev);
            s.vdPrev = vdRaw;
            const double g = restGain (vg);
            s.gHist[0] = s.gHist[1]; s.gHist[1] = s.gHist[2]; s.gHist[2] = g;
            s.rHist[0] = s.rHist[1]; s.rHist[1] = s.rHist[2]; s.rHist[2] = vdRaw - g * vth;
            // the cell's (even-order) distortion carries DC and its slow drift, which the coupling caps
            // after it block (C7, C8: a few Hz); the signal itself passes them flat
            const double vd = g * vth + s.cellResHp.processD (vdRaw - g * vth);

            // preamp
            const double u = tune.preGain * vd * invPre;
            const double vpre = preClip * (u + preCurve.process ((float) u, s.pre));

            // OUTPUT, class A line amp, output transformer
            const double ul = k[c].aOut * vpre * tune.lineGain * invLine;
            // the output transformer blocks the DC and slow drift of the line amp's (asymmetric) distortion.
            // Nothing at the output keeps a long memory (the signal's DC was blocked at the input), so turning
            // INPUT or OUTPUT down leaves no slow tail behind
            double y = lineClip * (ul + s.lineResHp.processD (lineCurve.process ((float) ul, s.line)));
            const double stNow = s.ab[(size_t) p] + s.outDb + gainConstDb + s.restDb;
            const double dOut = y * fluxStep;
            s.outFlux = s.outFlux * fluxLeak + dOut;
            s.outHyst = hysteresis (s.outHyst, dOut * hw);
            const double eo = outSatV * s.outFlux * s.outFlux * s.outFlux + tune.outHystV * s.outHyst;
            s.outHystLp += hystLpK * (eo - s.outHystLp);
            y -= eo - s.outHystLp;
            io[c][i] = (float) y;
            // the static gain this sample had: INPUT as applied to it, OUTPUT now, the unit's gain at rest
            s.traj[(size_t) i] = s.trajDelay.process ((float) stNow);
        }

        // between samples p-1 and p: the cell's output rebuilt from the band-limited input (its gain and small
        // nonlinear residual follow parabolas through the last three samples), then the preamp, the ratio
        // tap, Q7..Q10 (two outputs in antiphase, each with its swing), the rectifier, C22, the coupling caps
        if (useHp)
            for (int c = 0; c < numCh; ++c) { ch[(size_t) c].scHp.step(); ch[(size_t) c].scHpRes.step(); }
        for (int j = 1; j <= steps; ++j)
        {
            const double fr = (double) j / steps, xq = fr - 1.0;
            const double q0 = 0.5 * (xq + 1.0) * xq, q1 = -(xq + 2.0) * xq, q2 = 0.5 * (xq + 2.0) * (xq + 1.0);
            const double* w = interpW[j - 1];
            double e8s[2] = { 0.0, 0.0 }, e10s[2] = { 0.0, 0.0 };
            for (int c = 0; c < numCh; ++c)
            {
                auto& s = ch[(size_t) c];
                double sc;
                if (useKey)
                {
                    const double* kb = s.kb.data() + p - kHalf;
                    double kk = 0.0;
                    for (int t = 0; t < 2 * kHalf; ++t) kk += w[t] * kb[t];
                    sc = kk * keyScale;
                }
                else
                {
                    const double* xb = s.xb.data() + p - kHalf;
                    double xx = 0.0;
                    for (int t = 0; t < 2 * kHalf; ++t) xx += w[t] * xb[t];
                    const double gs = q0 * s.gHist[0] + q1 * s.gHist[1] + q2 * s.gHist[2];
                    double rs = q0 * s.rHist[0] + q1 * s.rHist[1] + q2 * s.rHist[2];
                    // The sidechain high-pass takes the low end out of what the detector hears. The 1176 detects
                    // its own output (feedback), so the filter goes ahead of the cell's gain: filtering after it
                    // would turn every step of the gain on a big low note into an edge the filter passes, which
                    // the detector answers with more gain reduction, and so on, slamming the gain down
                    if (useHp) { xx = s.scHp.process (xx); rs = s.scHpRes.process (rs); }
                    const double us = tune.preGain * (gs * tune.kIn * xx + rs) * invPre;
                    sc = preClip * (std::abs (us) < 0.25 ? us : clip8 (us));
                }
                if (useHp && useKey) sc = s.scHp.process (sc);
                const double vs = k[c].sc * sc;
                const double l8 = -tune.g8 * vs, l10 = tune.g10 * vs;
                // the transistors' swing limits only lower an anode, so the unlimited outputs bound it: a
                // rectifier that can't reach conduction this sub-step needs no more than the coupling caps' view
                const double vNode = link ? ch[0].v66 : s.v66;
                live[c] = ! k[c].off && (s.p21 + std::max (l8 - s.q20 + dOff1, l10 - s.q19 - dOff) - vNode - k[c].v0) > -30.0 * sD;
                if (live[c])
                {
                    e8s[c] = softClamp (l8, tune.e8Lo, tune.e8Hi, 0.4);
                    e10s[c] = softClamp (l10, tune.e10Lo, tune.e10Hi, 0.4);
                }
                else
                {
                    e8s[c] = std::clamp (l8, tune.e8Lo, tune.e8Hi);
                    e10s[c] = std::clamp (l10, tune.e10Lo, tune.e10Hi);
                }
                s.va1 = s.p21 + e8s[c] - s.q20 + dOff1;
                s.va2 = s.p21 + e10s[c] - s.q19 - dOff;
            }
            auto after = [&] (int c, double v, double iD)
            {
                auto& s = ch[(size_t) c];
                const bool side1 = s.va1 >= s.va2;
                s.q20 += cdt * ((e8s[c] - s.q20) * gR + (side1 ? iD : 0.0));
                s.q19 += cdt * ((e10s[c] - s.q19) * gR + (side1 ? 0.0 : iD));
                s.v66 = v;
                const double y = lpB0 * v + s.lp1;   // the gate's band-limited view of C22
                s.lp1 = lpB1 * v - lpA1 * y + s.lp2;
                s.lp2 = lpB2 * v - lpA2 * y;
                s.v66f = y;
            };
            if (link)
            {
                const double v = solveNode (ch[0].v66, 0, 2, h);
                after (0, v, ic[0]);
                after (1, v, ic[1]);
            }
            else
                for (int c = 0; c < numCh; ++c)
                    after (c, solveNode (ch[(size_t) c].v66, c, c + 1, h), ic[c]);
        }
        for (int c = 0; c < numCh; ++c)
        {
            auto& s = ch[(size_t) c];
            s.v26 += a9 * (s.v66 - s.v26);
            // the rest: C22 through R56/R57 and R7 alone (no rectifier current), C9 after it
            if (std::abs (s.vRest - k[c].w) > 1.0e-7 || std::abs (s.v26Rest - s.vRest) > 1.0e-7)
            {
                s.vRest = (cOverDt * s.vRest + k[c].w * k[c].gRel + s.v26Rest * gGate) / (cOverDt + k[c].gRel + gGate);
                s.v26Rest += a9 * (s.vRest - s.v26Rest);
                s.restDb = 20.0 * std::log10 (restGain (0.5 * (s.vRest + s.v26Rest)));
            }
            s.p21 += k[c].a21 * (k[c].tap - s.p21);
        }
    }

    // keep the last 2 * kHalf samples for the next block
    for (int c = 0; c < numCh; ++c)
    {
        auto& s = ch[(size_t) c];
        std::copy (s.xb.begin() + n, s.xb.begin() + n + 2 * kHalf, s.xb.begin());
        std::copy (s.kb.begin() + n, s.kb.begin() + n + 2 * kHalf, s.kb.begin());
        std::copy (s.ab.begin() + n, s.ab.begin() + n + 2 * kHalf, s.ab.begin());
    }

    for (int c = 0; c < numCh; ++c)
    {
        auto& s = ch[(size_t) c];
        s.pad.process (io[c], n);
        const double v66 = link ? ch[0].v66 : s.v66;
        // above its rest voltage C22 reads as the reduction it makes (the tracking UA calibrates); below it the
        // cell FET is simply off but the meter's bridge keeps following C22, so with all buttons in (rest
        // ~1.2 V lower) the needle pins to the right, as on the units
        if (v66 >= bias.w)
            grDb[(size_t) c] = (float) std::max (0.0, 20.0 * std::log10 (aRestCal / restGain (v66)));
        else
            grDb[(size_t) c] = (float) (-20.0 * std::log10 (std::min (2.0, 1.0 + meterSlope * (bias.w - v66))));
        cellGrDb[(size_t) c] = (float) (20.0 * std::log10 (aRestCal / restGain (0.5 * (v66 + s.v26))));
    }
    if (numCh == 1) { grDb[1] = grDb[0]; cellGrDb[1] = cellGrDb[0]; }
}

} // namespace cc
