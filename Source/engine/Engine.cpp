// Complete Compressor engine
#include "Engine.h"
#include "../models/La2a.h"

namespace cc
{
Engine::Engine()
{
    for (int s = 0; s < 2; ++s)
    {
        for (int m = 0; m < kNumModels; ++m) params.slotParams[s][m] = {};
        params.slotParams[s][(int) ModelId::LA2A] = StereoParams::both (la2a::defaults());
    }
}

void Engine::prepare (double sampleRate, int maxBlk, int numChannels)
{
    rate = sampleRate;
    maxBlock = std::max (16, maxBlk);
    channels = std::clamp (numChannels, 1, 2);
    for (int s = 0; s < 2; ++s)
    {
        slots[s].request (params.slotModel[s], params.nonRealtime ? params.renderQuality : params.quality);
        slots[s].prepare (rate, maxBlock);
    }
    ag.prepare (rate);
    for (int c = 0; c < 2; ++c)
    {
        dryDelay[c].setLength (latencySamples());
        dry[c].assign ((size_t) maxBlock, 0.0f);
        wet[c].assign ((size_t) maxBlock, 0.0f);
        keyBuf[c].assign ((size_t) maxBlock, 0.0f);
        agBuf[c].assign ((size_t) maxBlock, 0.0f);
    }
    for (auto& g : staticGain) g.assign ((size_t) maxBlock, 1.0f);
    for (auto* r : { &mixRamp, &outRamp, &deltaRamp, &bypassRamp, &staticRamp[0], &staticRamp[1] }) r->prepare (rate, 0.02);
    meterK = 1.0 - std::exp (-1.0 / (rate * 0.3));
    reset();
}

void Engine::reset()
{
    for (auto& s : slots) s.reset();
    for (auto& d : dryDelay) d.reset();
    ag.reset();
    mixRamp.setImmediate (params.mixPct * 0.01f);
    outRamp.setImmediate (dbToGain (params.outputDb));
    deltaRamp.setImmediate (params.delta ? 1.0f : 0.0f);
    bypassRamp.setImmediate (params.bypass ? 1.0f : 0.0f);
    for (int c = 0; c < 2; ++c)
    {
        float st = 0.0f;
        for (auto& s : slots) st += s.staticGainDb (c);
        staticRamp[c].setImmediate (-st);
        lastStaticDb[c] = 1.0e9f;
        msInCh[c] = msOutCh[c] = 0.0;
    }
    lastOutDb = 1.0e9f;
    msIn = msOut = 0.0;
}

uint64_t Engine::dynamicsKey (const EngineParams& p) const noexcept
{
    // everything that changes how much gain reduction there is (not the makeup controls, OUTPUT or MIX)
    uint64_t h = 1469598103934665603ull;
    auto mix = [&h] (double v)
    {
        const auto q = (int64_t) std::llround (v * 100.0);
        h ^= (uint64_t) q;
        h *= 1099511628211ull;
    };
    for (int s = 0; s < 2; ++s)
    {
        const auto m = p.slotModel[s];
        mix ((double) (int) m);
        if (m == ModelId::LA2A)
        {
            for (const auto& v : p.slotParams[s][(int) m].ch)
            {
                mix (v[la2a::PeakReduction]); mix (v[la2a::Mode]); mix (v[la2a::Voice]); mix (v[la2a::HfEmphasis]);
                if (s == 0 && p.slotModel[1] != ModelId::Off) mix (v[la2a::Gain]);   // feeds slot B's detector
            }
        }
    }
    mix (p.scHpfHz); mix (p.extKey ? 1.0 : 0.0); mix ((double) (int) p.stereo); mix (p.calibrationDbfs);
    return h;
}

void Engine::setParams (const EngineParams& p) noexcept
{
    params = p;
    const int q = p.nonRealtime ? p.renderQuality : p.quality;
    SharedParams sh;
    sh.scHpfHz = p.scHpfHz >= 20.0f ? p.scHpfHz : 0.0f;
    sh.extKey = p.extKey;
    sh.linked = p.stereo == StereoMode::Link;
    for (int s = 0; s < 2; ++s)
    {
        slots[s].request (p.slotModel[s], q);
        slots[s].setParams (p.slotParams[s], sh);
    }
    mixRamp.setTarget (std::clamp (p.mixPct, 0.0f, 100.0f) * 0.01f);
    outRamp.setTarget (dbToGain (std::clamp (p.outputDb, -24.0f, 24.0f)));
    deltaRamp.setTarget (p.delta ? 1.0f : 0.0f);
    bypassRamp.setTarget (p.bypass ? 1.0f : 0.0f);

    if (restoreRequest.exchange (false))
    {
        ag.setHeld (restoreResidual.load(), restoreLocked.load());
        agResidual.store (restoreResidual.load());
        agLocked.store (restoreLocked.load());
        keyPrimed = false;
        keyGrace = (int) (rate * 0.25);
    }
    const auto k = dynamicsKey (p);
    if (! keyPrimed || keyGrace > 0) { lastKey = k; keyPrimed = true; }
    else if (k != lastKey) { lastKey = k; ag.relearn(); }
}

void Engine::restoreAutoGain (float residualDb, bool locked) noexcept
{
    restoreResidual.store (std::isfinite (residualDb) ? std::clamp (residualDb, -24.0f, 24.0f) : 0.0f);
    restoreLocked.store (locked);
    agResidual.store (restoreResidual.load());
    agLocked.store (locked);
    restoreRequest.store (true);
}

void Engine::process (float* const* io, int numCh, int n, const float* const* key, int keyCh) noexcept
{
    numCh = std::clamp (numCh, 1, 2);
    if (relearnRequest.exchange (false)) ag.relearn();
    keyGrace = std::max (0, keyGrace - n);
    for (int off = 0; off < n; off += maxBlock)
    {
        const int len = std::min (maxBlock, n - off);
        float* ptr[2] = { io[0] + off, io[numCh > 1 ? 1 : 0] + off };
        const float* kp[2] = { nullptr, nullptr };
        if (key != nullptr && keyCh > 0)
        {
            kp[0] = key[0] + off;
            kp[1] = key[keyCh > 1 ? 1 : 0] + off;
        }
        runChunk (ptr, numCh, len, key != nullptr && keyCh > 0 ? kp : nullptr, keyCh);
    }
    agResidual.store (ag.residualDb());
    agLocked.store (ag.isLocked());
}

void Engine::runChunk (float* const* io, int numCh, int n, const float* const* key, int) noexcept
{
    const float toVolts = kZeroVuVolts / dbToGain (params.calibrationDbfs), fromVolts = 1.0f / toVolts;
    if (fromVolts != lastFromVolts) { lastFromVolts = fromVolts; lastStaticDb[0] = lastStaticDb[1] = 1.0e9f; }
    const bool ms = params.stereo == StereoMode::MidSide && numCh == 2;

    double inAcc = 0.0, inCh[2] = {};
    for (int c = 0; c < numCh; ++c)
        for (int i = 0; i < n; ++i)
        {
            const float x = io[c][i];
            inAcc += (double) x * x;
            dry[c][(size_t) i] = dryDelay[c].process (x);
            wet[c][(size_t) i] = x * toVolts;
        }
    if (ms)
        for (int i = 0; i < n; ++i)
        {
            const double m = 0.5 * ((double) io[0][i] + io[1][i]), sd = 0.5 * ((double) io[0][i] - io[1][i]);
            inCh[0] += m * m;
            inCh[1] += sd * sd;
        }
    else
        for (int c = 0; c < numCh; ++c)
            for (int i = 0; i < n; ++i) inCh[c] += (double) io[c][i] * io[c][i];

    float* w[2] = { wet[0].data(), wet[numCh > 1 ? 1 : 0].data() };
    const float* k[2] = { nullptr, nullptr };
    if (key != nullptr && params.extKey)
    {
        for (int c = 0; c < numCh; ++c)
            for (int i = 0; i < n; ++i) keyBuf[c][(size_t) i] = key[c][i] * toVolts;
        k[0] = keyBuf[0].data();
        k[1] = keyBuf[numCh > 1 ? 1 : 0].data();
    }
    if (ms)
    {
        for (int i = 0; i < n; ++i)
        {
            const float l = w[0][i], r = w[1][i];
            w[0][i] = 0.5f * (l + r);
            w[1][i] = 0.5f * (l - r);
            if (k[0] != nullptr)
            {
                const float kl = keyBuf[0][(size_t) i], kr = keyBuf[1][(size_t) i];
                keyBuf[0][(size_t) i] = 0.5f * (kl + kr);
                keyBuf[1][(size_t) i] = 0.5f * (kl - kr);
            }
        }
    }
    for (auto& s : slots) s.process (w, k[0] != nullptr ? k : nullptr, numCh, n);
    if (ms)
        for (int i = 0; i < n; ++i)
        {
            const float m = w[0][i], s = w[1][i];
            w[0][i] = m + s;
            w[1][i] = m - s;
        }

    // static compensation (the models' makeup and gain structure, per channel); auto gain learns the rest
    // from what is left, and keeps learning with AG off so it is ready when switched on
    float stDb[2] = { 0.0f, 0.0f };
    for (int c = 0; c < 2; ++c)
    {
        for (auto& s : slots) stDb[c] += s.staticGainDb (c);
        staticRamp[c].setTarget (-stDb[c]);
    }
    for (int c = 0; c < numCh; ++c)
        for (int i = 0; i < n; ++i)
        {
            const float db = staticRamp[c].next();
            if (db != lastStaticDb[c]) { lastStaticDb[c] = db; lastStaticGain[c] = dbToGain (db) * fromVolts; }
            staticGain[c][(size_t) i] = lastStaticGain[c];
            agBuf[c][(size_t) i] = w[c][i] * lastStaticGain[c];
        }
    if (numCh == 1) { staticRamp[1].setImmediate (staticRamp[0].current()); }
    const float* dp[2] = { dry[0].data(), dry[numCh > 1 ? 1 : 0].data() };
    const float* ap[2] = { agBuf[0].data(), agBuf[numCh > 1 ? 1 : 0].data() };
    ag.analyse (dp, ap, numCh, n);

    const bool agOn = params.autoGain;
    double outAcc = 0.0, outCh[2] = {};
    for (int i = 0; i < n; ++i)
    {
        const float res = ag.nextApplied();
        if (res != lastOutDb) { lastOutDb = res; lastOutGain = dbToGain (res); }
        const float outG = outRamp.next(), mix = mixRamp.next(), dl = deltaRamp.next(), byp = bypassRamp.next();
        for (int c = 0; c < numCh; ++c)
        {
            const float g = agOn ? staticGain[c][(size_t) i] * lastOutGain : fromVolts;
            const float d = dry[c][(size_t) i];
            const float processed = w[c][i] * g * outG;
            const float mixed = d + mix * (processed - d);
            const float out = mixed - dl * d;           // DELTA: only what the processing changed
            io[c][i] = d + (1.0f - byp) * (out - d);
            outAcc += (double) io[c][i] * io[c][i];
        }
        if (ms)
        {
            const double m = 0.5 * ((double) io[0][i] + io[1][i]), sd = 0.5 * ((double) io[0][i] - io[1][i]);
            outCh[0] += m * m;
            outCh[1] += sd * sd;
        }
        else
            for (int c = 0; c < numCh; ++c) outCh[c] += (double) io[c][i] * io[c][i];
    }

    const double kb = 1.0 - std::pow (1.0 - meterK, (double) n);
    msIn += (inAcc / (double) (n * numCh) - msIn) * kb;
    msOut += (outAcc / (double) (n * numCh) - msOut) * kb;
    meterIn.store ((float) msIn);
    meterOut.store ((float) msOut);
    for (int c = 0; c < 2; ++c)
    {
        const int src = c < numCh ? c : 0;
        msInCh[c] += (inCh[src] / (double) n - msInCh[c]) * kb;
        msOutCh[c] += (outCh[src] / (double) n - msOutCh[c]) * kb;
        meterInCh[c].store ((float) msInCh[c]);
        meterOutCh[c].store ((float) msOutCh[c]);
    }
    for (int c = 0; c < 2; ++c)
        meterGr[c].store (slots[0].gainReductionDb (c) + slots[1].gainReductionDb (c));
    meterAg.store (agOn ? (-0.5f * (stDb[0] + stDb[1]) + ag.residualDb()) : 0.0f);
}

} // namespace cc
