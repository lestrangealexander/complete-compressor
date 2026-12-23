// Complete Compressor — Sound Aquarium
#pragma once

#include "../engine/Model.h"
#include "../engine/Dsp.h"
#include <array>
#include <vector>

namespace cc
{
namespace m1176
{
    /** ModelParams indices. */
    enum Param : int
    {
        Input = 0,     // INPUT knob position 0..1 (dial: off, 40, 30, 20, 0 dB of attenuation at 0, 1/4, 1/2, 3/4, 1)
        Output = 1,    // OUTPUT knob position 0..1 (same dial)
        Attack = 2,    // 0 = OFF, 1..7 (7 fastest)
        Release = 3,   // 1..7 (7 fastest)
        Ratio = 4,     // 0..4: 4, 8, 12, 20, ALL (all buttons in)
        DistTrim = 5,  // internal R86 distortion trim, 0..1 of its 100 ohm travel (unit-wide; 1/3 = the null)
        QBias = 6,     // internal Q-bias trim, as the loss it sets at rest in dB (unit-wide; UA: 1.0)
        NumParams = 7
    };

    /** R86 at the distortion null: the gate then sits midway along the channel. */
    inline constexpr float kTrimNull = 0.333f;
    /** The gate's share of the cell's signal for an R86 position (simulated: 0.704 at 0 ohm .. 0.842 at 100). */
    inline double gateShareFor (double trim) noexcept { return 0.75 + 0.1376 * (trim - kTrimNull); }

    inline ModelParams defaults()
    {
        ModelParams p {};
        p[Input] = 0.6f;     // 24 dB of attenuation
        p[Output] = 0.75f;   // 20 dB of attenuation: about unity through the unit with no gain reduction
        p[Attack] = 3.0f;
        p[Release] = 7.0f;
        p[Ratio] = 0.0f;
        p[DistTrim] = kTrimNull;
        p[QBias] = 1.0f;
        return p;
    }

