// Complete Compressor — the LA3A (UREI / Teletronix LA-3A leveling amplifier)
//
// The circuit, stage by stage (UREI schematic C/1186 rev E, the UREI manual; Tools/la3a/NOTES.md):
//   rear GAIN switch (30 dB: a 20 dB H pad in; 50 dB: out) -> input transformer (600 ohm to a high-impedance
//   winding, loaded by R2 39k) -> optical attenuator: R1 68k in series (C15 100 pF across it), the T4B's
//   photocell across the output, loaded by the GAIN and PEAK REDUCTION pots (100k each); COMPRESS/LIMIT
//   shorts or keeps R3 1.3k between the PEAK REDUCTION pot's node and the cell's -> GAIN pot -> a solid-state
//   amplifier (2N5089 pair, 2N5087s, a 2N3053 / 2N4037 complementary output on one +27 V rail, heavy overall
//   feedback) -> output transformer.
//   Sidechain (after the attenuator: a feedback leveler, as the LA-2A): PEAK REDUCTION pot -> C6 into Q7
//   (2N5089; the rear HF contour, R28 with R29 and C7, in its emitter) -> Q8 follower -> the lamp driver
//   (Q10, with the 2N3053 / 2N4037 followers; R37 and C13 feedback) -> a step-up autotransformer -> the
//   T4B's electroluminescent panel.
//   T4B: the same cell as the LA-2A's (UREI used one part in both): the panel's light lowers the photocell;
//   the photocell's own physics gives the attack and the two-stage release. The LA-3A's driver swings the
//   panel harder than the LA-2A's 6AQ5, so a big peak lights it more and is caught sooner.
#pragma once

#include "../engine/Dsp.h"
#include "../engine/Model.h"

namespace cc
{
namespace la3a
{
    /** ModelParams indices. */
    enum Param : int
    {
        PeakReduction = 0,   // 0..100
        Gain = 1,            // 0..100
        Mode = 2,            // 0 = COMPRESS, 1 = LIMIT
        Range = 3,           // the rear GAIN switch: 0 = 30 dB (the pad in), 1 = 50 dB
        HfContour = 4,       // the rear HF contour (R28): 0 = flat .. 100 % (about 10 dB more reduction at 15 kHz)
        NumParams = 5
    };

    inline ModelParams defaults()
    {
        ModelParams p {};
        p[PeakReduction] = 40.0f; p[Gain] = 40.0f; p[Mode] = 0.0f; p[Range] = 0.0f; p[HfContour] = 0.0f;
        return p;
    }
} // namespace la3a

/** Everything fitted or chosen about the unit (see the .cpp and Tools/la3a/NOTES.md for where each comes from). */
struct La3aTuning
{
    // transformers: DC blocking only (no phase), core saturation and hysteresis as the LA2A's; output roll-off
    // (magnitude only)
    double inHpHz = 0.1, inSat = 0.004, inHystV = 4.0e-4, inHystW = 0.02;
    double outSat = 0.004, outHystV = 1.0e-3, outHystW = 0.02, outLpHz = 40000.0, outLpQ = 0.71;
    // input: the pad (dB, at 30 dB), the input transformer's step-up, the source driving it (ohm), its
    // winding resistances (ohm) and R2
    double padDb = 20.0, t1Ratio = 10.0, rSource = 50.0, t1Dcr = 40.0, t1DcrSec = 900.0, r2 = 39000.0;
    // attenuator (ohm, farad)
    double rSeries = 68000.0, c15 = 100.0e-12, rLimit = 2933.0, rGainPot = 100000.0, rPrPot = 100000.0, rDark = 4.0e6;
    // amplifier: closed-loop gain, its swing above and below the half-supply point (V peak), knee, second
    // harmonic; output transformer ratio and the unit's output resistance into 600 ohm (damping factor 8)
    double ampGain = 51.2, ampClipPos = 13.0, ampClipNeg = 11.5, ampKnee = 12.0, ampH2 = 0.0;
    double t2Ratio = 2.2, rOut = 75.0, rLoad = 600.0;
    // sidechain: C6's corner (Hz), the lamp driver's C13 shelf (Hz) and its open-loop limit (dB above the
    // closed loop), the gain from the PEAK REDUCTION wiper to the panel (dB), the panel's peak drive (V) at
    // the driver's top swing, the bottom swing against it, the driver's knee
    double c6Hz = 56.0, c13Hz = 72.0, drvOpenLoopDb = 24.0, scGainDb = 48.29, drvClipV = 145.0, drvAsym = 0.92, drvKnee = 6.0;
    // HF contour network: R28 (the pot), R29, C7
    double r28 = 10000.0, r29 = 1500.0, c7 = 4.7e-9;
    // panel + photocell (the LA2A's fitted T4: the same part)
    double elTau = 5.089e-05, kCell = 0.00033124, q = 1.69387;
    double tauAttack = 0.00466, tauFast = 0.03599, memShare = 0.51626, tauCharge = 11.5955, tauSlow = 0.8000, history = 3.6140;
    // pot laws (audio taper: (b^p - 1) / (b - 1))
    double gainTaper = 81.0, prTaper = 138.480;

    static constexpr int kCount = 50;
    double* data() noexcept { return &inHpHz; }
    const double* data() const noexcept { return &inHpHz; }
};
static_assert (sizeof (La3aTuning) == La3aTuning::kCount * sizeof (double), "La3aTuning must be plain doubles");

class La3a final : public Model
{
public:
    La3a();

