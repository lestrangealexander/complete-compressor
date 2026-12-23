// Complete Compressor — editor
//
// Everything sits on a fixed 1000 x 660 faceplate in the approved mockup's coordinates (Tools/gui/gen.py),
// and the whole faceplate is scaled for the interface size option.
#include "PluginEditor.h"
#include "models/M670.h"
#include "models/N33609.h"
#include "ParamText.h"
#include "models/M1176.h"
#include "models/Tg.h"

using namespace cc::ui;

namespace
{
constexpr float kUiScales[] = { 0.75f, 0.9f, 1.0f, 1.25f, 1.5f, 2.0f };
const char* const kModelDesc[] = { "FET LIMITING AMPLIFIER \xc2\xb7 BLACKFACE LN", "OPTO LEVELING AMPLIFIER \xc2\xb7 TUBE",
                                   "OPTO LEVELING AMPLIFIER \xc2\xb7 SOLID STATE", "VARIABLE-MU TUBE LIMITER \xc2\xb7 FAIRCHILD",
                                   "ZENER LIMITER \xc2\xb7 TG12413", "DIODE BRIDGE LIMITER \xc2\xb7 COMPRESSOR \xc2\xb7 METAL KNOB" };
const char* const kQualityHelp[] = { "ECO: lightest, for big sessions (aliasing below -85 dB)",
                                     "STD: alias-free for mixing (the default)",
                                     "HQ: the most headroom against aliasing" };

// the mockup's geometry
const juce::Rectangle<float> kPanel { 18.0f, 124.0f, 722.0f, 350.0f };
constexpr float kHeaderMid = 145.5f;                 // the panel header's centre line
const juce::Point<float> kVuCentre { 862.0f, 262.0f };

juce::RangedAudioParameter& param (CompleteCompressorProcessor& p, const juce::String& id) { return *p.apvts.getParameter (id); }

void setPlain (juce::RangedAudioParameter& p, float value)
{
    value = p.getNormalisableRange().snapToLegalValue (value);
    p.beginChangeGesture();
    p.setValueNotifyingHost (p.convertTo0to1 (value));
    p.endChangeGesture();
}

juce::String minus() { return juce::String::fromUTF8 ("\xe2\x88\x92"); }

juce::String signedDb (float v, int decimals = 1)
{
    if (std::abs (v) < 0.05f) return juce::String (0.0f, decimals);
    return (v > 0.0f ? "+" : minus()) + juce::String (std::abs (v), decimals);
}

juce::String modelName (cc::ModelId m) { return m == cc::ModelId::Off ? juce::String ("OFF") : juce::String (cc::kModelNames[(int) m]); }
} // namespace

//==============================================================================
/** The white ADVANCED panel over the meter. */
class AdvPanel final : public juce::Component
{
public:
    AdvPanel()
    {
        addAndMakeVisible (reset);
        reset.setTooltip ("Reset this panel (calibration, render quality and the model's extras)");
        for (auto* c : { &cal, &hf, &trim, &qbias, &dc })
            addAndMakeVisible (c);
        for (auto* c : { &render, &agValue, &relearn, &vintage, &reissue })
            addAndMakeVisible (c);
        agValue.setInterceptsMouseClicks (false, false);   // a display, not a button
        relearn.setDark (true);
        cal.setTooltip ("The digital level of 0 VU (the hardware's +4 dBu). Drag, or double-click to type");
        render.setTooltip ("Quality used when the host renders or bounces offline");
        agValue.setTooltip ("Auto gain: what it adds now, and whether it has finished learning and holds");
        relearn.setTooltip ("Learn the auto gain again from the next few seconds of audio");
        hf.setTooltip ("The LA2A's rear R37 trim: high-frequency emphasis in the sidechain. Drag, or double-click to type");
        vintage.setTooltip ("The 1960s Teletronix voice");
        reissue.setTooltip ("The modern UA reissue voice: a little cleaner and brighter");
        trim.setTooltip ("The 1176's internal R86 distortion trim. NULL is the factory setting (least distortion); "
                         "either side adds even harmonics while it compresses. Drag, or double-click to type");
        qbias.setTooltip ("The 1176's internal Q-bias trim, as the loss it sets at rest (factory: 1 dB). "
                          "More loss: earlier, softer compression. Drag, or double-click to type");
        dc.setTooltip ("The 670's DC THRESHOLD (a screwdriver adjustment inside): the bias of the sidechain's 12AX7 pair, so where "
                       "limiting begins (the manual: it sets the 3 dB limiting point, THRESHOLD the 10 dB one). Higher limits from lower "
                       "levels with a softer knee. FACTORY gives Fairchild's curve 3. Drag, or double-click to type");
    }

    void setModelRows (cc::ModelId m)
    {
        rows = m;
        const bool la2a = m == cc::ModelId::LA2A, la3a = m == cc::ModelId::LA3A, m76 = m == cc::ModelId::M1176, tg = m == cc::ModelId::TG;
        for (auto* c : std::initializer_list<juce::Component*> { &vintage, &reissue }) c->setVisible (la2a || la3a || tg);
        dc.setVisible (m == cc::ModelId::M670);
        hf.setVisible (la2a || la3a);
        // the LA3A's rear GAIN switch and the TG's input gain toggle take the LA2A's voice chips
        vintage.setButtonText (la3a ? "30 dB" : (tg ? "LOW" : "VINTAGE"));
        reissue.setButtonText (la3a ? "50 dB" : (tg ? "HIGH" : "REISSUE"));
        vintage.setTooltip (la3a ? "The rear GAIN switch at 30 dB: its pad in, for line-level sources (the default)"
                                 : (tg ? "Input gain LOW: 1200 ohm, a softer drive (Chandler: 6 dB over the TG12413's unity input)" : "The 1960s Teletronix voice"));
        reissue.setTooltip (la3a ? "The rear GAIN switch at 50 dB: no pad (UREI: for sources under 0 dBm)"
                                 : (tg ? "Input gain HIGH: 300 ohm, 6 dB more drive into the limiter (like the RS168 prototype's)" : "The modern UA reissue voice: a little cleaner and brighter"));
        hf.setTooltip (la3a ? "The LA3A's rear HF contour (R28): more gain reduction above 1 kHz, about 10 dB more at 15 kHz fully up. Drag, or double-click to type"
                            : "The LA2A's rear R37 trim: high-frequency emphasis in the sidechain. Drag, or double-click to type");
        for (auto* c : std::initializer_list<juce::Component*> { &trim, &qbias }) c->setVisible (m76);
        layout();
        repaint();
    }

    void setVoice (int v)
    {
        vintage.setDark (v == 0);
        reissue.setDark (v == 1);
    }

    void setAgText (const juce::String& s)
    {
        if (agValue.getButtonText() != s) { agValue.setButtonText (s); layout(); }
    }

    void layout()
    {
        constexpr float right = 216.0f;
        auto place = [] (juce::Component& c, float x1, float w, float rowTop)
        {
            c.setBounds (juce::Rectangle<float> (x1 - w, rowTop + 9.0f, w, 22.0f).toNearestInt());
        };
        place (cal, right, cal.idealWidth(), 42.0f);
        place (render, right, render.idealWidth(), 82.0f);
        place (relearn, right, relearn.idealWidth(), 122.0f);
        place (agValue, right - relearn.idealWidth() - 6.0f, agValue.idealWidth(), 122.0f);
        const float rw = reissue.idealWidth() - 2.0f, vw = vintage.idealWidth() - 2.0f;
        place (reissue, right, rw, 162.0f);
        place (vintage, right - rw - 4.0f, vw, 162.0f);
        place (hf, right, hf.idealWidth(), 202.0f);
        place (trim, right, trim.idealWidth(), 162.0f);
        place (qbias, right, qbias.idealWidth(), 202.0f);
        place (dc, right, dc.idealWidth(), 162.0f);
        reset.setBounds (192, 8, 28, 28);
    }

    void resized() override { layout(); }

    void paint (juce::Graphics& g) override
    {
        const auto b = getLocalBounds().toFloat();
        g.setColour (col::white);
        g.fillRoundedRectangle (b, 14.0f);
        drawText (g, "ADVANCED", 16.0f, 13.0f + 12.5f * 0.95f, font (Weight::Bold, 12.5f, 2.2f), col::ink, Anchor::Start);
        const bool la2a = rows == cc::ModelId::LA2A, la3a = rows == cc::ModelId::LA3A, m76 = rows == cc::ModelId::M1176, tg = rows == cc::ModelId::TG;
        const bool f670 = rows == cc::ModelId::M670;
        const bool extras = la2a || la3a || m76 || tg || f670;
        const char* labels[] = { "CALIBRATION", "RENDER", "AG", la2a ? "VOICE" : (la3a ? "GAIN RANGE" : (m76 ? "DIST TRIM" : (tg ? "INPUT GAIN" : (f670 ? "DC THRESHOLD" : "MODEL")))),
                                 la2a ? "HF EMPHASIS" : (la3a ? "HF CONTOUR" : (m76 ? "Q-BIAS" : "")) };
        for (int i = 0; i < 5; ++i)
        {
            const float top = 42.0f + 40.0f * (float) i;
            if (i == 4 && (! extras || tg || f670)) break;
            g.setColour (col::yellowLn);
            g.fillRect (14.0f, top, 202.0f, 1.5f);
            drawText (g, labels[i], 14.0f, top + 20.0f + 10.5f * 0.36f, font (Weight::Bold, 10.5f, 1.5f), col::ink, Anchor::Start);
        }
        if (! extras)
            drawText (g, "No extra settings", 216.0f, 162.0f + 20.0f + 10.5f * 0.36f, font (Weight::SemiBold, 10.5f, 0.0f),
                      col::ink.withAlpha (0.75f), Anchor::End);
    }

