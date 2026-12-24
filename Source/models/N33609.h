// Complete Compressor — the 33609 (Neve 33609, the original "metal knob" unit)
//
// The original 33609 is two 32264-type channels: discrete class A/B amplifiers (BA440) and Marinair / St Ives
// transformers; its later /C, /J and /JD versions keep the circuit and change the amplifier card and the
// transformers. The gain cell and sidechains are from Neve's circuit diagram EX11475 (the 33609/J board, which
// carries the original's circuit) and the /J handbook; the controls and times from the handbook and the unit
// (Tools/33609/NOTES.md has the sources and every derivation):
//   input transformer -> a balanced pad, R48 / R49 (47k each) into R11 (5k6), about 25 dB of loss -> the diode
//   bridge D14 - D17 across R11: a control current through the bridge forward-biases its four diodes, whose
//   resistance across the signal falls as the current rises (a shunt attenuator: like a long-tailed pair, the
//   bridge's signal current is the control current times tanh of the signal over 2 n Vt) -> J109 / BC214
//   followers -> the bridge-driver transformer -> RV1 -> the BA440 amplifier (GAIN MAKE-UP alters its feedback
//   when the compressor is in) -> the output transformer.
//   Compressor sidechain: from RV1 (after the bridge, before the make-up: a feedback design) -> TR2 / TR15 (the
//   THRESHOLD switch sets their gain) -> TR5, conducting on one half-cycle past its reference -> the RATIO
//   network (a zener and diodes: a logarithmic law, scaled per ratio) -> TR8 charging C13 through R31 -> the
//   RECOVERY resistor.
//   Limiter sidechain: from the amplifier's output -> THRESHOLD -> the TR6 / TR10 phase splitter, rectified both
//   ways -> TR11 / TR7 threshold detector and DC amplifier -> TR12 charging C14 through R28 (R30 alongside for
//   FAST).
//   The larger of the two control voltages drives the bridge through the law-correcting network.
#pragma once

#include "../engine/Dsp.h"
#include "../engine/Model.h"

namespace cc
{
namespace n33609
{
    /** ModelParams indices. */
    enum Param : int
    {
        LimThreshold = 0,    // limiter THRESHOLD position, kLimThresholdMin..23: -14 .. +15 dBu in 0.5 dB steps
                             // (the unit's switch is 1..23, +4 .. +15; below +4 is the plug-in's extension)
        LimRecovery = 1,     // limiter RECOVERY position, 1..6 (50, 100, 200, 800 ms, A1, A2)
        LimFast = 2,         // limiter ATTACK: 0 = slow (4 ms), 1 = fast (2 ms)
        LimIn = 3,           // limiter IN
        CompThreshold = 4,   // compressor THRESHOLD position, 1..16 (-20 .. +10 dBu in 2 dB steps)
        CompRatio = 5,       // RATIO position, 1..5 (1.5, 2, 3, 4, 6 : 1)
        CompRecovery = 6,    // compressor RECOVERY position, 1..6 (100, 400, 800, 1500 ms, A1, A2)
        CompGain = 7,        // GAIN MAKE-UP position, 0..10 (0 .. 20 dB in 2 dB steps)
        CompIn = 8,          // compressor IN
        NumParams = 9
    };

    inline constexpr int kLimThresholdSteps = 23, kCompThresholdSteps = 16, kRatioSteps = 5, kRecoverySteps = 6, kGainSteps = 11;
    /** The limiter THRESHOLD's lowest position: -14 dBu (the plug-in's extension; the unit's lowest is +4 dBu,
        position 1, 24 dB above the compressor's lowest, and its limiter listens after the compressor and GAIN,
        so behind a compressor working hard it hardly limits at all). -14 is as low as the circuit's own loop
        stays steady: from -16 dBu, with the slower recoveries, the bridge takes more reduction per control volt
        from a quiet signal than the detector's drive was built for, and it overshoots and hunts. */
    inline constexpr int kLimThresholdMin = -35;
    inline constexpr float kRatio[kRatioSteps] = { 1.5f, 2.0f, 3.0f, 4.0f, 6.0f };
    /** What each RATIO position does (Neve's test: 10 dB more input above the threshold gives 6.5, 5, 3.5, 2.5 and
        1.5 dB more output): the network's own slopes, a little steeper than the panel's numbers at the top. */
    inline constexpr float kRatioEffective[kRatioSteps] = { 1.54f, 2.0f, 2.86f, 4.0f, 6.67f };
    inline constexpr float kLimRecoveryMs[4] = { 50.0f, 100.0f, 200.0f, 800.0f };
    inline constexpr float kCompRecoveryMs[4] = { 100.0f, 400.0f, 800.0f, 1500.0f };
    /** The auto positions: fastest release, and the release after sustained limiting (ms): A1, A2. */
    inline constexpr float kLimAutoMs[2][2] = { { 40.0f, 1500.0f }, { 150.0f, 3000.0f } };
    inline constexpr float kCompAutoMs[2][2] = { { 40.0f, 800.0f }, { 150.0f, 1500.0f } };

