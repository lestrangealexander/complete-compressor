// Complete Compressor — CLEAN, a transparent digital compressor
//
// No hardware behind it: the aim is to change the level and nothing else. Every choice below is about keeping
// the gain signal smooth, because a compressor's only distortion is the sidebands its moving gain puts on the
// signal:
//   - a feed-forward detector in dBFS (a full-scale sine reads 0 in PEAK and in RMS), on the oversampled signal,
//     so PEAK sees the true peaks between samples;
//   - the static curve with a soft knee (the usual quadratic one);
//   - a hold of the largest reduction over the last few milliseconds (a quarter of RELEASE, at most 20 ms),
//     so the release doesn't ripple at twice the frequency of a low note;
//   - attack and release as one-pole time constants on the reduction in dB, then a second, gentler pole (half
//     the attack) that rounds the corners where attack meets release;
//   - LOOKAHEAD: the gain is computed from the signal before the delay every model has anyway (Model.h's
//     kModelDelay), so the reduction can start before a peak arrives at no extra latency (up to that delay:
//     0.9 ms at 44.1 kHz, 0.8 ms at 48 kHz, half that at 88.2 and 96 kHz);
//   - INPUT drives the compressor and, with auto gain off, sets the level going in; every control glides
//     over 20 ms, and switching PEAK and RMS crossfades the two readings;
//   - for auto gain, its static gain counts the reduction a 0 VU sine would get (as if it had automatic
//     makeup), so auto gain cancels the curve as THRESHOLD and RATIO move and learns only what the music adds;
//     that makeup rises no faster than the reduction can build (the slower of twice ATTACK and RELEASE, 30 ms
//     at least) and falls at once, so moving a control never makes the level overshoot.
#pragma once

#include "../engine/Dsp.h"
#include "../engine/Model.h"

namespace cc
{
namespace clean
{
    /** ModelParams indices. */
    enum Param : int
    {
        Input = 0,       // INPUT, dB (-12 .. +12)
        Threshold = 1,   // THRESHOLD, dBFS (-60 .. 0)
        Ratio = 2,       // RATIO, 1 .. kRatioInf (kRatioInf and above: infinity, a limiter)
        Attack = 3,      // ATTACK, ms (0.1 .. 100)
        Release = 4,     // RELEASE, ms (10 .. 2000)
        Knee = 5,        // KNEE, dB (0 .. 12): the width of the soft knee
        Lookahead = 6,   // LOOKAHEAD, ms (0 .. kMaxLookaheadMs; capped at what the model's delay allows)
        Detector = 7,    // 0 = PEAK, 1 = RMS
        NumParams = 8
    };

    inline constexpr float kRatioInf = 100.0f;
    inline constexpr float kMaxLookaheadMs = 0.8f;
    inline constexpr float kRmsWindowMs = 10.0f;

    inline ModelParams defaults()
    {
        ModelParams p {};
        p[Input] = 0.0f; p[Threshold] = -18.0f; p[Ratio] = 4.0f; p[Attack] = 10.0f; p[Release] = 200.0f;
        p[Knee] = 6.0f; p[Lookahead] = 0.0f; p[Detector] = 0.0f;
        return p;
    }

    /** The static curve: the gain change (dB, <= 0) for a detector level (dBFS). slope = 1 / ratio - 1. */
    inline float curveDb (float levelDb, float thresholdDb, float slope, float kneeDb) noexcept
    {
        const float over = levelDb - thresholdDb;
        if (kneeDb > 0.01f)
        {
            if (2.0f * over <= -kneeDb) return 0.0f;
            if (2.0f * over < kneeDb) { const float t = over + 0.5f * kneeDb; return slope * t * t / (2.0f * kneeDb); }
            return slope * over;
        }
        return over > 0.0f ? slope * over : 0.0f;
    }
} // namespace clean

class Clean final : public Model
{
public:
    Clean();

    void prepare (double rate, int factor, int quality, int maxBlock) override;
    void prepareAll (double sessionRate, int maxSessionBlock) override;
    void reset() override;
    void setParams (const StereoParams&, const SharedParams&) override;
    void process (float* const* io, const float* const* key, int numCh, int n) noexcept override;
    float gainReductionDb (int c) const noexcept override { return grDb[c & 1]; }
    /** INPUT, and the reduction a steady sine at 0 VU (its peak at the calibration + 3 dB) would get: auto gain
        cancels that at once, as it does a hardware unit's makeup, and learns only the rest. */
    float staticGainDb (int c) const noexcept override;
    const float* staticTrajectory (int c) const noexcept override { return ch[c & 1].traj.data(); }

private:
    struct Channel
    {
        ScHighPass scHp;
        std::vector<float> audio, gain;    // rings of delay + 1: the signal, and the gain computed from it
        std::vector<float> holdVal;        // the hold's running maximum: a monotonic queue in a ring
        std::vector<unsigned> holdAt;
        int holdHead = 0, holdTail = 0;
        double ms = 0.0;                   // RMS detector's mean square
        double k1 = 0.0, k2 = 0.0;         // the last two detector samples (PEAK's interpolation)
        double y1 = 0.0, y2 = 0.0;         // the reduction (dB) after attack/release, and after the rounding pole
        double mk = 0.0;                   // auto gain's makeup for the curve (dB), as it applies now
        Delay trajDelay;
        std::vector<float> traj;
        void reset();
    };

    void updateTimes (int c) noexcept;
    float holdPush (Channel& s, float v, unsigned t) noexcept;

    double rate = 176400.0;
    int delayN = 0, ringN = 1, holdCap = 1, writePos = 0, capBlock = 0;
    unsigned clock = 0;
    Channel ch[2];

    // controls: targets from setParams, gliding per sample
    float inDbTarget[2] {}, thrTarget[2] { -18.0f, -18.0f }, slopeTarget[2] { -0.75f, -0.75f }, kneeTarget[2] { 6.0f, 6.0f };
    float detTarget[2] {}, lookTarget[2] {};
    float attackMs[2] { 10.0f, 10.0f }, releaseMs[2] { 200.0f, 200.0f };
    Ramp inDb[2], thr[2], slope[2], knee[2], det[2];
    double kA[2] {}, kR[2] {}, kS[2] {}, kMk[2] {}, kRms = 0.0;
    int holdN[2] { 1, 1 }, lookN[2] {};
    bool linked = true, extKey = false;
    float v2d = 1.0f;                      // volts to digital full scale (the calibration)
    float refDb = -14.99f;                 // a 0 VU sine's peak, dBFS
    float grDb[2] {};
};

} // namespace cc
