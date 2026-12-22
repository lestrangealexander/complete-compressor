// LA3A: a tone at f0 and a level (dBu), PR; prints GR (vs PR 0) and THD over the last 0.5 s of `secs`.
//   la3a_thd f0 lev pr secs [idx=value ...]
#include "../../Source/models/La3a.h"
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <vector>
using namespace cc;
static double run (double f0, double lev, double pr, double secs, const La3aTuning& t, double* thd)
{
    const double fs = 192000.0; const int blk = 512;
    ModelParams p = la3a::defaults(); p[la3a::PeakReduction] = (float) pr; p[la3a::Gain] = 40; p[la3a::Range] = 0;
    La3a m; m.prepareAll (48000, 128); m.prepare (fs, 4, 1, blk); m.setTuning (t);
    SharedParams sp; m.setParams (StereoParams::both (p), sp); m.reset();
    std::vector<float> buf (blk); std::vector<double> tail;
    const double a = std::sqrt (2.0) * 0.7746 * std::pow (10.0, lev / 20.0);
    const long n = (long) (secs * fs), tl = (long) (fs * 0.5 / (fs / f0)) * (long) (fs / f0);
    double ph = 0.0, dph = 2.0 * M_PI * f0 / fs;
    for (long pos = 0; pos < n; pos += blk)
    {
        for (int i = 0; i < blk; ++i) { buf[i] = (float) (a * std::sin (ph)); ph += dph; }
        float* io[1] = { buf.data() };
        m.process (io, nullptr, 1, blk);
        for (int i = 0; i < blk; ++i) if (pos + i >= n - tl) tail.push_back (buf[i]);
    }
    auto amp = [&] (double f) { double re = 0, im = 0; for (size_t i = 0; i < tail.size(); ++i) { const double w = 0.5 - 0.5 * std::cos (2 * M_PI * i / tail.size()); re += w * tail[i] * std::cos (2 * M_PI * f * i / fs); im += w * tail[i] * std::sin (2 * M_PI * f * i / fs); } return std::hypot (re, im); };
    const double a1 = amp (f0); double h = 0; for (int k = 2; k <= 7; ++k) { const double ak = amp (k * f0) / a1; h += ak * ak; }
    if (thd) *thd = 100.0 * std::sqrt (h);
    return 20.0 * std::log10 (a1);
}
int main (int argc, char** argv)
{
    const double f0 = std::atof (argv[1]), lev = std::atof (argv[2]), pr = std::atof (argv[3]), secs = std::atof (argv[4]);
    La3aTuning t;
    for (int a = 5; a < argc; ++a) { int k; double v; if (std::sscanf (argv[a], "%d=%lf", &k, &v) == 2) t.data()[k] = v; }
    double thd = 0, thd0 = 0;
    const double l0 = run (f0, lev, 0, 1.0, t, &thd0), l = run (f0, lev, pr, secs, t, &thd);
    std::printf ("GR %.2f dB  THD %.3f %% (no GR %.3f %%)\n", l0 - l, thd, thd0);
}