    ResetButton reset;
    ChipSlider cal, hf, trim, qbias, dc;
    Chip render { "HQ" }, agValue { "LEARNING" }, relearn { "RELEARN" };
    Chip vintage { "VINTAGE", 10.0f, 0.9f }, reissue { "REISSUE", 10.0f, 0.9f };

private:
    cc::ModelId rows = cc::ModelId::LA2A;
};

//==============================================================================
class CompleteCompressorEditor::Faceplate final : public juce::Component, private juce::AsyncUpdater
{
public:
    Faceplate (CompleteCompressorProcessor& p, CompleteCompressorEditor& e) : proc (p), editor (e)
    {
        logo = pegasus (col::white);

        // ---- top strip
        for (auto* b : { &bypass, &delta })
        {
            b->setClickingTogglesState (true);
            addAndMakeVisible (b);
        }
        bypass.setBounds (18, 9, 84, 24);
        delta.setBounds (110, 9, 74, 24);
        bypass.setTooltip ("Bypass (ramped, latency kept)");
        delta.setTooltip ("Delta: hear only what the processing changes");
        buttonAtts.add (new juce::AudioProcessorValueTreeState::ButtonAttachment (proc.apvts, ParamIDs::bypass, bypass));
        buttonAtts.add (new juce::AudioProcessorValueTreeState::ButtonAttachment (proc.apvts, ParamIDs::delta, delta));

        addAndMakeVisible (quality);
        quality.setBounds (680, 9, 56, 24);
        quality.setTooltip ("Quality while playing: ECO, STD or HQ (oversampling for each model)");
        quality.onClick = [this] { editor.showQualityMenu(); };
        watch (ParamIDs::quality, [this] (float v)
        {
            quality.setLabel (cc::kQualityNames[juce::jlimit (0, 2, juce::roundToInt (v))]);
        });

        addAndMakeVisible (menuZone);
        addAndMakeVisible (saveZone);
        menuZone.setBounds (752, 9, 148, 24);
        saveZone.setBounds (900, 9, 82, 24);
        menuZone.onClick = [this] { editor.showPresetMenu(); };
        saveZone.onClick = [this] { editor.chooseAndSavePreset(); };

        // ---- slot, model and meter selectors
        addAndMakeVisible (slotBox);
        slotBox.setBounds (18, 58, 214, 52);
        slotBox.setSubLabels ({ "SLOT A", "SLOT B" });
        slotBox.onPick = [this] (int i) { proc.uiSlot.store (i); refreshAll(); };

        addAndMakeVisible (modelBox);
        modelBox.setBounds (248, 58, 492, 52);
        for (int m = 0; m < cc::kNumModels; ++m)
            if (! cc::modelAvailable ((cc::ModelId) m))
                modelBox.setCellEnabled (m, false, juce::String (cc::kModelNames[m]) + ": comes in a later build");
        modelBox.onPick = [this] (int i)
        {
            if (proc.uiSlot.load() == 0) { if (i < cc::kNumModels) setPlain (param (proc, ParamIDs::modelA), (float) i); }
            else setPlain (param (proc, ParamIDs::modelB), i == cc::kNumModels ? 0.0f : (float) (i + 1));
        };

        addAndMakeVisible (meterBox);
        meterBox.setBounds (772, 62, 180, 44);
        meterBox.onPick = [this] (int i) { proc.uiMeter.store (i); meterBox.setSelected (i); };
        meterBox.setSelected (proc.uiMeter.load());

        // ---- the panel header's channel picker (DUAL, M/S)
        for (int c = 0; c < 2; ++c)
        {
            auto& pill = chanPill[c];
            addAndMakeVisible (pill);
            pill.setBounds (c == 0 ? 597 : 665, 134, 62, 24);
            pill.onClick = [this, c] { proc.uiChannel.store (c); refreshAll(); };
        }

        // ---- the LA2A
        for (auto* k : { &prKnob, &gainKnob })
            addAndMakeVisible (k);
        prKnob.placeAt (150.0f, 302.0f);
        gainKnob.placeAt (590.0f, 302.0f);
        addAndMakeVisible (modeBox);
        modeBox.setBounds (302, 218, 136, 150);
        modeBox.onPick = [this] (int i) { if (modeParam != nullptr) setPlain (*modeParam, (float) i); };
        prKnob.slider.onDoubleClick = [this] { if (prParam != nullptr) openEntry (*prParam, prKnob.getKnobCentre(), 90); };
        gainKnob.slider.onDoubleClick = [this] { if (gainParam != nullptr) openEntry (*gainParam, gainKnob.getKnobCentre(), 90); };

        // ---- the 1176
        for (auto* k : { &inKnob, &outKnob, &attKnob, &relKnob })
            addAndMakeVisible (k);
        inKnob.placeAt (115.0f, 290.0f);
        outKnob.placeAt (610.0f, 290.0f);
        attKnob.placeAt (440.0f, 232.0f);
        relKnob.placeAt (440.0f, 378.0f);
        addAndMakeVisible (ratioBox);
        ratioBox.setBounds (222, 178, 118, 282);
        for (int i = 0; i < 4; ++i) ratioBox.setCellEnabled (i, true, ratioBox.getNumCells() > i ? juce::String ("Ratio ") + (i == 0 ? "20" : i == 1 ? "12" : i == 2 ? "8" : "4") + ":1" : juce::String());
        ratioBox.setCellEnabled (4, true, "All buttons in: late, hard, overshooting compression with lots of distortion");
        ratioBox.onPick = [this] (int i) { if (ratioParam != nullptr) setPlain (*ratioParam, (float) kRatioOfCell[i]); };
        inKnob.slider.setTooltip ("INPUT: drives the unit; more input, more gain reduction. Drag, or double-click to type");
        relKnob.slider.setTooltip ("RELEASE: 1 slowest (1.1 s) to 7 fastest (50 ms)");
        attKnob.slider.setTooltip (juce::String::fromUTF8 ("ATTACK: 1 slowest (800 \xc2\xb5s) to 7 fastest (20 \xc2\xb5s). Fully left clicks into OFF: no compression, just the amplifiers"));
        for (auto* k : { &inKnob, &outKnob, &attKnob, &relKnob })
            k->slider.onDoubleClick = [this, k]
            {
                if (auto* prm = paramOf (*k)) openEntry (*prm, k->getKnobCentre(), 110);
            };

        // ---- the TG
        for (auto* k : { &tgIn, &tgOut, &tgAtt, &tgRel })
            addAndMakeVisible (k);
        tgIn.placeAt (115.0f, 290.0f);
        tgOut.placeAt (610.0f, 290.0f);
        tgAtt.placeAt (440.0f, 232.0f);
        tgRel.placeAt (440.0f, 378.0f);
        addAndMakeVisible (tgModeBox);
        tgModeBox.setBounds (222, 178, 118, 212);
        tgModeBox.setCellEnabled (0, true, "COMP 1: EMI's 2:1 compressor (the circuit's own curve), slow times");
        tgModeBox.setCellEnabled (1, true, "COMP 2: COMP 1's curve with faster times, near LIMIT's");
        tgModeBox.setCellEnabled (2, true, "LIMIT: EMI's limiter, its knee rounded by three diodes; 8 ms attack at position 2");
        tgModeBox.onPick = [this] (int i) { if (tgModeParam != nullptr) setPlain (*tgModeParam, (float) i); };
        addAndMakeVisible (tgThd);
        tgThd.setBounds (222, 404, 118, 40);
        tgThd.setClickingTogglesState (true);
        tgThd.setTooltip ("THD: the limiter disengaged; the signal still runs through the zener cell and every amplifier. "
                          "INPUT drives the distortion: about 2 % at 0 dBu with INPUT full (Chandler's marks: .04 % at 7, 2 % at 11)");
        tgIn.slider.setTooltip ("INPUT: drives the limiter (there is no threshold control). 21 steps, the dial's 1 to 11 on every other one; "
                                "2 dB apart at the top, 3 dB below 6. Double-click to type a level in dB or a dial number");
        tgAtt.slider.setTooltip ("ATTACK: 11 positions; 2 is EMI's original. The time shown is the detector's for the mode chosen");
        tgRel.slider.setTooltip ("RELEASE: 21 positions; EMI's six originals are 3, 6, 10, 15, 18 and 21 (shown with a dot after the time)");
        for (auto* k : { &tgIn, &tgOut, &tgAtt, &tgRel })
            k->slider.onDoubleClick = [this, k]
            {
                if (auto* prm = paramOf (*k)) openEntry (*prm, k->getKnobCentre(), 110);
            };

        // ---- meter and the advanced panel
        addAndMakeVisible (vu);
        vu.setBounds (juce::Rectangle<float> (2.0f * CompVu::kRadius, 2.0f * CompVu::kRadius).withCentre (kVuCentre).toNearestInt());
        addAndMakeVisible (advButton);
        advButton.setBounds (930, 386, 46, 46);
        advButton.setTooltip ("Advanced settings");
        advButton.onClick = [this] { adv.setVisible (advButton.getToggleState()); };
        addChildComponent (adv);
        adv.setBounds (752, 116, 230, 270);
        shadow.setOwner (&adv);
        sliderAtts.add (new juce::SliderParameterAttachment (param (proc, ParamIDs::calibration), adv.cal));
        adv.cal.format = [] (double v) { return "0 VU = " + minus() + juce::String (std::abs (v), std::abs (v - std::round (v)) < 0.01 ? 0 : 1) + " dBFS"; };
        adv.cal.onDoubleClick = [this] { openEntry (param (proc, ParamIDs::calibration), adv.getBounds().toFloat().getCentre().withY (183.0f), 110); };
        adv.cal.onValueChange = [this] { adv.layout(); adv.cal.repaint(); };
        adv.render.onClick = [this] { showRenderMenu(); };
        watch (ParamIDs::renderQuality, [this] (float v)
        {
            adv.render.setButtonText (cc::kQualityNames[juce::jlimit (0, 2, juce::roundToInt (v))]);
            adv.layout();
        });
        adv.relearn.onClick = [this] { proc.getEngine().relearnAutoGain(); };
        adv.vintage.onClick = [this] { if (voiceParam != nullptr) setPlain (*voiceParam, 0.0f); };
        adv.reissue.onClick = [this] { if (voiceParam != nullptr) setPlain (*voiceParam, 1.0f); };
        adv.hf.format = [this] (double v)
        {
            if (shownModel() == cc::ModelId::LA3A)
                return juce::String::fromUTF8 ("R28 \xc2\xb7 ") + (v < 0.05 ? juce::String ("FLAT") : juce::String (juce::roundToInt (v)) + " %");
            return juce::String::fromUTF8 ("R37 \xc2\xb7 ") + juce::String (juce::roundToInt (v)) + " %";
        };
        adv.hf.onDoubleClick = [this] { if (hfParam != nullptr) openEntry (*hfParam, adv.getBounds().toFloat().getCentre().withY (339.0f), 90); };
        adv.hf.onValueChange = [this] { adv.layout(); adv.hf.repaint(); };
        adv.reset.onClick = [this] { resetAdvanced(); };
        adv.trim.format = [] (double v)
        {
            if (std::abs (v - cc::m1176::kTrimNull) < 0.004) return juce::String::fromUTF8 ("R86 \xc2\xb7 NULL");
            return juce::String::fromUTF8 ("R86 \xc2\xb7 ") + juce::String (juce::roundToInt (100.0 * v + 0.5)) + juce::String::fromUTF8 (" \xce\xa9");
        };
        adv.qbias.format = [] (double v) { return juce::String (v, 2) + " dB AT REST"; };
        adv.trim.onDoubleClick = [this] { if (trimParam != nullptr) openEntry (*trimParam, adv.getBounds().toFloat().getCentre().withY (299.0f), 90); };
        adv.qbias.onDoubleClick = [this] { if (qbiasParam != nullptr) openEntry (*qbiasParam, adv.getBounds().toFloat().getCentre().withY (339.0f), 90); };
        adv.trim.onValueChange = [this] { adv.layout(); adv.trim.repaint(); };
        adv.qbias.onValueChange = [this] { adv.layout(); adv.qbias.repaint(); };
        adv.dc.format = [] (double v)
        {
            return std::abs (v - cc::m670::kFactoryDc) < 0.005 ? juce::String::fromUTF8 ("FACTORY \xc2\xb7 ") + juce::String (v, 1) : juce::String (v, 1);
        };
        adv.dc.onDoubleClick = [this] { if (dcParam != nullptr) openEntry (*dcParam, adv.getBounds().toFloat().getCentre().withY (299.0f), 90); };
        adv.dc.onValueChange = [this] { adv.layout(); adv.dc.repaint(); };

        // ---- the 33609: the limiter's row above the compressor's, as on the unit
        for (auto* k : { &nLthr, &nLrec, &nCthr, &nRatio, &nCrec, &nGain })
        {
            addChildComponent (k);
            k->slider.onDoubleClick = [this, k]
            {
                if (auto* prm = paramOf (*k)) openEntry (*prm, k->getKnobCentre(), 110);
            };
        }
        nLthr.placeAt (190.0f, 222.0f);
        nLrec.placeAt (320.0f, 222.0f);
        nCthr.placeAt (190.0f, 392.0f);
        nRatio.placeAt (320.0f, 392.0f);
        nCrec.placeAt (450.0f, 392.0f);
        nGain.placeAt (580.0f, 392.0f);
        for (auto* b : { &nFast, &nLim, &nComp })
        {
            addChildComponent (b);
            b->setClickingTogglesState (true);
        }
        nFast.setBounds (400, 204, 96, 36);
        nLim.setBounds (516, 204, 124, 36);
        nComp.setBounds (644, 374, 88, 36);
        nLthr.slider.setTooltip ("Limiter THRESHOLD: the level it holds the output to, +4 to +15 dBu (Neve's calibration: a +20 dBu input "
                                 "comes out at this level). Double-click to type");
        nLrec.slider.setTooltip ("Limiter RECOVERY: 50, 100, 200 or 800 ms; A1 and A2 recover fast from short peaks (from 40 and 150 ms) "
                                 "and slowly from sustained limiting (to 1.5 and 3 s). Double-click to type");
        nFast.setTooltip ("Limiter ATTACK: FAST 2 ms (R30 beside R28), otherwise 4 ms");
        nLim.setTooltip ("LIMIT IN: the limiter's sidechain on (it hears the amplifier's output, after the make-up)");
        nCthr.slider.setTooltip ("Compressor THRESHOLD: -20 to +10 dBu in 2 dB steps. Double-click to type");
        nRatio.slider.setTooltip ("RATIO: 1.5, 2, 3, 4 or 6 to 1, from the ratio network's diodes (a soft knee). Double-click to type");
        nCrec.slider.setTooltip ("Compressor RECOVERY: 100, 400, 800 or 1500 ms; A1 and A2 recover fast from short peaks and slowly "
                                 "(to 800 and 1500 ms) from sustained compression. Double-click to type");
        nComp.setTooltip ("COMPRESS IN: the compressor's sidechain and GAIN MAKE-UP on");

        // ---- the 670
        for (auto* k : { &fIn, &fThr, &fTc })
        {
            addChildComponent (k);
            k->slider.onDoubleClick = [this, k]
            {
                if (auto* prm = paramOf (*k)) openEntry (*prm, k->getKnobCentre(), 110);
            };
        }
        fIn.placeAt (140.0f, 290.0f);
        fThr.placeAt (370.0f, 290.0f);
        fTc.placeAt (600.0f, 290.0f);
        fIn.slider.setTooltip ("INPUT GAIN: Fairchild's 600 ohm bridged-T, 1 dB a step. About -10 dB is unity gain with no limiting "
                               "(the manual's set-up); more drives the 6386s harder. Double-click to type");
        fThr.slider.setTooltip ("THRESHOLD (the AC threshold): how much of the output the sidechain hears. 0 is no limiting at all; "
                                "the first half of the turn covers only a quarter of the range (R113's tap), the factory curve is fully up. "
                                "Double-click to type");
        fTc.slider.setTooltip ("TIME CONSTANT: attack and release (from 10 dB of limiting). 5 and 6 release fast after single peaks "
                               "and slowly once the limiting goes on. Double-click to type");

        // ---- shared controls along the bottom
        addAndMakeVisible (scHpf);
        scHpf.placeAt (418.0f, 548.0f);
        attachKnob (scHpf, ParamIDs::scHpf, 90);
        scHpf.slider.setTooltip ("High-pass filter on the detector, so low end doesn't drive the compression");

        addAndMakeVisible (stereoBox);
        stereoBox.setBounds (482, 510, 173, 42);
        stereoBox.onPick = [this] (int i)
        {
            auto& sp = param (proc, ParamIDs::stereo);
            const int was = juce::roundToInt (sp.convertFrom0to1 (sp.getValue()));
            if (was == (int) cc::StereoMode::Link && i != (int) cc::StereoMode::Link) proc.copyChannelOneToTwo();
            setPlain (sp, (float) i);
        };
        watch (ParamIDs::stereo, [this] (float v)
        {
            stereoBox.setSelected (juce::jlimit (0, 2, juce::roundToInt (v)));
            triggerAsyncUpdate();
        });

        addAndMakeVisible (extKey);
        extKey.setBounds (482, 566, 173, 36);
        extKey.setClickingTogglesState (true);
        buttonAtts.add (new juce::AudioProcessorValueTreeState::ButtonAttachment (proc.apvts, ParamIDs::extKey, extKey));

        addAndMakeVisible (mix);
        mix.placeAt (722.0f, 548.0f);
        attachKnob (mix, ParamIDs::mix, 90);

        addAndMakeVisible (ag);
        ag.setBounds (791, 520, 56, 56);
        ag.setTooltip ("Auto gain: learns the level change over a few seconds, then holds it");
        buttonAtts.add (new juce::AudioProcessorValueTreeState::ButtonAttachment (proc.apvts, ParamIDs::autoGain, ag));
        watch (ParamIDs::autoGain, [this] (float v) { refreshMakeup (v > 0.5f); });

        addAndMakeVisible (output);
        output.placeAt (916.0f, 548.0f);
        attachKnob (output, ParamIDs::output, 90);

        // a parameter's listeners hear of a change before its stored value moves, so the panel is rebuilt
        // from the stored values a moment later
        watch (ParamIDs::modelA, [this] (float) { triggerAsyncUpdate(); });
        watch (ParamIDs::modelB, [this] (float) { triggerAsyncUpdate(); });

        addChildComponent (entry);
        addMouseListener (&clickAway, true);   // a click anywhere else applies an open type-in box

        for (auto* a : watchers) a->sendInitialUpdate();
        refreshAll();
    }

