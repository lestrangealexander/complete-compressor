// Complete Compressor — editor
//
// Faceplate v2: everything sits on a fixed 1000 x 784 faceplate in the approved mockup's coordinates
// (Tools/gui/gen2.py), and the whole faceplate is scaled for the interface size option. The model's main
// knob, the one OUTPUT and the meter share the big row; the model's other controls sit below them.
#include "PluginEditor.h"
#include "models/M670.h"
#include "models/N33609.h"
#include "models/M1176.h"
#include "models/Tg.h"
#include "models/Clean.h"
#include "ParamText.h"

using namespace cc::ui;
using Kind = FaceKnob::Kind;
using cc::ModelId;

namespace
{
constexpr float kUiScales[] = { 0.75f, 0.9f, 1.0f, 1.25f, 1.5f, 2.0f };
const char* const kQualityHelp[] = { "ECO: lightest, for big sessions (aliasing below -85 dB)",
                                     "STD: alias-free for mixing (the default)",
                                     "HQ: the most headroom against aliasing" };
constexpr float kCalibrations[] = { -24.0f, -22.0f, -20.0f, -18.0f, -16.0f, -14.0f, -12.0f, -10.0f, -8.0f, -6.0f };

// the mockup's geometry: the big row's centres, and the lower area's columns and rows
constexpr float kBigY = 310.0f, kColIn = 180.0f, kColOut = 500.0f, kColVu = 820.0f;
constexpr float kL = 180.0f, kM = 500.0f;
constexpr float kR1 = 566.0f, kR2 = 688.0f, kR0 = 618.0f, kRL = 626.0f;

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

juce::String modelName (ModelId m) { return m == ModelId::Off ? juce::String ("OFF") : juce::String (cc::kModelNames[(int) m]); }

/** The model's part of its parameter ids ("a_la2a_pr"). */
const char* modelKey (ModelId m)
{
    switch (m)
    {
        case ModelId::M1176: return "1176";
        case ModelId::LA2A: return "la2a";
        case ModelId::LA3A: return "la3a";
        case ModelId::M670: return "670";
        case ModelId::TG: return "tg";
        case ModelId::N33609: return "33609";
        case ModelId::Clean: return "clean";
        case ModelId::Off: break;
    }
    return "";
}

std::vector<FaceKnob::Mark> marks (std::initializer_list<std::pair<float, const char*>> l)
{
    std::vector<FaceKnob::Mark> v;
    for (auto& [pos, t] : l) v.push_back ({ pos, juce::String::fromUTF8 (t) });
    return v;
}

/** A label in the lower area (section headers, MODE, VOICE): 11 px bold, 2.6 px spacing, its CSS box's top at y. */
void drawLabel (juce::Graphics& g, const juce::String& s, float cx, float top)
{
    drawText (g, s, cx, top + 11.0f * 0.992f, font (Weight::Bold, 11.0f, 2.6f), col::ink.withAlpha (0.75f));
}

Segments::Style segStyle (float textSize = 13.0f, float spacing = 1.4f, float radius = 10.0f)
{
    Segments::Style s;
    s.textSize = textSize;
    s.spacing = spacing;
    s.radius = radius;
    return s;
}
} // namespace

