// Complete Compressor — the faceplate's own controls (the approved mockup, Tools/gui/gen.py)
#pragma once

#include "Widgets.h"

namespace cc::ui
{
//==============================================================================
/** A white-bordered box of buttons in a row or a column, with an optional header (MODEL, MODE, RATIO), like
    Technical Tape's select boxes. The chosen cell is solid white with salmon letters. Cells can be hidden
    (OFF only in slot B), greyed out with a tooltip (a model not built yet), and can carry a small second
    line above the label (SLOT A / LA2A). */
class Segments final : public juce::Component, public juce::TooltipClient
{
public:
    struct Style
    {
        bool vertical = false;
        juce::String header;
        float headerLength = 0.0f;   // along the box (px), without the rule after it
        float textSize = 17.0f, spacing = 1.5f;
        float headerSize = 12.0f, headerSpacing = 2.0f;
    };

    Segments (juce::StringArray labels, Style style);

    std::function<void (int)> onPick;
    void setSelected (int index);
    int getSelected() const noexcept { return selected; }
    void setLabel (int index, const juce::String& text);
    void setSubLabels (juce::StringArray subs);   // the small line above each label
    void setCellVisible (int index, bool visible);
    void setCellEnabled (int index, bool enabled, const juce::String& tooltip = {});
    bool isCellEnabled (int index) const noexcept;
    bool isCellVisible (int index) const noexcept { return index >= 0 && index < (int) hidden.size() && ! hidden[(size_t) index]; }
    int getNumCells() const noexcept { return labels.size(); }
    /** Picks a cell as a click would (tests); a greyed-out or hidden cell does nothing. */
    void pick (int index);

    juce::String getTooltip() override;
    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

    static constexpr float kBorder = 3.0f, kRadius = 12.5f, kDisabledAlpha = 0.4f;

private:
    juce::Rectangle<float> cellArea (int index) const;
    int cellAt (juce::Point<float> p) const;
    int visibleCount() const;

    juce::StringArray labels, subs, tips;
    Style style;
    std::vector<bool> hidden, disabled;
    int selected = 0, hover = -1, pressed = -1;
};

//==============================================================================
/** A knob as the mockup draws it: white disc, salmon track, white value arc, the scale printed round it,
    dots for a stepped control, its name underneath and the value under the name. */
class FaceKnob final : public juce::Component
{
public:
    enum class Size { Big, Mid, Small };
    struct Mark { float pos; juce::String text; };

    FaceKnob (const juce::String& name, Size size, bool bipolar, std::vector<Mark> scale, int steps = 0);
    ~FaceKnob() override;

    ValueSlider slider;
    /** Puts the knob's centre on (cx, cy) in the parent. */
    void placeAt (float cx, float cy);
    juce::Point<float> getKnobCentre() const;
    /** The value arc's colour (yellow while auto gain cancels a makeup control). */
    void setValueColour (juce::Colour c);

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    juce::String name;
    Size size;
    std::vector<Mark> scale;
    int steps;
    float r, ringW, labelR, top, halfW;
};

//==============================================================================
/** The round meter: gain reduction (0 at the 0 VU mark, swinging left), input or output VU. A second,
    salmon needle shows the other channel when STEREO isn't on LINK. */
class CompVu final : public juce::Component
{
public:
    CompVu() { setInterceptsMouseClicks (false, false); }
    /** Needle positions in dB on the VU scale (already ballistic). */
    void setNeedles (float db1, float db2, bool showSecond);
    void setLabel (const juce::String& s);
    static float angleFor (float db) noexcept;
    void paint (juce::Graphics&) override;

    static constexpr float kRadius = 110.0f;

private:
    juce::String label { "GAIN REDUCTION" };
    float n1 = -30.0f, n2 = -30.0f;
    bool second = false;
};

//==============================================================================
/** A pill with a white border (EXT KEY, the channel picker): white with salmon letters when on, salmon with
    white letters when off. */
class OutlinePill final : public juce::Button
{
public:
    OutlinePill (const juce::String& label, float textSize, float spacing, float border);
    void paintButton (juce::Graphics&, bool over, bool down) override;
    void setDimmed (bool d) { if (d != dimmed) { dimmed = d; repaint(); } }
private:
    float size, spacing, border;
    bool dimmed = false;
};

/** A small rounded chip in the advanced panel: yellow with charcoal letters, or charcoal with white letters
    (RELEARN, the chosen voice). */
class Chip final : public juce::Button
{
public:
    Chip (const juce::String& label, float textSize = 11.0f, float spacing = 0.8f);
    void paintButton (juce::Graphics&, bool over, bool down) override;
    void setDark (bool d) { if (d != dark) { dark = d; repaint(); } }
    float idealWidth() const;
private:
    float size, spacing;
    bool dark = false;
};

/** A chip that is also a control: drag up or down to change it, double-click to type, Option-click to reset. */
class ChipSlider final : public ValueSlider
{
public:
    ChipSlider();
    std::function<juce::String (double)> format;
    void paint (juce::Graphics&) override;
    float idealWidth();
};

/** The advanced panel's reset arrow. */
class ResetButton final : public juce::Button
{
public:
    ResetButton() : juce::Button ("reset") {}
    void paintButton (juce::Graphics&, bool over, bool down) override;
};

} // namespace cc::ui