    ~Faceplate() override
    {
        cancelPendingUpdate();
        removeMouseListener (&clickAway);
    }

    void handleAsyncUpdate() override { refreshAll(); }

    //==============================================================================
    /** The model in the slot shown, its channel, and everything that depends on them. */
    void refreshAll()
    {
        const int slot = proc.uiSlot.load();
        const auto ep = proc.readParams();
        const auto shown = shownModel();
        const bool linked = ep.stereo == cc::StereoMode::Link;
        const int ch = linked ? 0 : proc.uiChannel.load();

        slotBox.setSelected (slot);
        slotBox.setLabel (0, modelName (rawModel (0)));
        slotBox.setLabel (1, modelName (rawModel (1)));
        modelBox.setCellVisible (cc::kNumModels, slot == 1);
        modelBox.setSelected (shown == cc::ModelId::Off ? cc::kNumModels : (int) shown);
        stereoBox.setLabel (2, shown == cc::ModelId::M670 ? "LAT/V" : "M/S");

        const bool ms = ep.stereo == cc::StereoMode::MidSide;
        const bool showChannels = ! linked && shown != cc::ModelId::Off;
        for (int c = 0; c < 2; ++c)
        {
            chanPill[c].setVisible (showChannels);
            chanPill[c].setToggleState (c == ch, juce::dontSendNotification);
            chanPill[c].setButtonText (ms ? (shown == cc::ModelId::M670 ? (c == 0 ? "LAT" : "VERT") : (c == 0 ? "MID" : "SIDE"))
                                          : (c == 0 ? "CH 1" : "CH 2"));
        }

        // the LA2A's controls follow the slot and channel shown; the LA3A has the same front panel, so the
        // same controls serve it (its rear GAIN switch takes the voice chips)
        const bool la3a = shown == cc::ModelId::LA3A, opto = shown == cc::ModelId::LA2A || la3a;
        for (auto* c : std::initializer_list<juce::Component*> { &prKnob, &gainKnob, &modeBox })
            c->setVisible (opto);
        const char* optoId = la3a ? "la3a" : "la2a";
        const auto id = [slot, ch, optoId] (const char* control, bool perChannel)
        { return ParamIDs::slotParam (slot, optoId, control, perChannel ? ch : 0); };
        prParam = &param (proc, id ("pr", true));
        gainParam = &param (proc, id ("gain", true));
        modeParam = &param (proc, id ("mode", true));
        voiceParam = &param (proc, id (la3a ? "range" : "voice", false));
        hfParam = &param (proc, id ("hf", false));
        // the old attachments go first, or they would write the new parameter's value into the old one
        prAtt.reset(); gainAtt.reset(); hfAtt.reset(); modeAtt.reset(); voiceAtt.reset();
        prAtt = std::make_unique<juce::SliderParameterAttachment> (*prParam, prKnob.slider);
        gainAtt = std::make_unique<juce::SliderParameterAttachment> (*gainParam, gainKnob.slider);
        hfAtt = std::make_unique<juce::SliderParameterAttachment> (*hfParam, adv.hf);
        modeAtt = std::make_unique<juce::ParameterAttachment> (*modeParam, [this] (float v) { modeBox.setSelected (juce::roundToInt (v)); });
        voiceAtt = std::make_unique<juce::ParameterAttachment> (*voiceParam, [this] (float v)
        {
            adv.setVoice (juce::roundToInt (v));
            repaint (kPanel.toNearestInt());
        });
        modeAtt->sendInitialUpdate();
        voiceAtt->sendInitialUpdate();

        // the 1176's controls likewise (its trims belong to the unit)
        const bool m76 = shown == cc::ModelId::M1176;
        for (auto* c : std::initializer_list<juce::Component*> { &inKnob, &outKnob, &attKnob, &relKnob, &ratioBox })
            c->setVisible (m76);
        const auto id76 = [slot, ch] (const char* control, bool perChannel)
        { return ParamIDs::slotParam (slot, "1176", control, perChannel ? ch : 0); };
        inParam = &param (proc, id76 ("in", true));
        outParam = &param (proc, id76 ("out", true));
        attParam = &param (proc, id76 ("att", true));
        relParam = &param (proc, id76 ("rel", true));
        ratioParam = &param (proc, id76 ("ratio", true));
        trimParam = &param (proc, id76 ("trim", false));
        qbiasParam = &param (proc, id76 ("qbias", false));
        inAtt.reset(); outAtt.reset(); attAtt.reset(); relAtt.reset(); ratioAtt.reset(); trimAtt.reset(); qbiasAtt.reset();
        inAtt = std::make_unique<juce::SliderParameterAttachment> (*inParam, inKnob.slider);
        outAtt = std::make_unique<juce::SliderParameterAttachment> (*outParam, outKnob.slider);
        attAtt = std::make_unique<juce::SliderParameterAttachment> (*attParam, attKnob.slider);
        relAtt = std::make_unique<juce::SliderParameterAttachment> (*relParam, relKnob.slider);
        trimAtt = std::make_unique<juce::SliderParameterAttachment> (*trimParam, adv.trim);
        qbiasAtt = std::make_unique<juce::SliderParameterAttachment> (*qbiasParam, adv.qbias);
        ratioAtt = std::make_unique<juce::ParameterAttachment> (*ratioParam, [this] (float v)
        {
            const int r = juce::jlimit (0, 4, juce::roundToInt (v));
            for (int i = 0; i < 5; ++i)
                if (kRatioOfCell[i] == r) ratioBox.setSelected (i);
        });
        ratioAtt->sendInitialUpdate();

        // the 33609's controls, all per channel
        const bool n336 = shown == cc::ModelId::N33609;
        for (auto* c : std::initializer_list<juce::Component*> { &nLthr, &nLrec, &nCthr, &nRatio, &nCrec, &nGain, &nFast, &nLim, &nComp })
            c->setVisible (n336);
        const auto idN = [slot, ch] (const char* control) { return ParamIDs::slotParam (slot, "33609", control, ch); };
        nLthrParam = &param (proc, idN ("lthr"));
        nLrecParam = &param (proc, idN ("lrec"));
        nCthrParam = &param (proc, idN ("cthr"));
        nRatioParam = &param (proc, idN ("ratio"));
        nCrecParam = &param (proc, idN ("crec"));
        nGainParam = &param (proc, idN ("gain"));
        nLthrAtt.reset(); nLrecAtt.reset(); nCthrAtt.reset(); nRatioAtt.reset(); nCrecAtt.reset(); nGainAtt.reset();
        nFastAtt.reset(); nLimAtt.reset(); nCompAtt.reset();
        nLthrAtt = std::make_unique<juce::SliderParameterAttachment> (*nLthrParam, nLthr.slider);
        nLrecAtt = std::make_unique<juce::SliderParameterAttachment> (*nLrecParam, nLrec.slider);
        nCthrAtt = std::make_unique<juce::SliderParameterAttachment> (*nCthrParam, nCthr.slider);
        nRatioAtt = std::make_unique<juce::SliderParameterAttachment> (*nRatioParam, nRatio.slider);
        nCrecAtt = std::make_unique<juce::SliderParameterAttachment> (*nCrecParam, nCrec.slider);
        nGainAtt = std::make_unique<juce::SliderParameterAttachment> (*nGainParam, nGain.slider);
        nFastAtt = std::make_unique<juce::ButtonParameterAttachment> (param (proc, idN ("lfast")), nFast);
        nLimAtt = std::make_unique<juce::ButtonParameterAttachment> (param (proc, idN ("lim")), nLim);
        nCompAtt = std::make_unique<juce::ButtonParameterAttachment> (param (proc, idN ("comp")), nComp);

        // the 670's controls (its DC THRESHOLD on the advanced panel, one per unit)
        const bool f670 = shown == cc::ModelId::M670;
        for (auto* c : std::initializer_list<juce::Component*> { &fIn, &fThr, &fTc })
            c->setVisible (f670);
        const auto idF = [slot, ch] (const char* control, bool perChannel)
        { return ParamIDs::slotParam (slot, "670", control, perChannel ? ch : 0); };
        fInParam = &param (proc, idF ("in", true));
        fThrParam = &param (proc, idF ("thr", true));
        fTcParam = &param (proc, idF ("tc", true));
        dcParam = &param (proc, idF ("dc", false));
        fInAtt.reset(); fThrAtt.reset(); fTcAtt.reset(); dcAtt.reset();
        fInAtt = std::make_unique<juce::SliderParameterAttachment> (*fInParam, fIn.slider);
        fThrAtt = std::make_unique<juce::SliderParameterAttachment> (*fThrParam, fThr.slider);
        fTcAtt = std::make_unique<juce::SliderParameterAttachment> (*fTcParam, fTc.slider);
        dcAtt = std::make_unique<juce::SliderParameterAttachment> (*dcParam, adv.dc);

        // the TG's controls likewise (its input gain toggle belongs to the unit, on the voice chips)
        const bool tg = shown == cc::ModelId::TG;
        for (auto* c : std::initializer_list<juce::Component*> { &tgIn, &tgOut, &tgAtt, &tgRel, &tgModeBox, &tgThd })
            c->setVisible (tg);
        const auto idTg = [slot, ch] (const char* control, bool perChannel)
        { return ParamIDs::slotParam (slot, "tg", control, perChannel ? ch : 0); };
        tgInParam = &param (proc, idTg ("in", true));
        tgOutParam = &param (proc, idTg ("out", true));
        tgAttParam = &param (proc, idTg ("att", true));
        tgRelParam = &param (proc, idTg ("rel", true));
        tgModeParam = &param (proc, idTg ("mode", true));
        tgThdParam = &param (proc, idTg ("thd", true));
        tgInAtt.reset(); tgOutAtt.reset(); tgAttAtt.reset(); tgRelAtt.reset(); tgModeAtt.reset(); tgThdAtt.reset();
        tgInAtt = std::make_unique<juce::SliderParameterAttachment> (*tgInParam, tgIn.slider);
        tgOutAtt = std::make_unique<juce::SliderParameterAttachment> (*tgOutParam, tgOut.slider);
        tgAttAtt = std::make_unique<juce::SliderParameterAttachment> (*tgAttParam, tgAtt.slider);
        tgRelAtt = std::make_unique<juce::SliderParameterAttachment> (*tgRelParam, tgRel.slider);
        tgThdAtt = std::make_unique<juce::ButtonParameterAttachment> (*tgThdParam, tgThd);
        // ATTACK and RELEASE read in the chosen mode's times
        tgAtt.slider.textFromValueFunction = [this] (double v)
        {
            const int p = juce::jlimit (1, cc::tg::kAttackSteps, juce::roundToInt (v));
            return juce::String (p) + juce::String::fromUTF8 (" \xc2\xb7 ") + tgTime (cc::tg::kAttackMs[tgMode()][p - 1]);
        };
        tgRel.slider.textFromValueFunction = [this] (double v)
        {
            const int p = juce::jlimit (1, cc::tg::kReleaseSteps, juce::roundToInt (v));
            return juce::String (p) + juce::String::fromUTF8 (" \xc2\xb7 ") + tgTime (cc::tg::kReleaseMs[tgMode()][p - 1])
                   + (cc::tg::whiteRelease (p) ? juce::String::fromUTF8 (" \xe2\x80\xa2") : juce::String());
        };
        tgModeAtt = std::make_unique<juce::ParameterAttachment> (*tgModeParam, [this] (float v)
        {
            tgModeBox.setSelected (juce::jlimit (0, 2, juce::roundToInt (v)));
            tgAtt.repaint();
            tgRel.repaint();
        });
        tgModeAtt->sendInitialUpdate();
        if (tg) voiceParam = &param (proc, idTg ("high", false));
        if (tg)
        {
            voiceAtt.reset();
            voiceAtt = std::make_unique<juce::ParameterAttachment> (*voiceParam, [this] (float v)
            {
                adv.setVoice (juce::roundToInt (v));
                repaint (kPanel.toNearestInt());
            });
            voiceAtt->sendInitialUpdate();
        }
        adv.setModelRows (shown);
        refreshMakeup();
        repaint();
    }

