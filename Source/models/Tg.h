// Complete Compressor — the TG (Chandler Limited EMI TG12413 Zener Limiter)
//
// Chandler's unit is EMI's zener limiter with new controls around it. The model is EMI's TG12413 board, from
// its circuit diagram (TG12413 D101) and EMI's own description of it, with Chandler's front panel
// (Tools/tg/NOTES.md has the sources and every derivation):
//   input transformer (Chandler: LOW 1200 ohm, HIGH 300 ohm, 6 dB more drive) -> INPUT (21-position attenuator)
//   -> EMI's L pad (R78 / R79, about -10 dB, C24 + R80 lifting the top a little) -> VT1 follower -> the gain
//   cell: VT5 / VT6, a long-tailed pair with R19 / R21 3k9 in the emitters and two HS2051 zeners (5.1 V) in each
//   collector; the tail is the control current. A zener's voltage goes as the log of its current, so its
//   impedance goes inversely as the current, and so does the cell's gain. A big signal expands on the zener
//   side (the sine "triangulates") while the pair's junctions compress a little on the input side ->
//   VT8 / VT10 (+7 dB, rejecting the control's push-push) -> OUTPUT (S3, +-10 dB) -> the virtual-earth line
//   amplifier (+14 dB) -> output transformer.
//   Sidechain (after the cell: a feedback limiter): VT2 / VT3 (+9 dB) -> C2 / C6 -> VT13 / VT14, whose collectors
//   must swing past a back-off before VT15 conducts (less back-off in COMPRESS) -> the VT16 / VT17 virtual-earth
//   amplifier (3 dB; in LIMIT R39 and three diodes raise it to about 20 dB, the diodes rounding the knee) ->
//   D11 -> the attack resistor -> C18 (the control voltage), discharged through the release resistor -> VT24:
//   0.21 mA of control current per control volt, 1.2 mA per volt in the 8 dB overload region (VT27), until
//   VT24 saturates.
#pragma once

#include "../engine/Dsp.h"
#include "../engine/Model.h"

namespace cc
{
namespace tg
{
    /** ModelParams indices. */
    enum Param : int
    {
        Input = 0,       // INPUT switch position, 1..21 (21 = full)
        Output = 1,      // OUTPUT, -10..+10 dB in 1 dB steps
        Attack = 2,      // ATTACK position, 1..11 (2 = EMI's)
        Release = 3,     // RELEASE position, 1..21 (EMI's six: 3, 6, 10, 15, 18, 21)
        Mode = 4,        // 0 = COMP 1, 1 = COMP 2, 2 = LIMIT
        Thd = 5,         // THD toggle: 0 = limiting, 1 = THD (the limiter disengaged)
        InputGain = 6,   // the input gain toggle (the unit's): 0 = LOW (1200 ohm), 1 = HIGH (300 ohm, 6 dB more)
        NumParams = 7
    };

    inline constexpr int kInputSteps = 21, kAttackSteps = 11, kReleaseSteps = 21;

    /** INPUT, dB per position: 2 dB steps at the top (the dial's THD marks are 8 positions and 17 dB apart),
        3 dB below -20 dB. */
    inline constexpr float kInputDb[kInputSteps] = { -50.0f, -47.0f, -44.0f, -41.0f, -38.0f, -35.0f, -32.0f, -29.0f, -26.0f, -23.0f,
                                                     -20.0f, -18.0f, -16.0f, -14.0f, -12.0f, -10.0f, -8.0f, -6.0f, -4.0f, -2.0f, 0.0f };

    /** Chandler's attack times (ms) per mode (COMP 1, COMP 2, LIMIT) and position. */
    inline constexpr float kAttackMs[3][kAttackSteps] = {
        { 28.0f, 47.0f, 68.0f, 100.0f, 125.0f, 210.0f, 285.0f, 350.0f, 425.0f, 495.0f, 570.0f },
        { 10.0f, 16.0f, 24.0f, 36.0f, 50.0f, 75.0f, 100.0f, 125.0f, 150.0f, 175.0f, 200.0f },
        { 5.0f, 8.0f, 12.0f, 18.0f, 25.0f, 37.0f, 50.0f, 62.0f, 75.0f, 87.0f, 100.0f } };

    /** Chandler's release times (ms). */
    inline constexpr float kReleaseMs[3][kReleaseSteps] = {
        { 60.0f, 125.0f, 250.0f, 375.0f, 425.0f, 545.0f, 700.0f, 850.0f, 1000.0f, 1200.0f, 1600.0f, 2000.0f, 2250.0f, 2500.0f,
          2800.0f, 3500.0f, 4250.0f, 5000.0f, 7100.0f, 8500.0f, 10000.0f },
        { 20.0f, 50.0f, 100.0f, 130.0f, 150.0f, 200.0f, 250.0f, 300.0f, 400.0f, 500.0f, 600.0f, 700.0f, 800.0f, 900.0f,
          1000.0f, 1250.0f, 1500.0f, 2000.0f, 2500.0f, 3000.0f, 4000.0f },
        { 10.0f, 25.0f, 50.0f, 65.0f, 75.0f, 100.0f, 125.0f, 150.0f, 200.0f, 250.0f, 300.0f, 350.0f, 400.0f, 450.0f,
          500.0f, 625.0f, 750.0f, 1000.0f, 1250.0f, 1500.0f, 2000.0f } };

