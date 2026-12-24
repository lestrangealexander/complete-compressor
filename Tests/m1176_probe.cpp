// Drives the 1176 model directly (no engine), in volts, for comparison with the circuit simulation.
//   m1176_probe <rate> <in_db> <out_db> <attack 0=off|1..7> <release 1..7> <ratio 0..4> <in.f32> <out.f32> [kappa trim beta vto]
// in.f32: raw float32 mono input in volts at the unit's input; writes the output (volts) and, per sample,
// the meter's and the cell's gain reduction to <out>.gr (two float32 per 64-sample block).
#include "../Source/models/M1176.h"
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <string>
using namespace cc;
int main (int argc, char** argv)
{
    if (argc < 9) { std::fprintf (stderr, "usage\n"); return 1; }
    const double rate = std::atof (argv[1]);
    ModelParams p = m1176::defaults();
    p[m1176::Input] = (float) m1176::dialPos (std::atof (argv[2]));
    p[m1176::Output] = (float) m1176::dialPos (std::atof (argv[3]));
    p[m1176::Attack] = (float) std::atof (argv[4]);
    p[m1176::Release] = (float) std::atof (argv[5]);
    p[m1176::Ratio] = (float) std::atof (argv[6]);
    M1176 m;
    if (argc >= 13)
    {
        auto t = m.tuning();
        t.kappa = std::atof (argv[9]); t.gateShare = std::atof (argv[10]); t.beta = std::atof (argv[11]); t.vto = std::atof (argv[12]);
        if (argc >= 14) t.smooth = std::atof (argv[13]);
        m.setTuning (t);
        p[m1176::DistTrim] = (float) ((t.gateShare - 0.75) / 0.1376 + m1176::kTrimNull);
    }
    m.prepare (rate, 1, 1, 64);
    SharedParams sp; sp.linked = false;
    m.setParams (StereoParams::both (p), sp);
    m.reset();
    FILE* f = std::fopen (argv[7], "rb");
    std::vector<float> x;
    float buf[4096];
    size_t r;
    while ((r = std::fread (buf, 4, 4096, f)) > 0) x.insert (x.end(), buf, buf + r);
    std::fclose (f);
    std::vector<float> gr;
    const int B = 64;
    for (size_t i = 0; i < x.size(); i += B)
    {
        const int n = (int) std::min<size_t> (B, x.size() - i);
        float* io[1] = { x.data() + i };
        m.setParams (StereoParams::both (p), sp);
        m.process (io, nullptr, 1, n);
        gr.push_back (m.gainReductionDb (0));
        gr.push_back (m.cellGainReductionDb (0));
    }
    // undo the model's padding delay
    FILE* o = std::fopen (argv[8], "wb");
    const size_t pad = (size_t) modelDelayFor (rate);   // factor 1: the probe's rate is the session's
    std::fwrite (x.data() + pad, 4, x.size() - pad, o);
    std::fclose (o);
    std::string g = std::string (argv[8]) + ".gr";
    o = std::fopen (g.c_str(), "wb");
    std::fwrite (gr.data(), 4, gr.size(), o);
    std::fclose (o);
    return 0;
}