    /** GAIN turns yellow while auto gain cancels its level (it then sets how hard the amplifier is driven). */
    void refreshMakeup() { refreshMakeup (proc.apvts.getRawParameterValue (ParamIDs::autoGain)->load() > 0.5f); }
    void refreshMakeup (bool agOn)
    {
        gainKnob.setValueColour (agOn ? col::yellow : col::white);
        gainKnob.slider.setTooltip (agOn ? (shownModel() == cc::ModelId::LA3A ? "AG is on: it holds the level, so GAIN sets how hard the amplifier is driven"
                                                                              : "AG is on: it holds the level, so GAIN sets how hard the tube amplifier is driven")
                                         : "Makeup gain");
        outKnob.setValueColour (agOn ? col::yellow : col::white);
        outKnob.slider.setTooltip (agOn ? "AG is on: it holds the level, so OUTPUT sets how hard the line amplifier is driven. Double-click to type"
                                        : "OUTPUT: the line amplifier's level. Double-click to type");
        nGain.setValueColour (agOn ? col::yellow : col::white);
        nGain.slider.setTooltip (agOn ? "AG is on: it holds the level, so GAIN MAKE-UP sets how hard the amplifier and the limiter are driven. Double-click to type"
                                      : "GAIN MAKE-UP: 0 to 20 dB in 2 dB steps (the amplifier's feedback; only while COMPRESS IN is on). Double-click to type");
        tgOut.setValueColour (agOn ? col::yellow : col::white);
        tgOut.slider.setTooltip (agOn ? "AG is on: it holds the level, so OUTPUT (S3, +-10 dB in 1 dB steps) sets how hard the line amplifier is driven. Double-click to type"
                                      : "OUTPUT: S3, +-10 dB in 1 dB steps into the line amplifier. Double-click to type");
    }

