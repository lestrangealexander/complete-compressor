// The TG's static behaviour: output level, gain reduction and THD for a 1 kHz tone, per mode; THD mode's
// distortion against level. Build: g++ -std=c++20 -O2 -o tg_static Tools/tg/tg_static.cpp Source/models/Tg.cpp
#include "../../Source/models/Tg.h"
#include <cstdio>
#include <cmath>
#include <vector>
#include <cstdlib>

using namespace cc;

static double goertzel (const std::vector<float>& x, size_t from, size_t len, double f, double fs)
{
    const double w = 2.0 * kPi * f / fs, cw = 2.0 * std::cos (w);
    double s1 = 0, s2 = 0;
    for (size_t i = from; i < from + len; ++i) { const double s0 = x[i] + cw * s1 - s2; s2 = s1; s1 = s0; }
    const double re = s1 - s2 * std::cos (w), im = s2 * std::sin (w);
    return 2.0 * std::sqrt (re * re + im * im) / (double) len;
}

struct Result { double outDbu, gr, thd, h2, h3; };

static TgTuning gTune;
static Result run (ModelParams p, double dbu, double seconds = 3.0, double f = 1000.0)
{
    const double fs = 176400.0;
    Tg m;
    m.setTuning (gTune);
    m.prepare (fs, 4, 1, 4096);
    m.setParams (StereoParams::both (p), SharedParams {});
    m.reset();
    const double amp = 0.7746 * std::sqrt (2.0) * std::pow (10.0, dbu / 20.0);
    const size_t N = (size_t) (fs * seconds);
    std::vector<float> y (N);
    std::vector<float> buf (4096);
    size_t pos = 0;
    double ph = 0.0;
    while (pos < N)
    {
        const int n = (int) std::min<size_t> (4096, N - pos);
        for (int i = 0; i < n; ++i) { buf[(size_t) i] = (float) (amp * std::sin (ph)); ph += 2.0 * kPi * f / fs; }
        float* io[1] = { buf.data() };
        m.process (io, nullptr, 1, n);
        std::copy (buf.begin(), buf.begin() + n, y.begin() + (long) pos);
        pos += (size_t) n;
    }
    const size_t len = (size_t) (fs * 0.2 / (fs / f)) * (size_t) (fs / f);   // whole cycles (fs / f = 176.4)
    const size_t L = (size_t) std::lround (fs / f * 50.0 * 5.0);            // 250 cycles... integer samples: 44100
    (void) len;
    const size_t from = N - L;
    const double a1 = goertzel (y, from, L, f, fs);
    double hs = 0.0, h2 = 0.0, h3 = 0.0;
    for (int k = 2; k <= 15; ++k)
    {
        const double a = goertzel (y, from, L, f * k, fs);
        hs += a * a;
        if (k == 2) h2 = a;
        if (k == 3) h3 = a;
    }
    Result r;
    r.outDbu = 20.0 * std::log10 (a1 / std::sqrt (2.0) / 0.7746);
    r.gr = m.gainReductionDb (0);
    r.thd = 100.0 * std::sqrt (hs) / a1;
    r.h2 = 100.0 * h2 / a1; r.h3 = 100.0 * h3 / a1;
    return r;
}

int main()
{
    if (const char* e = std::getenv ("NVT")) gTune.nVt = std::atof (e);
    const int rel = std::getenv ("REL") ? std::atoi (std::getenv ("REL")) : 6;
    Tg probe;
    probe.setTuning (gTune);
    std::printf ("rest current %.4f mA, cell gain at rest %.4f, at the knee %.4f\n", probe.restAmps() * 1e3, probe.cellGain (probe.restAmps()),
                 probe.cellGain (1.94e-3));
    std::printf ("control current: Vc 0 %.3f mA, 2 V %.3f, 5 V %.3f, 8 V %.3f, 9 V %.3f, 10 V %.3f, 12 V %.3f, 15 V %.3f\n",
                 probe.controlCurrent (0) * 1e3, probe.controlCurrent (2) * 1e3, probe.controlCurrent (5) * 1e3, probe.controlCurrent (8) * 1e3,
                 probe.controlCurrent (9) * 1e3, probe.controlCurrent (10) * 1e3, probe.controlCurrent (12) * 1e3, probe.controlCurrent (15) * 1e3);
    const char* names[3] = { "COMP 1", "COMP 2", "LIMIT" };
    for (int mode = 0; mode < 3; ++mode)
    {
        std::printf ("\n%s (INPUT full, LOW, attack 2, release 6): in dBu -> out dBu, GR, THD %%\n", names[mode]);
        ModelParams p = tg::defaults();
        p[tg::Input] = 21; p[tg::Mode] = (float) mode; p[tg::Release] = (float) rel;
        double prevOut = 0.0;
        for (double l = -30.0; l <= 14.01; l += 4.0)
        {
            const auto r = run (p, l, mode == 0 ? 6.0 : 3.0);
            std::printf ("  %6.1f -> %7.2f  GR %5.2f  THD %.3f (h2 %.4f h3 %.4f)  slope %.2f\n", l, r.outDbu, r.gr, r.thd, r.h2, r.h3, l > -30 ? 4.0 / std::max (1e-3, r.outDbu - prevOut) : 0.0);
            prevOut = r.outDbu;
        }
    }
    std::printf ("\nTHD mode (INPUT full, LOW): in dBu -> THD %%\n");
    {
        ModelParams p = tg::defaults();
        p[tg::Input] = 21; p[tg::Thd] = 1;
        for (double l : { -16.0, -10.0, -4.0, 0.0, 4.0, 4.5, 5.0, 8.0 })
        {
            const auto r = run (p, l, 1.0);
            std::printf ("  %5.1f dBu: THD %.3f %% (h3 %.3f, h2 %.4f), out %.2f dBu\n", l, r.thd, r.h3, r.h2, r.outDbu);
        }
        p[tg::Input] = 13;
        const auto r = run (p, 0.0, 1.0);
        std::printf ("  INPUT 13 (the dial's 7), 0 dBu: THD %.4f %%\n", r.thd);
    }
    return 0;
}
