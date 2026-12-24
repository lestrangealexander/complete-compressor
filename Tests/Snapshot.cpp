// Developer tool: render the Complete Compressor editor to PNG with live audio running through it, and
// click its controls the way a user would.
//   CCSnapshot <output folder>
#include "PluginEditor.h"
#include "models/M1176.h"
#include "models/Clean.h"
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
    auto near = [] (juce::Point<float> c, float x, float y) { return std::abs (c.x - x) < 3.0f && std::abs (c.y - y) < 3.0f; };
    auto knobAt = [&] (float x, float y)
    {
        return find<cc::ui::FaceKnob> (*ed, [&] (cc::ui::FaceKnob& k) { return k.isVisible() && near (k.getKnobCentre(), x, y); });
    };
    auto knobText = [] (cc::ui::FaceKnob* k) { return k != nullptr ? k->slider.getTextFromValue (k->slider.getValue()) : juce::String ("(none)"); };
    auto segWith = [&] (const juce::String& firstLabel)
    {
        return find<cc::ui::Segments> (*ed, [&] (cc::ui::Segments& sg) { return sg.isVisible() && sg.getLabel (0) == firstLabel; });
    };

    // a new instance opens on the 1176
    check (juce::roundToInt (get (ParamIDs::modelA)) == 0, "a new instance starts on the 1176");
    check (knobAt (180.0f, 310.0f) != nullptr && knobAt (180.0f, 310.0f)->getName() == "INPUT", "... with its INPUT as the big knob");
    pump (60);
    shoot ("cc_default.png", 0);    // no audio: the later checks read GR at fixed points of the test programme's beat
    set (ParamIDs::modelA, 1.0f);   // the LA2A for what follows
    pump (60);
    set (ParamIDs::slotParam (0, "la2a", "pr"), 70.0f);   // some gain reduction on the test programme
    check (ed->getWidth() == 1000 && ed->getHeight() == 784, "editor is 1000 x 784 at 100 %");
    check (proc.getLatencySamples() == cc::Engine::latencySamplesFor (48000.0), "latency reported to the host ("
                                                                               + juce::String (proc.getLatencySamples()) + " samples at 48 kHz)");
    shoot ("cc_la2a.png");
    check (proc.getEngine().gainReductionDb (0) > 1.0f, "the LA2A compresses the test programme (GR "
                                                         + juce::String (proc.getEngine().gainReductionDb (0), 1) + " dB)");
    check (pill ("ADV") == nullptr, "no ADV button any more");
    check (knobAt (180.0f, 310.0f) != nullptr && knobAt (180.0f, 310.0f)->getName() == "GAIN", "the LA2A's GAIN is the big knob under INPUT's column");
    check (knobAt (500.0f, 310.0f) != nullptr && knobAt (500.0f, 310.0f)->getName() == "OUTPUT", "the one OUTPUT in the middle");
    check (knobAt (180.0f, 626.0f) != nullptr && knobAt (180.0f, 626.0f)->getName() == "PEAK REDUCTION", "PEAK REDUCTION below");

    auto* modelBox = find<cc::ui::Segments> (*ed, [] (cc::ui::Segments& s) { return s.getNumCells() == cc::kNumModels + 1; });
    check (modelBox != nullptr && modelBox->getSelected() == 1, "MODEL shows LA2A chosen in slot A");
    bool allOn = modelBox != nullptr && ! modelBox->isCellVisible (cc::kNumModels);
    for (int m = 0; m < cc::kNumModels && modelBox != nullptr; ++m) allOn = allOn && modelBox->isCellEnabled (m);
    check (allOn, "all seven models available (CLEAN too); OFF hidden in slot A");

    // the LA2A's VOICE on the faceplate
    if (auto* voice = segWith ("VINTAGE")) { voice->pick (1); pump (30); }
    check (juce::roundToInt (get (ParamIDs::slotParam (0, "la2a", "voice"))) == 1, "REISSUE selects the reissue voice");
    if (auto* voice = segWith ("VINTAGE")) { voice->pick (0); pump (30); }
    if (auto* mode = segWith ("COMPRESS")) { mode->pick (1); pump (30); }
    check (juce::roundToInt (get (ParamIDs::slotParam (0, "la2a", "mode"))) == 1, "LIMIT selects limit mode in slot A");
    if (auto* mode = segWith ("COMPRESS")) { mode->pick (0); pump (30); }

    // the LA3A: the opto front panel on its own parameters, its rear GAIN switch where the LA2A's VOICE is
    set (ParamIDs::slotParam (0, "la3a", "pr"), 70.0f);
    if (modelBox != nullptr) { modelBox->pick (2); pump (60); }
    check (juce::roundToInt (get (ParamIDs::modelA)) == 2, "LA3A chosen in slot A");
    for (int i = 0; i < 40; ++i) { runAudio (3); pump (5); }   // the new model running on the programme
    check (proc.getEngine().gainReductionDb (0) > 1.0f, "the LA3A compresses the test programme (GR "
                                                         + juce::String (proc.getEngine().gainReductionDb (0), 1) + " dB)");
    if (auto* r = segWith ("30 dB")) { r->pick (1); pump (30); }
    check (juce::roundToInt (get (ParamIDs::slotParam (0, "la3a", "range"))) == 1, "50 dB sets the LA3A's rear GAIN switch");
    check (juce::roundToInt (get (ParamIDs::slotParam (0, "la2a", "voice"))) == 0, "... and leaves the LA2A's voice alone");
    shoot ("cc_la3a.png");
    if (auto* r = segWith ("30 dB")) { r->pick (0); pump (30); }

    // the TG: INPUT drives it, ATTACK and RELEASE read in the mode's times, its input gain toggle on the face
    if (modelBox != nullptr) { modelBox->pick (4); pump (60); }
    check (juce::roundToInt (get (ParamIDs::modelA)) == 4, "TG chosen in slot A");
    set (ParamIDs::slotParam (0, "tg", "in"), 21.0f);
    for (int i = 0; i < 40; ++i) { runAudio (3); pump (5); }   // the new model running on the programme
    check (proc.getEngine().gainReductionDb (0) > 1.0f, "the TG limits the test programme (GR "
                                                         + juce::String (proc.getEngine().gainReductionDb (0), 1) + " dB)");
    shoot ("cc_tg.png");
    {
        auto* tgRel = knobAt (250.0f, 618.0f);
        check (knobText (tgRel).contains ("250 ms"), "RELEASE reads 10 = 250 ms in LIMIT (" + knobText (tgRel) + ")");
        auto* tgMode = segWith ("COMP 1");
        check (tgMode != nullptr && tgMode->getSelected() == 2, "MODE shows LIMIT");
        if (tgMode != nullptr) { tgMode->pick (0); pump (30); }
        check (juce::roundToInt (get (ParamIDs::slotParam (0, "tg", "mode"))) == 0, "COMP 1 selects compress mode");
        check (knobText (tgRel).contains ("1.2 s"), "... and RELEASE then reads COMP 1's time (" + knobText (tgRel) + ")");
        if (tgMode != nullptr) { tgMode->pick (2); pump (30); }
        if (auto* thd = pill ("DRIVE ONLY")) { click (*thd); pump (30); }
        check (get (ParamIDs::slotParam (0, "tg", "thd")) > 0.5f, "DRIVE ONLY engages the unit's THD mode");
        for (int i = 0; i < 40; ++i) { runAudio (4); pump (5); }
        check (proc.getEngine().gainReductionDb (0) < 0.5f, "DRIVE ONLY: the limiter lets go at its release time (GR "
                                                              + juce::String (proc.getEngine().gainReductionDb (0), 2) + " dB)");
        if (auto* thd = pill ("DRIVE ONLY")) { click (*thd); pump (30); }
        if (auto* hi = segWith ("LOW")) { hi->pick (1); pump (30); }
        check (juce::roundToInt (get (ParamIDs::slotParam (0, "tg", "high"))) == 1, "HIGH sets the TG's input gain toggle");
        check (juce::roundToInt (get (ParamIDs::slotParam (0, "la2a", "voice"))) == 0, "... and leaves the LA2A's voice alone");
        if (auto* lo = segWith ("LOW")) { lo->pick (0); pump (30); }
    }

    // the 670: INPUT GAIN, THRESHOLD and TIME CONSTANT; LAT / VERT in M/S
    if (modelBox != nullptr) { modelBox->pick (3); pump (60); }
    check (juce::roundToInt (get (ParamIDs::modelA)) == 3, "670 chosen in slot A");
    set (ParamIDs::slotParam (0, "670", "thr"), 10.0f);
    set (ParamIDs::slotParam (0, "670", "in"), 21.0f);
    for (int i = 0; i < 40; ++i) { runAudio (3); pump (5); }   // the new model running on the programme
    check (proc.getEngine().gainReductionDb (0) > 1.0f, "the 670 limits the test programme (GR "
                                                         + juce::String (proc.getEngine().gainReductionDb (0), 1) + " dB)");
    shoot ("cc_670.png");
    {
        auto* tc = knobAt (500.0f, 626.0f);
        check (knobText (tc).contains ("0.4 ms"), "TIME CONSTANT reads position 3 = 0.4 ms / 2 s (" + knobText (tc) + ")");
        set (ParamIDs::stereo, 2.0f);
        pump (30);
        check (pill ("LAT") != nullptr && pill ("VERT") != nullptr, "M/S shows the 670's LAT and VERT");
        shoot ("cc_670_latvert.png");
        set (ParamIDs::stereo, 0.0f);
        pump (30);
    }

    // the 33609: the compressor under INPUT's column, the limiter under OUTPUT's
    if (modelBox != nullptr) { modelBox->pick (5); pump (60); }
    check (juce::roundToInt (get (ParamIDs::modelA)) == 5, "33609 chosen in slot A");
    set (ParamIDs::slotParam (0, "33609", "cthr"), 1.0f);
    for (int i = 0; i < 40; ++i) { runAudio (3); pump (5); }   // the new model running on the programme
    check (proc.getEngine().gainReductionDb (0) > 1.0f, "the 33609 compresses the test programme (GR "
                                                         + juce::String (proc.getEngine().gainReductionDb (0), 1) + " dB)");
    if (auto* li = pill ("LIMITER")) { click (*li); pump (30); }
    check (get (ParamIDs::slotParam (0, "33609", "lim")) > 0.5f, "LIMITER turns the limiter on");
    shoot ("cc_33609.png");
    if (auto* li = pill ("LIMITER")) { click (*li); pump (30); }
    if (auto* in = pill ("IN")) { click (*in); pump (30); }
    check (get (ParamIDs::slotParam (0, "33609", "comp")) < 0.5f, "IN takes the compressor out");
    if (auto* in = pill ("IN")) { click (*in); pump (30); }

    // CLEAN
    if (modelBox != nullptr) { modelBox->pick (6); pump (60); }
    check (juce::roundToInt (get (ParamIDs::modelA)) == 6, "CLEAN chosen in slot A");
    set (ParamIDs::slotParam (0, "clean", "thr"), -36.0f);
    for (int i = 0; i < 40; ++i) { runAudio (3); pump (5); }   // the new model running on the programme
    check (proc.getEngine().gainReductionDb (0) > 1.0f, "CLEAN compresses the test programme (GR "
                                                         + juce::String (proc.getEngine().gainReductionDb (0), 1) + " dB)");
    check (knobText (knobAt (250.0f, 566.0f)) == "4:1", "RATIO reads 4:1 (" + knobText (knobAt (250.0f, 566.0f)) + ")");
    check (knobText (knobAt (110.0f, 688.0f)) == "10 ms", "ATTACK reads 10 ms (" + knobText (knobAt (110.0f, 688.0f)) + ")");
    check (knobText (knobAt (250.0f, 688.0f)) == "200 ms", "RELEASE reads 200 ms (" + knobText (knobAt (250.0f, 688.0f)) + ")");
    check (knobAt (570.0f, 566.0f) == nullptr && knobAt (500.0f, 566.0f) != nullptr && knobAt (500.0f, 566.0f)->getName() == "KNEE",
           "no LOOKAHEAD knob; KNEE in the middle of SHAPE");
    if (auto* r = knobAt (250.0f, 566.0f)) { r->slider.setValue (cc::clean::kRatioInf, juce::sendNotificationSync); pump (30); }
    check (get (ParamIDs::slotParam (0, "clean", "ratio")) >= cc::clean::kRatioInf - 0.01f, juce::String::fromUTF8 ("RATIO turns to \xe2\x88\x9e:1 (")
                                                                                              + knobText (knobAt (250.0f, 566.0f)) + ")");
    if (auto* det = segWith ("PEAK")) { det->pick (1); pump (30); }
    check (juce::roundToInt (get (ParamIDs::slotParam (0, "clean", "det"))) == 1, "RMS selects the RMS detector");
    shoot ("cc_clean.png");
    if (auto* r = knobAt (250.0f, 566.0f)) { r->slider.setValue (4.0, juce::sendNotificationSync); pump (30); }
    if (modelBox != nullptr) { modelBox->pick (1); pump (60); }
    check (juce::roundToInt (get (ParamIDs::modelA)) == 1, "back to the LA2A");

    // slot B: OFF shows the empty slot; LA2A there chains a second unit
    auto* slotBox = find<cc::ui::Segments> (*ed, [] (cc::ui::Segments& s) { return s.getNumCells() == 2 && s.getHeight() < 60 && s.getWidth() > 200; });
    if (slotBox != nullptr) { slotBox->pick (1); pump (30); }
    check (proc.uiSlot.load() == 1 && modelBox != nullptr && modelBox->getSelected() == cc::kNumModels && modelBox->isCellVisible (cc::kNumModels),
           "SLOT B shows OFF");
    check (knobAt (180.0f, 310.0f) == nullptr, "... with no model knobs");
    shoot ("cc_slot_b_empty.png", 10);
    if (modelBox != nullptr) { modelBox->pick (1); pump (30); }
    check (juce::roundToInt (get (ParamIDs::modelB)) == 2, "LA2A in slot B");
    shoot ("cc_chain_la2a_la2a.png");

    // stereo DUAL: channel 2 starts from channel 1's settings, then has its own
    if (slotBox != nullptr) { slotBox->pick (0); pump (30); }
    set (ParamIDs::slotParam (0, "la2a", "pr"), 70.0f);
    auto* stereo = segWith ("LINK");
    if (stereo != nullptr) { stereo->pick (1); pump (30); }
    check (juce::roundToInt (get (ParamIDs::stereo)) == 1, "DUAL selected");
    check (std::abs (get (ParamIDs::slotParam (0, "la2a", "pr", 1)) - 70.0f) < 0.01f, "channel 2 starts from channel 1's PEAK REDUCTION");
    if (auto* ch2 = pill ("CH 2")) { click (*ch2); pump (30); }
    if (auto* pr = knobAt (180.0f, 626.0f)) { pr->slider.setValue (30.0, juce::sendNotificationSync); pump (30); }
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
    auto* ratioBox = segWith ("4");
    check (ratioBox != nullptr && ratioBox->getSelected() == 0, "RATIO shows 4:1");
    if (ratioBox != nullptr) { ratioBox->pick (4); pump (30); }
    check (juce::roundToInt (get (ParamIDs::slotParam (0, "1176", "ratio"))) == 4, "ALL presses every ratio button");
    shoot ("cc_1176_all.png");
    if (ratioBox != nullptr) { ratioBox->pick (3); pump (30); }
    check (juce::roundToInt (get (ParamIDs::slotParam (0, "1176", "ratio"))) == 3, "20 selects 20:1");
    if (ratioBox != nullptr) { ratioBox->pick (0); pump (30); }
    auto* att = knobAt (110.0f, 618.0f);
    check (knobText (att).startsWith ("3"), "ATTACK reads 3 by default (" + knobText (att) + ")");
    if (att != nullptr) { att->slider.setValue (0.3, juce::sendNotificationSync); pump (30); }
    check (get (ParamIDs::slotParam (0, "1176", "att")) < 0.01f, "ATTACK clicks into OFF at the end of its travel");
    for (int i = 0; i < 30; ++i) { runAudio (4); pump (5); }
    // the FET still sits in the signal path, its resistance moving a little with a hot signal (INPUT -10)
    check (proc.getEngine().gainReductionDb (0) < 0.5f, "attack OFF: no compression (GR "
                                                          + juce::String (proc.getEngine().gainReductionDb (0), 2) + " dB)");
    if (att != nullptr) { att->slider.setValue (3.0, juce::sendNotificationSync); pump (30); }
    check (pill ("REISSUE") == nullptr && segWith ("VINTAGE") == nullptr, "the LA2A's voice is not offered for the 1176");

    // the meter's source
    if (auto* meter = segWith ("GR")) { meter->pick (2); pump (30); }
    check (proc.uiMeter.load() == 2, "OUT shows the output VU");
    shoot ("cc_meter_out.png", 10);
    if (auto* meter = segWith ("GR")) { meter->pick (0); pump (30); }

    if (auto* ag = pill ("AG")) { click (*ag); pump (30); }
    check (get (ParamIDs::autoGain) < 0.5f, "AG turns auto gain off");
    auto* bypass = pill ("BYPASS");
    if (bypass != nullptr) { click (*bypass); pump (30); }
    check (get (ParamIDs::bypass) > 0.5f, "BYPASS engages");
    shoot ("cc_bypass.png", 10);
    if (bypass != nullptr) { click (*bypass); pump (30); }

    proc.uiScale.store (1.5f);
    ed.reset (proc.createEditor());
    check (ed->getWidth() == 1500 && ed->getHeight() == 1176, "interface size 150 %");
    shoot ("cc_150.png", 5);
    ed.reset();
    check (true, "editor closed");

    std::printf ("%s (%d failure%s)\n", failures == 0 ? "all good" : "PROBLEMS", failures, failures == 1 ? "" : "s");
    return failures == 0 ? 0 : 1;
}