    juce::RangedAudioParameter* paramOf (const FaceKnob& k) const
    {
        if (&k == &inKnob) return inParam;
        if (&k == &outKnob) return outParam;
        if (&k == &attKnob) return attParam;
        if (&k == &relKnob) return relParam;
        if (&k == &tgIn) return tgInParam;
        if (&k == &tgOut) return tgOutParam;
        if (&k == &tgAtt) return tgAttParam;
        if (&k == &tgRel) return tgRelParam;
        if (&k == &nLthr) return nLthrParam;
        if (&k == &nLrec) return nLrecParam;
        if (&k == &nCthr) return nCthrParam;
        if (&k == &nRatio) return nRatioParam;
        if (&k == &nCrec) return nCrecParam;
        if (&k == &nGain) return nGainParam;
        if (&k == &fIn) return fInParam;
        if (&k == &fThr) return fThrParam;
        if (&k == &fTc) return fTcParam;
        return nullptr;
    }

    int tgMode() const
    {
        return tgModeParam != nullptr ? juce::jlimit (0, 2, juce::roundToInt (tgModeParam->convertFrom0to1 (tgModeParam->getValue()))) : 2;
    }

    static juce::String tgTime (float ms)
    {
        if (ms < 1000.0f) return juce::String (juce::roundToInt (ms)) + " ms";
        // seconds as the panel prints them: 1, 1.2, 1.25
        const int cs = juce::roundToInt (ms / 10.0f);
        return juce::String (cs / 100) + (cs % 100 == 0 ? juce::String() : "." + (cs % 10 == 0 ? juce::String ((cs % 100) / 10) : juce::String (cs % 100).paddedLeft ('0', 2))) + " s";
    }

    cc::ModelId rawModel (int slot) const
    {
        if (slot == 0) return (cc::ModelId) juce::jlimit (0, cc::kNumModels - 1, juce::roundToInt (proc.apvts.getRawParameterValue (ParamIDs::modelA)->load()));
        const int b = juce::jlimit (0, cc::kNumModels, juce::roundToInt (proc.apvts.getRawParameterValue (ParamIDs::modelB)->load()));
        return b == 0 ? cc::ModelId::Off : (cc::ModelId) (b - 1);
    }

