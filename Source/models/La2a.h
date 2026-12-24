// Complete Compressor — the LA2A (Teletronix LA-2A leveling amplifier)
//
// The circuit, stage by stage (Teletronix schematic and manual):
//   input transformer -> T4 attenuator: 68k in series, the photocell across the output (with the 100k gain
//   pot and 2.2M), plus 2.7k that the COMPRESS/LIMIT switch shorts in COMPRESS
//   -> GAIN pot -> two 12AX7 stages and a 12BH7 follower with about 20 dB of overall feedback
//   -> output transformer.
//   Sidechain: taken inside the attenuator (after the gain reduction: a feedback compressor; in LIMIT from
//   above the 2.7k, so it also hears some of the uncompressed signal) -> PEAK REDUCTION pot -> 12AX7 with
//   high-frequency emphasis (the R37 trim) -> 6AQ5 driver -> the T4's electroluminescent panel.
//   T4: the panel's light lowers the photoresistor; the photoresistor's own physics gives the ~10 ms attack
//   and the two-stage release (half in ~60 ms, the rest over seconds, slower after long or heavy reduction).
#pragma once

#include "../engine/Dsp.h"
#include "../engine/Model.h"
#include "TubeAmp.h"

namespace cc
{
namespace la2a
{
    /** ModelParams indices. */
    enum Param : int
    {
        PeakReduction = 0,   // 0..100
        Gain = 1,            // 0..100
        Mode = 2,            // 0 = COMPRESS, 1 = LIMIT
        Voice = 3,           // 0 = VINTAGE, 1 = REISSUE
        HfEmphasis = 4,      // 0..100 % (the rear R37 trim)
        NumParams = 5
    };

    inline ModelParams defaults()
    {
        ModelParams p {};
        p[PeakReduction] = 45.0f; p[Gain] = 30.0f; p[Mode] = 0.0f; p[Voice] = 0.0f; p[HfEmphasis] = 50.0f;
        return p;
    }
} // namespace la2a

/** Everything fitted or chosen about the unit. The reissue values are fitted to recordings of a real
    LA-2A (Tools/fit_la2a.py); the vintage voice changes a few of them (La2a::tuningFor). */
struct La2aTuning
{
    // transformers: low-frequency corner (Hz), flux saturation (cubic, at 1 V-second normalised flux)
    // transformers: DC blocking only, far below the audio band (their real low-frequency roll-off and its
    // phase are left out: no phase is modelled; what's left is under 1 degree at 20 Hz), core
    // saturation, and hysteresis (volts of error at the core's coercive force; the switching width in
    // units of the reference flux). Output: the top end of the reissue as measured in the SignalTrain
    // recordings (+0.3 dB at 10 kHz, +0.6 dB at 15 kHz, +0.7 dB at 18 kHz: a damped resonance), magnitude only.
    double inHpHz = 0.1, inSat = 0.004, inHystV = 4.0e-4, inHystW = 0.02;
    double outHpHz = 0.2 /* unused: kept for the tuning layout */, outSat = 0.004, outHystV = 1.0e-3, outHystW = 0.02, outLpHz = 30600.0, outLpQ = 0.91;
    // attenuator (ohms)
    double rSeries = 68000.0, rLimit = 2700.0, rParallel = 95652.0 /* 100k || 2.2M */, rDark = 4.0e6;
    // audio amplifier: maximum gain (GAIN fully up), second-harmonic factor, clip level (volts peak)
    // the amplifier itself is solved from its circuit (TubeAmp: 40 dB through the unit at GAIN 100, 0.22 %
    // THD, mostly 2nd, at +10 dBu out); these are kept for the fitting tools' layout only
    double ampMaxGain = 171.0, ampH2 = 0.016, ampClipV = 11.0, ampKnee = 6.0;
    // sidechain: gain (dB) from the PEAK REDUCTION pot to the panel, HF emphasis at 50 % (dB) and its corner,
    // the 6AQ5's swing (volts peak) and how hard it limits
    double scGainDb = 64.312, hfEmphasisDb = 4.0, hfEmphasisHz = 2500.0, drvClipV = 217.687, drvKnee = 2.0;
    // panel + photoresistor: light smoothing (s), conductance law G = kCell * (light / 100 V^2)^q (siemens)
    double elTau = 5.089e-05, kCell = 0.00033124, q = 1.69387;
    // photoresistor dynamics (s): attack, fast release, memory share, memory charge, slow release, history
    double tauAttack = 0.00466, tauFast = 0.03599, memShare = 0.51626, tauCharge = 11.5955,
           tauSlow = 0.8000, history = 3.6140;
    // pot laws (audio taper: (b^p - 1) / (b - 1))
    double gainTaper = 81.0, prTaper = 138.480;

