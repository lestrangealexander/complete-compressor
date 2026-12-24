// Complete Compressor — CLEAN (Clean.h has the design)
#include "Clean.h"

namespace cc
{
Clean::Clean()
{
    const auto d = clean::defaults();
    StereoParams sp = StereoParams::both (d);
    setParams (sp, SharedParams {});
}

void Clean::Channel::reset()
{
    std::fill (audio.begin(), audio.end(), 0.0f);
    std::fill (gain.begin(), gain.end(), 0.0f);
    holdHead = holdTail = 0;
    ms = 0.0;
    k1 = k2 = 0.0;
    y1 = y2 = 0.0;
    scHp.reset();
}

void Clean::prepareAll (double sessionRate, int maxSessionBlock)
{
    // the largest rate this model runs at for this session (HQ), so a later quality change allocates nothing
    const int factor = 1 << factorIndexFor (ModelId::Clean, 2, sessionRate);
    prepare (sessionRate * factor, factor, 2, maxSessionBlock * factor);
}

void Clean::prepare (double fs, int factor, int, int maxBlock)
{
    rate = fs;
    delayN = kModelDelay * factor;
    ringN = delayN + 1;
    holdCap = (int) std::ceil (0.0205 * rate) + 2;
    for (auto& s : ch)
    {
        if ((int) s.audio.size() < ringN) { s.audio.assign ((size_t) ringN, 0.0f); s.gain.assign ((size_t) ringN, 0.0f); }
        if ((int) s.holdVal.size() < holdCap) { s.holdVal.assign ((size_t) holdCap, 0.0f); s.holdAt.assign ((size_t) holdCap, 0); }
        if ((int) s.traj.size() < maxBlock) s.traj.assign ((size_t) maxBlock, 0.0f);
        s.trajDelay.setLength (delayN);
        s.scHp.prepare (rate, rate);
    }
    capBlock = std::max (capBlock, maxBlock);
    kRms = 1.0 - std::exp (-1.0 / (clean::kRmsWindowMs * 1.0e-3 * rate));
    for (int c = 0; c < 2; ++c)
    {
        for (auto* r : { &inDb[c], &thr[c], &slope[c], &knee[c], &det[c] }) r->prepare (rate, 0.02);
        lookN[c] = std::min (delayN, (int) std::lround (lookTarget[c] * 1.0e-3 * rate));
        updateTimes (c);
    }
    reset();
}

void Clean::reset()
{
    for (int c = 0; c < 2; ++c)
    {
        auto& s = ch[c];
        s.reset();
        inDb[c].setImmediate (inDbTarget[c]);
        thr[c].setImmediate (thrTarget[c]);
        slope[c].setImmediate (slopeTarget[c]);
        knee[c].setImmediate (kneeTarget[c]);
        det[c].setImmediate (detTarget[c]);
        const float st = staticGainDb (c);
        s.mk = inDbTarget[c] - st;
        s.trajDelay.fill (st);
        std::fill (s.traj.begin(), s.traj.end(), st);
        grDb[c] = 0.0f;
    }
    writePos = 0;
    clock = 0;
}

float Clean::staticGainDb (int c) const noexcept
{
    c &= 1;
    return inDbTarget[c] + clean::curveDb (refDb + inDbTarget[c], thrTarget[c], slopeTarget[c], kneeTarget[c]);
}

void Clean::updateTimes (int c) noexcept
{
    auto coeff = [this] (double seconds) { return 1.0 - std::exp (-1.0 / std::max (1.0, seconds * rate)); };
    kA[c] = coeff (attackMs[c] * 1.0e-3);
    kR[c] = coeff (releaseMs[c] * 1.0e-3);
    kS[c] = coeff (std::max (0.02, 0.5 * attackMs[c]) * 1.0e-3);
    kMk[c] = coeff (std::max ({ 2.0 * attackMs[c], (double) releaseMs[c], 30.0 }) * 1.0e-3);
    holdN[c] = std::clamp ((int) std::lround (std::min (releaseMs[c] / 4.0, 20.0) * 1.0e-3 * rate), 1, holdCap - 2);
}

void Clean::setParams (const StereoParams& sp, const SharedParams& s)
{
    for (int c = 0; c < 2; ++c)
    {
        const auto& q = sp.ch[c];
        inDbTarget[c] = std::clamp (q[clean::Input], -12.0f, 12.0f);
        thrTarget[c] = std::clamp (q[clean::Threshold], -60.0f, 0.0f);
        const float r = std::clamp (q[clean::Ratio], 1.0f, clean::kRatioInf);
        slopeTarget[c] = r >= clean::kRatioInf - 0.01f ? -1.0f : 1.0f / r - 1.0f;
        kneeTarget[c] = std::clamp (q[clean::Knee], 0.0f, 12.0f);
        detTarget[c] = q[clean::Detector] > 0.5f ? 1.0f : 0.0f;
        lookTarget[c] = std::clamp (q[clean::Lookahead], 0.0f, clean::kMaxLookaheadMs);
        lookN[c] = std::min (delayN, (int) std::lround (lookTarget[c] * 1.0e-3 * rate));
        const float a = std::clamp (q[clean::Attack], 0.1f, 100.0f), rl = std::clamp (q[clean::Release], 10.0f, 2000.0f);
        if (a != attackMs[c] || rl != releaseMs[c]) { attackMs[c] = a; releaseMs[c] = rl; updateTimes (c); }
        inDb[c].setTarget (inDbTarget[c]);
        thr[c].setTarget (thrTarget[c]);
        slope[c].setTarget (slopeTarget[c]);
        knee[c].setTarget (kneeTarget[c]);
        det[c].setTarget (detTarget[c]);
    }
    linked = s.linked;
    extKey = s.extKey;
    v2d = dbToGain (s.calDbfs) / kZeroVuVolts;
    refDb = s.calDbfs + 3.0103f;
    for (auto& c : ch) c.scHp.setCutoff (s.scHpfHz);
}

float Clean::holdPush (Channel& s, float v, unsigned t) noexcept
{
    // the largest value over the last holdN samples: a queue of falling values, newest at the tail
    while (s.holdTail != s.holdHead)
    {
        const int back = s.holdTail == 0 ? holdCap - 1 : s.holdTail - 1;
        if (s.holdVal[(size_t) back] > v) break;
        s.holdTail = back;
    }
    s.holdVal[(size_t) s.holdTail] = v;
    s.holdAt[(size_t) s.holdTail] = t;
    s.holdTail = s.holdTail + 1 == holdCap ? 0 : s.holdTail + 1;
    const int span = holdN[&s == &ch[0] ? 0 : 1];
    while (t - s.holdAt[(size_t) s.holdHead] >= (unsigned) span)
        s.holdHead = s.holdHead + 1 == holdCap ? 0 : s.holdHead + 1;
    return s.holdVal[(size_t) s.holdHead];
}

void Clean::process (float* const* io, const float* const* key, int numCh, int n) noexcept
{
    numCh = std::clamp (numCh, 1, 2);
    const bool useKey = extKey && key != nullptr;
    for (int i = 0; i < n; ++i)
    {
        float level[2] {}, inNow[2] {};
        for (int c = 0; c < numCh; ++c)
        {
            auto& s = ch[c];
            inNow[c] = inDb[c].next();
            const float x = io[c][i] * dbToGain (inNow[c]);
            s.audio[(size_t) writePos] = x;
            double k = useKey ? (double) key[std::min (c, 1)][i] : (double) x;
            s.scHp.step();
            if (s.scHp.isActive()) k = s.scHp.process (k);
            const double kd = k * v2d, sq = kd * kd;
            s.ms += kRms * (sq - s.ms);
            // PEAK: the true peak between samples. At a local extreme the parabola through it and its two
            // neighbours gives the peak (a sample one step back), so the reading of a steady tone doesn't
            // wobble as its peaks drift across the sample grid
            const double a = s.k2, b = s.k1;
            double pk = b * b;
            if ((b > 0.0 && b >= a && b >= kd) || (b < 0.0 && b <= a && b <= kd))
            {
                const double den = a - 2.0 * b + kd;
                if (den != 0.0) { const double v = b - 0.125 * (a - kd) * (a - kd) / den; pk = std::max (pk, v * v); }
            }
            s.k2 = b; s.k1 = kd;
            const float peakDb = (float) (10.0 * std::log10 (pk + 1.0e-20));
            const float rmsDb = (float) (10.0 * std::log10 (2.0 * s.ms + 1.0e-20));   // a sine reads its peak
            const float d = det[c].next();
            level[c] = peakDb + d * (rmsDb - peakDb);
        }
        if (linked && numCh == 2) level[0] = level[1] = std::max (level[0], level[1]);

        const int audioAt = writePos - delayN < 0 ? writePos - delayN + ringN : writePos - delayN;
        for (int c = 0; c < numCh; ++c)
        {
            auto& s = ch[c];
            const float want = -clean::curveDb (level[c], thr[c].next(), slope[c].next(), knee[c].next());
            const double h = holdPush (s, want, clock);
            s.y1 += (h > s.y1 ? kA[c] : kR[c]) * (h - s.y1);
            s.y2 += kS[c] * (s.y1 - s.y2);
            s.gain[(size_t) writePos] = (float) s.y2;
            const int back = delayN - lookN[c];
            const int gainAt = writePos - back < 0 ? writePos - back + ringN : writePos - back;
            const float g = s.gain[(size_t) gainAt];
            io[c][i] = s.audio[(size_t) audioAt] * dbToGain (-g);
            grDb[c] = g;
            // auto gain's makeup for the curve: it falls at once but rises only as fast as the reduction can
            // build, so moving THRESHOLD or RATIO never makes auto gain overshoot
            const double mk = -clean::curveDb (refDb + inNow[c], thr[c].current(), slope[c].current(), knee[c].current());
            s.mk = mk < s.mk ? mk : s.mk + kMk[c] * (mk - s.mk);
            s.traj[(size_t) i] = s.trajDelay.process ((float) (inNow[c] - s.mk));
        }
        writePos = writePos + 1 == ringN ? 0 : writePos + 1;
        ++clock;
    }
    if (numCh == 1) grDb[1] = grDb[0];
}

} // namespace cc