    cc::ModelId shownModel() const { return rawModel (proc.uiSlot.load()); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (col::salmon);
        g.setColour (col::yellow);
        g.fillRect (0, 0, kWidth, 42);
        drawText (g, "OS", 662.0f, 26.0f, font (Weight::SemiBold, 13.0f, 1.6f), col::ink);
        g.setColour (col::white);
        g.fillRoundedRectangle (752.0f, 9.0f, 230.0f, 24.0f, 12.0f);
        juce::Path divider;
        divider.startNewSubPath (900.0f, 14.0f);
        divider.lineTo (900.0f, 28.0f);
        g.setColour (col::ink.withAlpha (0.3f));
        strokeRound (g, divider, 1.5f);

        // the model panel: frame, header rule, name, description, link state
        g.setColour (col::white);
        g.drawRoundedRectangle (kPanel.reduced (1.5f), 12.5f, 3.0f);
        g.fillRect (kPanel.getX() + 1.5f, 164.0f, kPanel.getWidth() - 3.0f, 3.0f);
        const int slot = proc.uiSlot.load();
        const auto m = shownModel();
        const auto ep = proc.readParams();
        const auto nameFont = font (Weight::Bold, 21.0f, 2.2f);
        const juce::String name = (slot == 1 && m == cc::ModelId::Off) ? juce::String ("SLOT B") : modelName (m);
        drawText (g, name, 37.0f, kHeaderMid + 21.0f * 0.36f, nameFont, col::white, Anchor::Start);
        const float descX = 37.0f + textWidth (nameFont, name) + 2.2f + 14.0f;
        const juce::String desc = m == cc::ModelId::Off ? juce::String ("NOTHING CHAINED AFTER SLOT A") : juce::String::fromUTF8 (kModelDesc[(int) m]);
        drawText (g, desc, descX, kHeaderMid + 11.5f * 0.36f, font (Weight::SemiBold, 11.5f, 1.6f), col::white, Anchor::Start);
        if (ep.stereo == cc::StereoMode::Link && m != cc::ModelId::Off)
            drawText (g, "STEREO LINKED", 727.0f, kHeaderMid + 11.5f * 0.36f, font (Weight::Bold, 11.5f, 1.8f), col::white, Anchor::End);

        const float cx = kPanel.getCentreX();
        if (m == cc::ModelId::Off)
        {
            drawText (g, "SLOT B IS EMPTY", cx, 292.0f, font (Weight::Bold, 18.0f, 3.0f), col::white);
            drawText (g, "Pick a model to run after slot A", cx, 320.0f, font (Weight::Medium, 14.0f, 0.4f), col::white);
        }
        else if (! cc::modelAvailable (m))
        {
            drawText (g, modelName (m) + " COMES IN A LATER BUILD", cx, 292.0f, font (Weight::Bold, 18.0f, 3.0f), col::white);
            drawText (g, "Until then this slot passes the signal through untouched", cx, 320.0f, font (Weight::Medium, 14.0f, 0.4f), col::white);
        }
        else if (m == cc::ModelId::LA3A)
        {
            const int r = voiceParam != nullptr ? juce::roundToInt (voiceParam->convertFrom0to1 (voiceParam->getValue())) : 0;
            drawText (g, juce::String::fromUTF8 ("GAIN \xc2\xb7 ") + (r == 0 ? "30 dB" : "50 dB"), 370.0f, 395.0f,
                      font (Weight::Bold, 11.0f, 1.6f), col::ink.withAlpha (0.75f));
        }
        else if (m == cc::ModelId::TG)
        {
            const int hi = voiceParam != nullptr ? juce::roundToInt (voiceParam->convertFrom0to1 (voiceParam->getValue())) : 0;
            drawText (g, juce::String::fromUTF8 ("INPUT GAIN \xc2\xb7 ") + (hi == 0 ? "LOW" : "HIGH"), 281.0f, 462.0f,
                      font (Weight::Bold, 11.0f, 1.6f), col::ink.withAlpha (0.75f));
        }
        else if (m == cc::ModelId::N33609)
        {
            drawText (g, "LIMIT", 38.0f, 226.0f, font (Weight::Bold, 11.5f, 2.2f), col::ink.withAlpha (0.75f), Anchor::Start);
            drawText (g, "COMPRESS", 38.0f, 396.0f, font (Weight::Bold, 11.5f, 2.2f), col::ink.withAlpha (0.75f), Anchor::Start);
        }
        else if (m == cc::ModelId::LA2A)
        {
            const int voice = voiceParam != nullptr ? juce::roundToInt (voiceParam->convertFrom0to1 (voiceParam->getValue())) : 0;
            drawText (g, juce::String::fromUTF8 ("VOICE \xc2\xb7 ") + (voice == 0 ? "VINTAGE" : "REISSUE"), 370.0f, 395.0f,
                      font (Weight::Bold, 11.0f, 1.6f), col::ink.withAlpha (0.75f));
        }

        // readout under the meter
        drawText (g, readout, 852.0f, 407.0f, font (Weight::Bold, 15.0f, 1.2f), col::white);

        // badge and wordmark
        g.setColour (col::salmon);
        g.fillRoundedRectangle (23.5f, 501.5f, 117.0f, 117.0f, 11.0f);
        g.setColour (col::white);
        g.drawRoundedRectangle (23.5f, 501.5f, 117.0f, 117.0f, 11.0f, 3.0f);
        if (logo != nullptr)
            logo->drawWithin (g, { 36.0f, 512.0f, 92.0f, 94.0f }, juce::RectanglePlacement::centred, 1.0f);
        drawText (g, "Sound Aquarium Recording", 158.0f, 532.0f, font (Weight::Medium, 11.0f, 0.0f), col::white, Anchor::Start);
        drawText (g, "COMPLETE", 158.0f, 556.0f, font (Weight::Bold, 17.0f, 3.2f), col::white, Anchor::Start);
        drawText (g, "Compressor", 154.0f, 600.0f, scriptFont (42.0f), col::white, Anchor::Start);
        drawText (g, "STEREO", 568.5f, 503.0f, font (Weight::Bold, 11.0f, 2.2f), col::white);
    }

    void attachKnob (FaceKnob& k, const char* id, int entryWidth)
    {
        auto& p = param (proc, id);
        sliderAtts.add (new juce::SliderParameterAttachment (p, k.slider));
        k.slider.onDoubleClick = [this, &k, &p, entryWidth] { openEntry (p, k.getKnobCentre(), entryWidth); };
    }

    void watch (const char* id, std::function<void (float)> fn)
    {
        watchers.add (new juce::ParameterAttachment (param (proc, id), std::move (fn)));
    }

    /** Type-in box centred on `at` (faceplate coordinates); the typed value is clamped to the parameter. */
    void openEntry (juce::RangedAudioParameter& p, juce::Point<float> at, int width)
    {
        constexpr int h = 30;
        auto area = juce::Rectangle<int> (width, h).withCentre (at.roundToInt());
        area = area.constrainedWithin ({ 4, 4, kWidth - 8, kHeight - 8 });
        entry.open (area, p.getCurrentValueAsText(), [&p] (const juce::String& text)
        {
            const float v = p.convertFrom0to1 (p.getValueForText (text));
            setPlain (p, v);
        });
    }

