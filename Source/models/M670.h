// Complete Compressor — the 670 (Fairchild 670 stereo limiter, one channel per side)
//
// Rein Narma's feedback limiter, from Fairchild's 1959 manual and schematic (A-96039) and Raffensperger's DAFx-12
// paper on it (Tools/670/NOTES.md has the sources and every derivation):
//   INPUT GAIN (a 600 ohm bridged-T, twenty 1 dB steps) -> T101, centre-tapped, R101 / R102 terminating its two
//   primaries -> the grids of eight 6386 sections in push-pull (four in parallel per side: V101-V104), their
//   grids biased at -7.2 V through T101's centre tap, which also carries the control voltage. The 6386 is a
//   remote-cutoff triode: its plate current falls off slowly with grid voltage, so its gain does too. Each side's
//   cathodes go to the balance network through R103 / R104 (680 ohm), C101 (4 uF) across them: the signal is
//   bypassed, the control voltage (common to both sides) is not, so the standing current only moves as far as
//   the cathode feedback lets it, and what moves cancels in T102's centre-tapped primary.
//   Sidechain (fed from T102's secondary: a feedback limiter): pad -> T103 -> AC THRESHOLD (the front knob: a
//   dual 100k with 24k from its centre tap to ground) -> V105, a 12AX7 pair biased past cutoff by the DC
//   THRESHOLD (a screwdriver adjustment inside) -> V106 12BH7 -> V107 / V108 6973 push-pull into T104 -> a
//   germanium bridge -> the TIME CONSTANT network (S102, six positions: two have a second, slower path that only
//   charges when the limiting goes on), whose voltage is the control voltage.
#pragma once

#include "../engine/Dsp.h"
#include "../engine/Model.h"

namespace cc
{
namespace m670
{
    /** ModelParams indices. */
    enum Param : int
    {
        Input = 0,          // INPUT GAIN position, 1..21 (21 = no attenuation, 1 = -20 dB)
        Threshold = 1,      // (AC) THRESHOLD, 0..10 (0 = no limiting)
        TimeConst = 2,      // TIME CONSTANT position, 1..6
        DcThreshold = 3,    // DC THRESHOLD, 0..10 (more = limiting from lower levels); the factory's by default
        NumParams = 4
    };

    inline constexpr int kInputSteps = 21, kTimeSteps = 6;
    inline constexpr float kFactoryDc = 5.0f;

    /** INPUT GAIN, dB at a position. */
    inline float inputDb (int pos) noexcept { return (float) (std::clamp (pos, 1, kInputSteps) - kInputSteps); }

    /** The manual's attack (ms) and release (s, from 10 dB of limiting) per TIME CONSTANT position; positions 5
        and 6 release in two stages (single peaks, then programme that stays loud). */
    inline constexpr float kAttackMs[kTimeSteps] = { 0.2f, 0.2f, 0.4f, 0.4f, 0.4f, 0.2f };
    inline constexpr float kReleaseS[kTimeSteps] = { 0.3f, 0.8f, 2.0f, 5.0f, 2.0f, 0.3f };
    inline constexpr float kReleaseSlowS[kTimeSteps] = { 0.0f, 0.0f, 0.0f, 0.0f, 10.0f, 25.0f };

