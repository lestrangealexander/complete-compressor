// Complete Compressor engine — linear-phase oversampling with a constant latency
//
// One channel. Factors 1, 2, 4, 8 and 16 (index 0..4). Every factor, 1x included, delays the signal by
// exactly osf::kLatency base-rate samples, so changing the factor never changes the plug-in's latency.
#pragma once

#include "Dsp.h"
#include "OsFilters.h"

namespace cc
{
class Oversampler
{
public:
    static constexpr int kLatency = osf::kLatency;

    /** Allocates for blocks of up to maxBlock base-rate samples. */
    void prepare (int factorIndex, int maxBlock)
    {
        ri = std::clamp (factorIndex, 0, 4);
        // the taps are the same at every factor and the buffers are sized for the largest, so a quality
        // change on the audio thread allocates nothing once the first prepare has run
        if (! tapsBuilt || maxBlock > cap)
        {
            cap = std::max (1, maxBlock);
            const double* taps[4] = { osf::kStageA, osf::kHalfBand0, osf::kHalfBand1, osf::kHalfBand2 };
            const int lens[4] = { osf::kStageATaps, osf::kHalfBandTaps[0], osf::kHalfBandTaps[1], osf::kHalfBandTaps[2] };
            for (int s = 0; s < 4; ++s)
            {
                up[s].setTaps (taps[s], lens[s]);
                down[s].setTaps (taps[s], lens[s]);
            }
            for (auto& b : tmp) b.assign ((size_t) cap << 4, 0.0f);
            pad.setLength (osf::kPadAtRate[4] + 16);
            tail.setLength (kLatency);
            tapsBuilt = true;
        }
        pad.setLength (ri > 0 ? osf::kPadAtRate[ri] : 0);
        tail.setLength (ri > 0 ? kLatency - osf::kChainDelay[ri] : kLatency);
        reset();
    }

    void reset()
    {
        for (auto& s : up) s.reset();
        for (auto& s : down) s.reset();
        pad.reset();
        tail.reset();
    }

    int factorIndex() const noexcept { return ri; }
    int factor() const noexcept { return 1 << ri; }

    /** n base samples in, n << factorIndex samples out (into `os`, which must hold that many). */
    void upsample (const float* in, int n, float* os) noexcept
    {
        if (ri == 0)
        {
            std::copy (in, in + n, os);
            return;
        }
        const float* src = in;
        int len = n;
        for (int s = 0; s < ri; ++s)
        {
            float* dst = (s == ri - 1) ? os : tmp[s & 1].data();
            for (int i = 0; i < len; ++i)
                up[s].process (src[i], dst + 2 * i);
            src = dst;
            len *= 2;
        }
    }

    /** n << factorIndex samples in (`os`, used as scratch), n base samples out. */
    void downsample (float* os, int n, float* out) noexcept
    {
        if (ri == 0)
        {
            for (int i = 0; i < n; ++i) out[i] = tail.process (os[i]);
            return;
        }
        int len = n << ri;
        for (int i = 0; i < len; ++i) os[i] = pad.process (os[i]);
        const float* src = os;
        for (int s = ri - 1; s >= 0; --s)
        {
            len /= 2;
            float* dst = (s == 0) ? out : tmp[s & 1].data();
            for (int i = 0; i < len; ++i)
                dst[i] = down[s].process (src[2 * i], src[2 * i + 1]);
            src = dst;
        }
        for (int i = 0; i < n; ++i) out[i] = tail.process (out[i]);
    }

private:
    int ri = 0, cap = 1;
    bool tapsBuilt = false;
    UpStage up[4];
    DownStage down[4];
    Delay pad, tail;
    std::vector<float> tmp[2];
};

} // namespace cc
