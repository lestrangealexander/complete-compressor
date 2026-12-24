// Complete Compressor — sweeps and jumps every control of a model across its whole range on programme
// material, AG on and off, and reports the loudest output against the dry signal. Guards against blow-ups:
// a control at an extreme must never make the output louder than the programme by more than a few dB, and
// must never produce non-finite samples.
//
//   knob_sweep <programme.f32 (stereo, interleaved, 48 kHz)> <model: la2a|1176> <control> <ag 0|1> [quality]
//   controls: la2a: pr gain mode voice hf      1176: in out att rel ratio trim qbias
//             la3a: pr gain mode range hf
//             tg: in out att rel mode thd high
//             670: in thr tc dc      33609: lthr lrec lfast lim cthr ratio crec gain comp
//             clean: in thr ratio att rel knee look det
//             any:  schpf mix out
#include "../Source/engine/Engine.h"
#include "../Source/models/La2a.h"
#include "../Source/models/La3a.h"
#include "../Source/models/M1176.h"
#include "../Source/models/Tg.h"
#include "../Source/models/M670.h"
#include "../Source/models/N33609.h"
#include "../Source/models/Clean.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace cc;

namespace
{
struct Range { double lo, hi; };

Range rangeOf (const std::string& m, const std::string& k)
{
    if (k == "schpf") return { 0.0, 500.0 };
    if (k == "mix") return { 0.0, 100.0 };
    if (k == "out") return { -24.0, 24.0 };
    if (m == "clean")
    {
        if (k == "in") return { -12.0, 12.0 };
        if (k == "thr") return { -60.0, 0.0 };
        if (k == "ratio") return { 1.0, clean::kRatioInf };
        if (k == "att") return { 0.1, 100.0 };
        if (k == "rel") return { 10.0, 2000.0 };
        if (k == "knee") return { 0.0, 12.0 };
        if (k == "look") return { 0.0, clean::kMaxLookaheadMs };
        return { 0.0, 1.0 };
    }
    if (m == "670")
    {
        if (k == "in") return { 1.0, 21.0 };
        if (k == "tc") return { 1.0, 6.0 };
        return { 0.0, 10.0 };
    }
    if (m == "33609")
    {
        if (k == "lthr") return { 1.0, 23.0 };
        if (k == "cthr") return { 1.0, 16.0 };
        if (k == "ratio") return { 1.0, 5.0 };
        if (k == "lrec" || k == "crec") return { 1.0, 6.0 };
        if (k == "gain") return { 0.0, 10.0 };
        return { 0.0, 1.0 };
    }
    if (m == "tg")
    {
        if (k == "in") return { 1.0, 21.0 };
        if (k == "outtg") return { -10.0, 10.0 };
        if (k == "att") return { 1.0, 11.0 };
        if (k == "rel") return { 1.0, 21.0 };
        if (k == "mode") return { 0.0, 2.0 };
        return { 0.0, 1.0 };
    }
    if (m == "la2a" || m == "la3a")
    {
        if (k == "pr" || k == "gain" || k == "hf") return { 0.0, 100.0 };
        return { 0.0, 1.0 };
    }
    if (k == "in" || k == "out76" || k == "trim") return { 0.0, 1.0 };
    if (k == "att") return { 0.0, 7.0 };
    if (k == "rel") return { 1.0, 7.0 };
    if (k == "ratio") return { 0.0, 4.0 };
    if (k == "qbias") return { 0.2, 3.0 };
    return { 0.0, 1.0 };
}

void apply (EngineParams& p, const std::string& m, const std::string& k, double v)
{
    if (k == "schpf") { p.scHpfHz = (float) v; return; }
    if (k == "mix") { p.mixPct = (float) v; return; }
    if (k == "out") { p.outputDb = (float) v; return; }
    if (m == "670")
    {
        for (auto& ch : p.slotParams[0][(int) ModelId::M670].ch)
        {
            const int idx = k == "in" ? m670::Input : k == "thr" ? m670::Threshold : k == "tc" ? m670::TimeConst : m670::DcThreshold;
            ch[(size_t) idx] = (float) (k == "in" || k == "tc" ? std::round (v) : v);
        }
        return;
    }
    if (m == "clean")
    {
        const char* keys[clean::NumParams] = { "in", "thr", "ratio", "att", "rel", "knee", "look", "det" };
        for (auto& ch : p.slotParams[0][(int) ModelId::Clean].ch)
            for (int i = 0; i < clean::NumParams; ++i)
                if (k == keys[i]) ch[(size_t) i] = (float) (k == "det" ? std::round (v) : v);
        return;
    }
    if (m == "33609")
    {
        const char* keys[n33609::NumParams] = { "lthr", "lrec", "lfast", "lim", "cthr", "ratio", "crec", "gain", "comp" };
        for (auto& ch : p.slotParams[0][(int) ModelId::N33609].ch)
            for (int i = 0; i < n33609::NumParams; ++i)
                if (k == keys[i]) ch[(size_t) i] = (float) std::round (v);   // every 33609 control is stepped
        return;
    }
    for (auto& ch : p.slotParams[0][(int) (m == "la2a" ? ModelId::LA2A : m == "la3a" ? ModelId::LA3A : m == "tg" ? ModelId::TG : ModelId::M1176)].ch)
    {
        if (m == "tg")
        {
            const int idx = k == "in" ? tg::Input : k == "outtg" ? tg::Output : k == "att" ? tg::Attack : k == "rel" ? tg::Release
                          : k == "mode" ? tg::Mode : k == "thd" ? tg::Thd : tg::InputGain;
            ch[(size_t) idx] = (float) std::round (v);   // every TG control is stepped
        }
        else if (m == "la3a")
        {
            const int idx = k == "pr" ? la3a::PeakReduction : k == "gain" ? la3a::Gain : k == "mode" ? la3a::Mode
                          : k == "range" ? la3a::Range : la3a::HfContour;
            ch[(size_t) idx] = (float) (k == "mode" || k == "range" ? std::round (v) : v);
        }
        else if (m == "la2a")
        {
            const int idx = k == "pr" ? la2a::PeakReduction : k == "gain" ? la2a::Gain : k == "mode" ? la2a::Mode
                          : k == "voice" ? la2a::Voice : la2a::HfEmphasis;
            ch[(size_t) idx] = (float) (k == "mode" || k == "voice" ? std::round (v) : v);
        }
        else
        {
            const int idx = k == "in" ? m1176::Input : k == "out76" ? m1176::Output : k == "att" ? m1176::Attack
                          : k == "rel" ? m1176::Release : k == "ratio" ? m1176::Ratio : k == "trim" ? m1176::DistTrim
                          : m1176::QBias;
            double val = v;
            if (k == "ratio") val = std::round (v);
            if (k == "att" && v < 0.5) val = 0.0;
            if (k == "att" && v >= 0.5) val = std::max (1.0, v);
            ch[(size_t) idx] = (float) val;
        }
    }
}
} // namespace

