// Complete Compressor engine — learn-and-hold auto gain
//
// AG = the models' static gain, cancelled at once, plus a learned residual: how much loudness the gain
// reduction takes away. The residual is measured K-weighted (ITU-R BS.1770) in 100 ms blocks, gated like
// loudness metering (blocks under -70 dB, or 20 dB under the running level, are left out), over a long
// window. It settles within a few seconds of signal and then holds, so it never rides the music; the held
// value is saved with the session. A change to anything that alters the gain reduction starts a new
// learning from the held value.
#pragma once

#include "Dsp.h"

namespace cc
{
class AutoGain
{
public:
    static constexpr double kBlockS = 0.1, kTauS = 1.6, kStartAfterS = 0.6, kLockAfterS = 5.0;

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
        sumRef = sumProc = 0.0;
        learned = 0.0;
        refLevelDb = -200.0;
        applied = (float) (residual);
    }

    /** Start learning again (from the value held now). */
    void relearn() noexcept
    {
        locked = false;
        sumRef = sumProc = 0.0;
        learned = 0.0;
    }

    void setHeld (float residualDb, bool isLocked) noexcept
    {
        residual = residualDb;
        locked = isLocked;
        applied = residualDb;
        sumRef = sumProc = 0.0;
        learned = isLocked ? kLockAfterS : 0.0;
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
    void endBlock() noexcept
    {
        const double ms = accRef / (double) accN, mp = accProc / (double) accN;
        accRef = accProc = 0.0;
        accN = 0;
        const double db = 10.0 * std::log10 (std::max (ms, 1.0e-20));
        // follow the programme's level slowly, to gate out its quiet parts
        refLevelDb = refLevelDb < -190.0 ? db : refLevelDb + (db - refLevelDb) * 0.05;
        if (locked || db < -70.0 || db < refLevelDb - 20.0 || mp <= 1.0e-20) return;
        const double a = 1.0 - std::exp (-kBlockS / kTauS);
        if (learned <= 0.0) { sumRef = ms; sumProc = mp; }
        else { sumRef += (ms - sumRef) * a; sumProc += (mp - sumProc) * a; }
        learned += kBlockS;
        if (learned >= kStartAfterS)
            residual = 10.0 * std::log10 (sumRef / sumProc);
        if (learned >= kLockAfterS) locked = true;
    }

    double rate = 48000.0, smoothK = 0.001;
    int blockLen = 4800, accN = 0;
    Biquad shelf[2][2], hp[2][2];
    double accRef = 0.0, accProc = 0.0, sumRef = 0.0, sumProc = 0.0, learned = 0.0, refLevelDb = -200.0;
    double residual = 0.0;
    float applied = 0.0f;
    bool locked = false;
};

} // namespace cc