    /** dB of the INPUT/OUTPUT dial at a knob position (UREI's 600 ohm attenuators, marked in dB of loss). */
    double dialDb (double pos) noexcept;
    /** The knob position for a dial reading (the inverse of dialDb). */
    double dialPos (double db) noexcept;
    /** Nominal attack and release times shown on the panel for a knob reading (UA's 20..800 us, 50 ms..1.1 s,
        evenly across the travel of the linear pots). */
    double attackSeconds (double knob) noexcept;
    double releaseSeconds (double knob) noexcept;
} // namespace m1176

/** Everything about the unit that isn't a front-panel control. Values from the Rev D schematic unless noted
    (Tools/1176/NOTES.md); the FET and trim are tuned to measurements of a vintage Rev D. */
struct M1176Tuning
{
    // input: attenuator -> input transformer -> R4 termination; kIn sets UA's 45 dB through the unit
    double kIn = 0.145, rCell = 27096.0;                     // R5 plus the transformer's source resistance
    // gain-reduction FET (2N5457 class): I = h(Vgs) - h(Vgd), h(v) = beta sp(v - vto)^2 (1 + kappa sp)
    double beta = 1.125e-3, vto = -1.372, smooth = 0.03, kappa = 0.0;   // smooth: a real JFET's soft pinch-off (balances the measured IMD and release tail)
    double sourceShare = 0.5;    // the source's share of the signal (C28 to the R18/R84 divider)
    double gateShare = 0.75;     // the gate's share (R6/R7 from the R86 tap): 0.75 = the distortion null (set by DistTrim)
    double restLossDb = 1.0;     // Q-bias calibration: R59 set for 1 dB of loss at rest (UA procedure)
    // preamp (Q2, Q3, Q14) and its swing
    double preGain = 20.4, preClip = 9.5;
    // sidechain: ratio-board tap into Q7 (loaded), Q8/Q10 gains and swings, rectifier, C22 network
    std::array<double, 5> scTap { 0.1106, 0.1981, 0.2971, 0.5095, 0.3466 };   // ALL: +0.8 %, re-centred (anode offset, attack trim)
    double g8 = 9.10, g10 = 8.94, e8Lo = -13.8, e8Hi = 15.2, e10Lo = -16.2, e10Hi = 12.8;
    double relTaper = 1.0;             // RELEASE pot law: the share of R56 in circuit is x^relTaper (x: 0 at 7 .. 1 at 1); 1 = linear
    double r58 = 150.0, r64 = 1.5e3;   // the ratio bias ladder's ends (with all buttons in, only these two remain)
    double c22 = 0.22e-6, r54 = 440.0, r55 = 21.0e3, r56 = 5.0e6, r57 = 270.0e3, rGate = 4.4e6, tauGate = 1.1;
    double cCouple = 6.8e-6, r52 = 47.0e3, c21 = 100.0e-6;
    // the two rectifier halves don't match on a real unit. Moore's Blackface (more IMD in the normal modes, 50 Hz
    // THD and H2 at 1 kHz) points to a DC difference between the anodes: the aged coupling electrolytics C19/C20
    // leak into R52/R53 (4 uA through 47k is 0.19 V) and the diodes' forward voltages differ. anodeOffset is the
    // difference (V); offsetShare the part of it that raises Q8's anode, the rest lowering Q10's: set so every
    // ratio's threshold stays where the matched circuit had it (Tools/1176/NOTES.md)
    double anodeOffset = 0.20, offsetShare = 0.18;
    // with the halves unequal the weaker one charges C22 less on its peaks, so the attack would start ~15 %
    // slower: R54 (440, 470 nominal) and the ATTACK pot (21k, 25k nominal; carbon, +/-20 %) are re-centred to
    // keep the attack as it was (within 0.1-0.2 dB through the first 5 ms at every setting)
    // numerics, not circuit: the sidechain, rectifier and C22 run in this many steps per model sample, from a
    // band-limited reconstruction of the signal between samples (the diodes' sharp turn-on would otherwise
    // fold back into the audio band), and the gate's view of C22 is smoothed above the range that can mix
    // down into 20 Hz-20 kHz (a ripple component above ~40 kHz cannot; only its aliases could)
    int subSteps = 0;   // 0: by quality (ECO 2, STD 3, HQ 3 at twice the rate)
    double gateLpHz = 50000.0;
    double diodeIs = 1.0e-11, diodeN = 1.9;
    // line amp (Q4..Q6, class A) and output transformer: gain with OUTPUT fully up, swing, 2nd harmonic
    double lineGain = 60.1, lineClip = 24.0, lineH2 = 4.75e-5;
    // transformers: DC blocks far below the audio band (no phase), core saturation and hysteresis
    double inSat = 0.004, inHystV = 4.0e-4, outSat = 0.0015, outHystV = 4.0e-4, hystW = 0.02;
};

/** UREI 1176LN Rev D (Blackface), from its circuit: the FET cell with its LN bootstrap and gate drive, the
    sidechain's ratio network, rectifier and C22 timing (with the gate's fast half and slow half), the
    preamp, the class A line amp, transformers and the gain-reduction meter's own FET. Runs at the model
    rate; output delayed by kModelDelay * factor samples. */
class M1176 final : public Model
{
public:
    M1176();
    void prepare (double rate, int factor, int quality, int maxBlock) override;
    void prepareAll (double sessionRate, int maxSessionBlock) override;
    void reset() override;
    void setParams (const StereoParams&, const SharedParams&) override;
    void process (float* const* io, const float* const* key, int numCh, int n) noexcept override;
    /** The GR meter's reading: the reduction C22 makes; with all buttons in, C22 rests below the meter's zero
        and the needle pins right (a negative reading here), as on the units. */
    float gainReductionDb (int c) const noexcept override { return grDb[(size_t) (c & 1)]; }
    float staticGainDb (int ch) const noexcept override;
    const float* staticTrajectory (int c) const noexcept override { return ch[(size_t) (c & 1)].traj.data(); }

    /** Fitting and tests. */
    void setTuning (const M1176Tuning& t);
    const M1176Tuning& tuning() const noexcept { return tune; }
    /** Actual gain reduction of the cell now (dB), as opposed to the meter's reading. */
    float cellGainReductionDb (int c) const noexcept { return cellGrDb[(size_t) (c & 1)]; }

private:
    struct Bias
    {
        double w = 0.0;                     // Q-bias wiper: C22's rest voltage (release returns here)
        std::array<double, 5> tap {};       // rectifier bias per ratio position (index 4: all buttons)
        std::array<double, 5> rTap {};      // source resistance of each tap (with C21: its time constant)
    };

