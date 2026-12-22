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
// the loudness starts a new learning from the held value.
#pragma once

#include "Dsp.h"

namespace cc
{
class AutoGain
{
public:
    static constexpr double kBlockS = 0.1, kWarmUpS = 1.0, kStartAfterS = 1.6, kLockAfterS = 12.0;
    static constexpr int kMaxBlocks = 160;   // 400 ms blocks every 100 ms: more than the learning needs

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
        reset();
    }

    void reset()
    {
        for (int c = 0; c < 2; ++c)
            for (int w = 0; w < 2; ++w) { shelf[w][c].reset(); hp[w][c].reset(); }
        accRef = accProc = 0.0;
        accN = 0;
        subCount = 0;
        startLearning();
        applied = (float) residual;
    }

    /** Start learning again (from the value held now). */
    void relearn() noexcept
    {
        locked = false;
        startLearning();
    }

    void setHeld (float residualDb, bool isLocked) noexcept
    {
        residual = residualDb;
        locked = isLocked;
        applied = residualDb;
        startLearning();
        if (isLocked) learned = kLockAfterS;
    }

    /** Moves the residual, and what is applied now, by db at once (a model change's level hand-over). */
    void shift (double db) noexcept
    {
        residual += db;
        applied += (float) db;
    }

    float residualDb() const noexcept { return (float) residual; }
    bool isLocked() const noexcept { return locked; }

    /** ref: the dry input, delayed to line up; proc: the processed signal after the static compensation,
        before the residual. Both at the session rate. */
    void analyse (const float* const* ref, const float* const* proc, int numCh, int n) noexcept
    {
        numCh = std::clamp (numCh, 1, 2);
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
            if (++accN >= blockLen) endBlock();
        }
    }

    /** The residual in dB, smoothed per sample (call once per sample while applying). */
    float nextApplied() noexcept
    {
        applied += (float) ((residual - applied) * smoothK);
        return applied;
    }

private:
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
        if (locked || subCount < 4) return;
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
            if (lr > 0.0 && lp > 0.0) residual = 10.0 * std::log10 (lr / lp);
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

    double rate = 48000.0, smoothK = 0.001;
    int blockLen = 4800, accN = 0, subCount = 0, numBlocks = 0;
    Biquad shelf[2][2], hp[2][2];
    double accRef = 0.0, accProc = 0.0, subRef[4] {}, subProc[4] {};
    double blkRef[kMaxBlocks] {}, blkProc[kMaxBlocks] {};
    double learned = 0.0, sinceStart = 0.0;
    double residual = 0.0;
    float applied = 0.0f;
    bool locked = false;
};

} // namespace cc