int main (int argc, char** argv)
{
    if (argc < 5) { std::fprintf (stderr, "usage: knob_sweep prog.f32 la2a|1176 control ag [quality]\n"); return 2; }
    std::vector<float> prog;
    if (FILE* f = std::fopen (argv[1], "rb"))
    {
        float b[8192];
        size_t r;
        while ((r = std::fread (b, sizeof (float), 8192, f)) > 0) prog.insert (prog.end(), b, b + r);
        std::fclose (f);
    }
    const std::string model = argv[2];
    std::string knob = argv[3];
    if (model == "1176" && knob == "out") knob = "out76";
    if (model == "tg" && knob == "out") knob = "outtg";
    const bool ag = std::atoi (argv[4]) != 0;
    const int quality = argc > 5 ? std::atoi (argv[5]) : 1;
    const double fs = 48000.0;
    const int block = 256;
    const size_t frames = prog.size() / 2;

    EngineParams p;
    p.slotModel[0] = model == "la2a" ? ModelId::LA2A : model == "la3a" ? ModelId::LA3A : model == "tg" ? ModelId::TG
                   : model == "670" ? ModelId::M670 : model == "33609" ? ModelId::N33609 : model == "clean" ? ModelId::Clean : ModelId::M1176;
    p.slotModel[1] = ModelId::Off;
    p.slotParams[0][(int) ModelId::LA2A] = StereoParams::both (la2a::defaults());
    p.slotParams[0][(int) ModelId::M1176] = StereoParams::both (m1176::defaults());
    p.slotParams[0][(int) ModelId::LA3A] = StereoParams::both (la3a::defaults());
    p.slotParams[0][(int) ModelId::TG] = StereoParams::both (tg::defaults());
    p.slotParams[0][(int) ModelId::M670] = StereoParams::both (m670::defaults());
    p.slotParams[0][(int) ModelId::N33609] = StereoParams::both (n33609::defaults());
    p.slotParams[0][(int) ModelId::Clean] = StereoParams::both (clean::defaults());
    if (model == "33609") for (auto& ch : p.slotParams[0][(int) ModelId::N33609].ch) ch[n33609::LimIn] = 1.0f;   // both sections working
    p.autoGain = ag;
    p.quality = p.renderQuality = quality;
    if (const char* sm = std::getenv ("STEREO")) p.stereo = (StereoMode) std::atoi (sm);   // 0 linked, 1 dual, 2 M/S
    Engine e;
    e.setParams (p);
    e.prepare (fs, block, 2);

    // the schedule (seconds): 0-4 default; 4-12 a slow sweep from the top of the range to the bottom; hold;
    // 16 jump to the top; 18 jump to the bottom; 20 a sweep up; then steps through the bottom tenth
    const Range r = rangeOf (model, knob);
    auto valueAt = [&] (double t) -> double
    {
        if (t < 4.0) return -1.0;   // default
        if (t < 12.0) return r.hi + (r.lo - r.hi) * (t - 4.0) / 8.0;
        if (t < 16.0) return r.lo;
        if (t < 18.0) return r.hi;
        if (t < 20.0) return r.lo;
        if (t < 26.0) return r.lo + (r.hi - r.lo) * (t - 20.0) / 6.0;
        const int step = (int) ((t - 26.0) / 0.5);
        return r.lo + (r.hi - r.lo) * 0.1 * (double) ((step % 10));
    };

    std::vector<float> l (block), rr (block);
    double worstOver = -999.0, worstAt = 0.0, worstPeak = 0.0;
    long nonFinite = 0;
    double segPeakOut = 0.0, segPeakIn = 0.0;
    const int segLen = (int) (fs * (std::getenv ("SEG") ? std::atof (std::getenv ("SEG")) : 0.1));
    int segN = 0;
    const size_t total = std::min (frames, (size_t) (fs * 34.0));
    // the dry reference is the input delayed by the plug-in's latency
    std::vector<float> dryL (frames + 4096, 0.0f);
    for (size_t i = 0; i < frames; ++i) dryL[i + (size_t) Engine::latencySamples()] = std::max (std::abs (prog[2 * i]), std::abs (prog[2 * i + 1]));
    for (size_t pos = 0; pos + block <= total; pos += block)
    {
        const double t = (double) pos / fs;
        const double v = valueAt (t);
        EngineParams q = p;
        if (t >= 4.0) apply (q, model, knob, v);
        e.setParams (q);
        for (int i = 0; i < block; ++i) { l[(size_t) i] = prog[2 * (pos + i)]; rr[(size_t) i] = prog[2 * (pos + i) + 1]; }
        float* io[2] = { l.data(), rr.data() };
        e.process (io, 2, block);
        for (int i = 0; i < block; ++i)
        {
            const float a = l[(size_t) i], b = rr[(size_t) i];
            if (! std::isfinite (a) || ! std::isfinite (b)) { ++nonFinite; continue; }
            segPeakOut = std::max (segPeakOut, (double) std::max (std::abs (a), std::abs (b)));
            segPeakIn = std::max (segPeakIn, (double) dryL[pos + (size_t) i]);
            if (++segN == segLen)
            {
                const double over = 20.0 * std::log10 ((segPeakOut + 1e-9) / (segPeakIn + 1e-6));
                if (segPeakOut > 1e-4 && over > worstOver) { worstOver = over; worstAt = t; worstPeak = segPeakOut; }
                if (std::getenv ("TRACE") && t > std::atof (std::getenv ("TRACE")) && t < std::atof (std::getenv ("TRACE")) + (std::getenv ("SPAN") ? std::atof (std::getenv ("SPAN")) : 2.0))
                {
                    const auto& g = e.autoGainState();
                    std::printf ("  t %.3f out peak %+.1f dBFS dry peak %+.1f dBFS   AG res %+.1f loss %+.1f ref %+.1f interim %d\n", t, 20 * std::log10 (segPeakOut + 1e-12), 20 * std::log10 (segPeakIn + 1e-12),
                                 g.residualDb(), g.lossNowDb(), g.lossRefDb(), g.interimActive() ? 1 : 0);
                }
                segPeakOut = segPeakIn = 0.0;
                segN = 0;
            }
        }
    }
    std::printf ("%s %-6s AG %d: loudest 100 ms against the dry peak %+6.1f dB at %5.1f s (peak %.2f = %+.1f dBFS), non-finite %ld\n",
                 model.c_str(), knob.c_str(), ag ? 1 : 0, worstOver, worstAt, worstPeak, 20.0 * std::log10 (worstPeak + 1e-12), nonFinite);
    return 0;
}
