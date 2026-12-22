// Complete Compressor engine
#include "Engine.h"
#include "../models/La2a.h"
#include "../models/M1176.h"

namespace cc
{
Engine::Engine()
{
    for (int s = 0; s < 2; ++s)
    {
        for (int m = 0; m < kNumModels; ++m) params.slotParams[s][m] = {};
        params.slotParams[s][(int) ModelId::LA2A] = StereoParams::both (la2a::defaults());
        params.slotParams[s][(int) ModelId::M1176] = StereoParams::both (m1176::defaults());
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
    for (auto& h : handBuf) h.assign ((size_t) maxBlock, 0.0f);
    for (int c = 0; c < 2; ++c) { handDelay[0][c].setLength (Slot::kLatency); handDelay[1][c].setLength (0); }
    for (auto* r : { &mixRamp, &outRamp, &deltaRamp, &bypassRamp, &agRamp, &staticRamp[0][0], &staticRamp[0][1], &staticRamp[1][0],
                     &staticRamp[1][1] })
        r->prepare (rate, 0.02);
    gateRamp.prepare (rate, 0.015);
    for (int c = 0; c < 2; ++c)
    {
        // a slot's model sees its input after the upsampling filters (84.5 samples at 2x, a few more at
        // higher factors), so its control changes reach the output that much sooner than its latency.
        // Fixed, so the line never has to be resized while a change is passing through it.
        staticDelay[0][c].setLength (2 * Slot::kLatency - Slot::kControlLead);
        staticDelay[1][c].setLength (Slot::kLatency - Slot::kControlLead);
    }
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
    agRamp.setImmediate (params.autoGain ? 1.0f : 0.0f);
    for (int c = 0; c < 2; ++c)
    {
        for (int s = 0; s < 2; ++s)
        {
            const float st = -slots[s].staticGainDb (c);
            staticRamp[s][c].setImmediate (st);
            staticDelay[s][c].fill (st);
        }
        lastStaticDb[c] = 1.0e9f;
        msInCh[c] = msOutCh[c] = 0.0;
        for (int s = 0; s < 2; ++s) { handDelay[s][c].reset(); handHold[s][c] = 0.0f; }
    }
    foldPending[0] = foldPending[1] = false;
    gate = Gate::Open;
    gateRamp.setImmediate (1.0f);
    msActive = params.stereo == StereoMode::MidSide;
    calActive = params.calibrationDbfs;
    lastOutDb = 1.0e9f;
    msIn = msOut = 0.0;
}

uint64_t Engine::dynamicsKey (const EngineParams& p) const noexcept
{
    // everything that changes the loudness beyond what the static compensation covers (not OUTPUT or MIX)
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
                // GAIN too: it drives the amplifier, which compresses and clips when pushed
                mix (v[la2a::PeakReduction]); mix (v[la2a::Mode]); mix (v[la2a::Voice]); mix (v[la2a::HfEmphasis]); mix (v[la2a::Gain]);
            }
        }
        if (m == ModelId::M1176)
            for (const auto& v : p.slotParams[s][(int) m].ch)   // every control shapes its compression or colour
                for (int k = 0; k < m1176::NumParams; ++k) mix (v[(size_t) k]);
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
    agRamp.setTarget (p.autoGain ? 1.0f : 0.0f);
    // a new stereo domain or calibration: fade out, switch, refill, fade in
    if (gate == Gate::Open && ((p.stereo == StereoMode::MidSide) != msActive || p.calibrationDbfs != calActive))
    {
        gate = Gate::Closing;
        gateRamp.setTarget (0.0f);
    }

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
    // the gate: closing, then (once shut) switch the stereo domain and calibration, empty the slots, open
    if (gate == Gate::Closing && ! gateRamp.isRamping() && gateRamp.current() <= 0.0f)
    {
        msActive = params.stereo == StereoMode::MidSide;
        calActive = params.calibrationDbfs;
        for (auto& s : slots) s.reset();
        gate = Gate::Settling;
        settleLeft = 2 * Slot::kLatency + 1;
    }
    else if (gate == Gate::Settling)
    {
        settleLeft -= n;
        if (settleLeft <= 0) { gate = Gate::Opening; gateRamp.setTarget (1.0f); }
    }
    else if (gate == Gate::Opening && ! gateRamp.isRamping())
        gate = Gate::Open;

