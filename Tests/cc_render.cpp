// Complete Compressor — offline renderer and benchmarks (no DAW, no JUCE)
//
//   cc_render in.wav out.wav [key=value ...]      process a file
//   cc_render --cpu [key=value ...]                time 20 s of stereo noise at 48 kHz (or rate=...)
//
// keys: a=la2a|1176|la3a|670|tg|33609|clean|off  la3a: pr gain mode range (0 = 30 dB, 1 = 50 dB) hf3 (0..100)
//         b=off|la2a|1176  pr gain mode voice hf (slot A's LA2A)  bpr bgain bmode (slot B's)
//       1176: in76 out76 (dial dB)  att76 (0 = off, 1..7)  rel76 (1..7)  ratio76 (0..4: 4, 8, 12, 20, all)
//             trim76 (R86, 0..1)  qbias76 (rest loss dB); b-prefixed for slot B
//       tg: intg (1..21)  outtg (-10..10 dB)  atttg (1..11)  reltg (1..21)  modetg (0 COMP 1, 1 COMP 2, 2 LIMIT)
//           thdtg (0/1)  hightg (0 LOW, 1 HIGH)
//       670: in670 (1..21)  thr670 (0..10)  tc670 (1..6)  dc670 (0..10)
//       33609: lthr (1..23)  lrec (1..6)  lfast  lim  cthr (1..16)  ratio (1..5)  crec (1..6)  gain (0..10)  comp
//       clean: cin (dB)  cthrd (dBFS)  cratio  catt (ms)  crel (ms)  cknee (dB)  clook (ms)  cdet (0 PEAK, 1 RMS)
//       quality=0|1|2  render=0|1  mix out ag delta bypass stereo=0|1|2  schpf  extkey  cal  block
//       aghold=<dB>  (start auto gain locked at this residual)   gainsched=<sec>:<key>=<value> (change mid-file)
#include "../Source/engine/Engine.h"
#include "../Source/models/La2a.h"
#include "../Source/models/La3a.h"
#include "../Source/models/M1176.h"
#include "../Source/models/Tg.h"
#include "../Source/models/M670.h"
#include "../Source/models/N33609.h"
#include "../Source/models/Clean.h"
#include "WavIO.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <new>
#include <cstdlib>
#include <iostream>
#include <map>
#include <random>

using namespace cc;

