// LA3A static curves at the model rate: a 1 kHz tone held for `secs`, the output level over its last 0.5 s.
//   la3a_static secs pr gain mode range [tuning overrides: index=value ...]
#include "../../Source/models/La3a.h"
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <vector>
#include <cstring>
using namespace cc;
int main (int argc, char** argv)
{
    const double secs = std::atof (argv[1]);
    ModelParams p = la3a::defaults();
    p[la3a::PeakReduction] = (float) std::atof (argv[2]); p[la3a::Gain] = (float) std::atof (argv[3]);
    p[la3a::Mode] = (float) std::atof (argv[4]); p[la3a::Range] = (float) std::atof (argv[5]);
    La3aTuning t;
    for (int a = 6; a < argc; ++a) { int k; double v; if (std::sscanf (argv[a], "%d=%lf", &k, &v) == 2) t.data()[k] = v; }
    const double fs = 192000.0; const int blk = 512;
    std::vector<float> buf (blk);
    // levels in dBu (stdin, one per line)
    double lev;
    while (std::scanf ("%lf", &lev) == 1)
    {
        La3a m; m.prepareAll (48000, 128); m.prepare (fs, 4, 1, blk);
        m.setTuning (t);
        SharedParams sp; m.setParams (StereoParams::both (p), sp); m.reset();
        const double a = std::sqrt (2.0) * 0.7746 * std::pow (10.0, lev / 20.0);
        const long n = (long) (secs * fs), tail = (long) (0.5 * fs);
        double acc = 0.0; long cnt = 0; double ph = 0.0, dph = 2.0 * M_PI * 1000.0 / fs;
        for (long pos = 0; pos < n; pos += blk)
        {
            for (int i = 0; i < blk; ++i) { buf[i] = (float) (a * std::sin (ph)); ph += dph; }
            float* io[1] = { buf.data() };
            m.process (io, nullptr, 1, blk);
            if (pos >= n - tail) for (int i = 0; i < blk; ++i) { acc += (double) buf[i] * buf[i]; ++cnt; }
        }
        const double out = 20.0 * std::log10 (std::sqrt (acc / cnt) / 0.7746);
        std::printf ("%.2f %.3f %.2f\n", lev, out, m.gainReductionDb (0));
    }
}