    inline bool whiteRelease (int pos) noexcept { return pos == 3 || pos == 6 || pos == 10 || pos == 15 || pos == 18 || pos == 21; }

    inline ModelParams defaults()
    {
        ModelParams p {};
        p[Input] = 15.0f; p[Output] = 0.0f; p[Attack] = 2.0f; p[Release] = 10.0f; p[Mode] = 2.0f; p[Thd] = 0.0f; p[InputGain] = 0.0f;
        return p;
    }
} // namespace tg

/** Everything fitted or chosen about the unit (see the .cpp and Tools/tg/NOTES.md for where each comes from). */
struct TgTuning
{
    // Chandler's transformers: DC blocking only (no phase), core saturation and hysteresis as the other models';
    // the output's roll-off (magnitude only)
    double inHpHz = 0.1, inSat = 0.003, inHystV = 3.0e-4, inHystW = 0.02;
    double outSat = 0.003, outHystV = 8.0e-4, outHystW = 0.02, outLpHz = 50000.0, outLpQ = 0.71;
    // input: LOW's drive over EMI's board input (dB; calibrated: 2 % THD at 0 dBu, INPUT full, THD on), HIGH's
    // extra; EMI's pad (ohm, farad), what loads it (R4 || R5), VT1's gain
    double lowDb = 0.46, highDb = 6.0;
    double r78 = 7500.0, r79 = 3900.0, r80 = 20000.0, c24 = 150.0e-12, c25 = 220.0e-12, rShunt = 28000.0, follower = 0.99;
    // the cell: R19 / R21, the pair's junctions (Vt), the zeners (log law: n Vt, saturation current, bulk
    // resistance), how far the matched pairs differ (fraction of the slope), the range from rest to the knee
    // (dB: the meter's +10 to -10; this sets the rest current)
    double rE = 3900.0, vt = 0.02585, nVt = 0.35, zIs = 1.0e-12, zRs = 10.0, zMismatch = 0.006, restRangeDb = 20.0;
    // control current: VT24's emitter load (ohm) and its Thevenin voltage, VT27's turn-on (VT24's emitter, V) and
    // R69, VT24's saturation (the tail's standing voltage and R19 / 2, the meter's drop, VCE(sat)), VT27's softness
    double rCtl = 4730.0, vCtl = -15.27, vKnee = -6.1, r69 = 1000.0, vTail = 6.15, rTail = 1950.0, vMeter = 0.5, vSat = 0.2, kneeV = 0.05;
    // after the cell: VT8 / VT10 (re one collector) and their limit (V at one collector); the line amplifier's
    // gain at S3's centre (dB), its swing (V peak) and knee
    double ltpGain = 2.25, ltpLimit = 2.7, lineDb = 14.0, ampClipPos = 12.0, ampClipNeg = 11.0, ampKnee = 10.0;
    // sidechain: VT2 / VT3, C2 / C6's corner (Hz), VT13 / VT14's collector swing per base volt and its largest
    // (LIMIT, COMPRESS), the back-off (LIMIT, COMPRESS), R38, R41, R39 and the three diodes (n Vt, Is), VT17's top
    // swing, the VE node (V), D11's drop
    double scGain1 = 2.818, scHpHz = 2.7, scGain2 = 14.6, sMaxLimit = 13.3, sMaxComp = 15.0, backOffLimit = 7.45, backOffComp = 3.05;
    double r38 = 27000.0, r41 = 39000.0, r39 = 3900.0, dNVt = 0.0465, dIs = 2.5e-9, veMax = 15.5, veNode = 0.6, d11 = 0.6;

    static constexpr int kCount = 55;
    double* data() noexcept { return &inHpHz; }
    const double* data() const noexcept { return &inHpHz; }
};
static_assert (sizeof (TgTuning) == TgTuning::kCount * sizeof (double), "TgTuning must be plain doubles");

class Tg final : public Model
{
public:
    Tg();

    void prepare (double rate, int factor, int quality, int maxBlock) override;
    void prepareAll (double sessionRate, int maxSessionBlock) override;
    void reset() override;
    void setParams (const StereoParams&, const SharedParams&) override;
    void process (float* const* io, const float* const* key, int numCh, int n) noexcept override;
    float gainReductionDb (int c) const noexcept override { return grDb[c & 1]; }
    float staticGainDb (int ch) const noexcept override;
    const float* staticTrajectory (int c) const noexcept override { return ch[c & 1].traj.data(); }

    void setTuning (const TgTuning& t);
    const TgTuning& tuning() const noexcept { return tune; }

