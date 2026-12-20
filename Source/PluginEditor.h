// Complete Compressor — editor (the faceplate in the approved mockup)
#pragma once

#include "PluginProcessor.h"
#include "ui/Face.h"

class CompleteCompressorEditor final : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit CompleteCompressorEditor (CompleteCompressorProcessor&);
    ~CompleteCompressorEditor() override;

    void paint (juce::Graphics&) override {}
    void resized() override {}

    static constexpr int kWidth = 1000, kHeight = 660;

    /** Saves the current settings as a preset file (what SAVE does once a file is chosen). */
    bool savePresetTo (const juce::File& file);

    class Faceplate;
    Faceplate& getFaceplate() noexcept { return *face; }

private:
    void timerCallback() override;
    void applySize();
    void showPresetMenu();
    void showQualityMenu();
    void chooseAndSavePreset();
    void chooseAndLoadPreset();
    void showProblem (const juce::String& title, const juce::String& message);
    void refreshPresetLabel();

    CompleteCompressorProcessor& proc;
    cc::ui::TapeLookAndFeel lnf;
    std::unique_ptr<Faceplate> face;
    juce::TooltipWindow tooltips { this, 600 };
    int savedFlashTicks = 0;
    std::unique_ptr<juce::FileChooser> fileChooser;
    float needle[2] = { -30.0f, -30.0f };
    double lastTick = 0.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CompleteCompressorEditor)
};