    void prepare (double rate, int factor, int quality, int maxBlock) override;
    void prepareAll (double sessionRate, int maxSessionBlock) override;
    void reset() override;
    void setParams (const StereoParams&, const SharedParams&) override;
    void process (float* const* io, const float* const* key, int numCh, int n) noexcept override;
    float gainReductionDb (int c) const noexcept override { return grDb[c & 1]; }
    float staticGainDb (int ch) const noexcept override;
    const float* staticTrajectory (int c) const noexcept override { return ch[c & 1].traj.data(); }

    /** Overrides the constants (fitting and tests). Takes effect at once. */
    void setTuning (const La3aTuning& t);
    const La3aTuning& tuning() const noexcept { return tune; }

    static double taper (double p01, double base) noexcept
    {
        p01 = std::clamp (p01, 0.0, 1.0);
        return (std::pow (base, p01) - 1.0) / (base - 1.0);
    }

private:
    struct Cell
    {
        double gFast = 0.0, gMem = 0.0;
        void reset() { gFast = gMem = 0.0; }
    };
    struct Chan
    {
        OnePole inHp;
        ScHighPass scHp;                   // the plug-in's sidechain high-pass
        OnePole c6;                        // C6 into Q7: the detector's own high-pass
        double hfZ = 0.0, drvZ = 0.0;      // the HF contour's and C13's first-order sections (state)
        OnePole ampResHp;                  // the amplifier's distortion residual: no DC or sub-audio drift
        BlockFirFilter outFir, xsFir;      // the output transformer's roll-off; C15's GR-dependent lift
        Delay padOut, kDelay;              // the rest of the model's delay; C15's weight, delayed to the FIRs
        std::vector<float> traj, gOut, xs, kNow;
        Delay trajDelay;
        double gOutPrev = 1.0;
        double inFlux = 0.0, outFlux = 0.0, light = 0.0;
        double inHyst = 0.0, outHyst = 0.0, inHystLp = 0.0, outHystLp = 0.0;
        Biquad lightLp;
        AdaaCurve::State amp, drv;
        double zHist[4] = {};   // the lamp drive's last four samples: it is read in half-sample steps
        double zFa = 0.0;       // the curve's integral at zHist[1]
        void reset();
    };

    void rebuildFilters();
    void updateCell (Cell& c, double light) noexcept;
    /** The attenuator for a cell and switch position: gains from the input transformer's open-circuit
        secondary voltage to the cell's node (out, to the GAIN pot) and to the PEAK REDUCTION pot's (tap), and
        the load the cell's node sees (ohm, for C15). */
    void dividerGains (const Cell& c, double limitAmount, double& out, double& tap, double& zLoad) const noexcept;
    /** C15's lift at 15 kHz over the low-frequency gain, minus one, for a load on the attenuator. */
    double c15Excess (double zLoad) const noexcept;
    void updateNominal() noexcept;
    double sourceGain() const noexcept;   // input terminals to the transformer's loaded secondary (open circuit)
    double sourceOhms() const noexcept;   // ... and that secondary's resistance

    La3aTuning tune;
    double rate = 96000.0;
    int ctrlEvery = 4, factor = 2, quality = 1, maxBlock = 1024, capBlock = 0, firDelay = 16;
    struct FirDesign { double rate = 0.0; int delay = 0; std::vector<float> out, xs; };
    FirDesign firCache[4];
    // the cell runs every sample (its attack and release switch with the light's ripple: stepped at the control
    // rate, that switching folded the ripple's harmonics down to a few tens of Hz); the divider takes its
    // conductance averaged over each control step
    double condAcc[2][2] = {};
    Cell cellRun[2];

    double prTarget[2] = {}, gainTarget[2] = {}, hfTarget = 0.0;
    double prGain[2] = {}, smoothK = 0.001;
    // GAIN (and the rear switch) move through two one-pole stages in dB: no corner where a move starts or
    // ends, even one of 100 dB, so turning GAIN right down fades out without a click
    double gainDb[2] = {}, gainDb1[2] = {}, gainDbTarget[2] = {}, ampGain[2] = { 1.0, 1.0 }, glideK = 0.001;
    double padDb1 = -20.0, padDbNow = -20.0;
    double limitAmt[2] = {}, limitTarget[2] = {};
    bool limit[2] = { false, false }, range50 = false, linked = true, extKey = false;
    float scHpfHz = 0.0f;
    double hfBuilt = -1.0;
    double hfB0 = 1.0, hfB1 = 0.0, hfA1 = 0.0;      // the HF contour section's coefficients
    double drvB0 = 1.0, drvB1 = 0.0, drvA1 = 0.0;   // C13's
    double padGain = 0.1, padNow = 0.1;

    Chan ch[2];
    Cell cell[2];
    double gOut[2] = { 1.0, 1.0 }, gTap[2] = { 1.0, 1.0 }, dOut[2] = {}, dTap[2] = {};
    double nomNow[2] = { 1.0, 1.0 }, dNom[2] = {};
    double xsNow[2] = {}, dXs[2] = {};              // C15's GR-dependent lift weight, per sample
    int ctrlCount = 0;
    double aEl = 0.0, aAtt = 0.0, aFast = 0.0, aCharge = 0.0, slowPerStep = 0.0;
    double nominalOut[2] = { 1.0, 1.0 }, nominalTap = 1.0, darkExcess = 0.0;
    float grDb[2] = {};
    AdaaCurve ampCurve, drvPower;
    bool curvesBuilt = false;
};

} // namespace cc