//==============================================================================
class CompleteCompressorEditor::Faceplate final : public juce::Component, private juce::AsyncUpdater
{
public:
    Faceplate (CompleteCompressorProcessor& p, CompleteCompressorEditor& e) : proc (p), editor (e)
    {
        logo = pegasus (col::white);

        // ---- top bar
        for (auto* b : { &bypass, &delta, &extKey })
        {
            b->setClickingTogglesState (true);
            addAndMakeVisible (b);
        }
        bypass.setBounds (18, 9, 78, 24);
        delta.setBounds (104, 9, 68, 24);
        extKey.setBounds (180, 9, 86, 24);
        bypass.setTooltip ("Bypass (ramped, latency kept)");
        delta.setTooltip ("Delta: hear only what the processing changes");
        buttonAtts.add (new juce::AudioProcessorValueTreeState::ButtonAttachment (proc.apvts, ParamIDs::bypass, bypass));
        buttonAtts.add (new juce::AudioProcessorValueTreeState::ButtonAttachment (proc.apvts, ParamIDs::delta, delta));
        buttonAtts.add (new juce::AudioProcessorValueTreeState::ButtonAttachment (proc.apvts, ParamIDs::extKey, extKey));

        // the channel picker, while STEREO is on DUAL or M/S
        for (int c = 0; c < 2; ++c)
        {
            auto& pill = chanPill[c];
            addChildComponent (pill);
            pill.setBounds (284 + 72 * c, 9, 64, 24);
            pill.setTooltip ("The channel the knobs below set (STEREO on DUAL or M/S gives each its own settings)");
            pill.onClick = [this, c] { proc.uiChannel.store (c); refreshAll(); };
        }

        addAndMakeVisible (quality);
        quality.setBounds (680, 9, 56, 24);
        quality.setTooltip ("Quality while playing: ECO, STD or HQ (oversampling for each model)");
        quality.onClick = [this] { editor.showQualityMenu(); };
        watch (ParamIDs::quality, [this] (float v) { quality.setLabel (cc::kQualityNames[juce::jlimit (0, 2, juce::roundToInt (v))]); });

        addAndMakeVisible (menuZone);
        addAndMakeVisible (saveZone);
        menuZone.setBounds (752, 9, 145, 24);
        saveZone.setBounds (898, 9, 84, 24);
        menuZone.onClick = [this] { editor.showPresetMenu(); };
        saveZone.onClick = [this] { editor.chooseAndSavePreset(); };

        // ---- slot and model
        addAndMakeVisible (slotBox);
        slotBox.setBounds (18, 58, 214, 50);
        slotBox.setSubLabels ({ "SLOT A", "SLOT B" });
        slotBox.onPick = [this] (int i) { proc.uiSlot.store (i); refreshAll(); };

        addAndMakeVisible (modelBox);
        modelBox.setBounds (250, 58, 732, 50);
        for (int m = 0; m < cc::kNumModels; ++m)
            if (! cc::modelAvailable ((ModelId) m))
                modelBox.setCellEnabled (m, false, juce::String (cc::kModelNames[m]) + ": comes in a later build");
        modelBox.setCellEnabled ((int) ModelId::Clean, true, "CLEAN: a transparent compressor, no hardware behind it");
        modelBox.onPick = [this] (int i)
        {
            if (proc.uiSlot.load() == 0) { if (i < cc::kNumModels) setPlain (param (proc, ParamIDs::modelA), (float) i); }
            else setPlain (param (proc, ParamIDs::modelB), i == cc::kNumModels ? 0.0f : (float) (i + 1));
        };

        // ---- the controls row: STEREO, MIX / AG / HPF over OUTPUT, the meter's source over the meter
        addAndMakeVisible (stereoBox);
        stereoBox.setBounds (73, 136, 214, 32);
        stereoBox.onPick = [this] (int i)
        {
            auto& sp = param (proc, ParamIDs::stereo);
            const int was = juce::roundToInt (sp.convertFrom0to1 (sp.getValue()));
            if (was == (int) cc::StereoMode::Link && i != (int) cc::StereoMode::Link) proc.copyChannelOneToTwo();
            setPlain (sp, (float) i);
        };
        stereoBox.setCellEnabled (0, true, "LINK: one detector for both channels, one set of controls");
        stereoBox.setCellEnabled (1, true, "DUAL: each channel its own detector and controls");
        stereoBox.setCellEnabled (2, true, "M/S: mid and side, each its own detector and controls");
        watch (ParamIDs::stereo, [this] (float v)
        {
            stereoBox.setSelected (juce::jlimit (0, 2, juce::roundToInt (v)));
            triggerAsyncUpdate();
        });

        addAndMakeVisible (mix);
        mix.placeAt (kColOut - 62.0f, 152.0f);
        attachKnob (mix, ParamIDs::mix, 90);
        mix.slider.setTooltip ("MIX: dry against processed (parallel compression). Double-click to type");

        addAndMakeVisible (ag);
        ag.setBounds (juce::roundToInt (kColOut) - 21, 131, 42, 42);
        buttonAtts.add (new juce::AudioProcessorValueTreeState::ButtonAttachment (proc.apvts, ParamIDs::autoGain, ag));
        watch (ParamIDs::autoGain, [this] (float v) { refreshMakeup (v > 0.5f); });

        addAndMakeVisible (hpf);
        hpf.placeAt (kColOut + 62.0f, 152.0f);
        attachKnob (hpf, ParamIDs::scHpf, 90);
        hpf.slider.setTooltip ("HPF: a high-pass filter on the detector, so low end doesn't drive the compression. Double-click to type");

        addAndMakeVisible (meterBox);
        meterBox.setBounds (juce::roundToInt (kColVu) - 90, 136, 180, 32);
        meterBox.onPick = [this] (int i) { proc.uiMeter.store (i); meterBox.setSelected (i); };
        meterBox.setSelected (proc.uiMeter.load());

        // ---- the big row: the model's main knob (below), OUTPUT, the meter
        addAndMakeVisible (output);
        output.placeAt (kColOut, kBigY);
        attachKnob (output, ParamIDs::output, 90);
        output.slider.setTooltip ("OUTPUT: the plug-in's output level, after the models and auto gain. Double-click to type");
        addAndMakeVisible (vu);
        vu.setBounds (juce::Rectangle<float> (218.0f, 218.0f).withCentre ({ kColVu, kBigY }).toNearestInt());

        // ---- the LA2A and LA3A: the same front panel; VOICE (LA2A) or the rear GAIN switch (LA3A)
        const std::initializer_list<ModelId> opto { ModelId::LA2A, ModelId::LA3A };
        addKnob (gainKnob, kColIn, kBigY, opto, "gain", true, "Makeup gain");
        addKnob (prKnob, kL, kRL, opto, "pr", true, "PEAK REDUCTION: how hard the unit compresses. Double-click to type");
        addChoice (modeBox, kM - 130.0f, 566.0f, 260.0f, 42.0f, opto, "mode", true);
        modeBox.setCellEnabled (0, true, "COMPRESS: the gentle curve");
        modeBox.setCellEnabled (1, true, "LIMIT: a harder curve");
        addChoice (voiceBox, kM - 130.0f, 658.0f, 260.0f, 42.0f, { ModelId::LA2A }, "voice", false);
        bindChoice (voiceBox, { ModelId::LA3A }, "range", false);

        // ---- the 1176
        addKnob (inKnob, kColIn, kBigY, { ModelId::M1176 }, "in", true,
                 "INPUT: drives the unit; more input, more gain reduction. Double-click to type");
        addKnob (attKnob, 110.0f, kR0, { ModelId::M1176 }, "att", true,
                 juce::String::fromUTF8 ("ATTACK: 1 slowest (800 \xc2\xb5s) to 7 fastest (20 \xc2\xb5s). Fully left clicks into OFF: no compression, just the amplifiers"));
        addKnob (relKnob, 250.0f, kR0, { ModelId::M1176 }, "rel", true, "RELEASE: 1 slowest (1.1 s) to 7 fastest (50 ms)");
        addChoice (ratioBox, kM - 150.0f, kR0 - 25.0f, 300.0f, 50.0f, { ModelId::M1176 }, "ratio", true);
        for (int i = 0; i < 4; ++i) ratioBox.setCellEnabled (i, true, juce::String ("Ratio ") + ratioBox.getLabel (i) + ":1");
        ratioBox.setCellEnabled (4, true, "All buttons in: late, hard, overshooting compression with lots of distortion");

        // ---- the TG
        addKnob (tgIn, kColIn, kBigY, { ModelId::TG }, "in", true,
                 "INPUT: drives the limiter (there is no threshold control). 21 steps, the dial's 1 to 11 on every other one; "
                 "2 dB apart at the top, 3 dB below 6. Double-click to type a level in dB or a dial number");
        addKnob (tgAtt, 110.0f, kR0, { ModelId::TG }, "att", true, "ATTACK: 11 positions; 2 is EMI's original. The time shown is the detector's for the mode chosen");
        addKnob (tgRel, 250.0f, kR0, { ModelId::TG }, "rel", true, "RELEASE: 21 positions; EMI's six originals are 3, 6, 10, 15, 18 and 21 (shown with a dot after the time)");
        addChoice (tgModeBox, kM - 150.0f, 554.0f, 300.0f, 42.0f, { ModelId::TG }, "mode", true);
        tgModeBox.setCellEnabled (0, true, "COMP 1: EMI's 2:1 compressor (the circuit's own curve), slow times");
        tgModeBox.setCellEnabled (1, true, "COMP 2: COMP 1's curve with faster times, near LIMIT's");
        tgModeBox.setCellEnabled (2, true, "LIMIT: EMI's limiter, its knee rounded by three diodes; 8 ms attack at position 2");
        addButton (tgThd, kM - 150.0f, 652.0f, 140.0f, 42.0f, { ModelId::TG }, "thd", true);
        tgThd.setTooltip ("THD: the limiter disengaged; the signal still runs through the zener cell and every amplifier. "
                          "INPUT drives the distortion: about 2 % at 0 dBu with INPUT full (Chandler's marks: .04 % at 7, 2 % at 11)");
        addChoice (tgHighBox, kM + 10.0f, 652.0f, 140.0f, 42.0f, { ModelId::TG }, "high", false);
        tgHighBox.setCellEnabled (0, true, "Input gain LOW: 1200 ohm, a softer drive (Chandler: 6 dB over the TG12413's unity input)");
        tgHighBox.setCellEnabled (1, true, "Input gain HIGH: 300 ohm, 6 dB more drive into the limiter (like the RS168 prototype's)");

        // ---- the 670
        addKnob (fIn, kColIn, kBigY, { ModelId::M670 }, "in", true,
                 "INPUT GAIN: Fairchild's 600 ohm bridged-T, 1 dB a step. About -10 dB is unity gain with no limiting "
                 "(the manual's set-up); more drives the 6386s harder. Double-click to type");
        addKnob (fThr, kL, kRL, { ModelId::M670 }, "thr", true,
                 "THRESHOLD (the AC threshold): how much of the output the sidechain hears. 0 is no limiting at all; "
                 "the first half of the turn covers only a quarter of the range (R113's tap), the factory curve is fully up. Double-click to type");
        addKnob (fTc, kM, kRL, { ModelId::M670 }, "tc", true,
                 "TIME CONSTANT: attack and release (from 10 dB of limiting). 5 and 6 release fast after single peaks "
                 "and slowly once the limiting goes on. Double-click to type");

        // ---- the 33609: the compressor under INPUT's column, the limiter under OUTPUT's
        addKnob (nGain, kColIn, kBigY, { ModelId::N33609 }, "gain", true, "GAIN MAKE-UP");
        addKnob (nCthr, 110.0f, kR1, { ModelId::N33609 }, "cthr", true, "Compressor THRESHOLD: -20 to +10 dBu in 2 dB steps. Double-click to type");
        addKnob (nRatio, 250.0f, kR1, { ModelId::N33609 }, "ratio", true, "RATIO: 1.5, 2, 3, 4 or 6 to 1, from the ratio network's diodes (a soft knee). Double-click to type");
        addKnob (nCrec, 110.0f, kR2, { ModelId::N33609 }, "crec", true,
                 "Compressor RECOVERY: 100, 400, 800 or 1500 ms; A1 and A2 recover fast from short peaks and slowly "
                 "(to 800 and 1500 ms) from sustained compression. Double-click to type");
        addButton (nComp, 250.0f - 28.0f, kR2 - 28.0f, 56.0f, 56.0f, { ModelId::N33609 }, "comp", true);
        nComp.setTooltip ("COMPRESS IN: the compressor's sidechain and GAIN MAKE-UP on");
        addButton (nFast, kM - 120.0f, kR1 - 20.0f, 104.0f, 40.0f, { ModelId::N33609 }, "lfast", true);
        nFast.setTooltip ("Limiter ATTACK: FAST 2 ms (R30 beside R28), otherwise 4 ms");
        addButton (nLim, kM + 8.0f, kR1 - 20.0f, 120.0f, 40.0f, { ModelId::N33609 }, "lim", true);
        nLim.setTooltip ("LIMITER IN: the limiter's sidechain on (it hears the amplifier's output, after the make-up)");
        addKnob (nLthr, 430.0f, kR2, { ModelId::N33609 }, "lthr", true,
                 "Limiter THRESHOLD: the level it holds the output to, +4 to +15 dBu (Neve's calibration: a +20 dBu input "
                 "comes out at this level). Double-click to type");
        addKnob (nLrec, 570.0f, kR2, { ModelId::N33609 }, "lrec", true,
                 "Limiter RECOVERY: 50, 100, 200 or 800 ms; A1 and A2 recover fast from short peaks (from 40 and 150 ms) "
                 "and slowly from sustained limiting (to 1.5 and 3 s). Double-click to type");

        // ---- CLEAN
        addKnob (cIn, kColIn, kBigY, { ModelId::Clean }, "in", true,
                 "INPUT: the level into the compressor (with AG off, the level through it too). Double-click to type");
        addKnob (cThr, 110.0f, kR1, { ModelId::Clean }, "thr", true, "THRESHOLD: where compression starts, in dBFS (peak, or a sine's peak in RMS). Double-click to type");
        addKnob (cRatio, 250.0f, kR1, { ModelId::Clean }, "ratio", true, juce::String::fromUTF8 ("RATIO: 1:1 to 20:1, then \xe2\x88\x9e:1 (a limiter) at the end of the turn. Double-click to type"));
        addKnob (cAtt, 110.0f, kR2, { ModelId::Clean }, "att", true, "ATTACK: 0.1 to 100 ms. Double-click to type");
        addKnob (cRel, 250.0f, kR2, { ModelId::Clean }, "rel", true,
                 "RELEASE: 10 ms to 2 s. The reduction is held for a quarter of it (20 ms at most) before it lets go, "
                 "so low notes don't ripple. Double-click to type");
        addKnob (cKnee, 430.0f, kR1, { ModelId::Clean }, "knee", true, "KNEE: 0 (hard) to 12 dB wide, centred on the threshold. Double-click to type");
        addKnob (cLook, 570.0f, kR1, { ModelId::Clean }, "look", true,
                 "LOOKAHEAD: the reduction starts this much before the peak arrives, inside the latency every model has "
                 "(up to 0.8 ms at 44.1 and 48 kHz, 0.4 ms at 88.2 and 96 kHz). Double-click to type");
        addChoice (cDet, kM - 120.0f, kR2 - 21.0f, 240.0f, 42.0f, { ModelId::Clean }, "det", true);
        cDet.setCellEnabled (0, true, "PEAK: the true peak, between samples too");
        cDet.setCellEnabled (1, true, "RMS: the level over 10 ms (a sine reads its peak, so THRESHOLD means the same)");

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
        modelBox.setSelected (shown == ModelId::Off ? cc::kNumModels : (int) shown);
        stereoBox.setLabel (2, shown == ModelId::M670 ? "LAT/V" : "M/S");

        const bool ms = ep.stereo == cc::StereoMode::MidSide;
        const bool showChannels = ! linked && shown != ModelId::Off;
        for (int c = 0; c < 2; ++c)
        {
            chanPill[c].setVisible (showChannels);
            chanPill[c].setToggleState (c == ch, juce::dontSendNotification);
            chanPill[c].setLabel (ms ? (shown == ModelId::M670 ? (c == 0 ? "LAT" : "VERT") : (c == 0 ? "MID" : "SIDE"))
                                     : (c == 0 ? "CH 1" : "CH 2"));
        }

        // only the shown model's controls
        for (auto& parts : partsOf)
            for (auto* c : parts) c->setVisible (false);
        if (shown != ModelId::Off)
            for (auto* c : partsOf[(int) shown]) c->setVisible (true);

        // every attachment goes first: one left on a control would write the new parameter's value into the old one
        for (auto* b : knobBinds) b->att.reset();
        for (auto* b : choiceBinds) b->att.reset();
        for (auto* b : buttonBinds) b->att.reset();
        tgModeWatch.reset();
        const auto idFor = [slot, ch, shown] (const char* control, bool perChannel)
        { return ParamIDs::slotParam (slot, modelKey (shown), control, perChannel ? ch : 0); };
        const auto has = [shown] (const std::vector<ModelId>& v) { return std::find (v.begin(), v.end(), shown) != v.end(); };
        for (auto* b : knobBinds)
        {
            b->param = has (b->models) ? &param (proc, idFor (b->control, b->perChannel)) : nullptr;
            if (b->param != nullptr) b->att = std::make_unique<juce::SliderParameterAttachment> (*b->param, b->knob.slider);
        }
        for (auto* b : choiceBinds)
        {
            b->param = has (b->models) ? &param (proc, idFor (b->control, b->perChannel)) : nullptr;
            if (b->param == nullptr) continue;
            auto& seg = b->seg;
            b->att = std::make_unique<juce::ParameterAttachment> (*b->param, [&seg] (float v) { seg.setSelected (juce::roundToInt (v)); });
            b->att->sendInitialUpdate();
        }
        for (auto* b : buttonBinds)
        {
            b->param = has (b->models) ? &param (proc, idFor (b->control, b->perChannel)) : nullptr;
            if (b->param != nullptr) b->att = std::make_unique<juce::ButtonParameterAttachment> (*b->param, b->button);
        }

        // the LA2A's VOICE or the LA3A's rear GAIN switch
        voiceBox.setLabel (0, shown == ModelId::LA3A ? "30 dB" : "VINTAGE");
        voiceBox.setLabel (1, shown == ModelId::LA3A ? "50 dB" : "REISSUE");
        voiceBox.setCellEnabled (0, true, shown == ModelId::LA3A ? "The rear GAIN switch at 30 dB: its pad in, for line-level sources (the default)"
                                                                 : "The 1960s Teletronix voice");
        voiceBox.setCellEnabled (1, true, shown == ModelId::LA3A ? "The rear GAIN switch at 50 dB: no pad (UREI: for sources under 0 dBm)"
                                                                 : "The modern UA reissue voice: a little cleaner and brighter");

        // the TG's ATTACK and RELEASE read in the chosen mode's times
        if (shown == ModelId::TG)
        {
            tgModeParam = &param (proc, idFor ("mode", true));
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
            tgModeWatch = std::make_unique<juce::ParameterAttachment> (*tgModeParam, [this] (float) { tgAtt.repaint(); tgRel.repaint(); });
        }
        else
            tgModeParam = nullptr;

        // CLEAN's LOOKAHEAD shows what the session's rate allows (the delay every model has: 40 samples)
        if (shown == ModelId::Clean)
            cLook.slider.textFromValueFunction = [this] (double v)
            {
                if (v < 0.005) return juce::String ("OFF");
                const double rate = proc.getRate() > 0.0 ? proc.getRate() : 48000.0;
                const double cap = 1000.0 * cc::kModelDelay / rate;
                return v > cap + 0.005 ? juce::String (cap, 2) + " ms (max)" : juce::String (v, 2) + " ms";
            };

        refreshMakeup();
        repaint();
    }

