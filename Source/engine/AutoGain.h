// Complete Compressor engine — learn-and-hold auto gain
//
// AG = the models' static gain, cancelled at once, plus a learned residual: how much loudness the gain
// reduction (and any clipping) takes away. The residual is the difference between the integrated loudness
// of the dry input and of the processed signal, measured exactly as loudness meters do (ITU-R BS.1770:
// K-weighted, 400 ms blocks every 100 ms, an absolute gate at -70 LUFS and a relative gate 10 LU under the
// gated level, each signal gated on its own), over the later half of what has been heard since learning
// began. The first second after a start or a change is left out (the compressor is still settling); the
// value moves from 1.6 s, is close after a few seconds and holds after 12 s of signal (judged on the last
// six), so it never rides the music. Silence doesn't count. The held value is saved with the session and presets. A change to anything that alters
// the loudness starts a new learning from the held value. Until that learning gives its first value, the held
// value follows the change, since the change, in how much quieter the processed signal is than the dry one
// (K-weighted powers over about 0.4 s, as loudness weighs them): turning a unit's compression or its drive into
// clipping down or up holds the level at once instead of jumping for a second and a half. It is never let
// more than 6 dB above what the last 50 ms say (after a big change the slower measure would lag, too loud),
// and a unit turned right down (nothing measurable coming out) holds it. The residual never goes past +/-34 dB
// (v1.3.2; it was 24, which the 33609 with its limiter below +4 dBu and GAIN up can need more than).
#pragma once

#include "Dsp.h"

namespace cc
{
class AutoGain
{
public:
    static constexpr double kBlockS = 0.1, kWarmUpS = 1.0, kStartAfterS = 1.6, kLockAfterS = 12.0;
    static constexpr int kMaxBlocks = 160;   // 400 ms blocks every 100 ms: more than the learning needs
    static constexpr double kMaxResidualDb = 34.0;   // the engine stops learning past 34 dB in all (its 40 dB ceiling less 6)
    static constexpr double kLossSlowS = 0.4;     // power averaging behind the interim's loss measurement ...
    static constexpr double kLossFastS = 0.05;    // ... and behind its quick check
    static constexpr double kLossFastTolDb = 6.0; // the interim never more than this above the quick check
    static constexpr double kLossTrustDb = 30.0;  // a loss further than this from the reference: nothing to measure

    void prepare (double fs)
    {
        rate = fs;
        blockLen = std::max (1, (int) std::lround (fs * kBlockS));
        for (int c = 0; c < 2; ++c)
            for (int w = 0; w < 2; ++w)
            {
                shelf[w][c].set (Biquad::kShelf (fs));
                hp[w][c].set (Biquad::kHighPass (fs));
            }
        smoothK = 1.0 - std::exp (-1.0 / (fs * 0.25));
        interimK = 1.0 - std::exp (-1.0 / (fs * 0.015));   // the interim moves a block at a time: smoothed per sample
        reset();
    }

    void reset()
    {
        for (int c = 0; c < 2; ++c)
            for (int w = 0; w < 2; ++w) { shelf[w][c].reset(); hp[w][c].reset(); }
        accRef = accProc = 0.0;
        accN = 0;
        subCount = 0;
        capped = stale = false;
        for (auto& b : subCapped) b = false;
        startLearning();
        applied = (float) residual;
        lossAvg = lossRef = interimS = 0.0;
        slowRef = slowProc = fastRef = fastProc = 0.0;
        lossPrimed = interimOn = false;
    }

    /** Start learning again (from the value held now). */
    void relearn() noexcept
    {
        locked = false;
        startLearning();
        // the held value belongs to the loss there was when it was measured; from now until the new
        // measurement it moves with the loss (a run of changes keeps the first reference)
        if (! interimOn) { lossRef = lossAvg; interimOn = lossPrimed; }
    }

    /** While a slot is changing model its hand-over holds the level, so the interim value is held too. */
    void setSlotChanging (bool changing) noexcept { slotChanging = changing; }

