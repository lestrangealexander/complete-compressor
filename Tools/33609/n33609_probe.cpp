// The 33609 against Neve's figures: limit ratio and attack, compress ratios, recovery, distortion.
// Build: g++ -std=c++20 -O2 -o n33609_probe Tools/33609/n33609_probe.cpp Source/models/N33609.cpp
#include "../../Source/models/N33609.h"
#include <cstdio>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>
#include <map>
#include <cstdlib>

using namespace cc;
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
static double pk (double dbu) { return 0.7746 * std::sqrt (2.0) * std::pow (10.0, dbu / 20.0); }
static double dbu (double a) { return 20.0 * std::log10 (std::max (1e-12, a / (0.7746 * std::sqrt (2.0)))); }
static ModelParams params()
{
    ModelParams p = n33609::defaults();
    p[n33609::LimThreshold] = (float) opt ("lthr", 9);     // +8 dBu
    p[n33609::LimRecovery] = (float) opt ("lrec", 2);
    p[n33609::LimFast] = (float) opt ("fast", 1);
    p[n33609::LimIn] = (float) opt ("lim", 0);
    p[n33609::CompThreshold] = (float) opt ("cthr", 1);    // -20 dBu
    p[n33609::CompRatio] = (float) opt ("ratio", 2);
    p[n33609::CompRecovery] = (float) opt ("crec", 1);
    p[n33609::CompGain] = (float) opt ("gain", 0);
    p[n33609::CompIn] = (float) opt ("comp", 0);
    return p;
}
static N33609Tuning gTune;
struct Unit
{
    N33609 m; std::vector<float> buf = std::vector<float> (4096);
    Unit() { m.setTuning (gTune); m.prepare (fs, 4, 1, 4096); m.setParams (StereoParams::both (params()), SharedParams {}); m.reset(); }
    template <typename G> std::vector<float> run (G&& gen, double sec, std::vector<float>* gr = nullptr)
    {
        const size_t N = (size_t) (fs * sec); std::vector<float> y (N); size_t pos = 0;
        while (pos < N)
        {
            const int n = (int) std::min<size_t> (gr ? 32 : 4096, N - pos);
            for (int i = 0; i < n; ++i) buf[(size_t) i] = (float) gen (pos + (size_t) i);
            float* io[1] = { buf.data() }; m.process (io, nullptr, 1, n);
            std::copy (buf.begin(), buf.begin() + n, y.begin() + (long) pos);
            if (gr) gr->push_back (m.gainReductionDb (0));
            pos += (size_t) n;
        }
        return y;
    }
};
struct Tone { double out, gr, thd; };
static Tone tone (double in, double f = 1000.0, double sec = 2.0)
{
    Unit u; const double a = pk (in);
    auto y = u.run ([&] (size_t i) { return a * std::sin (2 * kPi * f * (double) i / fs); }, sec);
    const size_t L = (size_t) std::lround (fs / f * std::floor (0.2 * f)), from = y.size() - L;
    const double a1 = goertzel (y, from, L, f); double hs = 0;
    for (int k = 2; k <= 9; ++k) { const double ak = goertzel (y, from, L, f * k); hs += ak * ak; }
    return { dbu (a1), u.m.gainReductionDb (0), 100.0 * std::sqrt (hs) / a1 };
}
int main (int argc, char** argv)
{
    const std::string cmd = argc > 1 ? argv[1] : "";
    static const char* names[N33609Tuning::kCount] = { "rSeries","rShunt","nVt","rBulk","mismatch","iMax","isSat","inRatio","ampClip","ampKnee","ampAsym",
        "lawDbPerV","limGain","limSwing","r28","r30","c14","compKneeDb","compSwing","r31","c13","compAttackMs","autoCapRatio",
        "inHpHz","inSat","inHystV","inHystW","outSat","outHystV","outHystW","outLpHz","outLpQ","couplingHz" };
    for (int i = 2; i < argc; ++i)
    {
        const char* eq = std::strchr (argv[i], '='); if (! eq) continue;
        const std::string k (argv[i], (size_t) (eq - argv[i])); bool hit = false;
        for (int j = 0; j < N33609Tuning::kCount; ++j) if (k == names[j]) { gTune.data()[j] = std::atof (eq + 1); hit = true; }
        if (! hit) gOpt[k] = std::atof (eq + 1);
    }
    if (cmd == "curve")
        for (double in = opt ("from", -30); in <= opt ("to", 25) + 1e-9; in += opt ("stepdb", 5))
        {
            const Tone t = tone (in, opt ("f", 1000.0));
            std::printf ("in %6.1f  out %7.2f  GR %6.2f  THD %.4f%%\n", in, t.out, t.gr, t.thd);
        }
    else if (cmd == "step")
    {
        // the handbook's attack: input at `base` dBu stepped up `lim` dB; time for the output to come back within
        // 1 dB of where it was (and the recovery: the step back down, time for GR to settle)
        const double base = opt ("base", 10), lim = opt ("db", 10), f = 1000.0;
        Unit u; std::vector<float> gr;
        const double t1 = 1.5, t2 = 3.0;
        auto y = u.run ([&] (size_t i) { const double t = (double) i / fs; return (t >= t1 && t < t2 ? pk (base + lim) : pk (base)) * std::sin (2 * kPi * f * t); }, opt ("sec", 8.0), &gr);
        // output envelope per cycle
        const size_t per = (size_t) std::lround (fs / f);
        auto env = [&] (size_t c0) { float m = 0; for (size_t k = c0; k < c0 + per && k < y.size(); ++k) m = std::max (m, std::abs (y[k])); return dbu (m); };
        const double before = env ((size_t) (t1 * fs) - 2 * per), after = env ((size_t) (t2 * fs) - 2 * per);
        double ta = -1;
        for (size_t c0 = (size_t) (t1 * fs); c0 < (size_t) (t2 * fs); c0 += per / 4)
            if (env (c0) <= after + 1.0) { ta = (double) c0 / fs - t1; break; }
        const double dtb = 32.0 / fs; const size_t iOff = (size_t) (t2 / dtb);
        const double g1 = gr[iOff - 2], g0 = gr[(size_t) (t1 / dtb) - 2];
        std::printf ("before %.2f dBu, limited %.2f dBu (GR %.2f -> %.2f), attack to within 1 dB: %.2f ms\n", before, after, g0, g1, ta * 1e3);
        for (double frac : { 0.63, 0.9 })
        {
            double tr = -1;
            for (size_t k = iOff; k < gr.size(); ++k) if (gr[k] - g0 <= (1.0 - frac) * (g1 - g0)) { tr = (k - iOff) * dtb; break; }
            std::printf ("  recovery %.0f%%: %.3f s\n", 100 * frac, tr);
        }
    }
    else if (cmd == "burst")
    {
        // auto release: a short burst against a long one, `db` above the threshold
        for (double len : { 0.05, 3.0 })
        {
            Unit u; std::vector<float> gr; const double t1 = 0.5, f = 1000.0;
            u.run ([&] (size_t i) { const double t = (double) i / fs; return (t >= t1 && t < t1 + len ? pk (opt ("level", 15)) : pk (-20)) * std::sin (2 * kPi * f * t); }, t1 + len + 8.0, &gr);
            const double dtb = 32.0 / fs; const size_t iOff = (size_t) ((t1 + len) / dtb);
            const double g1 = gr[iOff - 1];
            double t63 = -1, t90 = -1;
            for (size_t k = iOff; k < gr.size(); ++k) { if (t63 < 0 && gr[k] <= 0.37 * g1) t63 = (k - iOff) * dtb; if (gr[k] <= 0.1 * g1) { t90 = (k - iOff) * dtb; break; } }
            std::printf ("burst %.2f s: GR %.2f dB, back to 37%% in %.3f s, to 10%% in %.3f s\n", len, g1, t63, t90);
        }
    }
    else std::printf ("commands: curve step burst\n");
    return 0;
}
