// Complete Compressor engine — one slot of the chain
#include "Slot.h"
#include "../models/La2a.h"
#include "../models/La3a.h"
#include "../models/M1176.h"
#include "../models/Tg.h"
#include "../models/M670.h"
#include "../models/N33609.h"
#include "../models/Clean.h"
#include "OsFilters.h"

namespace cc
{
Slot::Slot()
{
    models[(int) ModelId::LA2A] = std::make_unique<La2a>();
    models[(int) ModelId::M1176] = std::make_unique<M1176>();
    models[(int) ModelId::LA3A] = std::make_unique<La3a>();
    models[(int) ModelId::TG] = std::make_unique<Tg>();
    models[(int) ModelId::M670] = std::make_unique<M670>();
    models[(int) ModelId::N33609] = std::make_unique<N33609>();
    models[(int) ModelId::Clean] = std::make_unique<Clean>();
    for (int m = 0; m < kNumModels; ++m) params[m] = {};
    params[(int) ModelId::LA2A] = StereoParams::both (la2a::defaults());
    params[(int) ModelId::M1176] = StereoParams::both (m1176::defaults());
    params[(int) ModelId::LA3A] = StereoParams::both (la3a::defaults());
    params[(int) ModelId::TG] = StereoParams::both (tg::defaults());
    params[(int) ModelId::M670] = StereoParams::both (m670::defaults());
    params[(int) ModelId::N33609] = StereoParams::both (n33609::defaults());
    params[(int) ModelId::Clean] = StereoParams::both (clean::defaults());
}

Slot::~Slot() = default;

Model* Slot::modelFor (ModelId m) const noexcept
{
    const int i = (int) m;
    return (i >= 0 && i < kNumModels) ? models[i].get() : nullptr;
}

float Slot::staticOf (ModelId m, int ch) const noexcept
{
    if (auto* mp = modelFor (m)) return mp->staticGainDb (ch);
    return 0.0f;
}

void Slot::prepare (double sessionRate, int maxBlk)
{
    rate = sessionRate;
    maxBlock = std::max (1, maxBlk);
    model = modelAvailable (wantModel) ? wantModel : ModelId::Off;
    quality = wantQuality;
    factorIndex = model == ModelId::Off ? 0 : factorIndexFor (model, quality, rate);
    cur = 0;
    for (int c = 0; c < 2; ++c)
    {
        for (int s = 0; s < 2; ++s)
        {
            os[s][c].prepare (factorIndex, maxBlock);
            osKey[s][c].prepare (factorIndex, maxBlock);
            osBuf[s][c].assign ((size_t) maxBlock << 4, 0.0f);
            keyBuf[s][c].assign ((size_t) maxBlock << 4, 0.0f);
        }
        dry[c].setLength (latency());
        dryBuf[c].assign ((size_t) maxBlock, 0.0f);
        outA[c].assign ((size_t) maxBlock, 0.0f);
        outB[c].assign ((size_t) maxBlock, 0.0f);
        comp[c].assign ((size_t) maxBlock, 0.0f);
        for (int s = 0; s < 2; ++s)
        {
            trajDelay[s][c].setLength (latency());   // the longest it will be
            trajBase[s][c].assign ((size_t) maxBlock, 0.0f);
        }
    }
    setFactor[0] = setFactor[1] = factorIndex;
    // every model is prepared up front for every quality, then at the rate it runs at now, so a later
    // change of model or quality allocates nothing
    for (int m = 0; m < kNumModels; ++m)
        if (auto* mp = models[m].get())
        {
            mp->prepareAll (rate, maxBlock);
            const int ri = factorIndexFor ((ModelId) m, quality, rate);
            mp->prepare (rate * (double) (1 << ri), 1 << ri, quality, maxBlock << ri);
            preparedFactor[m] = ri;
            preparedQuality[m] = quality;
        }
    // a change: the new model warms up for 0.4 s alongside (its level measured over the last 0.25 s), a
    // 30 ms crossfade, then 60 ms to hand the level match over
    warmLen = std::max (1, (int) std::lround (rate * 0.4));
    measureLen = std::max (1, (int) std::lround (rate * 0.25));
    fadeLen = std::max (1, (int) std::lround (rate * 0.015));
    crossLen = std::max (1, (int) std::lround (rate * 0.03));
    handLen = std::max (1, (int) std::lround (rate * 0.06));
    reset();
}

void Slot::reset()
{
    for (int c = 0; c < 2; ++c)
    {
        for (int s = 0; s < 2; ++s) { os[s][c].reset(); osKey[s][c].reset(); }
        dry[c].reset();
        inPow[c] = outPow[c] = 0.0;
        holdGain[c] = 1.0f;
    }
    if (auto* mp = modelFor (model))
    {
        mp->setParams (params[(int) model], shared);
        mp->reset();
    }
    for (int c = 0; c < 2; ++c)
    {
        trajDelay[cur][c].setLength (trajectoryDelay (factorIndex));
        trajDelay[cur][c].fill (staticOf (model, c));
    }
    phase = Phase::Run;
    aRunning = model != ModelId::Off;
    lossOffset = 0.0f;
}

int Slot::trajectoryDelay (int ri) noexcept
{
    // a model's output reaches the slot's output after the down-sampling half of the oversampler: the
    // whole latency less the up-sampling half (the two halves are the same filters)
    const double up = ri <= 0 ? 0.0 : 0.5 * (osf::kChainDelay[ri] - (double) osf::kPadAtRate[ri] / (double) (1 << ri));
    return (int) std::lround (Oversampler::kLatency - up);
}

void Slot::setParams (const StereoParams* perModel, const SharedParams& s) noexcept
{
    for (int m = 0; m < kNumModels; ++m) params[m] = perModel[m];
    shared = s;
}

float Slot::gainReductionDb (int ch) const noexcept
{
    // during a change: the outgoing unit's until the crossfade, then the incoming one's
    const bool incomingShown = phase == Phase::Handover || (phase == Phase::Cross && x >= 0.5f);
    if (auto* mp = modelFor (incomingShown ? incoming : model)) return mp->gainReductionDb (ch);
    return 0.0f;
}

float Slot::staticGainDb (int ch) const noexcept
{
    if (phase != Phase::Run) return stA[ch & 1];
    return staticOf (model, ch);
}

void Slot::runModel (ModelId m, int set, float* const* io, const float* const* key, int numCh, int n,
                     std::vector<float>* out) noexcept
{
    auto* mp = modelFor (m);
    if (mp == nullptr)
    {
        for (int c = 0; c < numCh; ++c)
        {
            std::copy (dryBuf[c].begin(), dryBuf[c].begin() + n, out[c].begin());
            std::fill (trajBase[set][c].begin(), trajBase[set][c].begin() + n, 0.0f);
        }
        return;
    }
    mp->setParams (params[(int) m], shared);
    const int ri = setFactor[set];
    float* ptr[2] = { osBuf[set][0].data(), osBuf[set][1].data() };
    const float* kptr[2] = { keyBuf[set][0].data(), keyBuf[set][1].data() };
    const bool useKey = shared.extKey && key != nullptr;
    for (int c = 0; c < numCh; ++c)
    {
        os[set][c].upsample (io[c], n, ptr[c]);
        if (useKey) osKey[set][c].upsample (key[c], n, keyBuf[set][c].data());
    }
    mp->process (ptr, useKey ? kptr : nullptr, numCh, n << ri);
    const int last = (1 << ri) - 1;
    for (int c = 0; c < numCh; ++c)
    {
        os[set][c].downsample (ptr[c], n, out[c].data());
        // the static gain each output sample had, decimated and delayed as the audio is
        const float* tr = mp->staticTrajectory (c);
        for (int i = 0; i < n; ++i) trajBase[set][c][(size_t) i] = trajDelay[set][c].process (tr[(i << ri) + last]);
    }
}

void Slot::beginChange (ModelId next, int nextFactor) noexcept
{
    for (int c = 0; c < 2; ++c) stA[c] = staticOf (model, c);
    incoming = next;
    inFactor = nextFactor;
    inQuality = wantQuality;
    x = 0.0f;
    count = 0;
    pA[0] = pA[1] = pB[0] = pB[1] = 0.0;
    if (next == model && next != ModelId::Off)
    {
        // the same unit at another quality: it can't run twice, so hold its level on the dry signal first
        for (int c = 0; c < 2; ++c)
            holdGain[c] = inPow[c] > 1.0e-10 ? (float) std::sqrt (outPow[c] / inPow[c]) : dbToGain (stA[c]);
        phase = Phase::FadeToHold;
        return;
    }
    holdGain[0] = holdGain[1] = 1.0f;
    aRunning = model != ModelId::Off;
    startIncoming();
    phase = Phase::Overlap;
}

void Slot::startIncoming() noexcept
{
    const int set = 1 - cur;
    if (auto* mp = modelFor (incoming))
    {
        const int i = (int) incoming;
        if (preparedFactor[i] != inFactor || preparedQuality[i] != inQuality)
        {
            mp->prepare (rate * (double) (1 << inFactor), 1 << inFactor, inQuality, maxBlock << inFactor);
            preparedFactor[i] = inFactor;
            preparedQuality[i] = inQuality;
        }
        mp->setParams (params[i], shared);
        mp->reset();
    }
    for (int c = 0; c < 2; ++c)
    {
        os[set][c].prepare (inFactor, maxBlock);   // no allocation: sized for the largest factor
        osKey[set][c].prepare (inFactor, maxBlock);
        trajDelay[set][c].setLength (trajectoryDelay (inFactor));
        trajDelay[set][c].fill (staticOf (incoming, c));
    }
    setFactor[set] = inFactor;
}

void Slot::process (float* const* io, const float* const* key, int numCh, int n) noexcept
{
    numCh = std::clamp (numCh, 1, 2);
    const ModelId want = modelAvailable (wantModel) ? wantModel : ModelId::Off;
    const int wantF = want == ModelId::Off ? 0 : factorIndexFor (want, wantQuality, rate);
    if (phase == Phase::Run
        && (want != model || (model != ModelId::Off && (wantF != factorIndex || wantQuality != quality))))
        beginChange (want, wantF);

    for (int c = 0; c < numCh; ++c)
        for (int i = 0; i < n; ++i) dryBuf[c][(size_t) i] = dry[c].process (io[c][i]);

    // the outgoing (or only) model, or the dry signal held at its level
    if (aRunning) runModel (model, cur, io, key, numCh, n, outA);
    else
        for (int c = 0; c < numCh; ++c)
            for (int i = 0; i < n; ++i) outA[c][(size_t) i] = dryBuf[c][(size_t) i] * holdGain[c];
    const bool bRuns = phase == Phase::Overlap || phase == Phase::Cross || phase == Phase::Handover;
    if (bRuns) runModel (incoming, 1 - cur, io, key, numCh, n, outB);

    if (phase == Phase::Run)
    {
        for (int c = 0; c < numCh; ++c)
        {
            for (int i = 0; i < n; ++i) comp[c][(size_t) i] = lossOffset - (aRunning ? trajBase[cur][c][(size_t) i] : 0.0f);
            double pi = 0.0, po = 0.0;
            for (int i = 0; i < n; ++i)
            {
                const float d = dryBuf[c][(size_t) i], y = outA[c][(size_t) i];
                pi += (double) d * d;
                po += (double) y * y;
                io[c][i] = y;
            }
            const double a = 1.0 - std::exp (-(double) n / (0.3 * rate));   // the level over ~0.3 s
            inPow[c] += a * (pi / n - inPow[c]);
            outPow[c] += a * (po / n - outPow[c]);
        }
        return;
    }

    bool finished = false, toOverlap = false, crossDone = false;
    for (int i = 0; i < n; ++i)
    {
        switch (phase)
        {
            case Phase::FadeToHold:
                x = std::min (1.0f, x + 1.0f / (float) fadeLen);
                for (int c = 0; c < numCh; ++c)
                {
                    const float a = outA[c][(size_t) i], h = dryBuf[c][(size_t) i] * holdGain[c];
                    io[c][i] = a + x * (h - a);
                }
                for (int c = 0; c < numCh; ++c) comp[c][(size_t) i] = lossOffset - stA[c];
                if (x >= 1.0f) toOverlap = true;   // the rest of this block is the held dry signal
                break;

            case Phase::Overlap:
                for (int c = 0; c < numCh; ++c)
                {
                    const float a = outA[c][(size_t) i], b = outB[c][(size_t) i];
                    io[c][i] = a;
                    comp[c][(size_t) i] = lossOffset - stA[c];
                    if (count >= warmLen - measureLen) { pA[c] += (double) a * a; pB[c] += (double) b * b; }
                }
                if (++count >= warmLen)
                {
                    // the match: the incoming unit's level against the outgoing one's on the same signal
                    float sum = 0.0f;
                    for (int c = 0; c < 2; ++c)
                    {
                        stB[c] = staticOf (incoming, c);
                        const bool heard = c < numCh && pA[c] > 1.0e-9 * measureLen && pB[c] > 1.0e-9 * measureLen;
                        hDb[c] = heard ? (float) (10.0 * std::log10 (pA[c] / pB[c])) : stA[c] - stB[c];
                        hDb[c] = std::clamp (hDb[c], -40.0f, 40.0f);
                        if (c < numCh) sum += hDb[c] - (stA[c] - stB[c]);
                    }
                    lossShift = sum / (float) numCh;   // the loudness the new unit's compression takes, beyond the old
                    for (int c = 0; c < 2; ++c) eEnd[c] = stA[c] - stB[c] + lossShift;
                    phase = Phase::Cross;
                    x = 0.0f;
                }
                break;

            case Phase::Cross:
                x = std::min (1.0f, x + 1.0f / (float) crossLen);
                for (int c = 0; c < numCh; ++c)
                {
                    const float a = outA[c][(size_t) i], b = outB[c][(size_t) i] * dbToGain (hDb[c]);
                    io[c][i] = a + x * (b - a);
                    comp[c][(size_t) i] = lossOffset - stA[c];
                }
                if (x >= 1.0f) { phase = Phase::Handover; x = 0.0f; crossDone = true; }
                break;

            case Phase::Handover:
                x = std::min (1.0f, x + 1.0f / (float) handLen);
                for (int c = 0; c < numCh; ++c)
                {
                    io[c][i] = outB[c][(size_t) i] * dbToGain (hDb[c] * (1.0f - x));
                    comp[c][(size_t) i] = lossOffset - stA[c] + eEnd[c] * x;
                }
                if (x >= 1.0f)
                {
                    // from here the new unit's own static gain, and what was handed over kept as an offset
                    phase = Phase::Run;
                    finished = true;
                    lossOffset = std::clamp (lossOffset + lossShift, -24.0f, 24.0f);
                }
                break;

            case Phase::Run:
                // finished earlier in this block: the new unit as it is
                for (int c = 0; c < numCh; ++c)
                {
                    io[c][i] = outB[c][(size_t) i];
                    comp[c][(size_t) i] = lossOffset - (incoming != ModelId::Off ? trajBase[1 - cur][c][(size_t) i] : 0.0f);
                }
                break;
        }
    }

    if (toOverlap)
    {
        aRunning = false;      // the model stops; it is prepared again at its new quality as the incoming unit
        startIncoming();
        phase = Phase::Overlap;
    }
    if (crossDone) aRunning = false;
    if (finished)
    {
        model = incoming;
        quality = inQuality;
        factorIndex = inFactor;
        cur = 1 - cur;
        aRunning = model != ModelId::Off;
        holdGain[0] = holdGain[1] = 1.0f;
        for (int c = 0; c < 2; ++c) { inPow[c] = 0.0; outPow[c] = 0.0; }
    }
}

} // namespace cc
