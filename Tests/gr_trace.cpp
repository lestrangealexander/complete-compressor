// Writes the gain reduction (slot meter, dB) per 32-sample block and the output, for a programme file and
// settings given as key=value (as cc_render): gr_trace in.f32 out_prefix key=value ...
#include "../Source/engine/Engine.h"
#include "../Source/models/La2a.h"
#include "../Source/models/M1176.h"
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>
using namespace cc;
int main (int argc, char** argv)
{
    std::map<std::string, std::string> kv;
    for (int i = 3; i < argc; ++i) { std::string a = argv[i]; auto e = a.find ('='); if (e != std::string::npos) kv[a.substr (0, e)] = a.substr (e + 1); }
    auto num = [&] (const char* k, double d) { auto it = kv.find (k); return it == kv.end() ? d : std::atof (it->second.c_str()); };
    std::vector<float> prog;
    if (FILE* f = std::fopen (argv[1], "rb")) { float b[8192]; size_t r; while ((r = std::fread (b, 4, 8192, f)) > 0) prog.insert (prog.end(), b, b + r); std::fclose (f); }
    EngineParams p;
    const std::string m = kv.count ("a") ? kv["a"] : "1176";
    p.slotModel[0] = m == "la2a" ? ModelId::LA2A : ModelId::M1176;
    p.slotModel[1] = ModelId::Off;
    auto la = la2a::defaults(); la[la2a::PeakReduction] = (float) num ("pr", 45); la[la2a::Gain] = (float) num ("gain", 30); la[la2a::Mode] = (float) num ("mode", 0);
    auto m7 = m1176::defaults(); m7[m1176::Input] = (float) m1176::dialPos (num ("in76", -24)); m7[m1176::Output] = (float) m1176::dialPos (num ("out76", -20));
    m7[m1176::Attack] = (float) num ("att76", 3); m7[m1176::Release] = (float) num ("rel76", 7); m7[m1176::Ratio] = (float) num ("ratio76", 0);
    p.slotParams[0][(int) ModelId::LA2A] = StereoParams::both (la);
    p.slotParams[0][(int) ModelId::M1176] = StereoParams::both (m7);
    p.scHpfHz = (float) num ("schpf", 0); p.autoGain = num ("ag", 0) > 0.5; p.quality = p.renderQuality = (int) num ("quality", 1);
    p.stereo = (StereoMode) (int) num ("stereo", 0);
    Engine e; e.setParams (p); e.prepare (48000.0, 32, 2);
    const size_t n = prog.size() / 2;
    std::vector<float> l (32), r (32), out; std::vector<float> gr;
    for (size_t pos = 0; pos + 32 <= n; pos += 32)
    {
        for (int i = 0; i < 32; ++i) { l[i] = prog[2 * (pos + i)]; r[i] = prog[2 * (pos + i) + 1]; }
        float* io[2] = { l.data(), r.data() };
        e.process (io, 2, 32);
        gr.push_back (e.gainReductionDb (0));
        for (int i = 0; i < 32; ++i) { out.push_back (l[i]); out.push_back (r[i]); }
    }
    std::string pre = argv[2];
    if (FILE* f = std::fopen ((pre + ".gr").c_str(), "wb")) { std::fwrite (gr.data(), 4, gr.size(), f); std::fclose (f); }
    if (FILE* f = std::fopen ((pre + ".f32").c_str(), "wb")) { std::fwrite (out.data(), 4, out.size(), f); std::fclose (f); }
    return 0;
}