    struct Chan
    {
        double v66 = 0.0, v26 = 0.0, q19 = 0.0, q20 = 0.0, p21 = 0.0;
        // C22 and the gate's slow half as they would be with no signal: the cell's gain at rest as it moves
        // after a RATIO or Q-bias change (through the same network), for the static gain
        double vRest = 0.0, v26Rest = 0.0, restDb = 0.0;
        double va1 = 0.0, va2 = 0.0;        // rectifier anodes this sub-step
        std::vector<double> xb, kb;         // the input after the transformer (and the key), with look-ahead
        std::vector<float> ab;              // INPUT (dB) as it was applied to each sample in xb
        std::vector<float> traj;            // static gain (dB) per output sample of the last block
        Delay trajDelay;                    // ... through the same delay as the audio (pad)
        double gHist[3] {}, rHist[3] {};    // the cell's small-signal gain and its residual, two samples back to now
        double v66f = 0.0, lp1 = 0.0, lp2 = 0.0;   // C22 as the gate sees it (band-limited), and its filter
        double vdPrev = 0.0;
        double inFlux = 0.0, outFlux = 0.0, inHyst = 0.0, outHyst = 0.0;
        double inHystLp = 0.0, outHystLp = 0.0;   // the hysteresis terms' slow part (a core's remanence passes no DC)
        OnePole inHp;
        ScHighPass scHp, scHpRes;   // the sidechain high-pass (at the sub-step rate): on the input, on the cell's residual
        OnePole lineResHp;   // the line amplifier's distortion residual: no DC or sub-audio drift
        OnePole cellResHp;   // ... and the FET cell's
        AdaaCurve::State pre, line;
        Delay pad;
        // INPUT and OUTPUT move through two one-pole stages in dB (no corner where a move starts or ends, so
        // turning one right down fades out without a click)
        double inDb = -24.0, outDb = -20.0, inDb1 = -24.0, outDb1 = -20.0;
        double inTarget = -24.0, outTarget = -20.0;
        int ratio = 0, ratioFrom = 0;     // a change of ratio glides from the old buttons over 20 ms
        double ratioMix = 1.0;              // 0 = all ratioFrom, 1 = all ratio
        double attack = 3.0, release = 7.0;
        bool attackOff = false;
    };

    double h (double v) const noexcept;
    double hd (double v) const noexcept;                 // dh/dv
    double restGain (double vg) const noexcept;          // small-signal gain of the cell at a gate voltage
    double solveCell (double vth, double vg, double start) const noexcept;
    Bias solveBias (double pos, bool allIn) const noexcept;
    void calibrate();

    M1176Tuning tune;
    double rate = 88200.0;
    int factor = 1;
    std::array<Chan, 2> ch;
    Bias bias, biasAll;
    double qbiasPos = 0.3, wCal = -1.37, aRestCal = 1.0;
    double meterSlope = 1.0;   // the meter's fall in deflection (1 = 0 VU) per volt on C22
    double lpB0 = 1.0, lpB1 = 0.0, lpB2 = 0.0, lpA1 = 0.0, lpA2 = 0.0;   // gate low-pass at the sub-step rate
    static constexpr int kHalf = 8;            // the reconstruction filter's half length (taps each side)
    static constexpr int kMaxSub = 8;
    double interpW[kMaxSub][2 * kHalf] {};     // its weights for each sub-step, over samples p-kHalf .. p+kHalf-1
    int bufCap = 0;                            // samples the look-ahead buffers hold
    int steps = 3;                             // sub-steps per sample now
    double gateNow = 0.75;                     // the gate's share as it glides to a new R86 setting
    void ensureBuffers (int maxBlock);
    float trimSet = -1.0f, qbiasSet = -1.0f;   // the trims as last applied (DistTrim, QBias)
    AdaaCurve preCurve, lineCurve;
    bool curvesBuilt = false;
    bool linked = true, extKey = false;
    float scHpfHz = 0.0f;
    std::array<float, 2> grDb {}, cellGrDb {};
    int rampSteps = 1;
    double glideK = 0.001;
};

} // namespace cc