    inline ModelParams defaults()
    {
        ModelParams p {};
        p[Input] = 11.0f; p[Threshold] = 5.0f; p[TimeConst] = 3.0f; p[DcThreshold] = kFactoryDc;
        return p;
    }
} // namespace m670

/** Everything fitted or chosen about the unit (see the .cpp and Tools/670/NOTES.md for where each comes from). */
struct M670Tuning
{
    // the 6386, a remote-cutoff triode, as up to six triodes in parallel of different amplification factor,
    // fitted to its plate characteristics and to Fairchild's IM against limiting (Tools/670/NOTES.md):
    // Ia = sum w_k (s ln(1 + exp((Vgk + Vak / mu_k) / s)))^ex  (A, V)
    double tw1 = 2.46403e-5, tw2 = 5.10737e-5, tw3 = 5.70344e-6, tw4 = 2.72692e-4, tw5 = 1.40811e-4, tw6 = 0.0;
    double tmu1 = 4.5866, tmu2 = 7.42198, tmu3 = 28.6575, tmu4 = 16.2351, tmu5 = 26.7015, tmu6 = 10.0, ts = 4.4477, tex = 1.46627;
    // the push-pull stage: sections per side, cathode resistance per side (R103 + half R105) and the balance
    // network's voltage, the grid bias, the plate supply, C101, how far the two sides differ (fraction)
    double nSec = 4.0, rk = 705.0, vBal = -3.1, vBias = -7.2, bPlus = 230.0, cByp = 4.0e-6, imbalance = 0.004;
    // T101: grid volts (each grid) per volt at the input terminals (so that unity gain is about 10 dB down on
    // INPUT GAIN, the manual's set-up); T102 (Triad HS-52, 20k : 600): plate-to-plate over secondary, the load (a
    // bridging input), the sidechain's input, the loss across the primary, its inductance
    double inRatio = 1.672, outRatio = 5.774, rLoad = 10000.0, rSc = 1000.0, rCore = 1.0e9, lm = 300.0;
    // grid current when a grid swings past its cathode (volts: where it starts and how soft, and the share of
    // the excess the secondary's resistance drops)
    double gridV0 = 0.3, gridW = 0.25, gridDrop = 0.95;
    // the sidechain: volts at V105's grids per output volt (AC THRESHOLD full), the 12AX7 pair's turn-on
    // softness (V), the gain to T104's secondary and its swing, the bridge (germanium: drop, sharpness), the
    // driver's output resistance, its most current; the DC THRESHOLD's range (volts of back-off, full CCW to CW)
    double scK = 8.745, scW = 2.959, scAv = 8.4, scClip = 100.0, dVd = 0.3, dLambda = 10.0, rOut = 160.0, iMax = 0.5;
    double phiCcw = 28.84, phiCw = 0.302;
    double acTapR = 24000.0, acPotR = 100000.0;
    // the transformers' cores (as the other models') and the response (magnitude only)
    double inHpHz = 0.1, inSat = 0.002, inHystV = 2.0e-4, inHystW = 0.02;
    double outSat = 0.004, outHystV = 6.0e-4, outHystW = 0.02, outLpHz = 27000.0, outLpQ = 0.65;

    static constexpr int kCount = 51;
    double* data() noexcept { return &tw1; }
    const double* data() const noexcept { return &tw1; }
};
static_assert (sizeof (M670Tuning) == M670Tuning::kCount * sizeof (double), "M670Tuning must be plain doubles");

class M670 final : public Model
{
public:
    M670();

    void prepare (double rate, int factor, int quality, int maxBlock) override;
    void prepareAll (double sessionRate, int maxSessionBlock) override;
    void reset() override;
    void setParams (const StereoParams&, const SharedParams&) override;
    void process (float* const* io, const float* const* key, int numCh, int n) noexcept override;
    float gainReductionDb (int c) const noexcept override { return grDb[c & 1]; }
    float staticGainDb (int ch) const noexcept override;
    const float* staticTrajectory (int c) const noexcept override { return ch[c & 1].traj.data(); }

    void setTuning (const M670Tuning& t);
    const M670Tuning& tuning() const noexcept { return tune; }

    /** Probes (tests and fitting). */
    double controlVolts (int c) const noexcept { return net[c & 1].v; }
    /** One 6386 section's plate current (A) and its slopes. */
    void tube (double vgk, double vak, double& ia, double& gm, double& ga) const noexcept;
    /** The stage at rest for a control voltage: cathode volts, one section's current, and the gain from one
        grid's swing to the output terminals. */
    void restPoint (double vControl, double& vk, double& ia, double& gain) const noexcept;
    /** The gain from the input terminals to the output, small signal, no limiting, INPUT at a position. */
    double terminalGainDb (int inputPos) const noexcept;
    /** Holds the control voltage (tests: the stage alone, at a fixed gain); negative lets the sidechain work. */
    void forceControl (double volts) noexcept { forced = volts; }
    /** The gain from one grid's swing to the output at a control voltage (small signal). */
    double stageGain (double vControl) const noexcept { return gainAt (vControl); }

private:
    /** The time-constant network: C_T across the bridge with R_T, and up to two slower R + C branches. */
    struct Net
    {
        double v = 0.0, vu = 0.0, vv = 0.0;
        void reset() { v = vu = vv = 0.0; }
    };
    struct NetValues { double ct, rt, ru, cu, rv, cv; };
    static NetValues netValues (int pos) noexcept;