    /** GAIN turns yellow while auto gain cancels its level (it then sets how hard the amplifier is driven). */
    void refreshMakeup() { refreshMakeup (proc.apvts.getRawParameterValue (ParamIDs::autoGain)->load() > 0.5f); }
    void refreshMakeup (bool agOn)
    {
        gainKnob.setValueColour (agOn ? col::yellow : col::white);
        gainKnob.slider.setTooltip (agOn ? (shownModel() == ModelId::LA3A ? "AG is on: it holds the level, so GAIN sets how hard the amplifier is driven"
                                                                          : "AG is on: it holds the level, so GAIN sets how hard the tube amplifier is driven")
                                         : "GAIN: the makeup gain. Double-click to type");
        nGain.setValueColour (agOn ? col::yellow : col::white);
        nGain.slider.setTooltip (agOn ? "AG is on: it holds the level, so GAIN MAKE-UP sets how hard the amplifier and the limiter are driven. Double-click to type"
                                      : "GAIN MAKE-UP: 0 to 20 dB in 2 dB steps (the amplifier's feedback; only while COMPRESS IN is on). Double-click to type");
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

    ModelId rawModel (int slot) const
    {
        if (slot == 0) return (ModelId) juce::jlimit (0, cc::kNumModels - 1, juce::roundToInt (proc.apvts.getRawParameterValue (ParamIDs::modelA)->load()));
        const int b = juce::jlimit (0, cc::kNumModels, juce::roundToInt (proc.apvts.getRawParameterValue (ParamIDs::modelB)->load()));
        return b == 0 ? ModelId::Off : (ModelId) (b - 1);
    }

    ModelId shownModel() const { return rawModel (proc.uiSlot.load()); }

    /** The parameter a model knob is on now (nullptr while its model isn't shown). */
    juce::RangedAudioParameter* paramOf (const FaceKnob& k) const
    {
        for (auto* b : knobBinds)
            if (&b->knob == &k && b->param != nullptr) return b->param;
        return nullptr;
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (col::salmon);
        g.setColour (col::yellow);
        g.fillRect (0, 0, kWidth, 42);
        drawText (g, "OS", 650.0f, 14.0f + 12.0f * 0.992f, font (Weight::Bold, 12.0f, 1.6f), col::ink, Anchor::Start);
        g.setColour (col::white);
        g.fillRoundedRectangle (752.0f, 9.0f, 230.0f, 24.0f, 12.0f);
        g.setColour (col::ink.withAlpha (0.3f));
        g.fillRect (897.0f, 14.0f, 1.0f, 14.0f);

        const auto m = shownModel();
        switch (m)
        {
            case ModelId::LA2A:
            case ModelId::LA3A:
                drawLabel (g, "MODE", kM, 546.0f);
                drawLabel (g, m == ModelId::LA3A ? "REAR GAIN SWITCH" : "VOICE", kM, 638.0f);
                break;
            case ModelId::M1176:
                drawLabel (g, "TIMING", kL, 522.0f);
                drawLabel (g, "RATIO", kM, 522.0f);
                break;
            case ModelId::TG:
                drawLabel (g, "TIMING", kL, 522.0f);
                drawLabel (g, "MODE", kM, 534.0f);
                drawLabel (g, "DRIVE", kM - 80.0f, 632.0f);
                drawLabel (g, "INPUT GAIN", kM + 80.0f, 632.0f);
                break;
            case ModelId::N33609:
                drawLabel (g, "COMPRESS", kL, 490.0f);
                drawLabel (g, "LIMIT", kM, 490.0f);
                drawText (g, "COMPRESSOR", 250.0f, kR2 + 50.0f + 11.0f * 0.992f, font (Weight::Bold, 11.0f, 2.0f), col::ink);
                break;
            case ModelId::Clean:
                drawLabel (g, "DYNAMICS", kL, 490.0f);
                drawLabel (g, "SHAPE", kM, 490.0f);
                break;
            case ModelId::Off:
                drawText (g, "SLOT B IS EMPTY", kColIn, kBigY - 4.0f, font (Weight::Bold, 16.0f, 3.0f), col::white);
                drawText (g, "Pick a model to run after slot A", kColIn, kBigY + 22.0f, font (Weight::Medium, 13.0f, 0.4f), col::white);
                break;
            case ModelId::M670:
                break;
        }

        // the meter's name and reading, as the big knobs' are
        drawText (g, meterName, kColVu, kBigY + 122.0f + 14.0f * 0.992f, font (Weight::Bold, 14.0f, 2.6f), col::ink);
        drawText (g, readout, kColVu, kBigY + 142.0f + 12.0f * 0.992f, font (Weight::SemiBold, 12.0f, 0.0f), col::ink.withAlpha (0.72f));

        // the Pegasus and the wordmark, in the tape plug-in's proportions: two lines justified to 150 px, the
        // script stretched to 200 px
        if (logo != nullptr)
            logo->drawWithin (g, { kColVu - 57.5f, 508.0f, 115.0f, 118.0f }, juce::RectanglePlacement::centred, 1.0f);
        drawJustifiedLine (g, "Sound Aquarium Recording", kColVu - 75.0f, 656.0f, 150.0f, false, Weight::Medium, 11.13f, col::white);
        drawJustifiedLine (g, "COMPLETE", kColVu - 75.0f, 676.0f, 150.0f, false, Weight::Bold, 16.26f, col::white);
        {
            // the script at 49.3 px, stretched to 200 px (the mockup's textLength, glyphs and spacing)
            auto sf = scriptFont (49.3f);
            const float natural = textWidth (sf, "Compressor");
            if (natural > 0.0f) sf.setHorizontalScale (200.0f / natural);
            drawText (g, "Compressor", kColVu - 100.0f, 718.0f, sf, col::white, Anchor::Start);
        }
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

    void setMeterText (const juce::String& name, const juce::String& value)
    {
        if (name != meterName || value != readout)
        {
            meterName = name;
            readout = value;
            repaint (juce::Rectangle<int> ((int) kColVu - 100, (int) kBigY + 118, 200, 44));
        }
    }

    CompleteCompressorProcessor& proc;
    CompleteCompressorEditor& editor;
    std::unique_ptr<juce::Drawable> logo;

    // ---- the top bar, slot and model, the controls row and the big row
    PillButton bypass { "BYPASS", 11.0f, 1.6f, Weight::Bold }, delta { "DELTA", 11.0f, 1.6f, Weight::Bold },
               extKey { "EXT KEY", 11.0f, 1.6f, Weight::Bold }, quality { "STD", 11.0f, 1.6f, Weight::Bold };
    PillButton chanPill[2] { { "CH 1", 11.0f, 1.6f, Weight::Bold }, { "CH 2", 11.0f, 1.6f, Weight::Bold } };
    ZoneButton menuZone { "MENU", true, true }, saveZone { "SAVE", false, false };
    Segments slotBox { { "LA2A", "OFF" }, [] { auto s = segStyle (16.0f, 1.0f, 12.0f); return s; }() };
    Segments modelBox { { "1176", "LA2A", "LA3A", "670", "TG", "33609", "CLEAN", "OFF" }, segStyle (16.0f, 1.2f, 12.0f) };
    Segments stereoBox { { "LINK", "DUAL", "M/S" }, segStyle (12.0f, 1.4f) };
    Segments meterBox { { "GR", "IN", "OUT" }, segStyle (12.0f, 1.4f) };
    FaceKnob mix { "MIX", Kind::Row, false, {}, 0, {}, true };
    RoundButton ag { "AG", true, 13.0f, 1.2f };
    FaceKnob hpf { "HPF", Kind::Row, false, {} };
    FaceKnob output { "OUTPUT", Kind::Big, true, marks ({ { 0.0f, "\xe2\x88\x92" "12" }, { 0.5f, "0" }, { 1.0f, "+12" } }) };
    CompVu vu;

    // ---- the models' controls
    FaceKnob gainKnob { "GAIN", Kind::Big, false, marks ({ { 0.0f, "0" }, { 0.5f, "50" }, { 1.0f, "100" } }), 11 };
    FaceKnob prKnob { "PEAK REDUCTION", Kind::Large, false, marks ({ { 0.0f, "0" }, { 0.5f, "50" }, { 1.0f, "100" } }), 11 };
    Segments modeBox { { "COMPRESS", "LIMIT" }, segStyle() };
    Segments voiceBox { { "VINTAGE", "REISSUE" }, segStyle() };

    FaceKnob inKnob { "INPUT", Kind::Big, false, marks ({ { 0.0f, "\xe2\x88\x9e" }, { 0.25f, "40" }, { 0.5f, "30" }, { 0.75f, "20" }, { 1.0f, "0" } }) };
    FaceKnob attKnob { "ATTACK", Kind::Mid2, false, marks ({ { 0.0f, "OFF" }, { 1.0f, "7" } }), 0,
                       { 0.0f, 0.12f, 0.12f + 0.88f / 6.0f, 0.12f + 0.88f * 2.0f / 6.0f, 0.12f + 0.88f * 3.0f / 6.0f,
                         0.12f + 0.88f * 4.0f / 6.0f, 0.12f + 0.88f * 5.0f / 6.0f, 1.0f } };
    FaceKnob relKnob { "RELEASE", Kind::Mid2, false, marks ({ { 0.0f, "1" }, { 1.0f, "7" } }), 7 };
    Segments ratioBox { { "4", "8", "12", "20", "ALL" }, segStyle (17.0f, 1.0f, 12.0f) };

    FaceKnob tgIn { "INPUT", Kind::Big, false, marks ({ { 0.0f, "1" }, { 0.5f, "6" }, { 1.0f, "11" } }), 11 };
    FaceKnob tgAtt { "ATTACK", Kind::Mid2, false, marks ({ { 0.0f, "1" }, { 1.0f, "11" } }), 11 };
    FaceKnob tgRel { "RELEASE", Kind::Mid2, false, marks ({ { 0.0f, "1" }, { 1.0f, "21" } }), 21 };
    Segments tgModeBox { { "COMP 1", "COMP 2", "LIMIT" }, segStyle() };
    OutlinePill tgThd { "THD", 13.0f, 2.0f, 3.0f };
    Segments tgHighBox { { "LOW", "HIGH" }, segStyle() };

    FaceKnob fIn { "INPUT GAIN", Kind::Big, false, marks ({ { 0.0f, "\xe2\x88\x92" "20" }, { 0.5f, "\xe2\x88\x92" "10" }, { 1.0f, "0" } }), 11 };
    FaceKnob fThr { "THRESHOLD", Kind::Large, false, marks ({ { 0.0f, "0" }, { 0.5f, "5" }, { 1.0f, "10" } }), 11 };
    FaceKnob fTc { "TIME CONSTANT", Kind::Large, false, marks ({ { 0.0f, "1" }, { 1.0f, "6" } }), 6 };

    FaceKnob nGain { "GAIN", Kind::Big, false, marks ({ { 0.0f, "0" }, { 0.5f, "10" }, { 1.0f, "20" } }), 11 };
    FaceKnob nCthr { "THRESHOLD", Kind::Small, false, marks ({ { 0.0f, "\xe2\x88\x92" "20" }, { 1.0f, "+10" } }) };
    FaceKnob nRatio { "RATIO", Kind::Small, false, marks ({ { 0.0f, "1.5" }, { 1.0f, "6" } }), 5 };
    FaceKnob nCrec { "RECOVERY", Kind::Small, false, marks ({ { 0.0f, "100" }, { 1.0f, "A2" } }), 6 };
    RoundButton nComp { "IN", true, 13.0f, 1.2f };
    OutlinePill nFast { "FAST", 13.0f, 2.0f, 3.0f }, nLim { "LIMITER", 13.0f, 2.0f, 3.0f };
    FaceKnob nLthr { "THRESHOLD", Kind::Small, false, marks ({ { 0.0f, "+4" }, { 1.0f, "+15" } }) };
    FaceKnob nLrec { "RECOVERY", Kind::Small, false, marks ({ { 0.0f, "50" }, { 1.0f, "A2" } }), 6 };

    FaceKnob cIn { "INPUT", Kind::Big, true, marks ({ { 0.0f, "\xe2\x88\x92" "12" }, { 0.5f, "0" }, { 1.0f, "+12" } }) };
    FaceKnob cThr { "THRESHOLD", Kind::Small, false, marks ({ { 0.0f, "\xe2\x88\x92" "60" }, { 1.0f, "0" } }) };
    FaceKnob cRatio { "RATIO", Kind::Small, false, marks ({ { 0.0f, "1" }, { 1.0f, "\xe2\x88\x9e" } }) };
    FaceKnob cAtt { "ATTACK", Kind::Small, false, marks ({ { 0.0f, "0.1" }, { 1.0f, "100" } }) };
    FaceKnob cRel { "RELEASE", Kind::Small, false, marks ({ { 0.0f, "10" }, { 1.0f, "2 s" } }) };
    FaceKnob cKnee { "KNEE", Kind::Small, false, marks ({ { 0.0f, "0" }, { 1.0f, "12" } }) };
    FaceKnob cLook { "LOOKAHEAD", Kind::Small, false, marks ({ { 0.0f, "0" }, { 1.0f, "0.8 ms" } }) };
    Segments cDet { { "PEAK", "RMS" }, segStyle() };

    ValueEntry entry;
    juce::String meterName { "GR" }, readout;
    std::vector<juce::Component*> partsOf[cc::kNumModels];
    juce::RangedAudioParameter* tgModeParam = nullptr;

    //==============================================================================
    // Every attachment is declared after the controls it is attached to, so that it is destroyed before them
    // (an attachment unhooks itself from its control when destroyed: the other way round crashed the host).
    struct KnobBind
    {
        FaceKnob& knob;
        std::vector<ModelId> models;
        const char* control;
        bool perChannel;
        juce::RangedAudioParameter* param = nullptr;
        std::unique_ptr<juce::SliderParameterAttachment> att;
    };
    struct ChoiceBind   // a box of cells on a choice (or stepped) parameter: cell i is value i
    {
        Segments& seg;
        std::vector<ModelId> models;
        const char* control;
        bool perChannel;
        juce::RangedAudioParameter* param = nullptr;
        std::unique_ptr<juce::ParameterAttachment> att;
    };
    struct ButtonBind
    {
        juce::Button& button;
        std::vector<ModelId> models;
        const char* control;
        bool perChannel;
        juce::RangedAudioParameter* param = nullptr;
        std::unique_ptr<juce::ButtonParameterAttachment> att;
    };
    juce::OwnedArray<KnobBind> knobBinds;
    juce::OwnedArray<ChoiceBind> choiceBinds;
    juce::OwnedArray<ButtonBind> buttonBinds;
    std::unique_ptr<juce::ParameterAttachment> tgModeWatch;

    void addKnob (FaceKnob& k, float cx, float cy, std::initializer_list<ModelId> models, const char* control, bool perChannel, const juce::String& tip)
    {
        addChildComponent (k);
        k.placeAt (cx, cy);
        k.slider.setTooltip (tip);
        auto* b = knobBinds.add (new KnobBind { k, models, control, perChannel });
        k.slider.onDoubleClick = [this, b] { if (b->param != nullptr) openEntry (*b->param, b->knob.getKnobCentre(), 120); };
        for (auto m : models) partsOf[(int) m].push_back (&k);
    }

    void bindChoice (Segments& seg, std::initializer_list<ModelId> models, const char* control, bool perChannel)
    {
        choiceBinds.add (new ChoiceBind { seg, models, control, perChannel });
        for (auto m : models) partsOf[(int) m].push_back (&seg);
    }

    void addChoice (Segments& seg, float x, float y, float w, float h, std::initializer_list<ModelId> models, const char* control, bool perChannel)
    {
        addChildComponent (seg);
        seg.setBounds (juce::Rectangle<float> (x, y, w, h).toNearestInt());
        bindChoice (seg, models, control, perChannel);
        seg.onPick = [this, &seg] (int i)
        {
            for (auto* b : choiceBinds)
                if (&b->seg == &seg && b->param != nullptr) setPlain (*b->param, (float) i);
        };
    }

    void addButton (juce::Button& button, float x, float y, float w, float h, std::initializer_list<ModelId> models, const char* control, bool perChannel)
    {
        addChildComponent (button);
        button.setBounds (juce::Rectangle<float> (x, y, w, h).toNearestInt());
        button.setClickingTogglesState (true);
        buttonBinds.add (new ButtonBind { button, models, control, perChannel });
        for (auto m : models) partsOf[(int) m].push_back (&button);
    }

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
    const bool second = ! linked && f.shownModel() != ModelId::Off;
    f.vu.setNeedles (needle[0], needle[1], second);
    f.vu.setLabel (mode == 0 ? "GAIN REDUCTION" : (mode == 1 ? "INPUT VU" : "OUTPUT VU"));
    f.meterBox.setSelected (mode);
    if (mode == 0)
        f.setMeterText ("GR", juce::String (std::max (0.0f, -target[0]), 1) + " dB");
    else
        f.setMeterText (mode == 1 ? "IN" : "OUT", target[0] <= -29.95f ? juce::String ("< ") + minus() + "30 VU" : signedDb (target[0]) + " VU");

    // auto gain's state on its button
    const auto agTip = ! ep.autoGain ? juce::String ("Auto gain is off. On: it learns the level change over a few seconds, then holds it")
                                     : (! e.autoGainLocked() ? juce::String ("Auto gain: learning the level change")
                                                             : "Auto gain: holding " + signedDb (e.autoGainDb()) + " dB (MENU: Relearn auto gain)");
    if (f.ag.getTooltip() != agTip) f.ag.setTooltip (agTip);

    // EXT KEY is faint while the host sends no sidechain
    const bool sc = proc.hasSidechain();
    f.extKey.setDimmed (! sc);
    f.extKey.setTooltip (sc ? "EXT KEY: the detector listens to the host's sidechain input"
                            : "EXT KEY: no sidechain input is connected in the host, so the detector hears the track");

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
        if (model == ModelId::Off || rate <= 0.0) continue;
        const int factor = 1 << cc::factorIndexFor (model, current, rate);
        m.addItem (-1, juce::String ("Slot ") + (s == 0 ? "A" : "B") + ": " + cc::kModelNames[(int) model] + " runs at "
                           + juce::String (factor) + "x (" + juce::String (rate * factor / 1000.0, 1) + " kHz)",
                   false, false);
    }
    auto& rp = param (proc, ParamIDs::renderQuality);
    m.addItem (-1, juce::String ("Offline renders use ") + cc::kQualityNames[juce::roundToInt (rp.convertFrom0to1 (rp.getValue()))]
                       + " (change it in MENU)", false, false);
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

    // what the advanced panel held: auto gain's relearn, the calibration and the offline quality
    const bool agOn = proc.apvts.getRawParameterValue (ParamIDs::autoGain)->load() > 0.5f;
    m.addItem (8, "Relearn auto gain", agOn);
    auto& cp = param (proc, ParamIDs::calibration);
    const float cal = cp.convertFrom0to1 (cp.getValue());
    juce::PopupMenu cals;
    bool listed = false;
    for (int i = 0; i < (int) std::size (kCalibrations); ++i)
    {
        const bool on = std::abs (cal - kCalibrations[i]) < 0.01f;
        listed |= on;
        cals.addItem (300 + i, "0 VU = " + minus() + juce::String (std::abs (kCalibrations[i]), 0) + " dBFS"
                                   + (kCalibrations[i] == -18.0f ? juce::String ("  (the default)") : juce::String()), true, on);
    }
    if (! listed)
        cals.addItem (-1, "0 VU = " + minus() + juce::String (std::abs (cal), 1) + " dBFS", false, true);
    m.addSubMenu ("Calibration: 0 VU = " + minus() + juce::String (std::abs (cal), std::abs (cal - std::round (cal)) < 0.01f ? 0 : 1) + " dBFS", cals);
    auto& rp = param (proc, ParamIDs::renderQuality);
    const int rq = juce::roundToInt (rp.convertFrom0to1 (rp.getValue()));
    juce::PopupMenu renders;
    for (int i = 0; i < cc::kNumQualities; ++i)
        renders.addItem (400 + i, cc::kQualityNames[i], true, i == rq);
    m.addSubMenu (juce::String ("Offline render quality: ") + cc::kQualityNames[rq], renders);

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
                         else if (r >= 300 && r < 300 + (int) std::size (kCalibrations)) setPlain (param (proc, ParamIDs::calibration), kCalibrations[r - 300]);
                         else if (r >= 400 && r < 400 + cc::kNumQualities) setPlain (param (proc, ParamIDs::renderQuality), (float) (r - 400));
                         else if (r == 1) proc.presets.step (-1);
                         else if (r == 2) proc.presets.step (1);
                         else if (r == 3) chooseAndSavePreset();
                         else if (r == 4) proc.presets.remove (current);
                         else if (r == 5) proc.presets.resetToDefault();
                         else if (r == 6) PresetManager::getFolder().startAsProcess();
                         else if (r == 7) chooseAndLoadPreset();
                         else if (r == 8) proc.getEngine().relearnAutoGain();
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
