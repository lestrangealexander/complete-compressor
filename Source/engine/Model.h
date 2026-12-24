// Complete Compressor engine — what every hardware model provides
#pragma once

#include <cmath>

#include <array>

namespace cc
{
/** The units, in the order of the model buttons (new units are appended: the numbers are saved in sessions). */
enum class ModelId : int { M1176 = 0, LA2A = 1, LA3A = 2, M670 = 3, TG = 4, N33609 = 5, Clean = 6, Off = 7 };
inline constexpr int kNumModels = 7;
inline constexpr const char* kModelNames[kNumModels] = { "1176", "LA2A", "LA3A", "670", "TG", "33609", "CLEAN" };

/** True for the models built so far (the others are greyed out on the faceplate). */
inline constexpr bool modelAvailable (ModelId m) noexcept
{
    return m == ModelId::LA2A || m == ModelId::M1176 || m == ModelId::LA3A || m == ModelId::TG || m == ModelId::M670 || m == ModelId::N33609
        || m == ModelId::Clean;
}

/** A model's own controls, as plain values in the units shown on the faceplate. Each model documents its
    indices (La2a.h for the LA2A). */
inline constexpr int kMaxModelParams = 12;
using ModelParams = std::array<float, kMaxModelParams>;

/** A model's controls for each channel: in DUAL and M/S each channel has its own; in LINK both are the same. */
struct StereoParams
{
    ModelParams ch[2] {};
    static StereoParams both (const ModelParams& p) { StereoParams s; s.ch[0] = s.ch[1] = p; return s; }
};

enum class StereoMode : int { Link = 0, Dual = 1, MidSide = 2 };

/** The controls every model shares. */
struct SharedParams
{
    float scHpfHz = 0.0f;     // detector high-pass; 0 = off
    bool extKey = false;      // the detector listens to the host's sidechain input
    bool linked = true;       // one detector for both channels (STEREO on LINK)
    float calDbfs = -18.0f;   // the calibration (dBFS at 0 VU), for a model that reads levels in dBFS (CLEAN)
    bool autoGain = true;     // AG on (CLEAN then makes up its own reduction; auto gain learns the rest)
};

/** Base-rate samples of linear-phase delay the hardware models use (their transformers' high-frequency
    roll-off, done without phase shift, and the extra oversampling around a clipping stage). */
inline constexpr int kModelDelay = 40;
/** How far ahead CLEAN sees: every model's delay is this much longer, so the latency never depends on the model. */
inline constexpr double kLookaheadSeconds = 0.005;
/** CLEAN's look-ahead at a session rate, in base-rate samples. */
inline int lookaheadFor (double sessionRate) noexcept { return (int) std::lround (kLookaheadSeconds * sessionRate); }
/** Base-rate samples every model delays its output by at a session rate: the hardware's 40 and CLEAN's
    look-ahead. A model that needs less pads up to it, so every model has the same latency. */
inline int modelDelayFor (double sessionRate) noexcept { return kModelDelay + lookaheadFor (sessionRate); }

/** Volts at the hardware's line level: 0 VU = +4 dBu = 1.228 V RMS. */
inline constexpr float kZeroVuVolts = 1.2276f;

/** A hardware unit, processing two channels at its oversampled rate, in volts. */
class Model
{
public:
    virtual ~Model() = default;

    /** Allocates; `rate` is the oversampled rate the model runs at, `factor` the oversampling factor,
        `quality` ECO, STD or HQ (0..2). The model must delay its output by exactly
        modelDelayFor (rate / factor) * factor samples at that rate. */
    virtual void prepare (double rate, int factor, int quality, int maxBlock) = 0;
    /** Called off the audio thread before prepare: does everything prepare might need at any quality
        (designs, the largest buffers), so a quality change later on the audio thread allocates nothing. */
    virtual void prepareAll (double sessionRate, int maxSessionBlock) { (void) sessionRate; (void) maxSessionBlock; }
    virtual void reset() = 0;
    /** Controls for the next block, per channel. Called before every process(). Settings that belong to
        the unit as a whole (a voice, a rear trim) are read from channel 1's. */
    virtual void setParams (const StereoParams&, const SharedParams&) = 0;
    /** In place. `key` holds the sidechain key (same rate and units) when SharedParams::extKey is set,
        otherwise it is null. numCh is 1 or 2. */
    virtual void process (float* const* io, const float* const* key, int numCh, int n) noexcept = 0;