    /** Probes (tests and fitting). */
    double controlVolts (int c) const noexcept { return vc[c & 1]; }
    double controlAmps (int c) const noexcept { return iCtl[c & 1]; }
    double restAmps() const noexcept { return iRest; }
    /** The cell's small-signal gain (one collector over VT6's base) at a control current. */
    double cellGain (double amps) const noexcept;
    /** The control current for a control voltage. */
    double controlCurrent (double volts) const noexcept;

private:
    struct Chan
    {
        OnePole inHp, scDc, ampResHp;
        ScHighPass scHp;
        BlockFirFilter inFir, outFir;
        Delay padOut, trajDelay;
        std::vector<float> traj;
        double t = 0.0, tSc = 0.0;                 // the cell's solution (atanh of the current split), audio and sidechain
        double vbHist[3] = {};                     // the detector's input (VT13 / VT14's base): the last three samples
        double vbSub = 0.0;                        // ... and at the last sub-step
        double inFlux = 0.0, outFlux = 0.0, inHyst = 0.0, outHyst = 0.0, inHystLp = 0.0, outHystLp = 0.0;
        double gOutPrev = 1.0;
        AdaaCurve::State amp, ltp;
        void reset();
    };

    void rebuildFilters();
    void computeConstants();
    /** Solves the cell for VT6's base voltage at half the tail current h, from (and into) `t`; returns one
        collector's output. */
    double cellSolve (double v, double h, double& t, bool withMismatch) const noexcept;
    double padMagnitude (double fHz) const noexcept;    // EMI's pad, over its DC gain
    double inputLinear (int c) const noexcept;          // terminals to VT6's base, at the targets

    TgTuning tune;
    double rate = 96000.0, dt = 1.0e-5;
    int factor = 2, quality = 1, maxBlock = 1024, capBlock = 0, inDelay = 4, outDelay = 16;
    // numerics, not circuit: the detector runs in this many steps per sample, on a parabola through the last
    // three samples of its input (C18's charge comes in pulses narrower than a sample at the peaks, whose
    // timing between samples has to be followed or the ripple they leave on the gain folds back)
    int subSteps = 4;
    // ... and its control current reaches the cell through a 2nd-order 20 kHz low-pass at the sub-step rate:
    // the ripple C18's pulses leave goes on up in harmonics of twice the signal's frequency, and the ones near
    // the model's own rate would otherwise fold back onto the gain (the circuit's ripple there only makes
    // harmonics far above the audio band)
    Biquad::Coeffs ctlLp;
    double ctlZ[2][2] = {};
    struct FirDesign { double rate = 0.0; int inDelay = 0, outDelay = 0; std::vector<float> in, out; };
    FirDesign firCache[4];

    // derived
    double padGain = 0.3, iRest = 1.75e-4, v0 = 0.83, iSat = 4.7e-3, gRest = 0.68, restConstDb = 0.0;
    std::vector<double> stringTable;     // the three diodes and R39: current (A) at e (V), on a grid
    double stringDe = 0.01;
    /** The detector from VT13 / VT14's base signal to the D11 / R47 junction (K), as a function of the signal's
        size, with its integral, per switch position (COMPRESS, LIMIT): the charging of C18 is read with
        first-order antiderivative anti-aliasing (its pulses at the signal's peaks would otherwise fold back as
        ripple on the gain). */
    struct DetTable
    {
        std::vector<double> k, kInt;
        double da = 1.0e-3, invDa = 1.0e3;
        int n = 0;
        double kAt (double a) const noexcept;
        double kIntAt (double a) const noexcept;
        /** The smallest size whose K reaches vcNow. */
        double reach (double vcNow) const noexcept;
        /** The antiderivative (in the signal) of max(0, K(|v|) - vc), odd in v. */
        double g (double v, double vcNow, double aStar) const noexcept;
    };
    DetTable det[2];
    std::vector<double> ctlTable;        // the control current against the control voltage, on a grid
    double ctlDv = 0.005, invCtlDv = 200.0;
    double controlCurrentFast (double vcNow) const noexcept
    {
        const double pos = std::max (0.0, vcNow) * invCtlDv;
        const int i = (int) pos, nt = (int) ctlTable.size();
        if (i + 1 >= nt) return ctlTable[(size_t) nt - 1];
        return ctlTable[(size_t) i] + (pos - i) * (ctlTable[(size_t) i + 1] - ctlTable[(size_t) i]);
    }
    void buildDetector();
    double detectorK (double a, bool lim) const noexcept;
    AdaaCurve ampCurve, ltpCurve;
    bool curvesBuilt = false;

    // controls
    int mode[2] = { 2, 2 }, attackPos[2] = { 2, 2 }, releasePos[2] = { 10, 10 };
    bool thd[2] = { false, false }, high = false, linked = true, extKey = false;
    float scHpfHz = 0.0f;
    double inDbTarget[2] = {}, inDb[2] = {}, inDb1[2] = {};
    double outDbTarget[2] = {}, outDb[2] = {}, outDb1[2] = {};
    double hiDbTarget = 0.0, hiDb = 0.0, hiDb1 = 0.0;
    double inLin[2] = { 0.3, 0.3 }, lineLin[2] = { 5.0, 5.0 };   // the glided levels, as gains
    double glideK = 0.001;

    // detector
    double vc[2] = {}, iCtl[2] = {}, kNode[2] = {};
    float grDb[2] = {};

    Chan ch[2];
};

} // namespace cc
