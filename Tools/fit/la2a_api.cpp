// Complete Compressor — the LA2A model as a C function, for fitting it to recordings from Python (ctypes).
// Mono. Runs exactly as the plug-in does (oversampled, the same model), and returns the output lined up
// with the input (the oversampler's latency removed).
#include "../../Source/engine/Oversampler.h"
#include "../../Source/models/La2a.h"

using namespace cc;

extern "C"
{
int la2a_tuning_count() { return La2aTuning::kCount; }

/** Writes the built-in constants for a voice (0 vintage, 1 reissue) into `out` (la2a_tuning_count doubles). */
void la2a_default_tuning (int voice, double* out)
{
    const auto t = La2a::tuningFor (voice);
    std::copy (t.data(), t.data() + La2aTuning::kCount, out);
}

/** in: n samples (any units); inGain scales them to volts (0 VU = 1.228 V RMS). out: volts, lined up with in.
    gr: gain reduction in dB per sample (may be null). tuning: la2a_tuning_count doubles, or null for the
    voice's own. Returns 0 on success. */
int la2a_process (const float* in, float* out, float* gr, int n, double fs, int factorIndex, const double* tuning,
                  double pr, double gain, int mode, int voice, double hf, double inGain)
{
    if (n <= 0) return 1;
    La2a model;
    const int block = 256, ri = std::clamp (factorIndex, 0, 4);
    ModelParams p = la2a::defaults();
    p[la2a::PeakReduction] = (float) pr;
    p[la2a::Gain] = (float) gain;
    p[la2a::Mode] = (float) mode;
    p[la2a::Voice] = (float) voice;
    p[la2a::HfEmphasis] = (float) hf;
    SharedParams sh;
    sh.linked = false;
    model.prepare (fs * (1 << ri), 1 << ri, 1, block << ri);
    if (tuning != nullptr)
    {
        La2aTuning t;
        std::copy (tuning, tuning + La2aTuning::kCount, t.data());
        model.setTuning (t);
    }
    model.setParams (StereoParams::both (p), sh);
    model.reset();
    Oversampler os;
    os.prepare (ri, block);
    const int lat = Oversampler::kLatency + modelDelayFor (fs);
    std::vector<float> buf ((size_t) block), osb ((size_t) block << ri), res ((size_t) n + (size_t) lat + (size_t) block);
    size_t w = 0;
    for (int off = 0; off < n + lat; off += block)
    {
        const int len = std::min (block, n + lat - off);
        for (int i = 0; i < len; ++i)
            buf[(size_t) i] = off + i < n ? (float) (in[off + i] * inGain) : 0.0f;
        os.upsample (buf.data(), len, osb.data());
        float* ptr[1] = { osb.data() };
        model.setParams (StereoParams::both (p), sh);
        model.process (ptr, nullptr, 1, len << ri);
        os.downsample (osb.data(), len, buf.data());
        const float g = model.gainReductionDb (0);
        for (int i = 0; i < len; ++i, ++w)
        {
            res[w] = buf[(size_t) i];
            const long t = (long) w - lat;
            if (gr != nullptr && t >= 0 && t < n) gr[t] = g;
        }
    }
    for (int i = 0; i < n; ++i) out[i] = res[(size_t) i + (size_t) lat];
    return 0;
}
}