    /** Gain reduction now, in dB (>= 0), per channel. */
    virtual float gainReductionDb (int ch) const noexcept = 0;
    /** The model's small-signal gain with no gain reduction at the current settings, in dB: what auto gain
        cancels at once (the makeup controls and the unit's own gain structure). */
    virtual float staticGainDb (int ch) const noexcept = 0;
    /** The same, per output sample of the last process() call (the model's rate): the static gain that
        applied to that very sample, so auto gain cancels a level control exactly as it moves, never ahead
        of it or behind. */
    virtual const float* staticTrajectory (int ch) const noexcept = 0;
};

} // namespace cc

namespace cc
{
/** Playback quality: ECO, STD, HQ. Each model runs at the lowest power-of-two multiple of the session rate
    that reaches its internal rate for that quality (the LA2A needs little; the fast units need more). */
inline constexpr int kNumQualities = 3;
inline constexpr const char* kQualityNames[kNumQualities] = { "ECO", "STD", "HQ" };

inline double targetRateFor (ModelId m, int quality) noexcept
{
    quality = quality < 0 ? 0 : (quality > 2 ? 2 : quality);
    // the LA2A's slow detector needs no more; its clipping amplifier gets its own extra oversampling
    if (m == ModelId::LA2A) { constexpr double r[3] = { 88200.0, 88200.0, 176400.0 }; return r[quality]; }
    // the 1176: its FET cell and fast rectifier need 4x even at ECO (STD and ECO differ in how finely the
    // rectifier is stepped between samples)
    if (m == ModelId::M1176) { constexpr double r[3] = { 176400.0, 176400.0, 352800.0 }; return r[quality]; }
    // the LA3A: its solid-state amplifier meets its rail hard (read with ADAA), and its lamp driver too; ECO
    // differs from STD in how often the photocell is updated
    if (m == ModelId::LA3A) { constexpr double r[3] = { 176400.0, 176400.0, 352800.0 }; return r[quality]; }
    // the TG: its zener cell's third harmonic must stay below the model's Nyquist even for a 15 kHz tone (at 2x
    // it folds back into the detector and beats against the signal); ECO differs from STD in how finely the
    // detector is stepped between samples
    if (m == ModelId::TG) { constexpr double r[3] = { 176400.0, 176400.0, 352800.0 }; return r[quality]; }
    // the 670: its push-pull stage near cutoff makes odd harmonics that must stay below the model's Nyquist, and
    // its bridge charges the network in pulses at the signal's peaks; ECO differs from STD only in the rate the
    // network is stepped at
    if (m == ModelId::M670) { constexpr double r[3] = { 176400.0, 176400.0, 352800.0 }; return r[quality]; }
    // the 33609: its limiter charges C14 in pulses at the peaks, and its amplifier meets its rails
    if (m == ModelId::N33609) { constexpr double r[3] = { 176400.0, 176400.0, 352800.0 }; return r[quality]; }
    // CLEAN: the gain it computes is smooth, but its PEAK detector must see the peaks between samples and a
    // fast attack's sidebands must stay below the model's Nyquist
    constexpr double r[3] = { 88200.0, 176400.0, 352800.0 };
    return r[quality];
}

/** Oversampling factor index (0..4 for 1x..16x) for a model at a session rate and quality. */
inline int factorIndexFor (ModelId m, int quality, double sessionRate) noexcept
{
    const double target = targetRateFor (m, quality);
    int ri = 0;
    while (ri < 4 && sessionRate * (double) (1 << ri) < target * 0.99) ++ri;
    return ri;
}
} // namespace cc