    struct Chan
    {
        OnePole inHp;
        ScHighPass scHp;
        BlockFirFilter outFir;
        Delay padOut, trajDelay;
        std::vector<float> traj;
        double vd = 0.0, vkc = 0.0, vdk = 0.0, iLm = 0.0;      // plate-to-plate, cathodes' mean, their difference, T102's magnetizing
        double inFlux = 0.0, outFlux = 0.0, inHyst = 0.0, outHyst = 0.0, inHystLp = 0.0, outHystLp = 0.0;
        double scDrive = 0.0;                                   // the bridge current, last sample
        double vsHist[3] = {}, vsSub = 0.0;                     // what the sidechain hears: the last three samples, the last sub-step
        double drivePrev = 0.0;                                 // the bridge's drive at the last sub-step
        double vdPrev = 0.0, vkcPrev = 0.0;                     // the stage's solution a sample earlier (the predictor)
        void reset();
    };

    void computeConstants();
    void rebuildFilters();
    double phiAc (double knob) const noexcept;
    double phiDc (double knob) const noexcept;
    double gainAt (double vControl) const noexcept;          // grid swing to output terminals, from the table
    /** Solves the push-pull stage for one sample: grid swing vg (each grid, opposite), control voltage. */
    double stageStep (Chan& s, double vg, double vControl) noexcept;
    /** What reaches the bridge from the sidechain's input (V105 -> T104): its size, volts. */
    double bridgeDrive (double vs, double phiA, double phiD) const noexcept;
    /** The bridge's current into the network over a sub-step in which its drive moved from d0 to d1, averaged
        (first-order antiderivative anti-aliasing: its pulses at the peaks are far narrower than a period of a
        high tone). */
    double bridgeCurrent (double d0, double d1, double vNet) const noexcept;
    // softplus and its antiderivative, tabulated
    std::vector<double> spTab, spIntTab;
    double spX0 = -40.0, spDx = 0.005, spInv = 200.0, siX0 = -40.0, siDx = 0.01, siInv = 100.0, siX1 = 80.0;
    double softplusFast (double x) const noexcept;
    double softplusInt (double x) const noexcept;

    M670Tuning tune;
    double rate = 96000.0, dt = 1.0e-5;
    int factor = 2, quality = 1, maxBlock = 1024, capBlock = 0, outDelay = 8;
    struct FirDesign { double rate = 0.0; int outDelay = 0; std::vector<float> out; };
    FirDesign firCache[4];

    // the tube's law, tabulated: g(x) = (s ln(1 + e^(x / s)))^ex and its slope, on a grid
    std::vector<double> tg, tgd;
    double tW[6] = {}, tImu[6] = {};
    int nTube = 0;
    double tx0 = -60.0, tdx = 0.02, tinv = 50.0;
    // the stage's gain against the control voltage, on a grid
    std::vector<double> gainTable;
    double gainDv = 0.25;
    double vkRest = 0.0, iRest = 0.0, gRest = 1.0, raa = 1.0, restDb = 0.0;
    double forced = -1.0;
    // numerics, not circuit: the bridge and the network run in this many steps per sample, on a parabola through
    // the last three samples of the sidechain's input (the bridge charges C_T in pulses at the signal's peaks,
    // much narrower than a period of a high tone: sampled once a sample, their harmonics fold back onto the
    // gain); the control voltage reaches the grids through a 2nd-order 20 kHz low-pass at the sub-step rate
    int subSteps = 4;
    Biquad::Coeffs ctlLp;
    double ctlZ[2][2] = {}, vGrid[2] = {};

    // controls
    int timePos[2] = { 3, 3 };
    double acKnob[2] = { 5.0, 5.0 }, dcKnob[2] = { 5.0, 5.0 };
    double phiA[2] = {}, phiD[2] = {};                    // as they move (a knob is turned, not stepped)
    double phiATarget[2] = {}, phiDTarget[2] = {}, phiA1[2] = {}, phiD1[2] = {};
    bool linked = true, extKey = false;
    float scHpfHz = 0.0f;
    double inDbTarget[2] = {}, inDb[2] = {}, inDb1[2] = {};
    double inLin[2] = { 1.0, 1.0 };
    double glideK = 0.001;

    Net net[2];
    float grDb[2] = {};
    Chan ch[2];
};

} // namespace cc