    void showRenderMenu()
    {
        juce::PopupMenu m;
        m.addSectionHeader ("QUALITY WHEN RENDERING");
        auto& rp = param (proc, ParamIDs::renderQuality);
        const int current = juce::roundToInt (rp.convertFrom0to1 (rp.getValue()));
        for (int i = 0; i < cc::kNumQualities; ++i)
            m.addItem (i + 1, cc::kQualityNames[i], true, i == current);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&adv.render), [this] (int r)
        {
            if (r > 0) setPlain (param (proc, ParamIDs::renderQuality), (float) (r - 1));
        });
    }

    void resetAdvanced()
    {
        setPlain (param (proc, ParamIDs::calibration), -18.0f);
        setPlain (param (proc, ParamIDs::renderQuality), 2.0f);
        if (voiceParam != nullptr) setPlain (*voiceParam, 0.0f);
        if (hfParam != nullptr) setPlain (*hfParam, shownModel() == cc::ModelId::LA3A ? 0.0f : 50.0f);
        if (trimParam != nullptr) setPlain (*trimParam, cc::m1176::kTrimNull);
        if (qbiasParam != nullptr) setPlain (*qbiasParam, 1.0f);
        if (dcParam != nullptr) setPlain (*dcParam, cc::m670::kFactoryDc);
    }

    void setReadout (const juce::String& s)
    {
        if (s != readout)
        {
            readout = s;
            repaint (juce::Rectangle<int> (770, 390, 170, 24));
        }
    }

    CompleteCompressorProcessor& proc;
    CompleteCompressorEditor& editor;
    std::unique_ptr<juce::Drawable> logo;

    PillButton bypass { "BYPASS" }, delta { "DELTA" }, quality { "STD", 12.0f, 0.8f, Weight::Bold };
    ZoneButton menuZone { "MENU", true, true }, saveZone { "SAVE", false, false };
    Segments slotBox { { "LA2A", "OFF" }, { false, {}, 0.0f, 17.0f, 1.5f } };
    Segments modelBox { { "1176", "LA2A", "LA3A", "670", "TG", "33609", "OFF" }, { false, "", 0.0f, 17.0f, 1.5f, 12.0f, 2.0f } };
    Segments meterBox { { "GR", "IN", "OUT" }, { false, {}, 0.0f, 14.0f, 1.8f } };
    OutlinePill chanPill[2] { { "CH 1", 11.5f, 1.4f, 2.0f }, { "CH 2", 11.5f, 1.4f, 2.0f } };

    FaceKnob prKnob { "PEAK REDUCTION", FaceKnob::Size::Big, false, { { 0.0f, "0" }, { 0.2f, "20" }, { 0.4f, "40" }, { 0.6f, "60" }, { 0.8f, "80" }, { 1.0f, "100" } } };
    FaceKnob gainKnob { "GAIN", FaceKnob::Size::Big, false, { { 0.0f, "0" }, { 0.2f, "20" }, { 0.4f, "40" }, { 0.6f, "60" }, { 0.8f, "80" }, { 1.0f, "100" } } };
    Segments modeBox { { "COMPRESS", "LIMIT" }, { true, "MODE", 32.0f, 15.0f, 2.0f, 12.5f, 2.2f } };

    static inline const std::vector<FaceKnob::Mark> kDial { { 0.0f, juce::String::fromUTF8 ("\xe2\x88\x9e") }, { 0.25f, "40" }, { 0.5f, "30" }, { 0.75f, "20" }, { 1.0f, "0" } };
    static constexpr int kRatioOfCell[5] = { 3, 2, 1, 0, 4 };   // the buttons top to bottom: 20, 12, 8, 4, ALL
    FaceKnob inKnob { "INPUT", FaceKnob::Size::Big, false, kDial };
    FaceKnob outKnob { "OUTPUT", FaceKnob::Size::Big, false, kDial };
    FaceKnob attKnob { "ATTACK", FaceKnob::Size::Small, false, { { 0.0f, "OFF" }, { 0.12f, "1" }, { 0.12f + 0.88f / 6.0f, "2" }, { 0.12f + 0.88f * 2.0f / 6.0f, "3" },
                                                                 { 0.12f + 0.88f * 3.0f / 6.0f, "4" }, { 0.12f + 0.88f * 4.0f / 6.0f, "5" }, { 0.12f + 0.88f * 5.0f / 6.0f, "6" }, { 1.0f, "7" } } };
    FaceKnob relKnob { "RELEASE", FaceKnob::Size::Small, false, { { 0.0f, "1" }, { 1.0f / 6.0f, "2" }, { 2.0f / 6.0f, "3" }, { 0.5f, "4" },
                                                                  { 4.0f / 6.0f, "5" }, { 5.0f / 6.0f, "6" }, { 1.0f, "7" } } };
    Segments ratioBox { { "20", "12", "8", "4", "ALL" }, { true, "RATIO", 32.0f, 18.0f, 2.0f, 12.5f, 2.2f } };

    FaceKnob tgIn { "INPUT", FaceKnob::Size::Big, false, { { 0.0f, "1" }, { 0.2f, "3" }, { 0.4f, "5" }, { 0.6f, "7" }, { 0.8f, "9" }, { 1.0f, "11" } }, 21 };
    FaceKnob tgOut { "OUTPUT", FaceKnob::Size::Big, true, { { 0.0f, minus() + "10" }, { 0.25f, minus() + "5" }, { 0.5f, "0" }, { 0.75f, "+5" }, { 1.0f, "+10" } }, 21 };
    FaceKnob tgAtt { "ATTACK", FaceKnob::Size::Small, false, { { 0.0f, "1" }, { 0.2f, "3" }, { 0.4f, "5" }, { 0.6f, "7" }, { 0.8f, "9" }, { 1.0f, "11" } }, 11 };
    FaceKnob tgRel { "RELEASE", FaceKnob::Size::Small, false, { { 0.0f, "1" }, { 0.25f, "6" }, { 0.5f, "11" }, { 0.75f, "16" }, { 1.0f, "21" } }, 21 };
    Segments tgModeBox { { "COMP 1", "COMP 2", "LIMIT" }, { true, "MODE", 32.0f, 15.0f, 1.6f, 12.5f, 2.2f } };
    OutlinePill tgThd { "THD", 13.0f, 2.2f, 3.0f };
    juce::RangedAudioParameter* tgInParam = nullptr;
    juce::RangedAudioParameter* tgOutParam = nullptr;
    juce::RangedAudioParameter* tgAttParam = nullptr;
    juce::RangedAudioParameter* tgRelParam = nullptr;
    juce::RangedAudioParameter* tgModeParam = nullptr;
    juce::RangedAudioParameter* tgThdParam = nullptr;
    std::unique_ptr<juce::SliderParameterAttachment> tgInAtt, tgOutAtt, tgAttAtt, tgRelAtt;
    std::unique_ptr<juce::ParameterAttachment> tgModeAtt;
    std::unique_ptr<juce::ButtonParameterAttachment> tgThdAtt;

    FaceKnob nLthr { "THRESHOLD", FaceKnob::Size::Small, false, { { 0.0f, "+4" }, { 4.0f / 11.0f, "+8" }, { 8.0f / 11.0f, "+12" }, { 1.0f, "+15" } }, 23 };
    FaceKnob nLrec { "RECOVERY", FaceKnob::Size::Small, false, { { 0.0f, "50" }, { 0.2f, "100" }, { 0.4f, "200" }, { 0.6f, "800" }, { 0.8f, "A1" }, { 1.0f, "A2" } }, 6 };
    FaceKnob nCthr { "THRESHOLD", FaceKnob::Size::Small, false, { { 0.0f, minus() + "20" }, { 1.0f / 3.0f, minus() + "10" }, { 2.0f / 3.0f, "0" }, { 1.0f, "+10" } }, 16 };
    FaceKnob nRatio { "RATIO", FaceKnob::Size::Small, false, { { 0.0f, "1.5" }, { 0.25f, "2" }, { 0.5f, "3" }, { 0.75f, "4" }, { 1.0f, "6" } }, 5 };
    FaceKnob nCrec { "RECOVERY", FaceKnob::Size::Small, false, { { 0.0f, "100" }, { 0.2f, "400" }, { 0.4f, "800" }, { 0.6f, "1.5k" }, { 0.8f, "A1" }, { 1.0f, "A2" } }, 6 };
    FaceKnob nGain { "GAIN", FaceKnob::Size::Small, false, { { 0.0f, "0" }, { 0.5f, "10" }, { 1.0f, "20" } }, 11 };
    OutlinePill nFast { "FAST", 13.0f, 2.2f, 3.0f }, nLim { "LIMIT IN", 13.0f, 2.2f, 3.0f }, nComp { "COMP IN", 13.0f, 2.2f, 3.0f };
    juce::RangedAudioParameter* nLthrParam = nullptr;
    juce::RangedAudioParameter* nLrecParam = nullptr;
    juce::RangedAudioParameter* nCthrParam = nullptr;
    juce::RangedAudioParameter* nRatioParam = nullptr;
    juce::RangedAudioParameter* nCrecParam = nullptr;
    juce::RangedAudioParameter* nGainParam = nullptr;
    std::unique_ptr<juce::SliderParameterAttachment> nLthrAtt, nLrecAtt, nCthrAtt, nRatioAtt, nCrecAtt, nGainAtt;
    std::unique_ptr<juce::ButtonParameterAttachment> nFastAtt, nLimAtt, nCompAtt;

    FaceKnob fIn { "INPUT GAIN", FaceKnob::Size::Big, false, { { 0.0f, minus() + "20" }, { 0.5f, minus() + "10" }, { 1.0f, "0" } }, 21 };
    FaceKnob fThr { "THRESHOLD", FaceKnob::Size::Big, false, { { 0.0f, "0" }, { 0.2f, "2" }, { 0.4f, "4" }, { 0.6f, "6" }, { 0.8f, "8" }, { 1.0f, "10" } } };
    FaceKnob fTc { "TIME CONSTANT", FaceKnob::Size::Big, false, { { 0.0f, "1" }, { 0.2f, "2" }, { 0.4f, "3" }, { 0.6f, "4" }, { 0.8f, "5" }, { 1.0f, "6" } }, 6 };
    juce::RangedAudioParameter* fInParam = nullptr;
    juce::RangedAudioParameter* fThrParam = nullptr;
    juce::RangedAudioParameter* fTcParam = nullptr;
    juce::RangedAudioParameter* dcParam = nullptr;
    std::unique_ptr<juce::SliderParameterAttachment> fInAtt, fThrAtt, fTcAtt;

    CompVu vu;
    RoundButton advButton { "ADV", true, 12.0f, 1.0f };
    AdvPanel adv;
    // Attachments to the panel's sliders are declared after it, so that they are destroyed before it: an
    // attachment unhooks itself from its slider when destroyed (the 670's DC THRESHOLD was declared before
    // the panel, and closing the editor crashed the host).
    std::unique_ptr<juce::SliderParameterAttachment> dcAtt;
    juce::DropShadower shadow { juce::DropShadow (col::ink.withAlpha (0.18f), 18, { 0, 6 }) };

    FaceKnob scHpf { "SC HPF", FaceKnob::Size::Small, false, { { 0.0f, "OFF" }, { 0.5f, "100" }, { 1.0f, "500" } } };
    Segments stereoBox { { "LINK", "DUAL", "M/S" }, { false, {}, 0.0f, 13.0f, 1.4f } };
    OutlinePill extKey { "EXT KEY", 13.0f, 2.2f, 3.0f };
    FaceKnob mix { "MIX", FaceKnob::Size::Mid, false, { { 0.0f, "0" }, { 0.5f, "50" }, { 1.0f, "100" } } };
    RoundButton ag { "AG", true };
    FaceKnob output { "OUTPUT", FaceKnob::Size::Mid, true, { { 0.0f, minus() + "12" }, { 0.5f, "0" }, { 1.0f, "+12" } } };
    ValueEntry entry;
    juce::String readout;

    juce::RangedAudioParameter* prParam = nullptr;
    juce::RangedAudioParameter* gainParam = nullptr;
    juce::RangedAudioParameter* modeParam = nullptr;
    juce::RangedAudioParameter* voiceParam = nullptr;
    juce::RangedAudioParameter* hfParam = nullptr;
    std::unique_ptr<juce::SliderParameterAttachment> prAtt, gainAtt, hfAtt;
    std::unique_ptr<juce::ParameterAttachment> modeAtt, voiceAtt;
    juce::RangedAudioParameter* inParam = nullptr;
    juce::RangedAudioParameter* outParam = nullptr;
    juce::RangedAudioParameter* attParam = nullptr;
    juce::RangedAudioParameter* relParam = nullptr;
    juce::RangedAudioParameter* ratioParam = nullptr;
    juce::RangedAudioParameter* trimParam = nullptr;
    juce::RangedAudioParameter* qbiasParam = nullptr;
    std::unique_ptr<juce::SliderParameterAttachment> inAtt, outAtt, attAtt, relAtt, trimAtt, qbiasAtt;
    std::unique_ptr<juce::ParameterAttachment> ratioAtt;

    struct ClickAway final : juce::MouseListener
    {
        explicit ClickAway (ValueEntry& e) : entry (e) {}
        void mouseDown (const juce::MouseEvent& e) override
        {
            if (entry.isVisible() && e.eventComponent != &entry && ! entry.isParentOf (e.eventComponent))
                entry.dismiss (true);
        }
        ValueEntry& entry;
    } clickAway { entry };

    juce::OwnedArray<juce::SliderParameterAttachment> sliderAtts;
    juce::OwnedArray<juce::AudioProcessorValueTreeState::ButtonAttachment> buttonAtts;
    juce::OwnedArray<juce::ParameterAttachment> watchers;
};

//==============================================================================
CompleteCompressorEditor::CompleteCompressorEditor (CompleteCompressorProcessor& p) : juce::AudioProcessorEditor (p), proc (p)
{
    setLookAndFeel (&lnf);
    face = std::make_unique<Faceplate> (p, *this);
    addAndMakeVisible (*face);
    tooltips.toFront (false);
    face->setBounds (0, 0, kWidth, kHeight);
    applySize();
    lastTick = juce::Time::getMillisecondCounterHiRes();
    startTimerHz (30);
}

CompleteCompressorEditor::~CompleteCompressorEditor()
{
    stopTimer();
    fileChooser.reset();
    face.reset();
    setLookAndFeel (nullptr);
}