namespace
{
std::map<std::string, std::string> parseArgs (int from, int argc, char** argv)
{
    std::map<std::string, std::string> kv;
    for (int i = from; i < argc; ++i)
    {
        std::string a = argv[i];
        const auto eq = a.find ('=');
        if (eq != std::string::npos) kv[a.substr (0, eq)] = a.substr (eq + 1);
    }
    return kv;
}

double num (const std::map<std::string, std::string>& kv, const std::string& k, double def)
{
    auto it = kv.find (k);
    return it == kv.end() ? def : std::atof (it->second.c_str());
}

ModelId modelOf (const std::string& s)
{
    if (s == "la2a") return ModelId::LA2A;
    if (s == "1176") return ModelId::M1176;
    if (s == "la3a") return ModelId::LA3A;
    if (s == "670") return ModelId::M670;
    if (s == "tg") return ModelId::TG;
    if (s == "33609") return ModelId::N33609;
    if (s == "clean") return ModelId::Clean;
    return ModelId::Off;
}

EngineParams paramsFrom (const std::map<std::string, std::string>& kv)
{
    EngineParams p;
    p.slotModel[0] = kv.count ("a") ? modelOf (kv.at ("a")) : ModelId::LA2A;
    p.slotModel[1] = kv.count ("b") ? modelOf (kv.at ("b")) : ModelId::Off;
    for (int s = 0; s < 2; ++s)
    {
        // channel 2 takes "pr2", "gain2", "mode2" (DUAL and M/S); otherwise the same as channel 1
        auto& sp = p.slotParams[s][(int) ModelId::LA2A];
        for (int c = 0; c < 2; ++c)
        {
            auto& v = sp.ch[c];
            v = la2a::defaults();
            const std::string pre = s == 0 ? "" : "b";
            auto get = [&] (const char* k, double def)
            {
                const auto k2 = pre + k + "2";
                return (float) (c == 1 && kv.count (k2) ? num (kv, k2, def) : num (kv, pre + k, def));
            };
            v[la2a::PeakReduction] = get ("pr", 45.0);
            v[la2a::Gain] = get ("gain", 30.0);
            v[la2a::Mode] = get ("mode", 0.0);
            v[la2a::Voice] = (float) num (kv, pre + "voice", 0.0);
            v[la2a::HfEmphasis] = (float) num (kv, pre + "hf", 50.0);
        }
        auto& s3 = p.slotParams[s][(int) ModelId::LA3A];
        for (int c = 0; c < 2; ++c)
        {
            auto& v = s3.ch[c];
            v = la3a::defaults();
            const std::string pre = s == 0 ? "" : "b";
            auto get = [&] (const char* k, double def)
            {
                const auto k2 = pre + k + "2";
                return (float) (c == 1 && kv.count (k2) ? num (kv, k2, def) : num (kv, pre + k, def));
            };
            v[la3a::PeakReduction] = get ("pr", 40.0);
            v[la3a::Gain] = get ("gain", 40.0);
            v[la3a::Mode] = get ("mode", 0.0);
            v[la3a::Range] = (float) num (kv, pre + "range", 0.0);
            v[la3a::HfContour] = (float) num (kv, pre + "hf3", 0.0);
        }
        auto& sq = p.slotParams[s][(int) ModelId::M1176];
        for (int c = 0; c < 2; ++c)
        {
            auto& v = sq.ch[c];
            v = m1176::defaults();
            const std::string pre = s == 0 ? "" : "b";
            auto get = [&] (const char* k, double def)
            {
                const auto k2 = pre + k + "2";
                return c == 1 && kv.count (k2) ? num (kv, k2, def) : num (kv, pre + k, def);
            };
            v[m1176::Input] = (float) m1176::dialPos (get ("in76", -24.0));
            v[m1176::Output] = (float) m1176::dialPos (get ("out76", -20.0));
            v[m1176::Attack] = (float) get ("att76", 3.0);
            v[m1176::Release] = (float) get ("rel76", 7.0);
            v[m1176::Ratio] = (float) get ("ratio76", 0.0);
            v[m1176::DistTrim] = (float) num (kv, pre + "trim76", m1176::kTrimNull);
            v[m1176::QBias] = (float) num (kv, pre + "qbias76", 1.0);
        }
        auto& st = p.slotParams[s][(int) ModelId::TG];
        for (int c = 0; c < 2; ++c)
        {
            auto& v = st.ch[c];
            v = tg::defaults();
            const std::string pre = s == 0 ? "" : "b";
            auto get = [&] (const char* k, double def)
            {
                const auto k2 = pre + k + "2";
                return (float) (c == 1 && kv.count (k2) ? num (kv, k2, def) : num (kv, pre + k, def));
            };
            v[tg::Input] = get ("intg", v[tg::Input]);
            v[tg::Output] = get ("outtg", v[tg::Output]);
            v[tg::Attack] = get ("atttg", v[tg::Attack]);
            v[tg::Release] = get ("reltg", v[tg::Release]);
            v[tg::Mode] = get ("modetg", v[tg::Mode]);
            v[tg::Thd] = get ("thdtg", v[tg::Thd]);
            v[tg::InputGain] = (float) num (kv, pre + "hightg", 0.0);
        }
        for (int c = 0; c < 2; ++c)
        {
            const std::string pre = s == 0 ? "" : "b";
            auto get = [&] (const char* k, double def)
            {
                const auto k2 = pre + k + "2";
                return (float) (c == 1 && kv.count (k2) ? num (kv, k2, def) : num (kv, pre + k, def));
            };
            auto& vf = p.slotParams[s][(int) ModelId::M670].ch[c];
            vf = m670::defaults();
            vf[m670::Input] = get ("in670", vf[m670::Input]);
            vf[m670::Threshold] = get ("thr670", vf[m670::Threshold]);
            vf[m670::TimeConst] = get ("tc670", vf[m670::TimeConst]);
            vf[m670::DcThreshold] = (float) num (kv, pre + "dc670", vf[m670::DcThreshold]);
            auto& vn = p.slotParams[s][(int) ModelId::N33609].ch[c];
            vn = n33609::defaults();
            const char* keys[n33609::NumParams] = { "lthr", "lrec", "lfast", "lim", "cthr", "ratio", "crec", "gain", "comp" };
            for (int k = 0; k < n33609::NumParams; ++k) vn[(size_t) k] = get (keys[k], vn[(size_t) k]);
            auto& vc = p.slotParams[s][(int) ModelId::Clean].ch[c];
            vc = clean::defaults();
            // "cthr" is the 33609's compressor threshold too: CLEAN reads "cthrd" (dBFS)
            const char* ckeys[clean::NumParams] = { "cin", "cthrd", "cratio", "catt", "crel", "cknee", "clook", "cdet" };
            for (int k = 0; k < clean::NumParams; ++k) vc[(size_t) k] = get (ckeys[k], vc[(size_t) k]);
        }
    }
    p.quality = (int) num (kv, "quality", 1);
    p.renderQuality = (int) num (kv, "quality", 1);
    p.nonRealtime = num (kv, "render", 0) > 0.5;
    p.mixPct = (float) num (kv, "mix", 100.0);
    p.outputDb = (float) num (kv, "out", 0.0);
    p.autoGain = num (kv, "ag", 1.0) > 0.5;
    p.delta = num (kv, "delta", 0.0) > 0.5;
    p.bypass = num (kv, "bypass", 0.0) > 0.5;
    p.stereo = (StereoMode) (int) num (kv, "stereo", 0.0);
    p.scHpfHz = (float) num (kv, "schpf", 0.0);
    p.extKey = num (kv, "extkey", 0.0) > 0.5;
    p.calibrationDbfs = (float) num (kv, "cal", -18.0);
    return p;
}
} // namespace