    // The sidechain and photoresistor values above are fitted (Tools/fit/fit_la2a.py) to the SignalTrain
    // recordings of a UA Teletronix LA-2A reissue: 55 settings of PEAK REDUCTION in COMPRESS and LIMIT,
    // 0.99 dB rms level error over 110 programme excerpts, with the published release kept in
    // (half in 40-90 ms, the rest over 0.5-5 s, longer after long compression). The recordings' digital level
    // is taken at this plugin's default calibration (0 VU = -18 dBFS), so at that setting the plugin answers
    // a given digital level as the recorded unit did.

    static constexpr int kCount = 34;
    double* data() noexcept { return &inHpHz; }
    const double* data() const noexcept { return &inHpHz; }
};
static_assert (sizeof (La2aTuning) == La2aTuning::kCount * sizeof (double), "La2aTuning must be plain doubles");

class La2a final : public Model
{
public:
    La2a();

    void prepare (double rate, int factor, int quality, int maxBlock) override;
    void prepareAll (double sessionRate, int maxSessionBlock) override;
    void reset() override;
    void setParams (const StereoParams&, const SharedParams&) override;
    void process (float* const* io, const float* const* key, int numCh, int n) noexcept override;
    float gainReductionDb (int c) const noexcept override { return grDb[c & 1]; }
    float staticGainDb (int ch) const noexcept override;
    const float* staticTrajectory (int c) const noexcept override { return ch[c & 1].traj.data(); }

    /** The constants for a voice (0 vintage, 1 reissue). */
    static La2aTuning tuningFor (int voice);
    /** Overrides the constants (fitting and tests). Takes effect at once. */
    void setTuning (const La2aTuning& t);
    const La2aTuning& tuning() const noexcept { return tune; }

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
        OnePole inHp, hf;
        ScHighPass scHp;   // the sidechain high-pass
        OnePole resHp;   // the amplifier's distortion residual: no DC or sub-audio drift reaches the output
        BlockFirFilter outLp;
        // the amplifier's clipping runs 4x or 8x faster again (two or three half-band stages), so a GAIN
        // driven into clipping stays clean; pad makes the stages' delay a whole number of samples. These
        // run a block at a time.
        BlockUp up[3];
        BlockDown dn[3];
        Delay pad, padOut;
        std::vector<float> w, stage[3];   // the amplifier's input, then each stage's faster signal
        std::vector<float> traj;          // static gain (dB) per output sample of the last block
        Delay trajDelay;                  // the static gain at the GAIN pot, delayed as the audio is
        Delay gainAtOut;                  // GAIN (linear), delayed to the output transformer
        std::vector<float> gOut;          // ... per sample of the block
        Delay gainAtAmp;                  // GAIN (linear), delayed to where the amplifier's curve runs
        std::vector<float> gAmp;          // ... per sample of the block
        double gAmpPrev = 1.0, gOutPrev = 1.0, gInPrev = 1.0;   // GAIN as each of those last saw it
        double inFlux = 0.0, outFlux = 0.0, light = 0.0;
        double inHyst = 0.0, outHyst = 0.0;   // the cores' hysteresis (fraction of the coercive force)
        double inHystLp = 0.0, outHystLp = 0.0;   // the hysteresis terms' slow part (a core's remanence passes no DC)
        double shift = 0.0;                   // bias shift at the second stage's grid (V)
        double sagI1 = 0.0, sagI = 0.0;       // supply current above idle, through the supply's two filter sections (A)
        TubeAmp::State tube;                  // the amplifier's curve (ADAA) and operating point
        TubeAmp::State tubeOld;               // after a voice change: the other amplifier, faded out
        int fadeLeft = 0, fadeLen = 0;        // the fade, in samples at the amplifier's rate
        Biquad lightLp;   // the panel and cell can't follow audio-rate flicker: keeps it out of the control rate
        AdaaCurve::State amp, drv;
        double zHist[4] = {};   // the panel drive's last four samples: it is read in half-sample steps
        double zFa = 0.0;       // the curve's integral at zHist[1]
        float scState = 0.0f;
        void reset();
    };

