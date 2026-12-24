// Complete Compressor — Sound Aquarium
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "PresetManager.h"
#include "engine/Engine.h"

namespace ParamIDs
{
inline constexpr const char* modelA = "modelA";            // 1176, LA2A, LA3A, 670, TG, 33609, CLEAN
inline constexpr const char* modelB = "modelB";            // OFF, 1176, LA2A, LA3A, 670, TG, 33609, CLEAN
inline constexpr const char* quality = "quality";          // ECO, STD, HQ (playback)
inline constexpr const char* renderQuality = "renderQuality";
inline constexpr const char* calibration = "calibration";  // dBFS RMS of 0 VU
inline constexpr const char* scHpf = "scHpf";              // Hz; the bottom of the range is OFF
inline constexpr const char* extKey = "extKey";
inline constexpr const char* stereo = "stereo";            // LINK, DUAL, M/S
inline constexpr const char* mix = "mix";
inline constexpr const char* output = "output";
inline constexpr const char* autoGain = "autoGain";
inline constexpr const char* delta = "delta";
inline constexpr const char* bypass = "bypass";

/** A model's own control in a slot: "a_la2a_pr", "b_la2a_gain" ... ; channel 1 is also the linked setting,
    channel 2 (DUAL and M/S) adds "_2": "a_la2a_pr_2". */
juce::String slotParam (int slot, const char* model, const char* control, int channel = 0);

/** The LA2A's per-channel controls, and the ones that belong to the unit as a whole. */
inline constexpr const char* la2aChannelControls[] = { "pr", "gain", "mode" };
inline constexpr const char* la2aUnitControls[] = { "voice", "hf" };

/** The 1176's controls, all per channel: INPUT, OUTPUT (dial positions 0..1), ATTACK (0 = OFF, 1..7),
    RELEASE (1..7), RATIO (4, 8, 12, 20, ALL). */
inline constexpr const char* m1176Controls[] = { "in", "out", "att", "rel", "ratio" };
/** The 1176's internal trims (one per unit): R86 distortion trim and the Q-bias (as its loss at rest). */
inline constexpr const char* m1176UnitControls[] = { "trim", "qbias" };
/** The LA3A's per-channel controls (as the LA2A's), and its rear GAIN switch (30 / 50 dB) and HF contour. */
inline constexpr const char* la3aChannelControls[] = { "pr", "gain", "mode" };
inline constexpr const char* la3aUnitControls[] = { "range", "hf" };
/** The TG's per-channel controls: INPUT (switch position 1..21), OUTPUT (-10..+10 dB), ATTACK (1..11), RELEASE
    (1..21), MODE (COMP 1, COMP 2, LIMIT), THD; and its input gain toggle (LOW, HIGH), one per unit. */
inline constexpr const char* tgChannelControls[] = { "in", "out", "att", "rel", "mode", "thd" };
inline constexpr const char* tgUnitControls[] = { "high" };
/** The 670's per-channel controls: INPUT GAIN (position 1..21: -20..0 dB), THRESHOLD (0..10), TIME CONSTANT
    (1..6); and its DC THRESHOLD (0..10), one per unit here. */
inline constexpr const char* m670ChannelControls[] = { "in", "thr", "tc" };
inline constexpr const char* m670UnitControls[] = { "dc" };
/** The 33609's controls, all per channel: limiter THRESHOLD (1..23), RECOVERY (1..6), ATTACK FAST, LIMIT IN;
    compressor THRESHOLD (1..16), RATIO (1..5), RECOVERY (1..6), GAIN MAKE-UP (0..10), COMPRESS IN. */
inline constexpr const char* n33609Controls[] = { "lthr", "lrec", "lfast", "lim", "cthr", "ratio", "crec", "gain", "comp" };
/** CLEAN's controls, all per channel, in the model's order: INPUT (dB), THRESHOLD (dBFS), RATIO, ATTACK (ms),
    RELEASE (ms), KNEE (dB), DETECTOR (PEAK, RMS). Its look-ahead is fixed at 5 ms. */
inline constexpr const char* cleanControls[] = { "in", "thr", "ratio", "att", "rel", "knee", "det" };
} // namespace ParamIDs

class CompleteCompressorProcessor final : public juce::AudioProcessor
{
public:
    CompleteCompressorProcessor();
    ~CompleteCompressorProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Complete Compressor"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.05; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Default"; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::AudioProcessorParameter* getBypassParameter() const override { return bypassParam; }

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

    juce::AudioProcessorValueTreeState apvts;
    PresetManager presets;

    // editor state kept with the session
    std::atomic<float> uiScale { 1.0f };
    std::atomic<int> uiSlot { 0 };        // which slot the faceplate shows
    std::atomic<int> uiMeter { 0 };       // GR, IN, OUT
    std::atomic<int> uiChannel { 0 };     // the channel shown in DUAL and M/S

    cc::Engine& getEngine() noexcept { return engine; }
    /** True when the host has connected a sidechain input. */
    bool hasSidechain() const noexcept { return sidechainLive.load(); }
    /** The sample rate the engine runs at (0 before the host prepares it). */
    double getRate() const noexcept { return currentRate.load(); }

    /** The engine's settings from the parameters now. */
    cc::EngineParams readParams() const;

    /** Copies channel 1's controls of both slots to channel 2 (when STEREO leaves LINK, so both channels
        start where the linked pair was). */
    void copyChannelOneToTwo();

private:
    cc::Engine engine;
    juce::AudioProcessorParameter* bypassParam = nullptr;
    std::atomic<bool> sidechainLive { false };
    std::atomic<double> currentRate { 0.0 };

    struct Raw
    {
        std::atomic<float>* modelA = nullptr; std::atomic<float>* modelB = nullptr;
        std::atomic<float>* quality = nullptr; std::atomic<float>* renderQuality = nullptr;
        std::atomic<float>* calibration = nullptr; std::atomic<float>* scHpf = nullptr;
        std::atomic<float>* extKey = nullptr; std::atomic<float>* stereo = nullptr;
        std::atomic<float>* mix = nullptr; std::atomic<float>* output = nullptr;
        std::atomic<float>* autoGain = nullptr; std::atomic<float>* delta = nullptr;
        std::atomic<float>* bypass = nullptr;
        std::atomic<float>* la2a[2][2][3] {};   // [slot][channel][PR, GAIN, MODE]
        std::atomic<float>* la2aUnit[2][2] {};  // [slot][VOICE, HF]
        std::atomic<float>* m1176[2][2][5] {};  // [slot][channel][INPUT, OUTPUT, ATTACK, RELEASE, RATIO]
        std::atomic<float>* m1176Unit[2][2] {}; // [slot][R86 TRIM, Q-BIAS]
        std::atomic<float>* la3a[2][2][3] {};   // [slot][channel][PR, GAIN, MODE]
        std::atomic<float>* la3aUnit[2][2] {};  // [slot][RANGE, HF CONTOUR]
        std::atomic<float>* tg[2][2][6] {};     // [slot][channel][INPUT, OUTPUT, ATTACK, RELEASE, MODE, THD]
        std::atomic<float>* tgUnit[2][1] {};    // [slot][INPUT GAIN]
        std::atomic<float>* m670[2][2][3] {};   // [slot][channel][INPUT GAIN, THRESHOLD, TIME CONSTANT]
        std::atomic<float>* m670Unit[2][1] {};  // [slot][DC THRESHOLD]
        std::atomic<float>* n33609[2][2][9] {}; // [slot][channel][control, as n33609Controls]
        std::atomic<float>* clean[2][2][7] {};  // [slot][channel][control, as cleanControls]
    } raw;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CompleteCompressorProcessor)
};
