// Complete Compressor engine — one slot of the chain (A or B)
//
// A slot runs its model at the model's oversampled rate and always delays the signal by exactly
// kLatency samples (the oversampling filters plus every model's fixed linear-phase delay), whatever the model, quality or OFF, so the chain's latency never changes.
// Changing model or quality fades to the slot's own delayed dry signal, swaps, lets the new model settle,
// and fades back in, so nothing clicks.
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
    float staticGainDb (int ch) const noexcept;
    static constexpr int kLatency = Oversampler::kLatency + kModelDelay;
    /** Base-rate samples between the slot's input and the model seeing it at 2x (the first upsampling
        filter): a control change in the model reaches the slot's output kLatency minus this after it. */
    static constexpr int kControlLead = 84;

private:
    enum class Phase { Run, FadeOut, Settle, FadeIn };
    Model* modelFor (ModelId m) const noexcept;
    void swapNow() noexcept;

    double rate = 48000.0;
    int maxBlock = 512;
    std::unique_ptr<Model> models[kNumModels];
    ModelId model = ModelId::Off, wantModel = ModelId::Off;
    int quality = 1, wantQuality = 1, factorIndex = 0;
    StereoParams params[kNumModels] {};
    SharedParams shared;

    Oversampler osAudio[2], osKey[2];
    Delay dry[2];
    std::vector<float> osBuf[2], keyBuf[2], dryBuf[2];
    Phase phase = Phase::Run;
    float wet = 1.0f;          // 0 = the slot's dry signal, 1 = the model
    int fadeLen = 1, settleLen = 1, settleLeft = 0;
    bool swapPending = false;
};

} // namespace cc
