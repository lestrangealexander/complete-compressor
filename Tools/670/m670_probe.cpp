// The 670's behaviour against Fairchild's figures: gain, the control law, INPUT vs OUTPUT curves, SMPTE IM against
// limiting, harmonic distortion, attack and release.
// Build: g++ -std=c++20 -O2 -o m670_probe Tools/670/m670_probe.cpp Source/models/M670.cpp
// Run:   m670_probe <command> [name=value ...]   (names: tuning fields, and in, ac, dc, tc, f, out, lim)
#include "../../Source/models/M670.h"
#include <cstdio>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>
#include <map>
#include <cstdlib>

using namespace cc;

static const char* kNames[M670Tuning::kCount] = {
    "tw1","tw2","tw3","tw4","tw5","tw6","tmu1","tmu2","tmu3","tmu4","tmu5","tmu6","ts","tex",
    "nSec","rk","vBal","vBias","bPlus","cByp","imbalance",
    "inRatio","outRatio","rLoad","rSc","rCore","lm",
    "gridV0","gridW","gridDrop",
    "scK","scW","scAv","scClip","dVd","dLambda","rOut","iMax",
    "phiCcw","phiCw","acTapR","acPotR",
    "inHpHz","inSat","inHystV","inHystW","outSat","outHystV","outHystW","outLpHz","outLpQ" };

static M670Tuning gTune;
static std::map<std::string, double> gOpt;
static double opt (const char* k, double d) { auto it = gOpt.find (k); return it == gOpt.end() ? d : it->second; }
static const double fs = 176400.0;

static double goertzel (const std::vector<float>& x, size_t from, size_t len, double f)
{
    const double w = 2.0 * kPi * f / fs, cw = 2.0 * std::cos (w);
    double s1 = 0, s2 = 0;
    for (size_t i = from; i < from + len; ++i) { const double s0 = x[i] + cw * s1 - s2; s2 = s1; s1 = s0; }
    const double re = s1 - s2 * std::cos (w), im = s2 * std::sin (w);
    return 2.0 * std::sqrt (re * re + im * im) / (double) len;
}
static double dbmToPeak (double dbm) { return 0.7746 * std::sqrt (2.0) * std::pow (10.0, dbm / 20.0); }
static double peakToDbm (double a) { return 20.0 * std::log10 (std::max (1e-12, a / (0.7746 * std::sqrt (2.0)))); }

struct Unit
{
    M670 m;
    std::vector<float> buf = std::vector<float> (4096);
    Unit (ModelParams p, double force = -1.0)
    {
        m.setTuning (gTune);
        m.forceControl (force);
        m.prepare (fs, 4, 1, 4096);
        m.setParams (StereoParams::both (p), SharedParams {});
        m.reset();
    }
    // runs a signal generator for `sec` seconds, keeping the output
    template <typename Gen> std::vector<float> run (Gen&& gen, double sec)
    {
        const size_t N = (size_t) (fs * sec);
        std::vector<float> y (N);
        size_t pos = 0;
        while (pos < N)
        {
            const int n = (int) std::min<size_t> (4096, N - pos);
            for (int i = 0; i < n; ++i) buf[(size_t) i] = (float) gen (pos + (size_t) i);
            float* io[1] = { buf.data() };
            m.process (io, nullptr, 1, n);
            std::copy (buf.begin(), buf.begin() + n, y.begin() + (long) pos);
            pos += (size_t) n;
        }
        return y;
    }
};

// INPUT for unity gain at no limiting (the manual's set-up), and what is left over (dB), unless `in` is given
static int gUnityPos = 11;
static double gResid = 0.0;
static ModelParams params()
{
    ModelParams p = m670::defaults();
    p[m670::Input] = (float) opt ("in", gUnityPos);
    p[m670::Threshold] = (float) opt ("ac", 10);
    p[m670::DcThreshold] = (float) opt ("dc", m670::kFactoryDc);
    p[m670::TimeConst] = (float) opt ("tc", 3);
    return p;
}

struct Tone { double outDbm, gr, thd, h2, h3, vc; };
static Tone tone (double inDbm, double f = 1000.0, double sec = 2.5)
{
    Unit u (params());
    const double a = dbmToPeak (inDbm - gResid);
    auto y = u.run ([&] (size_t i) { return a * std::sin (2.0 * kPi * f * (double) i / fs); }, sec);
    const size_t L = (size_t) std::lround (fs / f * std::floor (0.2 * f));
    const size_t from = y.size() - L;
    const double a1 = goertzel (y, from, L, f);
    double hs = 0.0, h2 = 0, h3 = 0;
    for (int k = 2; k <= 9; ++k) { const double ak = goertzel (y, from, L, f * k); hs += ak * ak; if (k == 2) h2 = ak; if (k == 3) h3 = ak; }
    return { peakToDbm (a1), u.m.gainReductionDb (0), 100.0 * std::sqrt (hs) / a1, 100.0 * h2 / a1, 100.0 * h3 / a1, u.m.controlVolts (0) };
}

