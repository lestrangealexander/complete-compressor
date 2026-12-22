// Complete Compressor engine — one slot of the chain (A or B)
//
// A slot runs its model at the model's oversampled rate and always delays the signal by exactly
// kLatency samples (the oversampling filters plus every model's fixed linear-phase delay), whatever the model,
// quality or OFF, so the chain's latency never changes.
//
// Changing model holds the level: the outgoing model keeps playing while the new one runs alongside on the
// same signal until its detector has settled, then the two are crossfaded with the new one matched to the
// old one's level, and that match is handed over (to the engine's auto gain when AG is on, or ramped away to
// the new unit's own level when it is off). A quality change of the same model can't run twice at once: it
// fades to the dry signal held at the model's level, settles, and hands over the same way.
#pragma once

#include "Model.h"
#include "Oversampler.h"
#include <memory>

namespace cc
{
class Slot
{
public:
    Slot();
    ~Slot();

    void prepare (double sessionRate, int maxBlock);
    void reset();

    /** What the slot should run; the change happens at the next quiet point of the fade. */
    void request (ModelId m, int q) noexcept { wantModel = m; wantQuality = q; }
    void setParams (const StereoParams* perModel, const SharedParams& shared) noexcept;

    /** In place, at the session rate, in volts. key may be null. */
    void process (float* const* io, const float* const* key, int numCh, int n) noexcept;

    ModelId activeModel() const noexcept { return model; }
    int activeFactorIndex() const noexcept { return factorIndex; }
    bool isSwitching() const noexcept { return phase != Phase::Run; }
    float gainReductionDb (int ch) const noexcept;
    /** The gain auto gain cancels at once: the running model's (during a change, the outgoing one's until the
        hand-over is taken by the engine). */
    float staticGainDb (int ch) const noexcept;

    /** During a change, per sample of the last process() call: dB the engine adds to that compensation so
        the level holds while the slot hands over. Null when there is none in that block. */
    const float* handoverDb (int ch) const noexcept { return eActive ? eDb[ch & 1].data() : nullptr; }
    /** Once, after the block in which a change finished: the new model's static gain per channel and the
        change in its loudness loss (mean of the channels, dB) for the engine to fold into its compensation. */
    bool takeHandover (float* staticNowDb, float& lossShiftDb) noexcept;

    static constexpr int kLatency = Oversampler::kLatency + kModelDelay;
    /** Base-rate samples between the slot's input and the model seeing it at 2x (the first upsampling
        filter): a control change in the model reaches the slot's output kLatency minus this after it. */
    static constexpr int kControlLead = 84;

private:
    enum class Phase { Run, FadeToHold, Overlap, Cross, Handover };
    Model* modelFor (ModelId m) const noexcept;
    float staticOf (ModelId m, int ch) const noexcept;
    void beginChange (ModelId next, int nextFactor) noexcept;
    void startIncoming() noexcept;
    void runModel (ModelId m, int set, float* const* io, const float* const* key, int numCh, int n, std::vector<float>* out) noexcept;

    double rate = 48000.0;
    int maxBlock = 512;
    std::unique_ptr<Model> models[kNumModels];
    int preparedFactor[kNumModels] {}, preparedQuality[kNumModels] {};
    ModelId model = ModelId::Off, wantModel = ModelId::Off;
    int quality = 1, wantQuality = 1, factorIndex = 0;
    StereoParams params[kNumModels] {};
    SharedParams shared;

    // two oversampler sets: the running model's (cur) and the incoming one's
    Oversampler os[2][2], osKey[2][2];
    int setFactor[2] { 0, 0 }, cur = 0;
    Delay dry[2];
    std::vector<float> osBuf[2][2], keyBuf[2][2], dryBuf[2], outA[2], outB[2], eDb[2];

    // the change in progress
    Phase phase = Phase::Run;
    ModelId incoming = ModelId::Off;
    int inFactor = 0, inQuality = 1;
    bool aRunning = false;           // the outgoing model still runs (otherwise: the dry signal at holdGain)
    float holdGain[2] { 1.0f, 1.0f };
    float stA[2] {}, stB[2] {};      // static gains, dB: outgoing (held), incoming
    float hDb[2] {}, eEnd[2] {};     // the incoming model's level match, and the engine's share at the end
    float lossShift = 0.0f;
    double pA[2] {}, pB[2] {};       // the two outputs' power over the measuring window
    float x = 0.0f;                  // fade position 0..1
    int count = 0, warmLen = 1, measureLen = 1, fadeLen = 1, crossLen = 1, handLen = 1;
    bool eActive = false, handoverReady = false;
    double inPow[2] {}, outPow[2] {}; // the running model's level, tracked (for a quality change)
};

} // namespace cc
