// Complete Compressor engine — one slot of the chain
#include "Slot.h"
#include "../models/La2a.h"
#include "../models/M1176.h"

namespace cc
{
Slot::Slot()
{
    models[(int) ModelId::LA2A] = std::make_unique<La2a>();
    models[(int) ModelId::M1176] = std::make_unique<M1176>();
    for (int m = 0; m < kNumModels; ++m) params[m] = {};
    params[(int) ModelId::LA2A] = StereoParams::both (la2a::defaults());
    params[(int) ModelId::M1176] = StereoParams::both (m1176::defaults());
}

Slot::~Slot() = default;

Model* Slot::modelFor (ModelId m) const noexcept
{
    const int i = (int) m;
    return (i >= 0 && i < kNumModels) ? models[i].get() : nullptr;
}

void Slot::prepare (double sessionRate, int maxBlk)
{
    rate = sessionRate;
    maxBlock = std::max (1, maxBlk);
    model = modelAvailable (wantModel) ? wantModel : ModelId::Off;
    quality = wantQuality;
    factorIndex = model == ModelId::Off ? 0 : factorIndexFor (model, quality, rate);
    for (int c = 0; c < 2; ++c)
    {
        osAudio[c].prepare (factorIndex, maxBlock);
        osKey[c].prepare (factorIndex, maxBlock);
        dry[c].setLength (kLatency);
        osBuf[c].assign ((size_t) maxBlock << 4, 0.0f);
        keyBuf[c].assign ((size_t) maxBlock << 4, 0.0f);
        dryBuf[c].assign ((size_t) maxBlock, 0.0f);
    }
    // every model is prepared up front for every quality, then at the rate it runs at now, so a later
    // swap or quality change allocates nothing
    for (int m = 0; m < kNumModels; ++m)
        if (auto* mp = models[m].get())
        {
            mp->prepareAll (rate, maxBlock);
            const int ri = factorIndexFor ((ModelId) m, quality, rate);
            mp->prepare (rate * (double) (1 << ri), 1 << ri, quality, maxBlock << ri);
        }
    fadeLen = std::max (1, (int) std::lround (rate * 0.015));
    settleLen = std::max (kLatency + 1, (int) std::lround (rate * 0.02));
    reset();
}

void Slot::reset()
{
    for (int c = 0; c < 2; ++c) { osAudio[c].reset(); osKey[c].reset(); dry[c].reset(); }
    if (auto* mp = modelFor (model))
    {
        mp->setParams (params[(int) model], shared);
        mp->reset();
    }
    phase = Phase::Run;
    wet = 1.0f;
}

void Slot::setParams (const StereoParams* perModel, const SharedParams& s) noexcept
{
    for (int m = 0; m < kNumModels; ++m) params[m] = perModel[m];
    shared = s;
}

float Slot::gainReductionDb (int ch) const noexcept
{
    if (auto* mp = modelFor (model)) return mp->gainReductionDb (ch) * wet;
    return 0.0f;
}

float Slot::staticGainDb (int ch) const noexcept
{
    // while the slot fades between its model and its own dry signal, so does its gain
    if (auto* mp = modelFor (model))
    {
        const float g = dbToGain (mp->staticGainDb (ch));
        return gainToDb ((1.0f - wet) + wet * g);
    }
    return 0.0f;
}

void Slot::swapNow() noexcept
{
    const ModelId next = modelAvailable (wantModel) ? wantModel : ModelId::Off;
    const int nextFactor = next == ModelId::Off ? 0 : factorIndexFor (next, wantQuality, rate);
    if (auto* mp = modelFor (next))
    {
        // a quality change runs the model at another rate: prepare it again (no allocation beyond the first)
        if (nextFactor != factorIndex || wantQuality != quality)
            mp->prepare (rate * (double) (1 << nextFactor), 1 << nextFactor, wantQuality, maxBlock << nextFactor);
        mp->setParams (params[(int) next], shared);
        mp->reset();
    }
    if (nextFactor != factorIndex)
        for (int c = 0; c < 2; ++c)
        {
            osAudio[c].prepare (nextFactor, maxBlock);
            osKey[c].prepare (nextFactor, maxBlock);
        }
    else
        for (int c = 0; c < 2; ++c) { osAudio[c].reset(); osKey[c].reset(); }
    model = next;
    quality = wantQuality;
    factorIndex = nextFactor;
}

void Slot::process (float* const* io, const float* const* key, int numCh, int n) noexcept
{
    numCh = std::clamp (numCh, 1, 2);
    const ModelId want = modelAvailable (wantModel) ? wantModel : ModelId::Off;
    const bool change = want != model
                        || (model != ModelId::Off && (factorIndexFor (model, wantQuality, rate) != factorIndex || wantQuality != quality));
    if (phase == Phase::Run && change)
    {
        if (model == ModelId::Off) { phase = Phase::Settle; swapPending = true; }
        else phase = Phase::FadeOut;
    }
    if (swapPending)
    {
        swapNow();
        swapPending = false;
        settleLeft = settleLen;
        wet = 0.0f;
    }

    for (int c = 0; c < numCh; ++c)
        for (int i = 0; i < n; ++i) dryBuf[c][(size_t) i] = dry[c].process (io[c][i]);

    if (auto* mp = modelFor (model))
    {
        mp->setParams (params[(int) model], shared);
        const int m = n << factorIndex;
        float* ptr[2] = { osBuf[0].data(), osBuf[1].data() };
        const float* kptr[2] = { keyBuf[0].data(), keyBuf[1].data() };
        const bool useKey = shared.extKey && key != nullptr;
        for (int c = 0; c < numCh; ++c)
        {
            osAudio[c].upsample (io[c], n, ptr[c]);
            if (useKey) osKey[c].upsample (key[c], n, keyBuf[c].data());
        }
        mp->process (ptr, useKey ? kptr : nullptr, numCh, m);
        for (int c = 0; c < numCh; ++c)
            osAudio[c].downsample (ptr[c], n, io[c]);
    }
    else
    {
        for (int c = 0; c < numCh; ++c) std::copy (dryBuf[c].begin(), dryBuf[c].begin() + n, io[c]);
        if (phase == Phase::Run) return;
    }

    // fades between the model and the slot's own delayed input
    const float step = 1.0f / (float) fadeLen;
    const bool off = model == ModelId::Off;
    for (int i = 0; i < n; ++i)
    {
        switch (phase)
        {
            case Phase::Run: break;
            case Phase::FadeOut:
                wet -= step;
                if (wet <= 0.0f) { wet = 0.0f; phase = Phase::Settle; swapPending = true; settleLeft = 0; }
                break;
            case Phase::Settle:
                if (! swapPending && settleLeft > 0 && --settleLeft == 0)
                {
                    if (off) { phase = Phase::Run; wet = 1.0f; }
                    else phase = Phase::FadeIn;
                }
                break;
            case Phase::FadeIn:
                wet += step;
                if (wet >= 1.0f) { wet = 1.0f; phase = Phase::Run; }
                break;
        }
        if (! off && wet < 1.0f)
            for (int c = 0; c < numCh; ++c)
                io[c][i] = dryBuf[c][(size_t) i] + wet * (io[c][i] - dryBuf[c][(size_t) i]);
    }
}

} // namespace cc