    /** The interim part (dB) added to what is applied: see the header. */
    double interimDb() const noexcept { return interimOn ? std::clamp (lossAvg - lossRef, -kMaxResidualDb, kMaxResidualDb) : 0.0; }

    void setHeld (float residualDb, bool isLocked) noexcept
    {
        residual = std::clamp ((double) residualDb, -kMaxResidualDb, kMaxResidualDb);
        locked = isLocked;
        applied = residualDb;
        startLearning();
        if (isLocked) learned = kLockAfterS;
    }

    /** Moves the residual, and what is applied now, by db at once (a model change's level hand-over). */
    void shift (double db) noexcept
    {
        const double before = residual;
        residual = std::clamp (residual + db, -kMaxResidualDb, kMaxResidualDb);
        applied += (float) (residual - before);
    }

    float residualDb() const noexcept { return (float) residual; }
    double lossNowDb() const noexcept { return lossAvg; }
    double lossRefDb() const noexcept { return lossRef; }
    bool interimActive() const noexcept { return interimOn; }
    bool isLocked() const noexcept { return locked; }

    /** ref: the dry input, delayed to line up; proc: the processed signal after the static compensation,
        before the residual. Both at the session rate. measurable: false while the static compensation is held
        at its ceiling (a level control turned right down): what comes out then says nothing about the
        compressor, so it is neither learned from nor followed. */
    void analyse (const float* const* ref, const float* const* proc, int numCh, int n, bool measurable = true) noexcept
    {
        if (! measurable) capped = stale = true;
        numCh = std::clamp (numCh, 1, 2);
        double sumR = 0.0, sumP = 0.0;
        for (int i = 0; i < n; ++i)
        {
            double r = 0.0, p = 0.0;
            for (int c = 0; c < numCh; ++c)
            {
                const double a = hp[0][c].processD (shelf[0][c].processD (ref[c][i]));
                const double b = hp[1][c].processD (shelf[1][c].processD (proc[c][i]));
                r += a * a;
                p += b * b;
            }
            accRef += r;
            accProc += p;
            sumR += r;
            sumP += p;
            if (++accN >= blockLen) endBlock();
        }
        if (n > 0 && measurable) trackLoss (sumR / n, sumP / n, n);
    }

    /** What is applied in dB: the residual smoothed per sample, plus the interim part (call once per sample). */
    float nextApplied() noexcept
    {
        applied += (float) ((residual - applied) * smoothK);
        interimS += (interimDb() - interimS) * interimK;
        return applied + (float) interimS;
    }

private:
    static double lossOf (double ref, double proc) noexcept { return 10.0 * std::log10 (ref / std::max (proc, 1.0e-30)); }

    /** The loss now (dry over processed, dB), followed for the interim value; once per analysed block, with the
        block's mean K-weighted powers. */
    void trackLoss (double r, double p, int n) noexcept
    {
        const double kf = 1.0 - std::exp (-(double) n / (rate * kLossFastS));
        const double ks = 1.0 - std::exp (-(double) n / (rate * kLossSlowS));
        if (stale && r >= kAbsGate)
        {
            // back from a stretch with nothing to measure: what the averages remember is from before it
            fastRef = slowRef = r;
            fastProc = slowProc = p;
            stale = false;
        }
        fastRef += kf * (r - fastRef);
        fastProc += kf * (p - fastProc);
        if (fastRef < kAbsGate) return;   // silence: nothing to measure
        const double lf = lossOf (fastRef, fastProc);
        if (! lossPrimed)
        {
            slowRef = fastRef; slowProc = fastProc;
            lossAvg = lossRef = lf;
            lossPrimed = true;
            return;
        }
        if (interimOn && std::abs (lf - lossRef) > kLossTrustDb) { stale = true; return; }   // the unit turned right down: hold
        slowRef += ks * (r - slowRef);
        slowProc += ks * (p - slowProc);
        const double before = lossAvg;
        lossAvg = std::min (lossOf (slowRef, slowProc), lf + kLossFastTolDb);
        if (slotChanging) lossRef += lossAvg - before;   // no interim movement during a hand-over
    }