    void rebuildFilters (bool full);
    void updateCell (Cell& c, double light) noexcept;
    void dividerGains (const Cell& c, double limitAmount, double& out, double& tap) const noexcept;
    void updateNominal() noexcept;

    La2aTuning tunes[2];      // vintage, reissue
    La2aTuning tune;          // the one in use
    int voice = 0, oldVoice = 0;
    bool tuningLocked = false;
    double rate = 96000.0;
    int ctrlEvery = 4, factor = 2, quality = 1, maxBlock = 1024;
    std::vector<float> outTaps[2];   // each voice's output roll-off at the rate in use
    // the roll-off designed for each rate the model can run at (prepareAll), so prepare designs nothing
    struct FirDesign { double rate = 0.0; int delay = 0; std::vector<float> taps[2]; };
    FirDesign firCache[4];
    int capBlock = 0;                // the buffers' size: the largest block at any quality
    // the cell runs every sample (its attack and release switch with the light's ripple: stepped at the control
    // rate, that switching folded the ripple's harmonics down to a few tens of Hz); the divider takes its
    // conductance averaged over each control step
    double condAcc[2][2] = {};
    Cell cellRun[2];
    int ampStages = 2;      // the amplifier's own extra oversampling: 0, 2 (4x) or 3 (8x) half-band stages

    // controls (targets and smoothed values)
    double prTarget[2] = {}, gainTarget[2] = {}, hfTarget = 0.5;
    double prGain[2] = {}, smoothK = 0.001;
    // GAIN moves through two one-pole stages in dB: no corner where a move starts or ends, even one of 100 dB,
    // so turning GAIN right down fades out without a click
    double gainDb[2] = {}, gainDb1[2] = {}, gainDbTarget[2] = {}, ampGain[2] = { 1.0, 1.0 }, glideK = 0.001;
    // COMPRESS / LIMIT: how much of the 2.7k the sidechain sits above (0 compress, 1 limit), moved over
    // 20 ms so the switch doesn't click
    double limitAmt[2] = {}, limitTarget[2] = {};
    bool limit[2] = { false, false }, linked = true, extKey = false;
    float scHpfHz = 0.0f;
    double hfBuilt = -1.0;

    Chan ch[2];
    Cell cell[2];
    double gOut[2] = { 1.0, 1.0 }, gTap[2] = { 1.0, 1.0 }, dOut[2] = {}, dTap[2] = {};
    double nomNow[2] = { 1.0, 1.0 }, dNom[2] = {};   // the dark divider's gain as the LIMIT switch moves (static gain)
    int ctrlCount = 0;
    double aEl = 0.0, aAtt = 0.0, aFast = 0.0, aCharge = 0.0, slowPerStep = 0.0;
    double nominalOut[2] = { 1.0, 1.0 }, nominalTap = 1.0;
    float grDb[2] = {};
    TubeAmp tubes[2];   // vintage (older, softer tubes) and reissue amplifiers
    AdaaCurve drvPower;
    std::vector<float> opSupply, opSupply2;   // per sample, per channel: the amplifier's supply (sag)
    bool curvesBuilt = false;
};

} // namespace cc
