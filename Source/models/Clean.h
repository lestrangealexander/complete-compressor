// Complete Compressor — CLEAN, a transparent digital compressor
//
// No hardware behind it: the aim is to change the level and nothing else. A compressor's only distortion is
// the sidebands its moving gain puts on the signal, so everything below keeps the gain smooth:
//   - a feed-forward detector in dBFS (a full-scale sine reads 0 in PEAK and in RMS), on the oversampled signal;
//     PEAK reads the true peak between samples, so a steady tone's reading doesn't wobble;
//   - the static curve with a soft knee (the usual quadratic one);
//   - a fixed 5 ms look-ahead (every model's delay is 5 ms longer for it, so the latency never depends on the
//     model): the reduction needed by a peak is held over the 5 ms before it and then smoothed by three
//     running averages 5 ms long in all, so it ramps down smoothly across those 5 ms and is complete exactly
//     when the peak arrives; with ATTACK at its fastest no peak overshoots, and the gain moves some 50 times
//     more slowly than a 0.1 ms attack would;
//   - ATTACK (a one-pole rise after the hold) for slower attacks that let transients through, RELEASE a
//     one-pole fall; after a peak the reduction is held for a quarter of RELEASE (20 ms at most) before it
//     lets go, so the release doesn't ripple at twice the frequency of a low note;
//   - INPUT drives the compressor and, with auto gain off, sets the level going in; every control glides
//     over 20 ms, and switching PEAK and RMS crossfades the two readings;
//   - with AG on, CLEAN makes up its own reduction (its static gain stays INPUT, as a hardware unit's is its
//     small-signal gain, so model and quality changes hand over cleanly) by the loudness the curve takes off
//     this material: a running
//     histogram of the detector's level through the gain's own hold, attack and release (1 dB bins, the last
//     2 s, each weighted by the signal's power) gives the power the curve leaves at the current THRESHOLD,
//     RATIO, KNEE and INPUT, so the
//     estimate follows any control at once and auto gain only learns what the timing adds. It rises no faster
//     than ATTACK builds the reduction (twice ATTACK, 30 ms at least) and falls as RELEASE lets it go, so
//     moving a control doesn't make the level overshoot; switching AG glides it in or out over 20 ms. (v1.3.0
//     read the curve at a 0 VU sine whatever the material, so quieter material came out louder as THRESHOLD
//     went down.)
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
        Detector = 6,    // 0 = PEAK, 1 = RMS
        NumParams = 7
    };

    inline constexpr float kRatioInf = 100.0f;
    inline constexpr float kRmsWindowMs = 10.0f;

    inline ModelParams defaults()
    {
        ModelParams p {};
        p[Input] = 0.0f; p[Threshold] = -18.0f; p[Ratio] = 4.0f; p[Attack] = 10.0f; p[Release] = 200.0f;
        p[Knee] = 6.0f; p[Detector] = 0.0f;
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
    /** INPUT: the small-signal gain (the makeup with AG on is in the audio itself). */
    float staticGainDb (int c) const noexcept override { return inDbTarget[c & 1]; }
    const float* staticTrajectory (int c) const noexcept override { return ch[c & 1].traj.data(); }

private:
    /** A running average over a fixed length (exact: the sum is recomputed every time the ring wraps). */
    struct Box
    {
        std::vector<float> buf;
        int len = 1, pos = 0;
        double sum = 0.0;
        void setLength (int n) { len = std::max (1, n); if ((int) buf.size() < len) buf.assign ((size_t) len, 0.0f); reset (0.0f); }
        void reset (float v) { std::fill (buf.begin(), buf.begin() + len, v); sum = (double) v * len; pos = 0; }
        float process (float v) noexcept
        {
            sum += (double) v - buf[(size_t) pos];
            buf[(size_t) pos] = v;
            if (++pos == len)
            {
                pos = 0;
                sum = 0.0;
                for (int i = 0; i < len; ++i) sum += buf[(size_t) i];
            }
            return (float) (sum / len);
        }
    };

    /** The largest value over the last `span` pushes: a queue of falling values in a ring. */
    struct MaxQueue
    {
        std::vector<float> val;
        std::vector<unsigned> at;
        int head = 0, tail = 0, cap = 1;
        void setCapacity (int n) { cap = std::max (2, n); if ((int) val.size() < cap) { val.assign ((size_t) cap, 0.0f); at.assign ((size_t) cap, 0); } head = tail = 0; }
        void reset() { head = tail = 0; }
        float push (float v, unsigned t, int span) noexcept
        {
            while (tail != head)
            {
                const int back = tail == 0 ? cap - 1 : tail - 1;
                if (val[(size_t) back] > v) break;
                tail = back;
            }
            val[(size_t) tail] = v;
            at[(size_t) tail] = t;
            tail = tail + 1 == cap ? 0 : tail + 1;
            while (t - at[(size_t) head] >= (unsigned) span) head = head + 1 == cap ? 0 : head + 1;
            return val[(size_t) head];
        }
    };

    struct Channel
    {
        ScHighPass scHp;
        std::vector<float> audio, gain;    // rings: the signal (the model's whole delay), the smoothed reduction
        MaxQueue hold;                     // the reduction's hold (look-ahead window and release hold)
        MaxQueue levelHold;                // the same hold on the detector's level, for auto gain's estimate
        double eLevel = -200.0;            // the level through the gain's attack and release (dB)
        double ms = 0.0;                   // RMS detector's mean square
        double k1 = 0.0, k2 = 0.0;         // the last two detector samples (PEAK's interpolation)
        double y1 = 0.0;                   // the reduction (dB) after attack and release
        double hist[120] {};               // power per envelope level, 1 dB bins from -100 dBFS, ahead of INPUT
        double mkTarget = 0.0;
        double mk = 0.0;                   // auto gain's makeup for the curve (dB), as it applies now
        Box box[3];
        Delay trajDelay;
        std::vector<float> traj;
        void reset();
    };

    void updateTimes (int c) noexcept;

    double rate = 176400.0;
    int delayN = 0, windowN = 0, audioRing = 1, gainRing = 1, holdCap = 1, writePos = 0, gainPos = 0, capBlock = 0;
    unsigned clock = 0;
    Channel ch[2];

    // controls: targets from setParams, gliding per sample
    float inDbTarget[2] {}, thrTarget[2] { -18.0f, -18.0f }, slopeTarget[2] { -0.75f, -0.75f }, kneeTarget[2] { 6.0f, 6.0f };
    float detTarget[2] {};
    float attackMs[2] { 10.0f, 10.0f }, releaseMs[2] { 200.0f, 200.0f };
    Ramp inDb[2], thr[2], slope[2], knee[2], det[2];
    double kA[2] {}, kR[2] {}, kMk[2] {}, kRms = 0.0, kHist = 1.0;
    static constexpr int kBins = 120, kHistBlock = 256;
    int histCount = 0;
    void updateMakeup (int c, float inputDb) noexcept;
    int holdN[2] { 1, 1 };
    bool linked = true, extKey = false;
    float v2d = 1.0f;                      // volts to digital full scale (the calibration)
    float grDb[2] {};
    Ramp makeupOn;                         // AG on: 1 (20 ms glide)
};

} // namespace cc
