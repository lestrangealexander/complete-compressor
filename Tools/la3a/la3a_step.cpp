// LA3A step response: a 1 kHz tone at lo dBu, stepping to hi dBu at 1 s; prints GR (meter) over time.
//   la3a_step lo hi pr gain mode range [idx=value ...]
#include "../../Source/models/La3a.h"
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <vector>
using namespace cc;
int main (int argc, char** argv)
{
    const double lo = std::atof (argv[1]), hi = std::atof (argv[2]);
    ModelParams p = la3a::defaults();
    p[la3a::PeakReduction] = (float) std::atof (argv[3]); p[la3a::Gain] = (float) std::atof (argv[4]);
    p[la3a::Mode] = (float) std::atof (argv[5]); p[la3a::Range] = (float) std::atof (argv[6]);
    La3aTuning t;
    for (int a = 7; a < argc; ++a) { int k; double v; if (std::sscanf (argv[a], "%d=%lf", &k, &v) == 2) t.data()[k] = v; }
    const double fs = 192000.0; const int blk = 96;   // 0.5 ms
    La3a m; m.prepareAll (48000, 128); m.prepare (fs, 4, 1, blk); m.setTuning (t);
    SharedParams sp; m.setParams (StereoParams::both (p), sp); m.reset();
    std::vector<float> buf (blk);
    double ph = 0.0, dph = 2.0 * M_PI * 1000.0 / fs;
    const double durS = std::getenv ("DUR") ? std::atof (std::getenv ("DUR")) : 3.0;
    const double stepOff = std::getenv ("OFF") ? std::atof (std::getenv ("OFF")) : 1e9;   // step back down at this time
    for (long pos = 0; pos < (long) (durS * fs); pos += blk)
    {
        const double tt = pos / fs;
        const double lev = (tt >= 1.0 && tt < stepOff) ? hi : lo;
        const double a = std::sqrt (2.0) * 0.7746 * std::pow (10.0, lev / 20.0);
        for (int i = 0; i < blk; ++i) { buf[i] = (float) (a * std::sin (ph)); ph += dph; }
        float* io[1] = { buf.data() };
        m.process (io, nullptr, 1, blk);
        std::printf ("%.4f %.3f\n", tt, m.gainReductionDb (0));
    }
}
