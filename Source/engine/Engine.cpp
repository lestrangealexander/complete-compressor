// Complete Compressor engine
#include "Engine.h"
#include "../models/La2a.h"
#include "../models/La3a.h"
#include "../models/M1176.h"
#include "../models/Tg.h"
#include "../models/M670.h"
#include "../models/N33609.h"

namespace cc
{
Engine::Engine()
{
    for (int s = 0; s < 2; ++s)
    {
        for (int m = 0; m < kNumModels; ++m) params.slotParams[s][m] = {};
        params.slotParams[s][(int) ModelId::LA2A] = StereoParams::both (la2a::defaults());
        params.slotParams[s][(int) ModelId::M1176] = StereoParams::both (m1176::defaults());
        params.slotParams[s][(int) ModelId::LA3A] = StereoParams::both (la3a::defaults());
        params.slotParams[s][(int) ModelId::TG] = StereoParams::both (tg::defaults());
        params.slotParams[s][(int) ModelId::M670] = StereoParams::both (m670::defaults());
        params.slotParams[s][(int) ModelId::N33609] = StereoParams::both (n33609::defaults());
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
    for (auto& g : staticDb) g.assign ((size_t) maxBlock, 0.0f);
    for (auto& d : compDelayA) d.setLength (Slot::latencyFor (rate));
    for (auto* r : { &mixRamp, &outRamp, &deltaRamp, &bypassRamp, &agRamp })
        r->prepare (rate, 0.02);
    gateRamp.prepare (rate, 0.015);
    meterK = 1.0 - std::exp (-1.0 / (rate * 0.3));
    guardRel = std::exp (-1.0 / (rate * 0.3));          // the guard's peak followers fall 8.7 dB in 0.3 s
    guardRec = 1.0 - std::exp (-1.0 / (rate * 0.1));    // and it lets go over 0.1 s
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
        compDelayA[c].fill (-slots[0].staticGainDb (c));
        lastStaticDb[c] = lastTotalDb[c] = 1.0e9f;
        chanPower[c] = 0.0;
        msInCh[c] = msOutCh[c] = 0.0;

    }
    gate = Gate::Open;
    gateRamp.setImmediate (1.0f);
    msActive = params.stereo == StereoMode::MidSide;
    calActive = params.calibrationDbfs;
    lastOutDb = 1.0e9f;
    msIn = msOut = 0.0;
    guardEnvDry = guardEnvOut = 0.0;
    guardGain = 1.0;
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
        if (m == ModelId::LA3A)
            for (const auto& v : p.slotParams[s][(int) m].ch)   // GAIN too: it drives the amplifier toward its rail
                for (int k = 0; k < la3a::NumParams; ++k) mix (v[(size_t) k]);
        if (m == ModelId::TG)
            for (const auto& v : p.slotParams[s][(int) m].ch)   // INPUT and OUTPUT too: INPUT drives the cell, OUTPUT the line amplifier
                for (int k = 0; k < tg::NumParams; ++k) mix (v[(size_t) k]);
        if (m == ModelId::M670)
            for (const auto& v : p.slotParams[s][(int) m].ch)   // INPUT GAIN too: it sets how hard the grids swing
                for (int k = 0; k < m670::NumParams; ++k) mix (v[(size_t) k]);
        if (m == ModelId::N33609)
            for (const auto& v : p.slotParams[s][(int) m].ch)   // GAIN MAKE-UP too: it drives the amplifier and the limiter
                for (int k = 0; k < n33609::NumParams; ++k) mix (v[(size_t) k]);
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
    sh.calDbfs = p.calibrationDbfs;
    sh.autoGain = p.autoGain;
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
        for (auto& sl : slots) sl.clearHandedOver();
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
    agResidual.store (ag.residualDb() + slots[0].handedOverDb() + slots[1].handedOverDb());   // what the session keeps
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
        settleLeft = latencySamples() + 1;
    }
    else if (gate == Gate::Settling)
    {
        settleLeft -= n;
        if (settleLeft <= 0) { gate = Gate::Opening; gateRamp.setTarget (1.0f); }
    }
    else if (gate == Gate::Opening && ! gateRamp.isRamping())
        gate = Gate::Open;

