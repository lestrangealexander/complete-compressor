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
        p[PeakReduction] = 45.0f; p[Gain] = 40.0f; p[Mode] = 0.0f; p[Voice] = 0.0f; p[HfEmphasis] = 50.0f;
        return p;
    }
} // namespace la2a

/** Everything fitted or chosen about the unit. The reissue values are fitted to recordings of a real
    LA-2A (Tools/fit_la2a.py); the vintage voice changes a few of them (La2a::tuningFor). */
struct La2aTuning
{
    // transformers: low-frequency corner (Hz), flux saturation (cubic, at 1 V-second normalised flux)
    double inHpHz = 7.0, inSat = 0.004;
    double outHpHz = 9.0, outSat = 0.004, outLpHz = 40000.0, outLpQ = 0.707;
    // attenuator (ohms)
    double rSeries = 68000.0, rLimit = 2700.0, rParallel = 95652.0 /* 100k || 2.2M */, rDark = 4.0e6;
    // audio amplifier: maximum gain (GAIN fully up), second-harmonic factor, clip level (volts peak)
    double ampMaxGain = 66.0, ampH2 = 0.010, ampClipV = 11.0, ampKnee = 6.0;
    // sidechain: gain (dB) from the PEAK REDUCTION pot to the panel, HF emphasis at 50 % (dB) and its corner,
    // the 6AQ5's swing (volts peak) and how hard it limits
    double scGainDb = 47.0, hfEmphasisDb = 4.0, hfEmphasisHz = 2500.0, drvClipV = 160.0, drvKnee = 2.0;
    // panel + photoresistor: light smoothing (s), conductance law G = kCell * (light / 100 V^2)^q (siemens)
    double elTau = 0.0015, kCell = 2.0e-5, q = 0.85;
    // photoresistor dynamics (s): attack, fast release, memory share, memory charge, slow release, history
    double tauAttack = 0.008, tauFast = 0.06, memShare = 0.7, tauCharge = 0.9, tauSlow = 1.6, history = 1.5;
    // pot laws (audio taper: (b^p - 1) / (b - 1))
    double gainTaper = 81.0, prTaper = 81.0;

    static constexpr int kCount = 30;
    double* data() noexcept { return &inHpHz; }
    const double* data() const noexcept { return &inHpHz; }
};
static_assert (sizeof (La2aTuning) == La2aTuning::kCount * sizeof (double), "La2aTuning must be plain doubles");

class La2a final : public Model
{
public:
    La2a();

    void prepare (double rate, int factor, int quality, int maxBlock) override;
    void reset() override;
    void setParams (const StereoParams&, const SharedParams&) override;
    void process (float* const* io, const float* const* key, int numCh, int n) noexcept override;
    float gainReductionDb (int c) const noexcept override { return grDb[c & 1]; }
    float staticGainDb (int ch) const noexcept override;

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
        OnePole inHp, outHp, hpSc1, hpSc2, hf;
        Fir outLp;
        // the amplifier's clipping runs 4x faster again (two half-band stages), so a GAIN driven into
        // clipping stays clean; pad makes the stages' delay a whole number of samples
        UpStage up1, up2;
        DownStage dn1, dn2;
        Delay pad4, padOut;
        double inFlux = 0.0, outFlux = 0.0, light = 0.0;
        AdaaCurve::State amp, drv;
        float scState = 0.0f;
        void reset();
    };

    void rebuildFilters (bool full);
    void updateCell (Cell& c, double light) noexcept;
    void dividerGains (const Cell& c, double limitAmount, double& out, double& tap) const noexcept;
    void updateNominal() noexcept;

    La2aTuning tunes[2];      // vintage, reissue
    La2aTuning tune;          // the one in use
    int voice = 0;
    bool tuningLocked = false;
    double rate = 96000.0;
    int ctrlEvery = 4, factor = 2, quality = 1;
    int ampStages = 2;      // the amplifier's own extra oversampling: 0, 1 (2x) or 2 (4x)

    // controls (targets and smoothed values)
    double prTarget[2] = {}, gainTarget[2] = {}, hfTarget = 0.5;
    double prGain[2] = {}, smoothK = 0.001;
    // GAIN moves along a straight line in dB over 20 ms, the same shape as auto gain's compensation, so with
    // AG on a GAIN move changes the drive but not the level
    double gainDb[2] = {}, gainDbStep[2] = {}, ampGain[2] = { 1.0, 1.0 };
    int gainLeft[2] = {}, gainSteps = 1;
    // COMPRESS / LIMIT: how much of the 2.7k the sidechain sits above (0 compress, 1 limit), moved over
    // 20 ms so the switch doesn't click
    double limitAmt[2] = {}, limitTarget[2] = {};
    bool limit[2] = { false, false }, linked = true, extKey = false;
    float scHpfHz = 0.0f, scHpfBuilt = -1.0f;
    double hfBuilt = -1.0;

    Chan ch[2];
    Cell cell[2];
    double gOut[2] = { 1.0, 1.0 }, gTap[2] = { 1.0, 1.0 }, dOut[2] = {}, dTap[2] = {};
    int ctrlCount = 0;
    double aEl = 0.0, aAtt = 0.0, aFast = 0.0, aCharge = 0.0, slowPerStep = 0.0;
    double nominalOut[2] = { 1.0, 1.0 }, nominalTap = 1.0;
    float grDb[2] = {};
    AdaaCurve ampCurves[2], drvCurve;
    bool curvesBuilt = false;
};

} // namespace cc