    inline float limThresholdDbu (int pos) noexcept { return 4.0f + 0.5f * (float) (std::clamp (pos, kLimThresholdMin, kLimThresholdSteps) - 1); }
    inline float compThresholdDbu (int pos) noexcept { return -20.0f + 2.0f * (float) (std::clamp (pos, 1, kCompThresholdSteps) - 1); }

    inline ModelParams defaults()
    {
        ModelParams p {};
        p[LimThreshold] = 17.0f; p[LimRecovery] = 5.0f; p[LimFast] = 0.0f; p[LimIn] = 0.0f;
        p[CompThreshold] = 10.0f; p[CompRatio] = 2.0f; p[CompRecovery] = 5.0f; p[CompGain] = 0.0f; p[CompIn] = 1.0f;
        return p;
    }
} // namespace n33609

/** Everything fitted or chosen about the unit (see the .cpp and Tools/33609/NOTES.md). */
struct N33609Tuning
{
    // the pad and the bridge: R48 + R49, R11, the diodes (n Vt, bulk resistance, how far D14 and D15 differ: a
    // fraction of n), the largest control current
    double rSeries = 94000.0, rShunt = 5600.0, nVt = 0.155, rBulk = 6.0, mismatch = 0.003, iMax = 0.012, isSat = 2.0e-9;
    // levels: the input transformer's ratio into the pad (with R47's load), the gain after the bridge that makes
    // the unit unity at no make-up (from the buffer to the output terminals)
    double inRatio = 0.5;
    // the BA440: its swing at the output terminals (V peak) and the knee's softness; its small asymmetry
    double ampClip = 25.0, ampKnee = 8.0, ampAsym = 0.03;
    // the law: dB of gain reduction per control volt (the law network makes it close to linear)
    double lawDbPerV = 5.0;
    // limiter: the detector's gain (control volts per volt of peak over threshold, at the terminals' scale), its
    // swing (TR12's emitter, V), R28, R30, C14; the compressor: the ratio network's knee (dB), TR8's swing,
    // R31, C13
    double limGain = 2000.0, limSwing = 20.0, r28 = 1600.0, r30 = 1600.0, c14 = 10.0e-6;
    double compKneeDb = 1.0, compSwing = 20.0, r31 = 560.0, c13 = 10.0e-6, compAttackMs = 3.0;
    // the auto release's second capacitor (as a multiple of the main one)
    double autoCapRatio = 4.0;
    // transformers (as the other models') and the top end (magnitude only)
    double inHpHz = 0.1, inSat = 0.0025, inHystV = 2.5e-4, inHystW = 0.02;
    double outSat = 0.0045, outHystV = 6.0e-4, outHystW = 0.02, outLpHz = 60000.0, outLpQ = 0.71, couplingHz = 0.8;

    static constexpr int kCount = 33;
    double* data() noexcept { return &rSeries; }
    const double* data() const noexcept { return &rSeries; }
};
static_assert (sizeof (N33609Tuning) == N33609Tuning::kCount * sizeof (double), "N33609Tuning must be plain doubles");

class N33609 final : public Model
{
public:
    N33609();

    void prepare (double rate, int factor, int quality, int maxBlock) override;
    void prepareAll (double sessionRate, int maxSessionBlock) override;
    void reset() override;
    void setParams (const StereoParams&, const SharedParams&) override;
    void process (float* const* io, const float* const* key, int numCh, int n) noexcept override;
    float gainReductionDb (int c) const noexcept override { return grDb[c & 1]; }
    float staticGainDb (int ch) const noexcept override;
    const float* staticTrajectory (int c) const noexcept override { return ch[c & 1].traj.data(); }

    void setTuning (const N33609Tuning& t);
    const N33609Tuning& tuning() const noexcept { return tune; }

    /** Probes. */
    double controlVolts (int c) const noexcept { return std::max (lim[c & 1].v, comp[c & 1].v); }
    /** The bridge's control current for a gain reduction (dB), and the reduction a current gives (small signal). */
    double currentFor (double grDb) const noexcept;
    double reductionFor (double amps) const noexcept;

private:
    /** A sidechain's storage capacitor and, on the auto positions, the second one behind it. */
    struct Store
    {
        double v = 0.0, vb = 0.0, dPrev = 0.0;
        void reset() { v = vb = dPrev = 0.0; }
    };