    const float toVolts = kZeroVuVolts / dbToGain (calActive), fromVolts = 1.0f / toVolts;
    if (fromVolts != lastFromVolts) { lastFromVolts = fromVolts; lastStaticDb[0] = lastStaticDb[1] = 1.0e9f; }
    const bool ms = msActive && numCh == 2;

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
        for (int s = 0; s < 2; ++s)
        {
            if (! foldPending[s]) staticRamp[s][c].setTarget (-slots[s].staticGainDb (c));   // held until the fold
            stDb[c] += slots[s].staticGainDb (c);
        }
    // a slot handing over after a model change: its share of the compensation, per sample
    bool anyHand = false;
    for (int s = 0; s < 2; ++s)
    {
        float st[2], loss = 0.0f;
        if (slots[s].takeHandover (st, loss))
        {
            foldPending[s] = true;
            foldWait[s] = s == 0 ? Slot::kLatency + n : 0;   // the delayed share must have reached its held value
            foldLoss[s] = loss;
            for (int c = 0; c < 2; ++c)
            {
                foldStatic[s][c] = st[c];
                const float* e = slots[s].handoverDb (c);
                handHold[s][c] = e != nullptr ? e[n - 1] : 0.0f;
            }
        }
        anyHand |= foldPending[s] || slots[s].handoverDb (0) != nullptr;
    }
    for (int c = 0; c < numCh; ++c)
    {
        auto* hb = handBuf[c].data();
        std::fill (hb, hb + n, 0.0f);
        if (! anyHand) continue;
        for (int s = 0; s < 2; ++s)
        {
            const float* e = slots[s].handoverDb (c);
            for (int i = 0; i < n; ++i)
            {
                const float v = e != nullptr ? e[i] : (foldPending[s] ? handHold[s][c] : 0.0f);
                hb[i] += handDelay[s][c].process (v);
            }
        }
    }
    for (int c = 0; c < numCh; ++c)
        for (int i = 0; i < n; ++i)
        {
            const float db = staticDelay[0][c].process (staticRamp[0][c].next()) + staticDelay[1][c].process (staticRamp[1][c].next())
                             + handBuf[c][(size_t) i];
            if (db != lastStaticDb[c]) { lastStaticDb[c] = db; lastStaticGain[c] = dbToGain (db) * fromVolts; }
            staticGain[c][(size_t) i] = lastStaticGain[c];
            agBuf[c][(size_t) i] = w[c][i] * lastStaticGain[c];
        }
    if (numCh == 1)
        for (int s = 0; s < 2; ++s)
            for (int i = 0; i < n; ++i) { staticRamp[s][1].next(); staticDelay[s][1].process (staticRamp[s][1].current()); }
    const float* dp[2] = { dry[0].data(), dry[numCh > 1 ? 1 : 0].data() };
    const float* ap[2] = { agBuf[0].data(), agBuf[numCh > 1 ? 1 : 0].data() };
    ag.analyse (dp, ap, numCh, n);

    const bool agOn = params.autoGain;
    double outAcc = 0.0, outCh[2] = {};
    for (int i = 0; i < n; ++i)
    {
        const float res = ag.nextApplied();
        if (res != lastOutDb) { lastOutDb = res; lastOutGain = dbToGain (res); }
        const float a = agRamp.next(), gt = gateRamp.next();
        const float outG = outRamp.next(), mix = mixRamp.next() * gt, dl = deltaRamp.next(), byp = bypassRamp.next();
        for (int c = 0; c < numCh; ++c)
        {
            const float g = fromVolts + a * (staticGain[c][(size_t) i] * lastOutGain - fromVolts);   // AG fades in and out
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
    // a finished hand-over, once it has reached the output: into the static compensation and the residual
    for (int s = 0; s < 2; ++s)
    {
        if (! foldPending[s]) continue;
        if (foldWait[s] > 0) { foldWait[s] -= n; continue; }
        for (int c = 0; c < 2; ++c)
        {
            staticRamp[s][c].setImmediate (-foldStatic[s][c]);
            staticDelay[s][c].fill (-foldStatic[s][c]);
            handDelay[s][c].fill (0.0f);
            handHold[s][c] = 0.0f;
            lastStaticDb[c] = 1.0e9f;
        }
        ag.shift (foldLoss[s]);
        foldPending[s] = false;
    }
    for (int c = 0; c < 2; ++c)
        meterGr[c].store (slots[0].gainReductionDb (c) + slots[1].gainReductionDb (c));
    meterAg.store (agOn ? (-0.5f * (stDb[0] + stDb[1]) + ag.residualDb()) : 0.0f);
}

} // namespace cc