// SMPTE IM: 60 Hz and 7 kHz at 4:1; input level is the composite's equivalent sine (peak = sum of the two)
static double smpte (double inDbm, double& outDbm, double& gr, double sec = 2.0, double force = -1.0)
{
    Unit u (params(), force);
    const double pk = dbmToPeak (inDbm - gResid), a1 = 0.8 * pk, a2 = 0.2 * pk;
    auto y = u.run ([&] (size_t i) { const double t = (double) i / fs; return a1 * std::sin (2 * kPi * 60 * t) + a2 * std::sin (2 * kPi * 7000 * t); }, sec);
    const size_t L = (size_t) (fs * 0.5);   // 30 cycles of 60 Hz
    const size_t from = y.size() - L;
    const double c = goertzel (y, from, L, 7000.0), lo = goertzel (y, from, L, 60.0);
    double sb = 0.0;
    for (int k = 1; k <= 4; ++k)
    {
        const double p = goertzel (y, from, L, 7000.0 + 60.0 * k), m = goertzel (y, from, L, 7000.0 - 60.0 * k);
        sb += (p + m) * (p + m);
    }
    outDbm = peakToDbm (lo + c);
    gr = u.m.gainReductionDb (0);
    return 100.0 * std::sqrt (sb) / c;
}

int main (int argc, char** argv)
{
    if (argc < 2) { std::printf ("commands: rest law curves curve im thd fr times step\n"); return 1; }
    const std::string cmd = argv[1];
    for (int i = 2; i < argc; ++i)
    {
        const char* eq = std::strchr (argv[i], '=');
        if (! eq) continue;
        const std::string k (argv[i], (size_t) (eq - argv[i])), v (eq + 1);
        bool hit = false;
        for (int j = 0; j < M670Tuning::kCount; ++j)
            if (k == kNames[j]) { gTune.data()[j] = std::atof (v.c_str()); hit = true; }
        if (! hit) gOpt[k] = std::atof (v.c_str());
    }
    M670 probe;
    probe.setTuning (gTune);
    {
        const double g = probe.terminalGainDb (21);
        gUnityPos = std::clamp ((int) std::lround (21.0 - g), 1, 21);
        gResid = probe.terminalGainDb (gUnityPos);
    }

    if (cmd == "rest")
    {
        double vk, ia, g;
        probe.restPoint (0.0, vk, ia, g);
        std::printf ("rest: Vk %.2f V, Ia %.2f mA per section, grid->out %.3f, INPUT 0 dB: %.2f dB, unity at %.1f dB\n",
                     vk, ia * 1e3, g, probe.terminalGainDb (21), -probe.terminalGainDb (21));
    }
    else if (cmd == "law")
    {
        double vk, ia, g0; probe.restPoint (0.0, vk, ia, g0);
        for (double v = 0; v <= 120; v += 5)
        {
            double g; probe.restPoint (v, vk, ia, g);
            std::printf ("Vc %5.1f: Vk %6.2f Ia %6.3f mA  GR %6.2f dB\n", v, vk, ia * 1e3, 20 * std::log10 (g0 / g));
        }
    }
    else if (cmd == "curve")
    {
        // one INPUT vs OUTPUT curve, unity gain at no limiting (the manual's set-up)
        for (double in = opt ("from", -10); in <= opt ("to", 30) + 1e-9; in += opt ("stepdb", 5))
        {
            const Tone t = tone (in);
            std::printf ("in %6.1f  out %6.2f  GR %6.2f  THD %6.3f%%  Vc %6.2f\n", in, t.outDbm, t.gr, t.thd, t.vc);
        }
    }
    else if (cmd == "thd")
    {
        for (double in = opt ("from", -10); in <= opt ("to", 30) + 1e-9; in += opt ("stepdb", 2))
        {
            const Tone t = tone (in, opt ("f", 1000.0));
            std::printf ("in %6.1f  out %6.2f  GR %6.2f  THD %6.3f%%  H2 %.4f%%  H3 %.4f%%\n", in, t.outDbm, t.gr, t.thd, t.h2, t.h3);
        }
    }
    else if (cmd == "im")
    {
        // IM at an output level and depth of limiting: INPUT for unity, the input `lim` dB above `out`, THRESHOLD
        // found so the output lands on `out`
        const double outT = opt ("out", 4), lim = opt ("lim", 10);
        if (lim <= 0.0)
        {
            gOpt["ac"] = 0.0;
            double od, gr; const double im = smpte (outT, od, gr);
            std::printf ("out %.2f dBm  GR %.2f  IM %.3f%%\n", od, gr, im);
            return 0;
        }
        double lo = 0.0, hi = 10.0, od = 0, gr = 0, im = 0;
        for (int it = 0; it < 14; ++it)
        {
            const double mid = 0.5 * (lo + hi);
            gOpt["ac"] = mid;
            im = smpte (outT + lim, od, gr);
            if (od > outT) lo = mid; else hi = mid;
        }
        std::printf ("out %.2f dBm  lim %.1f  GR %.2f  ac %.2f  IM %.3f%%\n", od, lim, gr, 0.5 * (lo + hi), im);
    }
    else if (cmd == "pts")
    {
        // stdin: lines of "ac dc in" -> the output level (unity set-up) and GR, one line each
        double a, d, in;
        while (std::scanf ("%lf %lf %lf", &a, &d, &in) == 3)
        {
            gOpt["ac"] = a; gOpt["dc"] = d;
            const Tone t = tone (in, 1000.0, opt ("sec", 2.0));
            std::printf ("%.3f %.3f\n", t.outDbm, t.gr);
            std::fflush (stdout);
        }
    }
    else if (cmd == "imo")
    {
        // the stage alone at a fixed control voltage: SMPTE IM at an output level and gain reduction
        const double outT = opt ("out", 4);
        for (double gr : { 0.0, 2.0, 4.0, 6.0, 8.0, 10.0, 12.0, 14.0, 16.0, 18.0, 20.0 })
        {
            if (gr > opt ("maxgr", 20)) break;
            const double g0 = probe.stageGain (0.0);
            double lo = 0.0, hi = 200.0;
            for (int it = 0; it < 60; ++it) { const double mid = 0.5 * (lo + hi); if (20 * std::log10 (g0 / probe.stageGain (mid)) < gr) lo = mid; else hi = mid; }
            const double vc = 0.5 * (lo + hi);
            double in = outT + gr, od = 0, g = 0, im = 0;
            for (int it = 0; it < 4; ++it)
            {
                im = smpte (in, od, g, 1.0, vc);
                in += outT - od;
            }
            std::printf ("out %6.2f  GR %5.1f  Vc %6.2f  IM %7.3f%%\n", od, gr, vc, im);
        }
    }
    else if (cmd == "fr")
    {
        gOpt["ac"] = 0.0;
        double ref = 0;
        for (double f : { 1000.0, 10.0, 20.0, 30.0, 40.0, 50.0, 60.0, 100.0, 200.0, 5000.0, 10000.0, 15000.0, 20000.0, 30000.0 })
        {
            Unit u (params());
            const double a = dbmToPeak (opt ("lvl", -10));
            auto y = u.run ([&] (size_t i) { return a * std::sin (2.0 * kPi * f * (double) i / fs); }, f < 50 ? 3.0 : 1.0);
            const size_t L = (size_t) std::lround (fs / f * std::max (1.0, std::floor (0.25 * f)));
            const double g = 20 * std::log10 (goertzel (y, y.size() - L, L, f) / a);
            if (f == 1000.0) ref = g;
            std::printf ("%7.0f Hz  %7.2f dB\n", f, g - ref);
        }
    }
    else if (cmd == "step")
    {
        // a tone stepping up by `lim` dB above the knee and back: GR against time
        const double base = opt ("base", 0), lim = opt ("lim", 10), f = 1000.0;
        Unit u (params());
        const double a0 = dbmToPeak (base), a1 = dbmToPeak (base + lim);
        const double t1 = 1.0, t2 = 1.5, total = opt ("sec", 12.0);
        std::vector<float> gr;
        const size_t N = (size_t) (fs * total), blk = 32;
        for (size_t pos = 0; pos < N; pos += blk)
        {
            for (size_t i = 0; i < blk; ++i)
            {
                const double t = (double) (pos + i) / fs;
                const double a = (t >= t1 && t < t2) ? a1 : a0;
                u.buf[i] = (float) (a * std::sin (2.0 * kPi * f * t));
            }
            float* io[1] = { u.buf.data() };
            u.m.process (io, nullptr, 1, (int) blk);
            gr.push_back (u.m.gainReductionDb (0));
        }
        const double dtb = (double) blk / fs;
        const size_t iOn = (size_t) (t1 / dtb), iOff = (size_t) (t2 / dtb);
        const double g0 = gr[iOn - 2], gPeak = gr[iOff - 2];
        // attack: time to 63 % of the step
        double ta = -1, tr = -1;
        for (size_t i = iOn; i < iOff; ++i) if (gr[i] - g0 >= 0.63 * (gPeak - g0)) { ta = (i - iOn) * dtb; break; }
        std::printf ("rest GR %.2f, limited GR %.2f, attack(63%%) %.2f ms\n", g0, gPeak, ta * 1e3);
        for (double lvl : { 0.5 * (gPeak - g0), 3.0, 1.0, 0.5 })
        {
            tr = -1;
            for (size_t i = iOff; i < gr.size(); ++i) if (gr[i] - g0 <= lvl) { tr = (i - iOff) * dtb; break; }
            std::printf ("  release to %.1f dB above rest: %.2f s\n", lvl, tr);
        }
    }
    return 0;
}