    void startLearning() noexcept
    {
        learned = 0.0;
        sinceStart = 0.0;
        numBlocks = 0;
    }

    void endBlock() noexcept
    {
        // 100 ms sub-blocks; a 400 ms block is the mean of the last four
        for (int k = 3; k > 0; --k) { subRef[k] = subRef[k - 1]; subProc[k] = subProc[k - 1]; }
        subRef[0] = accRef / (double) accN;
        subProc[0] = accProc / (double) accN;
        accRef = accProc = 0.0;
        accN = 0;
        subCount = std::min (subCount + 1, 4);
        for (int k = 3; k > 0; --k) subCapped[k] = subCapped[k - 1];
        subCapped[0] = capped;
        capped = false;
        if (locked || subCount < 4) return;
        if (subCapped[0] || subCapped[1] || subCapped[2] || subCapped[3]) return;   // nothing to learn from
        const double br = 0.25 * (subRef[0] + subRef[1] + subRef[2] + subRef[3]);
        const double bp = 0.25 * (subProc[0] + subProc[1] + subProc[2] + subProc[3]);
        sinceStart += kBlockS;
        if (br < kAbsGate || sinceStart <= kWarmUpS) return;   // silence, or still settling
        if (numBlocks < kMaxBlocks) { blkRef[numBlocks] = br; blkProc[numBlocks] = bp; ++numBlocks; }
        learned += kBlockS;
        if (learned >= kStartAfterS - kWarmUpS)
        {
            // the later half of what has been heard: a compressor with a long memory (the LA2A's cell keeps
            // deepening its reduction for ten seconds or so) is judged as it ends up, not as it started
            const int from = numBlocks / 2;
            const double lr = gatedLoudness (blkRef + from, numBlocks - from), lp = gatedLoudness (blkProc + from, numBlocks - from);
            if (lr > 0.0 && lp > 0.0)
            {
                // the measurement takes over from the interim value (smoothly: what was applied moves to it)
                const double moved = interimDb();
                applied += (float) moved;
                interimS -= moved;
                interimOn = false;
                residual = std::clamp (10.0 * std::log10 (lr / lp), -kMaxResidualDb, kMaxResidualDb);
            }
        }
        if (learned >= kLockAfterS - kWarmUpS) locked = true;
    }

    /** BS.1770 integrated loudness (as a mean power) of the stored blocks of one signal. */
    static double gatedLoudness (const double* blk, int count) noexcept
    {
        double sum = 0.0;
        int n = 0;
        for (int i = 0; i < count; ++i)
            if (blk[i] >= kAbsGate) { sum += blk[i]; ++n; }
        if (n == 0) return 0.0;
        const double rel = 0.1 * sum / n;   // 10 LU under the absolute-gated level
        sum = 0.0;
        n = 0;
        for (int i = 0; i < count; ++i)
            if (blk[i] >= kAbsGate && blk[i] >= rel) { sum += blk[i]; ++n; }
        return n > 0 ? sum / n : 0.0;
    }

    static constexpr double kAbsGate = 1.0e-7 * 1.1724;   // -70 LUFS: 10^((-70 + 0.691) / 10)

    double rate = 48000.0, smoothK = 0.001, interimK = 0.001, interimS = 0.0;
    int blockLen = 4800, accN = 0, subCount = 0, numBlocks = 0;
    Biquad shelf[2][2], hp[2][2];
    double accRef = 0.0, accProc = 0.0, subRef[4] {}, subProc[4] {};
    double blkRef[kMaxBlocks] {}, blkProc[kMaxBlocks] {};
    double learned = 0.0, sinceStart = 0.0;
    double residual = 0.0;
    float applied = 0.0f;
    bool locked = false;
    double slowRef = 0.0, slowProc = 0.0, fastRef = 0.0, fastProc = 0.0;
    bool capped = false, subCapped[4] {}, stale = false;
    double lossAvg = 0.0, lossRef = 0.0;
    bool lossPrimed = false, interimOn = false, slotChanging = false;
};

} // namespace cc
