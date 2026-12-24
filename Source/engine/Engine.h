// Complete Compressor engine — the whole plug-in's signal path, without JUCE
//
//   input -> (to volts at the calibration level) -> [M/S encode] -> slot A -> slot B -> [M/S decode]
//   -> (back to digital) -> auto gain -> OUTPUT -> MIX against the delayed dry input -> DELTA -> BYPASS
//
// Latency: two slots of Slot::latencyFor each, always.
#pragma once

#include "AutoGain.h"
#include <atomic>
#include "Slot.h"

namespace cc
{
struct EngineParams
{
    ModelId slotModel[2] = { ModelId::LA2A, ModelId::Off };
    StereoParams slotParams[2][kNumModels] {};   // [slot][model], each with its two channels
    int quality = 1;              // ECO, STD, HQ while playing
    int renderQuality = 2;        // ... while rendering offline
    bool nonRealtime = false;
    float scHpfHz = 0.0f;         // 0 = off
    bool extKey = false;
    StereoMode stereo = StereoMode::Link;
    float mixPct = 100.0f;
    float outputDb = 0.0f;
    bool autoGain = true;
    bool delta = false;
    bool bypass = false;
    float calibrationDbfs = -18.0f;   // the digital RMS level of 0 VU
};

class Engine
{
public:
    Engine();

    void prepare (double sampleRate, int maxBlock, int numChannels);
    void reset();
    void setParams (const EngineParams& p) noexcept;

    /** In place. key: the host's sidechain input (may be null; keyCh 1 or 2). */
    void process (float* const* io, int numCh, int n, const float* const* key = nullptr, int keyCh = 0) noexcept;

    /** The plug-in's latency at a session rate: two slots, always (446 samples and 2 x 5 ms of CLEAN's
        look-ahead: 888 at 44.1 kHz, 926 at 48 kHz). */
    static int latencySamplesFor (double sessionRate) noexcept { return 2 * Slot::latencyFor (sessionRate); }
    int latencySamples() const noexcept { return latencySamplesFor (rate); }

    // meters and state for the editor (read from any thread)
    float inputMeanSquare() const noexcept { return meterIn.load(); }
    float outputMeanSquare() const noexcept { return meterOut.load(); }
    /** Per processing channel: left and right, or mid and side in M/S. */
    float inputMeanSquare (int ch) const noexcept { return meterInCh[ch & 1].load(); }
    float outputMeanSquare (int ch) const noexcept { return meterOutCh[ch & 1].load(); }
    float gainReductionDb (int ch) const noexcept { return meterGr[ch & 1].load(); }
    float autoGainDb() const noexcept { return meterAg.load(); }
    bool autoGainLocked() const noexcept { return agLocked.load(); }

    /** Auto gain's held value, for the session (the processor saves and restores it). restoreAutoGain may be
        called from any thread: it takes effect at the next setParams, and the settings that arrive with it
        (for the next quarter second) are not taken as a change that needs relearning. */
    float autoGainResidual() const noexcept { return agResidual.load(); }
    void restoreAutoGain (float residualDb, bool locked) noexcept;
    void relearnAutoGain() noexcept { relearnRequest.store (true); }
    /** For tests: auto gain's state (residual, interim). */
    const AutoGain& autoGainState() const noexcept { return ag; }

    int activeFactor (int slot) const noexcept { return 1 << slots[slot & 1].activeFactorIndex(); }

private:
    void runChunk (float* const* io, int numCh, int n, const float* const* key, int keyCh) noexcept;
    uint64_t dynamicsKey (const EngineParams& p) const noexcept;

    double rate = 48000.0;
    int maxBlock = 512, channels = 2;
    EngineParams params;
    Slot slots[2];
    AutoGain ag;
    Delay dryDelay[2];
    std::vector<float> dry[2], wet[2], keyBuf[2], agBuf[2], staticDb[2];
    Ramp mixRamp, outRamp, deltaRamp, bypassRamp, agRamp;
    // auto gain's compensation for each slot, per sample and aligned with the slot's audio by the slot itself;
    // slot A's then passes slot B's latency
    Delay compDelayA[2];
    // stereo domain (L/R or M/S) and calibration changes: fade the processing out, switch, let the slots
    // empty, fade back in
    enum class Gate { Open, Closing, Settling, Opening };
    Gate gate = Gate::Open;
    Ramp gateRamp;
    int settleLeft = 0;
    bool msActive = false;
    float calActive = -18.0f;
    uint64_t lastKey = 0;
    bool keyPrimed = false;
    int keyGrace = 0;                 // samples during which a settings change is adopted without relearning
    std::atomic<bool> relearnRequest { false }, restoreRequest { false };
    std::atomic<float> restoreResidual { 0.0f };
    std::atomic<bool> restoreLocked { false };
    static constexpr float kMaxMakeupDb = 40.0f;   // auto gain's ceiling (static and residual together)
    static constexpr float kSafetyPeak = 31.6f;    // +30 dBFS: never reached by any setting; a guard against runaways
    // auto gain's guard: with AG on, the output is never let more than this much louder than the dry signal
    // brought up by what AG means to add (its residual). Far above anything a compressor does, so it never acts
    // in use; it is there so that no fault, now or in a model still to come, can ever be made loud by AG.
    static constexpr float kGuardMarginDb = 12.0f;
    double guardEnvDry = 0.0, guardEnvOut = 0.0, guardGain = 1.0, guardRel = 0.0, guardRec = 0.0;
    float lastFromVolts = 0.0f, lastStaticDb[2] = { 1.0e9f, 1.0e9f }, lastStaticGain[2] = { 1.0f, 1.0f }, lastOutDb = 1.0e9f, lastOutGain = 1.0f;
    float lastTotalDb[2] = { 1.0e9f, 1.0e9f }, lastTotalGain[2] = { 1.0f, 1.0f };
    double chanPower[2] {};   // each channel's mean square going into the slots, over about 3 s
    /** The make-up's ceiling, reached smoothly (a 2 dB knee): a level control turned down into it bends the
        make-up over instead of breaking it, so the fade doesn't click. Exact to 0.01 dB 10 dB below. */
    static float softCeiling (float db) noexcept
    {
        constexpr float k = 2.0f;
        const float z = (kMaxMakeupDb - db) / k;
        return z > 30.0f ? db : kMaxMakeupDb - k * std::log1p (std::exp (z));
    }

    double meterK = 0.0, msIn = 0.0, msOut = 0.0, msInCh[2] {}, msOutCh[2] {};
    std::atomic<float> meterIn { 0.0f }, meterOut { 0.0f }, meterInCh[2] { 0.0f, 0.0f }, meterOutCh[2] { 0.0f, 0.0f },
                       meterGr[2] { 0.0f, 0.0f }, meterAg { 0.0f };
    std::atomic<float> agResidual { 0.0f };
    std::atomic<bool> agLocked { false };
};

} // namespace cc