void CompleteCompressorEditor::applySize()
{
    const float s = juce::jlimit (0.5f, 3.0f, proc.uiScale.load());
    face->setTransform (juce::AffineTransform::scale (s));
    setSize (juce::roundToInt ((float) kWidth * s), juce::roundToInt ((float) kHeight * s));
}

void CompleteCompressorEditor::timerCallback()
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    const float dt = (float) juce::jlimit (0.0, 0.2, (now - lastTick) * 0.001);
    lastTick = now;

    auto& e = proc.getEngine();
    auto& f = *face;
    const auto ep = proc.readParams();
    const bool linked = ep.stereo == cc::StereoMode::Link;
    const int shownCh = linked ? 0 : proc.uiChannel.load();
    const int mode = proc.uiMeter.load();
    const float zeroVu = std::pow (10.0f, ep.calibrationDbfs / 10.0f);
    auto vuOf = [zeroVu] (float ms) { return 10.0f * std::log10 (std::max (ms, 1e-12f) / zeroVu); };

    float target[2];
    for (int k = 0; k < 2; ++k)
    {
        const int c = k == 0 ? shownCh : 1 - shownCh;
        if (mode == 0)
            target[k] = linked ? -std::max (e.gainReductionDb (0), e.gainReductionDb (1)) : -e.gainReductionDb (c);
        else if (mode == 1)
            target[k] = linked ? vuOf (e.inputMeanSquare()) : vuOf (e.inputMeanSquare (c));
        else
            target[k] = linked ? vuOf (e.outputMeanSquare()) : vuOf (e.outputMeanSquare (c));
        target[k] = std::max (-30.0f, target[k]);
        // a VU movement's inertia over the engine's averaging (gain reduction comes straight from the cell)
        const float k1 = 1.0f - std::exp (-dt / (mode == 0 ? 0.08f : 0.045f));
        needle[k] += (target[k] - needle[k]) * k1;
    }
    const bool second = ! linked && f.shownModel() != cc::ModelId::Off;
    f.vu.setNeedles (needle[0], needle[1], second);
    f.vu.setLabel (mode == 0 ? "GAIN REDUCTION" : (mode == 1 ? "INPUT VU" : "OUTPUT VU"));
    f.meterBox.setSelected (mode);
    if (mode == 0)
        f.setReadout (juce::String (std::max (0.0f, -target[0]), 1) + " dB GR");
    else
        f.setReadout (target[0] <= -29.95f ? juce::String ("< ") + minus() + "30 VU" : signedDb (target[0]) + " VU");

    // auto gain in the advanced panel
    if (! ep.autoGain) f.adv.setAgText ("OFF");
    else if (! e.autoGainLocked()) f.adv.setAgText ("LEARNING");
    else f.adv.setAgText (signedDb (e.autoGainDb()) + " dB HELD");
    f.adv.relearn.setEnabled (ep.autoGain);

    // EXT KEY is faint while the host sends no sidechain
    const bool sc = proc.hasSidechain();
    f.extKey.setDimmed (! sc);
    f.extKey.setTooltip (sc ? "The detector listens to the host's sidechain input"
                            : "No sidechain input is connected in the host: the detector hears the track");

    if (savedFlashTicks > 0 && --savedFlashTicks == 0)
        f.saveZone.setButtonText ("SAVE");
    refreshPresetLabel();
}

void CompleteCompressorEditor::showQualityMenu()
{
    juce::PopupMenu m;
    m.addSectionHeader ("QUALITY WHILE PLAYING");
    auto& qp = param (proc, ParamIDs::quality);
    const int current = juce::roundToInt (qp.convertFrom0to1 (qp.getValue()));
    for (int i = 0; i < cc::kNumQualities; ++i)
        m.addItem (i + 1, kQualityHelp[i], true, i == current);
    m.addSeparator();
    const double rate = proc.getRate();
    const auto ep = proc.readParams();
    for (int s = 0; s < 2; ++s)
    {
        const auto model = ep.slotModel[s];
        if (model == cc::ModelId::Off || rate <= 0.0) continue;
        const int factor = 1 << cc::factorIndexFor (model, current, rate);
        m.addItem (-1, juce::String ("Slot ") + (s == 0 ? "A" : "B") + ": " + cc::kModelNames[(int) model] + " runs at "
                           + juce::String (factor) + "x (" + juce::String (rate * factor / 1000.0, 1) + " kHz)",
                   false, false);
    }
    auto& rp = param (proc, ParamIDs::renderQuality);
    m.addItem (-1, juce::String ("Offline renders use ") + cc::kQualityNames[juce::roundToInt (rp.convertFrom0to1 (rp.getValue()))]
                       + " (set in ADV)", false, false);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&face->quality), [this] (int r)
    {
        if (r > 0) setPlain (param (proc, ParamIDs::quality), (float) (r - 1));
    });
}

void CompleteCompressorEditor::showPresetMenu()
{
    const auto files = proc.presets.list();
    const auto current = proc.presets.currentFile;
    juce::PopupMenu m;
    m.addSectionHeader ("COMPLETE COMPRESSOR " CC_VERSION_STRING);
    if (files.isEmpty())
        m.addItem (-1, "No presets saved yet", false, false);
    for (int i = 0; i < files.size(); ++i)
        m.addItem (1000 + i, PresetManager::displayName (files[i]), true, files[i] == current);
    m.addSeparator();
    m.addItem (1, "Previous preset", ! files.isEmpty());
    m.addItem (2, "Next preset", ! files.isEmpty());
    m.addItem (3, "Save preset...");
    m.addItem (7, "Load preset file...");
    m.addItem (4, "Delete \"" + proc.presets.currentName + "\"", current.existsAsFile());
    m.addItem (5, "Reset to default");
    m.addItem (6, "Show presets folder");
    m.addSeparator();

    juce::PopupMenu sizes;
    for (int i = 0; i < (int) std::size (kUiScales); ++i)
        sizes.addItem (200 + i, juce::String (juce::roundToInt (kUiScales[i] * 100.0f)) + " %", true,
                       std::abs (proc.uiScale.load() - kUiScales[i]) < 0.01f);
    m.addSubMenu ("Interface size", sizes);

    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&face->menuZone),
                     [this, files, current] (int r)
                     {
                         if (r >= 1000 && r - 1000 < files.size()) proc.presets.load (files[r - 1000]);
                         else if (r >= 200 && r < 200 + (int) std::size (kUiScales)) { proc.uiScale.store (kUiScales[r - 200]); applySize(); }
                         else if (r == 1) proc.presets.step (-1);
                         else if (r == 2) proc.presets.step (1);
                         else if (r == 3) chooseAndSavePreset();
                         else if (r == 4) proc.presets.remove (current);
                         else if (r == 5) proc.presets.resetToDefault();
                         else if (r == 6) PresetManager::getFolder().startAsProcess();
                         else if (r == 7) chooseAndLoadPreset();
                         refreshPresetLabel();
                     });
}

void CompleteCompressorEditor::chooseAndSavePreset()
{
    const auto current = proc.presets.currentFile;
    const auto start = current.existsAsFile() ? current
                                              : PresetManager::getFolder().getChildFile (PresetManager::suggestName() + PresetManager::kExtension);
    fileChooser = std::make_unique<juce::FileChooser> ("Save preset", start, juce::String ("*") + PresetManager::kExtension);
    fileChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::warnAboutOverwriting,
                              [safe = juce::Component::SafePointer<CompleteCompressorEditor> (this)] (const juce::FileChooser& fc)
                              {
                                  const auto file = fc.getResult();
                                  if (safe != nullptr && file != juce::File())
                                      safe->savePresetTo (file);
                              });
}

void CompleteCompressorEditor::chooseAndLoadPreset()
{
    fileChooser = std::make_unique<juce::FileChooser> ("Load preset", PresetManager::getFolder(), juce::String ("*") + PresetManager::kExtension);
    fileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [safe = juce::Component::SafePointer<CompleteCompressorEditor> (this)] (const juce::FileChooser& fc)
                              {
                                  const auto file = fc.getResult();
                                  if (safe == nullptr || file == juce::File()) return;
                                  if (! safe->proc.presets.load (file))
                                      safe->showProblem ("Preset not loaded", file.getFileName() + " isn't a Complete Compressor preset.");
                                  safe->refreshPresetLabel();
                              });
}

bool CompleteCompressorEditor::savePresetTo (const juce::File& file)
{
    const auto result = proc.presets.saveTo (file);
    if (result.failed())
    {
        showProblem ("Preset not saved", result.getErrorMessage());
        return false;
    }
    face->saveZone.setButtonText ("SAVED");
    savedFlashTicks = 45;
    refreshPresetLabel();
    return true;
}

void CompleteCompressorEditor::showProblem (const juce::String& title, const juce::String& message)
{
    juce::NativeMessageBox::showForOptionsAsync (juce::MessageBoxOptions()
                                                     .withIconType (juce::MessageBoxIconType::WarningIcon)
                                                     .withTitle (title)
                                                     .withMessage (message)
                                                     .withButton ("OK", 1)
                                                     .withAssociatedComponent (this),
                                                 std::function<void (int)> {});
}

void CompleteCompressorEditor::refreshPresetLabel()
{
    const auto& f = proc.presets.currentFile;
    const auto label = f != juce::File() ? f.getFileNameWithoutExtension().toUpperCase() : juce::String ("MENU");
    if (face->menuZone.getButtonText() != label)
        face->menuZone.setButtonText (label);
}