// --rtcheck: counts heap allocations made inside process() while every setting is switched
static std::atomic<long> gAllocs { 0 };
static std::atomic<bool> gCounting { false };
void* operator new (std::size_t n)
{
    if (gCounting.load (std::memory_order_relaxed)) gAllocs.fetch_add (1, std::memory_order_relaxed);
    if (void* p = std::malloc (n == 0 ? 1 : n)) return p;
    throw std::bad_alloc();
}
void operator delete (void* p) noexcept { std::free (p); }
void operator delete (void* p, std::size_t) noexcept { std::free (p); }

int main (int argc, char** argv)
{
    if (argc >= 2 && std::string (argv[1]) == "--rtcheck")
    {
        const double fs = argc > 2 ? std::atof (argv[2]) : 48000.0;
        const int block = 256;
        Engine e;
        auto p = paramsFrom ({});
        e.setParams (p);
        e.prepare (fs, block, 2);
        std::vector<float> l ((size_t) block, 0.0f), r ((size_t) block, 0.0f);
        long phase = 0;
        auto run = [&] (int blocks)
        {
            for (int b = 0; b < blocks; ++b, ++phase)
            {
                for (int i = 0; i < block; ++i) { l[(size_t) i] = 0.3f * std::sin (0.05f * (float) (phase * block + i)); r[(size_t) i] = l[(size_t) i]; }
                float* io[2] = { l.data(), r.data() };
                e.setParams (p);
                gCounting = true;
                e.process (io, 2, block);
                gCounting = false;
            }
        };
        run (100);
        const long before = gAllocs.load();
        for (int round = 0; round < 2; ++round)
            for (int q : { 2, 0, 1 })
            {
                p.quality = q; run (60);
                p.slotModel[1] = ModelId::LA2A; run (60);
                p.slotModel[0] = ModelId::Off; run (60);
                p.slotModel[0] = ModelId::LA2A; p.slotModel[1] = ModelId::Off; run (60);
                for (auto& sp : p.slotParams[0][(int) ModelId::LA2A].ch) { sp[la2a::Voice] = 1.0f - sp[la2a::Voice]; sp[la2a::Mode] = 1.0f - sp[la2a::Mode]; }
                run (60);
                p.slotModel[0] = ModelId::M1176; run (60);
                for (auto& sp : p.slotParams[0][(int) ModelId::M1176].ch) { sp[m1176::Ratio] = 4.0f; sp[m1176::Attack] = 7.0f; sp[m1176::Input] = 1.0f; }
                run (60);
                p.slotModel[1] = ModelId::M1176; run (60);
                for (auto& sp : p.slotParams[0][(int) ModelId::M1176].ch) { sp[m1176::Ratio] = 0.0f; sp[m1176::Attack] = 0.0f; sp[m1176::Input] = 0.6f; }
                run (60);
                p.slotModel[0] = ModelId::LA3A; run (60);
                for (auto& sp : p.slotParams[0][(int) ModelId::LA3A].ch) { sp[la3a::Range] = 1.0f - sp[la3a::Range]; sp[la3a::Mode] = 1.0f - sp[la3a::Mode]; sp[la3a::HfContour] = 100.0f - sp[la3a::HfContour]; }
                run (60);
                p.slotModel[1] = ModelId::LA3A; run (60);
                p.slotModel[0] = ModelId::TG; run (60);
                for (auto& sp : p.slotParams[0][(int) ModelId::TG].ch) { sp[tg::Mode] = 2.0f - sp[tg::Mode]; sp[tg::Thd] = 1.0f - sp[tg::Thd]; sp[tg::Input] = 21.0f; sp[tg::InputGain] = 1.0f - sp[tg::InputGain]; }
                run (60);
                p.slotModel[1] = ModelId::TG; p.scHpfHz = 90.0f; run (60);
                p.scHpfHz = 0.0f;
                p.slotModel[0] = ModelId::M670; run (60);
                for (auto& sp : p.slotParams[0][(int) ModelId::M670].ch) { sp[m670::TimeConst] = 7.0f - sp[m670::TimeConst]; sp[m670::Input] = 21.0f; sp[m670::Threshold] = 10.0f; }
                run (60);
                p.slotModel[1] = ModelId::M670; p.scHpfHz = 90.0f; run (60);
                p.scHpfHz = 0.0f;
                p.slotModel[0] = ModelId::N33609; run (60);
                for (auto& sp : p.slotParams[0][(int) ModelId::N33609].ch) { sp[n33609::LimIn] = 1.0f - sp[n33609::LimIn]; sp[n33609::CompRecovery] = 7.0f - sp[n33609::CompRecovery]; sp[n33609::CompGain] = 10.0f; }
                run (60);
                p.slotModel[1] = ModelId::N33609; p.scHpfHz = 90.0f; run (60);
                p.scHpfHz = 0.0f;
                p.slotModel[0] = ModelId::Clean; run (60);
                for (auto& sp : p.slotParams[0][(int) ModelId::Clean].ch)
                {
                    sp[clean::Detector] = 1.0f - sp[clean::Detector]; sp[clean::Lookahead] = 0.8f - sp[clean::Lookahead];
                    sp[clean::Attack] = sp[clean::Attack] < 1.0f ? 30.0f : 0.1f; sp[clean::Release] = sp[clean::Release] < 100.0f ? 1500.0f : 20.0f;
                    sp[clean::Ratio] = sp[clean::Ratio] < 50.0f ? clean::kRatioInf : 2.0f; sp[clean::Threshold] = -40.0f;
                }
                run (60);
                p.slotModel[1] = ModelId::Clean; p.scHpfHz = 90.0f; run (60);
                p.scHpfHz = 0.0f;
                p.slotModel[0] = ModelId::LA2A; p.slotModel[1] = ModelId::Off; run (60);
                p.stereo = StereoMode::MidSide; run (60);
                p.stereo = StereoMode::Dual; run (60);
                p.stereo = StereoMode::Link; p.calibrationDbfs = -14.0f; run (60);
                p.calibrationDbfs = -18.0f; p.nonRealtime = true; run (60);
                p.nonRealtime = false; p.scHpfHz = 150.0f; run (60);
                p.scHpfHz = 0.0f; run (60);
            }
        std::printf ("allocations inside process() while switching everything: %ld\n", gAllocs.load() - before);
        return gAllocs.load() - before == 0 ? 0 : 1;
    }
    if (argc >= 2 && std::string (argv[1]) == "--cpu")
    {
        const auto kv = parseArgs (2, argc, argv);
        const double fs = num (kv, "rate", 48000.0);
        const int block = (int) num (kv, "block", 256), seconds = (int) num (kv, "seconds", 20);
        Engine e;
        auto p = paramsFrom (kv);
        e.setParams (p);
        e.prepare (fs, block, 2);
        e.setParams (p);
        std::mt19937 rng (1);
        std::normal_distribution<float> nd (0.0f, 0.25f);
        std::vector<float> l ((size_t) block), r ((size_t) block);
        const int blocks = (int) (fs * seconds / block);
        // warm up
        for (int b = 0; b < 50; ++b)
        {
            for (int i = 0; i < block; ++i) { l[(size_t) i] = nd (rng); r[(size_t) i] = nd (rng); }
            float* io[2] = { l.data(), r.data() };
            e.process (io, 2, block);
        }
        double total = 0.0;
        for (int b = 0; b < blocks; ++b)
        {
            for (int i = 0; i < block; ++i) { l[(size_t) i] = nd (rng); r[(size_t) i] = nd (rng); }
            float* io[2] = { l.data(), r.data() };
            const auto t0 = std::chrono::high_resolution_clock::now();
            e.process (io, 2, block);
            total += std::chrono::duration<double> (std::chrono::high_resolution_clock::now() - t0).count();
        }
        std::printf ("cpu %.3f %% of one core (%.1f s of stereo at %.0f Hz, block %d, factor %dx)\n",
                     100.0 * total / seconds, (double) seconds, fs, block, e.activeFactor (0));
        return 0;
    }
    if (argc < 3)
    {
        std::cerr << "usage: cc_render in.wav out.wav [key=value ...] | --cpu [key=value ...]\n";
        return 1;
    }
    wav::Audio in;
    if (! wav::read (argv[1], in)) { std::cerr << "can't read " << argv[1] << "\n"; return 1; }
    const auto kv = parseArgs (3, argc, argv);
    const int block = (int) num (kv, "block", 512);
    const int nCh = std::min (2, (int) in.ch.size());
    Engine e;
    auto p = paramsFrom (kv);
    e.setParams (p);
    e.prepare (in.rate, block, nCh);
    if (kv.count ("aghold")) e.restoreAutoGain ((float) num (kv, "aghold", 0.0), true);
    e.setParams (p);

    // optional change of one setting partway through: sched=<seconds>:<key>=<value>
    double schedAt = -1.0;
    std::map<std::string, std::string> sched;
    if (kv.count ("sched"))
    {
        const auto s = kv.at ("sched");
        const auto colon = s.find (':');
        schedAt = std::atof (s.substr (0, colon).c_str());
        const auto rest = s.substr (colon + 1);
        const auto eq = rest.find ('=');
        sched = kv;
        sched[rest.substr (0, eq)] = rest.substr (eq + 1);
    }

    const size_t n = in.frames(), lat = (size_t) Engine::latencySamples();
    const bool keepLatency = num (kv, "keeplatency", 0.0) > 0.5;
    wav::Audio out;
    out.rate = in.rate;
    out.ch.assign ((size_t) nCh, std::vector<float> (n + lat, 0.0f));
    for (int c = 0; c < nCh; ++c) std::copy (in.ch[(size_t) c].begin(), in.ch[(size_t) c].end(), out.ch[(size_t) c].begin());
    std::vector<float> grTrace;
    for (size_t off = 0; off < n + lat; off += (size_t) block)
    {
        const int len = (int) std::min ((size_t) block, n + lat - off);
        if (schedAt >= 0.0 && (double) off / in.rate >= schedAt) { e.setParams (paramsFrom (sched)); schedAt = -1.0; }
        float* io[2] = { out.ch[0].data() + off, out.ch[(size_t) (nCh - 1)].data() + off };
        e.process (io, nCh, len);
        grTrace.push_back (e.gainReductionDb (0));
    }
    if (! keepLatency)
        for (auto& c : out.ch) c.erase (c.begin(), c.begin() + (long) lat);
    else
        for (auto& c : out.ch) c.resize (n);
    wav::write (argv[2], out);
    std::printf ("latency %zu  ag_residual %.3f  ag_locked %d  factor %dx  gr_last %.2f\n", lat, e.autoGainResidual(),
                 (int) e.autoGainLocked(), e.activeFactor (0), e.gainReductionDb (0));
    if (kv.count ("grout"))
    {
        FILE* f = std::fopen (kv.at ("grout").c_str(), "wb");
        if (f != nullptr) { std::fwrite (grTrace.data(), 4, grTrace.size(), f); std::fclose (f); }
    }
    return 0;
}