    const float toVolts = kZeroVuVolts / dbToGain (calActive), fromVolts = 1.0f / toVolts;
    if (fromVolts != lastFromVolts) { lastFromVolts = fromVolts; lastStaticDb[0] = lastStaticDb[1] = lastTotalDb[0] = lastTotalDb[1] = 1.0e9f; }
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
    // each channel's share of the level going in (mid and side in M/S), over about 3 s: DUAL and M/S weigh
    // the channels' static gains by it, so auto gain keeps the overall level and the balance stays as set
    if (numCh == 2)
    {
        const double k3 = 1.0 - std::exp (-(double) n / (3.0 * rate));
        for (int c = 0; c < 2; ++c)
        {
            double e = 0.0;
            for (int i = 0; i < n; ++i) e += (double) w[c][i] * w[c][i];
            chanPower[c] += k3 * (e / std::max (1, n) - chanPower[c]);
        }
    }
    for (auto& s : slots) s.process (w, k[0] != nullptr ? k : nullptr, numCh, n);
    // in M/S the slots' channels are mid and side, and so are their static gains: every per-channel gain below
    // is applied to mid and side, and only then is the signal turned back into left and right

    // static compensation (the models' makeup and gain structure, per channel); auto gain learns the rest
    // from what is left, and keeps learning with AG off so it is ready when switched on
    float stDb[2] = { 0.0f, 0.0f };
    for (int c = 0; c < 2; ++c)
        for (int s = 0; s < 2; ++s) stDb[c] += slots[s].staticGainDb (c);
    // auto gain's interim value is held while a slot hands over
    ag.setSlotChanging (slots[0].isSwitching() || slots[1].isSwitching());
    // the slots' compensation, per sample and exactly aligned with their audio (slot A's through slot B's
    // latency): their models' static gain as it applied to each sample, and any model change's hand-over.
    // Never more than +40 dB: a level control turned right down would otherwise bring the unit's residues
    // (and anything else) up by 100 dB and more. Near the ceiling auto gain learns nothing.
    bool capped = false;
    for (int c = 0; c < numCh; ++c)
    {
        const float* ca = slots[0].compensationDb (c);
        const float* cb = slots[1].compensationDb (c);
        for (int i = 0; i < n; ++i)
        {
            const float full = compDelayA[c].process (ca[i]) + cb[i];
            capped |= full > kMaxMakeupDb - 6.0f;
            staticDb[c][(size_t) i] = full;
        }
    }
    // DUAL and M/S: one correction for both channels, the one that keeps their summed power, each weighted by
    // its share of the level going in. Turning one channel's level up or down then moves the balance as asked
    // (a near-silent side hardly moves the correction at all) while the overall level stays put. LINK: the
    // channels' gains are the same anyway.
    if (numCh == 2 && params.stereo != StereoMode::Link)
    {
        const double tot = chanPower[0] + chanPower[1];
        const double w0 = tot > 1.0e-14 ? chanPower[0] / tot : 0.5, w1 = 1.0 - w0;
        float last0 = 1.0e9f, last1 = 1.0e9f, common = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            const float f0 = staticDb[0][(size_t) i], f1 = staticDb[1][(size_t) i];
            if (f0 != last0 || f1 != last1)
            {
                last0 = f0; last1 = f1;
                common = f0 == f1 ? f0 : (float) (-10.0 * std::log10 (w0 * std::pow (10.0, -0.1 * f0) + w1 * std::pow (10.0, -0.1 * f1)));
            }
            staticDb[0][(size_t) i] = staticDb[1][(size_t) i] = common;
        }
    }
    for (int c = 0; c < numCh; ++c)
        for (int i = 0; i < n; ++i)
        {
            const float full = staticDb[c][(size_t) i];
            if (full != lastStaticDb[c]) { lastStaticDb[c] = full; lastStaticGain[c] = dbToGain (softCeiling (full)) * fromVolts; }
            agBuf[c][(size_t) i] = w[c][i] * lastStaticGain[c];
        }
    if (ms)
        for (int i = 0; i < n; ++i)
        {
            const float m = agBuf[0][(size_t) i], sd = agBuf[1][(size_t) i];
            agBuf[0][(size_t) i] = m + sd;
            agBuf[1][(size_t) i] = m - sd;
        }
    if (numCh == 1)
        for (int i = 0; i < n; ++i) compDelayA[1].process (slots[0].compensationDb (1)[i]);
    const float* dp[2] = { dry[0].data(), dry[numCh > 1 ? 1 : 0].data() };
    const float* ap[2] = { agBuf[0].data(), agBuf[numCh > 1 ? 1 : 0].data() };
    ag.analyse (dp, ap, numCh, n, ! capped);

    const bool agOn = params.autoGain;
    const float handed = std::max (0.0f, slots[0].handedOverDb() + slots[1].handedOverDb());
    float processedBuf[2] = {};
    double outAcc = 0.0, outCh[2] = {};
    for (int i = 0; i < n; ++i)
    {
        const float res = ag.nextApplied();
        const float a = agRamp.next(), gt = gateRamp.next();
        const float outG = outRamp.next(), mix = mixRamp.next() * gt, dl = deltaRamp.next(), byp = bypassRamp.next();
        // the guard (see kGuardMarginDb): peak followers on the dry and the processed signal, both channels
        // together; it pulls the processed signal down at once when it goes too far, and lets go slowly
        double peakDry = 0.0, peakOut = 0.0;
        for (int c = 0; c < numCh; ++c)
        {
            // all of AG, static and residual: +40 dB at most, reached smoothly
            const float tdb = staticDb[c][(size_t) i] + res;
            if (tdb != lastTotalDb[c]) { lastTotalDb[c] = tdb; lastTotalGain[c] = dbToGain (softCeiling (tdb)) * fromVolts; }
            const float comp = lastTotalGain[c];
            const float g = fromVolts + a * (comp - fromVolts);   // AG fades in and out
            processedBuf[c] = w[c][i] * g * outG;
        }
        if (ms)
        {
            const float m = processedBuf[0], sd = processedBuf[1];
            processedBuf[0] = m + sd;
            processedBuf[1] = m - sd;
        }
        for (int c = 0; c < numCh; ++c)
        {
            peakDry = std::max (peakDry, (double) std::abs (dry[c][(size_t) i]));
            peakOut = std::max (peakOut, (double) std::abs (processedBuf[c]));
        }
        guardEnvDry = std::max (peakDry, guardEnvDry * guardRel);
        guardEnvOut = std::max (peakOut, guardEnvOut * guardRel);
        {
            const double limit = guardEnvDry * dbToGain (std::max (0.0f, res) + handed + kGuardMarginDb) * outG;
            const double target = guardEnvOut > limit ? limit / guardEnvOut : 1.0;
            guardGain = target < guardGain ? target : guardGain + guardRec * (target - guardGain);
        }
        const float guard = 1.0f + a * (float) (guardGain - 1.0);
        for (int c = 0; c < numCh; ++c)
        {
            const float d = dry[c][(size_t) i];
            const float processed = processedBuf[c] * guard;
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

    // last-resort protection: a block that has gone non-finite is replaced by silence and the units reset;
    // nothing ever leaves louder than +30 dBFS
    if (! std::isfinite (outAcc))
    {
        for (int c = 0; c < numCh; ++c) std::fill (io[c], io[c] + n, 0.0f);
        for (auto& s : slots) s.reset();
        outAcc = 0.0;
        std::fill (std::begin (outCh), std::end (outCh), 0.0);
    }
    else if (outAcc > 0.0)
        for (int c = 0; c < numCh; ++c)
            for (int i = 0; i < n; ++i) io[c][i] = std::clamp (io[c][i], -kSafetyPeak, kSafetyPeak);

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
