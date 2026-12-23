// Developer tool: render the Complete Compressor editor to PNG with live audio running through it, and
// click its controls the way a user would.
//   CCSnapshot <output folder>
#include "PluginEditor.h"
#include "models/M1176.h"
#include <cmath>

namespace
{
template <typename T>
T* find (juce::Component& root, std::function<bool (T&)> pred = {})
{
    for (auto* c : root.getChildren())
    {
        if (auto* t = dynamic_cast<T*> (c))
            if (pred == nullptr || pred (*t))
                return t;
        if (auto* deeper = find<T> (*c, pred))
            return deeper;
    }
    return nullptr;
}

int failures = 0;
void check (bool ok, const juce::String& what)
{
    std::printf ("  %s  %s\n", ok ? "ok  " : "FAIL", what.toRawUTF8());
    if (! ok) ++failures;
}

void click (juce::Component& c)
{
    if (auto* b = dynamic_cast<juce::Button*> (&c))
        b->triggerClick();
}
} // namespace

int main (int argc, char** argv)
{
    std::setvbuf (stdout, nullptr, _IOLBF, 0);   // line by line, so the log survives a crash
    juce::ScopedJuceInitialiser_GUI gui;
    const juce::File outDir (argc > 1 ? juce::String (argv[1]) : juce::File::getCurrentWorkingDirectory().getFullPathName());
    outDir.createDirectory();

    CompleteCompressorProcessor proc;
    proc.setPlayConfigDetails (2, 2, 48000.0, 512);
    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    proc.prepareToPlay (48000.0, 512);
    std::printf ("prepareToPlay: %.0f ms, latency %d samples\n", juce::Time::getMillisecondCounterHiRes() - t0, proc.getLatencySamples());
    auto get = [&proc] (const juce::String& id) { return proc.apvts.getRawParameterValue (id)->load(); };
    auto set = [&proc] (const juce::String& id, float v)
    {
        auto* p = proc.apvts.getParameter (id);
        p->setValueNotifyingHost (p->convertTo0to1 (v));
    };

    // programme: a drum-ish pulse over a chord, hot enough to compress (about +6 VU on the beats)
    juce::AudioBuffer<float> buf (2, 512);
    juce::MidiBuffer midi;
    double ph[3] = { 0, 0, 0 };
    const double fr[3] = { 110.0, 277.2, 659.3 };
    long n = 0;
    auto runAudio = [&] (int blocks)
    {
        for (int b = 0; b < blocks; ++b)
        {
            for (int i = 0; i < 512; ++i, ++n)
            {
                float x = 0.0f;
                for (int k = 0; k < 3; ++k)
                {
                    ph[k] += 2.0 * juce::MathConstants<double>::pi * fr[k] / 48000.0;
                    x += 0.12f * (float) std::sin (ph[k]);
                }
                const double beat = std::fmod ((double) n / 48000.0, 0.5);
                x *= (float) (0.5 + 0.5 * std::exp (-beat * 8.0));
                buf.setSample (0, i, x);
                buf.setSample (1, i, 0.8f * x);
            }
            proc.processBlock (buf, midi);
        }
    };
    auto pump = [] (int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil (ms); };

    std::unique_ptr<juce::AudioProcessorEditor> ed (proc.createEditor());
    ed->setVisible (true);
    auto shoot = [&] (const juce::String& name, int rounds = 40)
    {
        for (int i = 0; i < rounds; ++i) { runAudio (3); pump (15); }
        auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
        juce::PNGImageFormat png;
        auto f = outDir.getChildFile (name);
        f.deleteFile();
        juce::FileOutputStream os (f);
        png.writeImageToStream (img, os);
        std::printf ("wrote %s\n", f.getFullPathName().toRawUTF8());
    };
    auto pill = [&] (const juce::String& label)
    {
        return find<juce::Button> (*ed, [&label] (juce::Button& b) { return b.getButtonText() == label && b.isVisible(); });
    };

    std::printf ("Complete Compressor editor checks\n");
    set (ParamIDs::slotParam (0, "la2a", "pr"), 70.0f);   // some gain reduction on the test programme
    check (ed->getWidth() == 1000 && ed->getHeight() == 660, "editor is 1000 x 660 at 100 %");
    check (proc.getLatencySamples() == cc::Engine::latencySamples(), "latency reported to the host");
    shoot ("cc_la2a.png");
    check (proc.getEngine().gainReductionDb (0) > 1.0f, "the LA2A compresses the test programme (GR "
                                                         + juce::String (proc.getEngine().gainReductionDb (0), 1) + " dB)");

    auto* modelBox = find<cc::ui::Segments> (*ed, [] (cc::ui::Segments& s) { return s.getNumCells() == cc::kNumModels + 1; });
    check (modelBox != nullptr && modelBox->getSelected() == 1, "MODEL shows LA2A chosen in slot A");
    check (modelBox != nullptr && modelBox->isCellEnabled (0) && modelBox->isCellEnabled (1) && modelBox->isCellEnabled (2)
               && modelBox->isCellEnabled (3) && modelBox->isCellEnabled (4) && modelBox->isCellEnabled (5)
               && ! modelBox->isCellVisible (cc::kNumModels),
           "all six models available; OFF hidden in slot A");

    // the LA3A: the opto front panel on its own parameters, its rear GAIN switch in ADV
    set (ParamIDs::slotParam (0, "la3a", "pr"), 70.0f);
    if (modelBox != nullptr) { modelBox->pick (2); pump (60); }
    check (juce::roundToInt (get (ParamIDs::modelA)) == 2, "LA3A chosen in slot A");
    pump (120);
    check (proc.getEngine().gainReductionDb (0) > 1.0f, "the LA3A compresses the test programme (GR "
                                                         + juce::String (proc.getEngine().gainReductionDb (0), 1) + " dB)");
    shoot ("cc_la3a.png");
    if (auto* adv = pill ("ADV")) { click (*adv); pump (30); }
    if (auto* r50 = pill ("50 dB")) { click (*r50); pump (30); }
    check (juce::roundToInt (get (ParamIDs::slotParam (0, "la3a", "range"))) == 1, "50 dB sets the LA3A's rear GAIN switch");
    check (juce::roundToInt (get (ParamIDs::slotParam (0, "la2a", "voice"))) == 0, "... and leaves the LA2A's voice alone");
    shoot ("cc_la3a_adv.png");
    if (auto* r30 = pill ("30 dB")) { click (*r30); pump (30); }
    if (auto* adv = pill ("ADV")) { click (*adv); pump (30); }
    if (modelBox != nullptr) { modelBox->pick (1); pump (60); }
    check (juce::roundToInt (get (ParamIDs::modelA)) == 1, "back to the LA2A");

    // the TG: its own front panel; INPUT drives it, ATTACK and RELEASE read in the mode's times, its input gain
    // toggle in ADV
    if (modelBox != nullptr) { modelBox->pick (4); pump (60); }
    check (juce::roundToInt (get (ParamIDs::modelA)) == 4, "TG chosen in slot A");
    set (ParamIDs::slotParam (0, "tg", "in"), 21.0f);
    pump (120);
    check (proc.getEngine().gainReductionDb (0) > 1.0f, "the TG limits the test programme (GR "
                                                         + juce::String (proc.getEngine().gainReductionDb (0), 1) + " dB)");
    shoot ("cc_tg.png");
    {
        auto nearTg = [] (juce::Point<float> c, float x, float y) { return std::abs (c.x - x) < 3.0f && std::abs (c.y - y) < 3.0f; };
        auto* tgRel = find<cc::ui::FaceKnob> (*ed, [&] (cc::ui::FaceKnob& k) { return k.isVisible() && nearTg (k.getKnobCentre(), 440.0f, 378.0f); });
        check (tgRel != nullptr && tgRel->slider.getTextFromValue (tgRel->slider.getValue()).contains ("250 ms"),
               "RELEASE reads 10 = 250 ms in LIMIT (" + (tgRel != nullptr ? tgRel->slider.getTextFromValue (tgRel->slider.getValue()) : juce::String()) + ")");
        auto* tgMode = find<cc::ui::Segments> (*ed, [] (cc::ui::Segments& sg) { return sg.getNumCells() == 3 && sg.isVisible() && sg.getHeight() > 100; });
        check (tgMode != nullptr && tgMode->getSelected() == 2, "MODE shows LIMIT");
        if (tgMode != nullptr) { tgMode->pick (0); pump (30); }
        check (juce::roundToInt (get (ParamIDs::slotParam (0, "tg", "mode"))) == 0, "COMP 1 selects compress mode");
        check (tgRel != nullptr && tgRel->slider.getTextFromValue (tgRel->slider.getValue()).contains ("1.2 s"),
               "... and RELEASE then reads COMP 1's time (" + (tgRel != nullptr ? tgRel->slider.getTextFromValue (tgRel->slider.getValue()) : juce::String()) + ")");
        if (tgMode != nullptr) { tgMode->pick (2); pump (30); }
        if (auto* thd = pill ("THD")) { click (*thd); pump (30); }
        check (get (ParamIDs::slotParam (0, "tg", "thd")) > 0.5f, "THD engages THD mode");
        for (int i = 0; i < 40; ++i) { runAudio (4); pump (5); }
        check (proc.getEngine().gainReductionDb (0) < 0.5f, "THD mode: the limiter lets go at its release time (GR "
                                                              + juce::String (proc.getEngine().gainReductionDb (0), 2) + " dB)");
        shoot ("cc_tg_thd.png", 10);
        if (auto* thd = pill ("THD")) { click (*thd); pump (30); }
        if (auto* adv = pill ("ADV")) { click (*adv); pump (30); }
        if (auto* hi = pill ("HIGH")) { click (*hi); pump (30); }
        check (juce::roundToInt (get (ParamIDs::slotParam (0, "tg", "high"))) == 1, "HIGH sets the TG's input gain toggle");
        check (juce::roundToInt (get (ParamIDs::slotParam (0, "la2a", "voice"))) == 0, "... and leaves the LA2A's voice alone");
        shoot ("cc_tg_adv.png");
        if (auto* lo = pill ("LOW")) { click (*lo); pump (30); }
        if (auto* adv = pill ("ADV")) { click (*adv); pump (30); }
    }
    if (modelBox != nullptr) { modelBox->pick (1); pump (60); }
    check (juce::roundToInt (get (ParamIDs::modelA)) == 1, "back to the LA2A again");

    // the 670: INPUT GAIN, THRESHOLD and TIME CONSTANT on its face, the DC THRESHOLD in ADV, LAT / VERT in M/S
    if (modelBox != nullptr) { modelBox->pick (3); pump (60); }
    check (juce::roundToInt (get (ParamIDs::modelA)) == 3, "670 chosen in slot A");
    set (ParamIDs::slotParam (0, "670", "thr"), 10.0f);
    set (ParamIDs::slotParam (0, "670", "in"), 21.0f);
    pump (120);
    check (proc.getEngine().gainReductionDb (0) > 1.0f, "the 670 limits the test programme (GR "
                                                         + juce::String (proc.getEngine().gainReductionDb (0), 1) + " dB)");
    shoot ("cc_670.png");
    {
        auto near = [] (juce::Point<float> c, float x, float y) { return std::abs (c.x - x) < 3.0f && std::abs (c.y - y) < 3.0f; };
        auto* tc = find<cc::ui::FaceKnob> (*ed, [&] (cc::ui::FaceKnob& k) { return k.isVisible() && near (k.getKnobCentre(), 600.0f, 290.0f); });
        check (tc != nullptr && tc->slider.getTextFromValue (tc->slider.getValue()).contains ("0.4 ms"),
               "TIME CONSTANT reads position 3 = 0.4 ms / 2 s (" + (tc != nullptr ? tc->slider.getTextFromValue (tc->slider.getValue()) : juce::String()) + ")");
        if (auto* adv = pill ("ADV")) { click (*adv); pump (30); }
        auto* dcChip = find<cc::ui::ChipSlider> (*ed, [] (cc::ui::ChipSlider& c) { return c.isVisible() && c.format != nullptr && c.format (c.getValue()).contains ("FACTORY"); });
        check (dcChip != nullptr, "ADV shows the DC THRESHOLD at FACTORY");
        shoot ("cc_670_adv.png");
        if (auto* adv = pill ("ADV")) { click (*adv); pump (30); }
        set (ParamIDs::stereo, 2.0f);
        pump (30);
        check (pill ("LAT") != nullptr && pill ("VERT") != nullptr, "M/S shows the 670's LAT and VERT");
        shoot ("cc_670_latvert.png");
        set (ParamIDs::stereo, 0.0f);
        pump (30);
    }

    // the 33609: the limiter's row and the compressor's, all per channel
    if (modelBox != nullptr) { modelBox->pick (5); pump (60); }
    check (juce::roundToInt (get (ParamIDs::modelA)) == 5, "33609 chosen in slot A");
    set (ParamIDs::slotParam (0, "33609", "cthr"), 1.0f);
    pump (120);
    check (proc.getEngine().gainReductionDb (0) > 1.0f, "the 33609 compresses the test programme (GR "
                                                         + juce::String (proc.getEngine().gainReductionDb (0), 1) + " dB)");
    if (auto* li = pill ("LIMIT IN")) { click (*li); pump (30); }
    check (get (ParamIDs::slotParam (0, "33609", "lim")) > 0.5f, "LIMIT IN turns the limiter on");
    shoot ("cc_33609.png");
    if (auto* li = pill ("LIMIT IN")) { click (*li); pump (30); }
    if (modelBox != nullptr) { modelBox->pick (1); pump (60); }
    check (juce::roundToInt (get (ParamIDs::modelA)) == 1, "back to the LA2A once more");

    // the LA2A's MODE box
    auto* modeBox = find<cc::ui::Segments> (*ed, [] (cc::ui::Segments& s) { return s.getNumCells() == 2 && s.getHeight() > 100; });
    if (modeBox != nullptr) { modeBox->pick (1); pump (30); }
    check (juce::roundToInt (get (ParamIDs::slotParam (0, "la2a", "mode"))) == 1, "LIMIT selects limit mode in slot A");

    // advanced panel
    if (auto* adv = pill ("ADV")) { click (*adv); pump (30); }
    if (auto* reissue = pill ("REISSUE")) { click (*reissue); pump (30); }
    check (juce::roundToInt (get (ParamIDs::slotParam (0, "la2a", "voice"))) == 1, "REISSUE selects the reissue voice");
    shoot ("cc_la2a_limit_adv.png");
    if (auto* adv = pill ("ADV")) { click (*adv); pump (30); }

    // slot B: OFF shows the empty panel; LA2A there chains a second unit
    auto* slotBox = find<cc::ui::Segments> (*ed, [] (cc::ui::Segments& s) { return s.getNumCells() == 2 && s.getHeight() < 60 && s.getWidth() > 200; });
    if (slotBox != nullptr) { slotBox->pick (1); pump (30); }
    check (proc.uiSlot.load() == 1 && modelBox != nullptr && modelBox->getSelected() == cc::kNumModels, "SLOT B shows OFF");
    shoot ("cc_slot_b_empty.png", 10);
    if (modelBox != nullptr) { modelBox->pick (1); pump (30); }
    check (juce::roundToInt (get (ParamIDs::modelB)) == 2, "LA2A in slot B");
    shoot ("cc_chain_la2a_la2a.png");

    // stereo DUAL: channel 2 starts from channel 1's settings, then has its own
    if (slotBox != nullptr) { slotBox->pick (0); pump (30); }
    set (ParamIDs::slotParam (0, "la2a", "pr"), 70.0f);
    auto* stereo = find<cc::ui::Segments> (*ed, [] (cc::ui::Segments& s) { return s.getNumCells() == 3 && s.getWidth() == 173; });
    if (stereo != nullptr) { stereo->pick (1); pump (30); }
    check (juce::roundToInt (get (ParamIDs::stereo)) == 1, "DUAL selected");
    check (std::abs (get (ParamIDs::slotParam (0, "la2a", "pr", 1)) - 70.0f) < 0.01f, "channel 2 starts from channel 1's PEAK REDUCTION");
    if (auto* ch2 = pill ("CH 2")) { click (*ch2); pump (30); }
    auto* pr = find<cc::ui::FaceKnob> (*ed, [] (cc::ui::FaceKnob& k) { return k.isVisible() && k.getKnobCentre().x < 200.0f && k.getKnobCentre().y < 400.0f; });
    if (pr != nullptr) { pr->slider.setValue (30.0, juce::sendNotificationSync); pump (30); }
    check (std::abs (get (ParamIDs::slotParam (0, "la2a", "pr", 1)) - 30.0f) < 0.01f
               && std::abs (get (ParamIDs::slotParam (0, "la2a", "pr", 0)) - 70.0f) < 0.01f,
           "CH 2's knob moves channel 2 only");
    shoot ("cc_dual_ch2.png");

    // the 1176 in slot A alone (slot B emptied), back on LINK
    set (ParamIDs::modelB, 0.0f);
    if (stereo != nullptr) { stereo->pick (0); pump (30); }
    if (modelBox != nullptr) { modelBox->pick (0); pump (30); }
    check (juce::roundToInt (get (ParamIDs::modelA)) == 0, "1176 chosen in slot A");
    set (ParamIDs::slotParam (0, "1176", "in"), (float) cc::m1176::dialPos (-10.0));
    shoot ("cc_1176.png");
    check (proc.getEngine().gainReductionDb (0) > 1.0f, "the 1176 compresses the test programme (GR "
                                                         + juce::String (proc.getEngine().gainReductionDb (0), 1) + " dB)");
    auto* ratioBox = find<cc::ui::Segments> (*ed, [] (cc::ui::Segments& s) { return s.getNumCells() == 5 && s.isVisible(); });
    check (ratioBox != nullptr && ratioBox->getSelected() == 3, "RATIO shows 4:1");
    if (ratioBox != nullptr) { ratioBox->pick (4); pump (30); }
    check (juce::roundToInt (get (ParamIDs::slotParam (0, "1176", "ratio"))) == 4, "ALL presses every ratio button");
    shoot ("cc_1176_all.png");
    if (ratioBox != nullptr) { ratioBox->pick (0); pump (30); }
    check (juce::roundToInt (get (ParamIDs::slotParam (0, "1176", "ratio"))) == 3, "20 selects 20:1");
    auto near = [] (juce::Point<float> c, float x, float y) { return std::abs (c.x - x) < 3.0f && std::abs (c.y - y) < 3.0f; };
    auto* att = find<cc::ui::FaceKnob> (*ed, [&] (cc::ui::FaceKnob& k) { return k.isVisible() && near (k.getKnobCentre(), 440.0f, 232.0f); });
    check (att != nullptr && att->slider.getTextFromValue (att->slider.getValue()).startsWith ("3"), "ATTACK reads 3 by default");
    if (att != nullptr) { att->slider.setValue (0.3, juce::sendNotificationSync); pump (30); }
    check (get (ParamIDs::slotParam (0, "1176", "att")) < 0.01f, "ATTACK clicks into OFF at the end of its travel");
    for (int i = 0; i < 30; ++i) { runAudio (4); pump (5); }
    check (proc.getEngine().gainReductionDb (0) < 0.2f, "attack OFF: no gain reduction (GR "
                                                          + juce::String (proc.getEngine().gainReductionDb (0), 2) + " dB)");
    if (att != nullptr) { att->slider.setValue (3.0, juce::sendNotificationSync); pump (30); }
    if (auto* adv = pill ("ADV")) { click (*adv); pump (30); }
    check (pill ("REISSUE") == nullptr, "the LA2A's voice is not offered for the 1176");
    auto* trim = find<cc::ui::ChipSlider> (*ed, [] (cc::ui::ChipSlider& c) { return c.isVisible() && c.format != nullptr && c.format (c.getValue()).contains ("R86"); });
    check (trim != nullptr && trim->format (trim->getValue()).contains ("NULL"), "ADV shows the R86 distortion trim at its null");
    shoot ("cc_1176_adv.png");
    if (auto* adv = pill ("ADV")) { click (*adv); pump (30); }

    if (auto* ag = pill ("AG")) { click (*ag); pump (30); }
    check (get (ParamIDs::autoGain) < 0.5f, "AG turns auto gain off");
    auto* bypass = pill ("BYPASS");
    if (bypass != nullptr) { click (*bypass); pump (30); }
    check (get (ParamIDs::bypass) > 0.5f, "BYPASS engages");
    shoot ("cc_bypass.png", 10);

    proc.uiScale.store (1.5f);
    ed.reset (proc.createEditor());
    check (ed->getWidth() == 1500 && ed->getHeight() == 990, "interface size 150 %");
    shoot ("cc_150.png", 5);
    ed.reset();
    check (true, "editor closed");

    std::printf ("%s (%d failure%s)\n", failures == 0 ? "all good" : "PROBLEMS", failures, failures == 1 ? "" : "s");
    return failures == 0 ? 0 : 1;
}