    struct Chan
    {
        OnePole inHp, couple, ampResHp;
        ScHighPass scHp;
        BlockFirFilter outFir;
        Delay padOut, trajDelay;
        std::vector<float> traj;
        double p = 0.0, pPrev = 0.0;         // the bridge's current split (its solution), and a sample earlier
        double inFlux = 0.0, outFlux = 0.0, inHyst = 0.0, outHyst = 0.0, inHystLp = 0.0, outHystLp = 0.0;
        double gOutPrev = 1.0;
        double compSig = 0.0, limSig = 0.0;  // what each sidechain hears, this sample
        double compHist[6] = {}, limHist[6] = {};   // ... and the last six samples of each
        double limPrev = 0.0;                       // the limiter's input at the last sub-step
        AdaaCurve::State amp;
        void reset();
    };

    void rebuildFilters();
    void computeConstants();
    /** Solves the pad and bridge for the source voltage v (differential, at the pad) and control current i;
        returns the voltage across the bridge. */
    double bridgeSolve (double v, double i, double& p) const noexcept;
    /** The bridge's voltage for a split p at current i, the pad's input that gives it, and the antiderivative of
        the bridge's voltage in that input (for first-order ADAA of the bridge's nonlinearity). */
    void bridgeAt (double p, double i, double& vd, double& v, double& integral) const noexcept;
    double currentAt (double vControl) const noexcept;
    // softplus and its antiderivative, tabulated (the one-way charge's junction)
    std::vector<double> spTab, spIntTab;
    static constexpr double kSpX0 = -40.0, kSpDx = 0.005, kSiX0 = -40.0, kSiDx = 0.01, kSiX1 = 80.0;
    double softplusFast (double x) const noexcept;
    double softplusInt (double x) const noexcept;
    void stepStore (Store& s, double drive, double rCharge, double cMain, double tauRelease, double tauFast, bool autoMode) noexcept;

    N33609Tuning tune;
    double rate = 96000.0, dt = 1.0e-5;
    int factor = 2, quality = 1, maxBlock = 1024, capBlock = 0, outDelay = 8;
    struct FirDesign { double rate = 0.0; int outDelay = 0; std::vector<float> out; };
    FirDesign firCache[4];
    AdaaCurve ampCurve;
    bool curvesBuilt = false;

    // derived: the pad's loss at rest, the gain after the bridge (unity overall), the current law table
    double padRest = 0.056, postGain = 1.0;
    std::vector<double> lawTable;
    double lawDv = 0.01;

    // controls
    int limRec[2] = { 5, 5 }, compRec[2] = { 5, 5 }, ratioPos[2] = { 2, 2 };
    bool limFast[2] = {}, limIn[2] = {}, compIn[2] = { true, true };
    double limThr[2] = { 10.0, 10.0 }, compThr[2] = { -2.0, -2.0 };
    bool linked = true, extKey = false;
    float scHpfHz = 0.0f;
    double gainDbTarget[2] = {}, gainDb[2] = {}, gainDb1[2] = {};
    double gainLin[2] = { 1.0, 1.0 };
    // the switches as they move (two 5 ms stages, so nothing jumps): the thresholds in dB, the ratio's slope, and
    // how far each section's IN is engaged
    double cThrG[2][2] = {}, lThrG[2][2] = {}, ratioG[2][2] = {}, compOnG[2][2] = {}, limOnG[2][2] = {};
    double glideK = 0.001;

    Store lim[2], comp[2];
    // numerics, not circuit: the sidechains run in this many steps per sample, on a quintic through the last six
    // samples of what they hear (centred, two samples late: a short interpolator's images would beat against the
    // signal in the rectifiers) (the limiter's rectifier and the threshold detectors switch sharply at the
    // peaks: sampled once a sample, their pulses' harmonics fold back onto the gain); the control voltage reaches
    // the bridge through a 2nd-order 8 kHz low-pass at the sub-step rate (TR1 and the law network into the bridge)
    int subSteps = 3;
    double interpW[8][6] = {};
    // the limiter's detector over a sub-step in kFine pieces while it conducts (the signal near its threshold):
    // the points inside each sub-step, on the same quintic
    static constexpr int kFine = 4;
    double interpWF[8 * kFine][6] = {};
    Biquad::Coeffs ctlLp, drvLp;
    double ctlZ[2][2] = {}, vBridge[2] = {};
    double limDrvZ[2][2] = {}, compDrvZ[2][2] = {};   // the detectors' DC amplifiers' bandwidth (C24 and friends)
    float grDb[2] = {};
    Chan ch[2];
};

} // namespace cc
