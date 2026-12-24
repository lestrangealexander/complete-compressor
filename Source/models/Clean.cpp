// Complete Compressor — CLEAN (Clean.h has the design)
#include "Clean.h"

namespace cc
{
Clean::Clean()
{
    setParams (StereoParams::both (clean::defaults()), SharedParams {});
}

void Clean::Channel::reset()
{
    std::fill (audio.begin(), audio.end(), 0.0f);
    std::fill (gain.begin(), gain.end(), 0.0f);
    hold.reset();
    levelHold.reset();
    eLevel = -200.0;
    ms = 0.0;
    k1 = k2 = 0.0;
    y1 = 0.0;
    std::fill (std::begin (hist), std::end (hist), 0.0);
    mkTarget = 0.0;
    for (auto& b : box) b.reset (0.0f);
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
    const double sessionRate = fs / factor;
    delayN = modelDelayFor (sessionRate) * factor;     // the audio's delay: what every model has
    windowN = lookaheadFor (sessionRate) * factor;     // 5 ms: the look-ahead and the smoothing
    audioRing = delayN + 1;
    gainRing = delayN - windowN + 1;                   // the smoothed reduction is windowN behind its peak already
    holdCap = windowN + (int) std::ceil (0.0205 * rate) + 4;
    for (auto& s : ch)
    {
        if ((int) s.audio.size() < audioRing) s.audio.assign ((size_t) audioRing, 0.0f);
        if ((int) s.gain.size() < gainRing) s.gain.assign ((size_t) gainRing, 0.0f);
        s.hold.setCapacity (holdCap);
        s.levelHold.setCapacity (holdCap);
        if ((int) s.traj.size() < maxBlock) s.traj.assign ((size_t) maxBlock, 0.0f);
        // three running averages, windowN + 1 samples in all (lengths l1 + l2 + l3 - 2)
        const int l1 = windowN / 3 + 1, l2 = windowN / 3 + 1, l3 = windowN + 3 - l1 - l2;
        s.box[0].setLength (l1);
        s.box[1].setLength (l2);
        s.box[2].setLength (l3);
        s.trajDelay.setLength (delayN);
        s.scHp.prepare (rate, rate);
    }
    capBlock = std::max (capBlock, maxBlock);
    kRms = 1.0 - std::exp (-1.0 / (clean::kRmsWindowMs * 1.0e-3 * rate));
    kHist = std::exp (-(double) kHistBlock / (2.0 * rate));
    for (int c = 0; c < 2; ++c)
    {
        for (auto* r : { &inDb[c], &thr[c], &slope[c], &knee[c], &det[c] }) r->prepare (rate, 0.02);
        makeupOn.prepare (rate, 0.02);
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
        s.mk = 0.0;
        const float st = staticGainDb (c);
        s.trajDelay.fill (st);
        std::fill (s.traj.begin(), s.traj.end(), st);
        grDb[c] = 0.0f;
    }
    makeupOn.setImmediate (makeupOn.getTarget());
    writePos = gainPos = 0;
    clock = 0;
    histCount = 0;
}

void Clean::updateTimes (int c) noexcept
{
    auto coeff = [this] (double seconds) { return 1.0 - std::exp (-1.0 / std::max (1.0, seconds * rate)); };
    kA[c] = coeff (attackMs[c] * 1.0e-3);
    kR[c] = coeff (releaseMs[c] * 1.0e-3);
    kMk[c] = coeff (std::max (2.0 * attackMs[c], 30.0) * 1.0e-3);
    holdN[c] = std::clamp ((int) std::lround (std::min (releaseMs[c] / 4.0, 20.0) * 1.0e-3 * rate), 1, std::max (1, holdCap - windowN - 4));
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
    makeupOn.setTarget (s.autoGain ? 1.0f : 0.0f);
    for (auto& c : ch) c.scHp.setCutoff (s.scHpfHz);
}

void Clean::updateMakeup (int c, float inputDb) noexcept
{
    // the loudness the curve takes off: power before over power after, the histogram's last 2 s at the
    // controls as they are now
    auto& s = ch[c];
    const float offset = extKey ? 0.0f : inputDb;
    double before = 0.0, after = 0.0;
    for (int b = 0; b < kBins; ++b)
    {
        s.hist[b] *= kHist;
        if (s.hist[b] <= 1.0e-30) continue;
        const float lv = (float) b - 100.0f + 0.5f + offset;
        const float gr = clean::curveDb (lv, thr[c].current(), slope[c].current(), knee[c].current());
        before += s.hist[b];
        after += s.hist[b] * std::exp (0.2302585093 * gr);
    }
    s.mkTarget = before > 1.0e-20 && after > 0.0 ? 10.0 * std::log10 (before / after) : 0.0;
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
            const float gIn = dbToGain (inNow[c]);
            const float x = io[c][i] * gIn;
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
        // auto gain's estimate: the detector's level through the gain's own hold, attack and release (so the
        // curve of it is the reduction), ahead of INPUT for the signal's own detector, binned with the power
        // of the audio it applies to
        for (int c = 0; c < numCh; ++c)
        {
            auto& s = ch[c];
            const double hl = s.levelHold.push (level[c], clock, windowN + 1 + holdN[c]);
            s.eLevel += (hl > s.eLevel ? kA[c] : kR[c]) * (hl - s.eLevel);
            const float pre = (float) s.eLevel - (useKey ? 0.0f : inNow[c]);
            const int b = std::clamp ((int) std::floor (pre + 100.0f), 0, kBins - 1);
            const double xr = io[c][i];
            ch[c].hist[b] += xr * xr;
        }
        if (++histCount == kHistBlock)
        {
            histCount = 0;
            for (int c = 0; c < numCh; ++c) updateMakeup (c, inNow[c]);
        }

        const float mkOn = makeupOn.next();
        const int audioAt = writePos + 1 == audioRing ? 0 : writePos + 1;    // written delayN samples ago
        const int gainAt = gainPos + 1 == gainRing ? 0 : gainPos + 1;        // written delayN - windowN ago
        for (int c = 0; c < numCh; ++c)
        {
            auto& s = ch[c];
            const float want = -clean::curveDb (level[c], thr[c].next(), slope[c].next(), knee[c].next());
            // held over the look-ahead window and the release hold; rises with ATTACK, falls with RELEASE;
            // then the window's smoothing, which also puts the ramp in front of the peak
            const double h = s.hold.push (want, clock, windowN + 1 + holdN[c]);
            s.y1 += (h > s.y1 ? kA[c] : kR[c]) * (h - s.y1);
            float sm = (float) s.y1;
            for (auto& bx : s.box) sm = bx.process (sm);
            s.gain[(size_t) gainPos] = sm;
            const float g = s.gain[(size_t) gainAt];
            io[c][i] = s.audio[(size_t) audioAt] * dbToGain ((float) (mkOn * s.mk) - g);
            grDb[c] = g;
            // the makeup (AG on) moves as the reduction itself can: up no faster than ATTACK builds it (twice
            // ATTACK, 30 ms at least), down as RELEASE lets it go
            const double mk = s.mkTarget;
            s.mk += (mk > s.mk ? kMk[c] : kR[c]) * (mk - s.mk);
            s.traj[(size_t) i] = s.trajDelay.process (inNow[c]);
        }
        writePos = writePos + 1 == audioRing ? 0 : writePos + 1;
        gainPos = gainPos + 1 == gainRing ? 0 : gainPos + 1;
        ++clock;
    }
    if (numCh == 1) grDb[1] = grDb[0];
}

} // namespace cc
