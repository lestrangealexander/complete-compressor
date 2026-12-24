// Complete Compressor — Sound Aquarium
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "ParamText.h"
#include "models/La2a.h"
#include "models/M1176.h"
#include "models/La3a.h"
#include "models/Tg.h"
#include "models/M670.h"
#include "models/N33609.h"
#include "models/Clean.h"

juce::String ParamIDs::slotParam (int slot, const char* model, const char* control, int channel)
{
    return juce::String (slot == 0 ? "a_" : "b_") + model + "_" + control + (channel == 1 ? "_2" : "");
}

namespace
{
juce::String plainNumber (float v)
{
    const float r = std::round (v);
    return std::abs (v - r) < 0.05f ? juce::String ((int) r) : juce::String (v, 1);
}

/** An 1176 INPUT or OUTPUT dial: its position, shown as the attenuation it sets. */
juce::String dialText (float pos, int)
{
    const double db = cc::m1176::dialDb (pos);
    if (db <= -119.0) return juce::String::fromUTF8 ("\xe2\x88\x9e");
    if (db > -0.05) return "0 dB";
    return juce::String::fromUTF8 ("\xe2\x88\x92") + juce::String (-db, std::abs (db) < 9.95 ? 1 : 0) + " dB";
}

std::function<float (const juce::String&)> dialParser (float fallback)
{
    return [=] (const juce::String& s)
    {
        const auto t = s.trim();
        if (t == juce::String::fromUTF8 ("\xe2\x88\x9e") || t.equalsIgnoreCase ("inf") || t.equalsIgnoreCase ("off")) return 0.0f;
        if (auto v = cc::parseTypedValue (t, false, {})) return (float) cc::m1176::dialPos (-std::abs (*v));
        return fallback;
    };
}

/** "3 · 540 µs": the knob's reading and the nominal time it sets. */
juce::String timeText (float knob, double seconds)
{
    juce::String t;
    if (seconds < 1.0e-3) t = juce::String (juce::roundToInt (seconds * 1.0e6)) + juce::String::fromUTF8 (" \xc2\xb5s");
    else if (seconds < 1.0) t = juce::String (seconds * 1.0e3, seconds < 0.01 ? 1 : 0) + " ms";
    else t = juce::String (seconds, 2) + " s";
    return plainNumber (knob) + juce::String::fromUTF8 (" \xc2\xb7 ") + t;
}

/** A TG switch: its position and the time it gives in a mode (0 COMP 1, 1 COMP 2, 2 LIMIT). */
juce::String tgTimeText (int pos, float ms)
{
    const int cs = juce::roundToInt (ms / 10.0f);
    const juce::String t = ms < 1000.0f ? juce::String (juce::roundToInt (ms)) + " ms"
                                        : juce::String (cs / 100) + (cs % 100 == 0 ? juce::String() : "." + (cs % 10 == 0 ? juce::String ((cs % 100) / 10) : juce::String (cs % 100).paddedLeft ('0', 2))) + " s";
    return juce::String (pos) + juce::String::fromUTF8 (" \xc2\xb7 ") + t;
}

/** A 670 TIME CONSTANT position: its number, attack and release (positions 5 and 6: fast / slow). */
juce::String m670TimeText (int pos)
{
    pos = juce::jlimit (1, cc::m670::kTimeSteps, pos);
    auto secs = [] (float s) { return (s < 1.0f ? juce::String (s, 1) : juce::String (juce::roundToInt (s))) + " s"; };
    juce::String r = secs (cc::m670::kReleaseS[pos - 1]);
    if (cc::m670::kReleaseSlowS[pos - 1] > 0.0f) r += "/" + juce::String (juce::roundToInt (cc::m670::kReleaseSlowS[pos - 1]));
    return juce::String (pos) + juce::String::fromUTF8 (" \xc2\xb7 ") + juce::String (cc::m670::kAttackMs[pos - 1], 1) + " ms / " + r;
}

/** The R86 trim as the resistance it sets, or NULL at the distortion null. */
juce::String trimText (float pos)
{
    if (std::abs (pos - cc::m1176::kTrimNull) < 0.004f) return "NULL";
    return juce::String (juce::roundToInt (100.0f * pos + 0.5f)) + juce::String::fromUTF8 (" \xce\xa9");
}

/** The 1176 ATTACK knob: it clicks into OFF at the counter-clockwise end, then sweeps 1 (slowest) to 7
    (fastest) over the rest of its travel, as the panel prints it. */
juce::NormalisableRange<float> attackRange()
{
    constexpr float offEnd = 0.12f;   // the share of the travel before 1
    juce::NormalisableRange<float> r (
        0.0f, 7.0f,
        [] (float, float, float n) { return n < 0.5f * offEnd ? 0.0f : 1.0f + 6.0f * juce::jlimit (0.0f, 1.0f, (n - offEnd) / (1.0f - offEnd)); },
        [] (float, float, float v) { return v < 0.5f ? 0.0f : offEnd + (1.0f - offEnd) * (juce::jlimit (1.0f, 7.0f, v) - 1.0f) / 6.0f; },
        [] (float, float, float v)
        {
            if (v < 0.5f) return 0.0f;
            return juce::jlimit (1.0f, 7.0f, std::round (v * 100.0f) / 100.0f);
        });
    return r;
}

juce::String dbText (float v, int)
{
    if (std::abs (v) < 0.05f) return "0.0 dB";
    return (v > 0.0f ? "+" : juce::String::fromUTF8 ("\xe2\x88\x92")) + juce::String (std::abs (v), 1) + " dB";
}

std::function<float (const juce::String&)> parser (float fallback, bool frequency = false, std::optional<float> off = {})
{
    return [=] (const juce::String& s) { return cc::parseTypedValue (s, frequency, off).value_or (fallback); };
}

constexpr float kHpfOff = 19.0f;   // the bottom of the SC HPF range: off

/** A range swept logarithmically (times), snapped to a few significant figures. */
juce::NormalisableRange<float> logRange (float lo, float hi)
{
    return { lo, hi,
             [] (float a, float b, float n) { return a * std::pow (b / a, juce::jlimit (0.0f, 1.0f, n)); },
             [] (float a, float b, float v) { return std::log (juce::jlimit (a, b, v) / a) / std::log (b / a); },
             [] (float a, float b, float v)
             {
                 v = juce::jlimit (a, b, v);
                 const float q = v < 1.0f ? 0.01f : (v < 10.0f ? 0.1f : (v < 100.0f ? 1.0f : 10.0f));
                 return juce::jlimit (a, b, std::round (v / q) * q);
             } };
}

/** CLEAN's RATIO: 1:1 to 20:1 logarithmically over most of the turn, then infinity over the last 4 %. */
juce::NormalisableRange<float> cleanRatioRange()
{
    constexpr float knee = 0.96f;
    return { 1.0f, cc::clean::kRatioInf,
             [] (float, float, float n) { return n >= 0.98f ? cc::clean::kRatioInf : std::pow (20.0f, juce::jlimit (0.0f, knee, n) / knee); },
             [] (float, float, float v) { return v >= 50.0f ? 1.0f : knee * std::log (juce::jlimit (1.0f, 20.0f, v)) / std::log (20.0f); },
             [] (float, float, float v)
             {
                 if (v >= 50.0f) return cc::clean::kRatioInf;
                 v = juce::jlimit (1.0f, 20.0f, v);
                 return std::round (v * (v < 10.0f ? 10.0f : 1.0f)) / (v < 10.0f ? 10.0f : 1.0f);
             } };
}

juce::String msText (float ms)
{
    if (ms >= 1000.0f) return juce::String (ms / 1000.0f, 2).trimCharactersAtEnd ("0").trimCharactersAtEnd (".") + " s";
    if (ms >= 100.0f) return juce::String (juce::roundToInt (ms)) + " ms";
    if (ms >= 10.0f) return juce::String (ms, std::abs (ms - std::round (ms)) < 0.05f ? 0 : 1) + " ms";
    return juce::String (ms, ms < 1.0f ? 2 : 1).trimCharactersAtEnd ("0").trimCharactersAtEnd (".") + " ms";
}

/** A time typed in ms, or in s with an "s". */
float parseMs (const juce::String& t, float fallback)
{
    const float v = cc::parseTypedValue (t, false, {}).value_or (fallback);
    const auto low = t.toLowerCase().trim();
    return low.endsWith ("s") && ! low.endsWith ("ms") ? v * 1000.0f : v;
}
} // namespace

juce::AudioProcessorValueTreeState::ParameterLayout CompleteCompressorProcessor::createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout layout;

    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ParamIDs::modelA, 1 }, "Slot A Model",
                                                        StringArray { "1176", "LA2A", "LA3A", "670", "TG", "33609", "CLEAN" }, 1));
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ParamIDs::modelB, 1 }, "Slot B Model",
                                                        StringArray { "OFF", "1176", "LA2A", "LA3A", "670", "TG", "33609", "CLEAN" }, 0));

    // the LA2A's controls, in each slot; PEAK REDUCTION, GAIN and MODE once more for channel 2 (DUAL, M/S)
    for (int s = 0; s < 2; ++s)
    {
        for (int c = 0; c < 2; ++c)
        {
            const auto prefix = String (s == 0 ? "A " : "B ") + "LA2A ";
            const auto suffix = c == 0 ? String() : String (" Ch 2");
            auto knob = [&] (const char* id, const char* name, float def)
            {
                layout.add (std::make_unique<AudioParameterFloat> (
                    ParameterID { ParamIDs::slotParam (s, "la2a", id, c), 1 }, prefix + name + suffix,
                    NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, def,
                    AudioParameterFloatAttributes()
                        .withStringFromValueFunction ([] (float v, int) { return plainNumber (v); })
                        .withValueFromStringFunction (parser (def))));
            };
            knob ("pr", "Peak Reduction", 45.0f);
            knob ("gain", "Gain", 30.0f);
            layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ParamIDs::slotParam (s, "la2a", "mode", c), 1 },
                                                                prefix + "Mode" + suffix, StringArray { "Compress", "Limit" }, 0));
        }
        // the 1176: every control per channel (in DUAL and M/S each side is its own unit)
        for (int c = 0; c < 2; ++c)
        {
            const auto prefix = String (s == 0 ? "A " : "B ") + "1176 ";
            const auto suffix = c == 0 ? String() : String (" Ch 2");
            auto id = [&] (const char* control) { return ParameterID { ParamIDs::slotParam (s, "1176", control, c), 1 }; };
            auto dial = [&] (const char* control, const char* name, float def)
            {
                layout.add (std::make_unique<AudioParameterFloat> (
                    id (control), prefix + name + suffix, NormalisableRange<float> { 0.0f, 1.0f, 0.0001f }, def,
                    AudioParameterFloatAttributes().withStringFromValueFunction (dialText).withValueFromStringFunction (dialParser (def))));
            };
            dial ("in", "Input", 0.6f);
            dial ("out", "Output", 0.75f);
            layout.add (std::make_unique<AudioParameterFloat> (
                id ("att"), prefix + "Attack" + suffix, attackRange(), 3.0f,
                AudioParameterFloatAttributes()
                    .withStringFromValueFunction ([] (float v, int) { return v < 0.5f ? juce::String ("OFF") : timeText (v, cc::m1176::attackSeconds (v)); })
                    .withValueFromStringFunction ([] (const juce::String& t)
                    {
                        if (t.trim().startsWithIgnoreCase ("off")) return 0.0f;
                        return juce::jlimit (1.0f, 7.0f, cc::parseTypedValue (t, false, {}).value_or (3.0f));
                    })));
            layout.add (std::make_unique<AudioParameterFloat> (
                id ("rel"), prefix + "Release" + suffix, NormalisableRange<float> { 1.0f, 7.0f, 0.01f }, 7.0f,
                AudioParameterFloatAttributes()
                    .withStringFromValueFunction ([] (float v, int) { return timeText (v, cc::m1176::releaseSeconds (v)); })
                    .withValueFromStringFunction (parser (7.0f))));
            layout.add (std::make_unique<AudioParameterChoice> (id ("ratio"), prefix + "Ratio" + suffix,
                                                                StringArray { "4:1", "8:1", "12:1", "20:1", "All" }, 0));
        }

        {
            const auto prefix = String (s == 0 ? "A " : "B ") + "1176 ";
            layout.add (std::make_unique<AudioParameterFloat> (
                ParameterID { ParamIDs::slotParam (s, "1176", "trim"), 1 }, prefix + "Distortion Trim (R86)",
                NormalisableRange<float> { 0.0f, 1.0f, 0.001f }, cc::m1176::kTrimNull,
                AudioParameterFloatAttributes()
                    .withStringFromValueFunction ([] (float v, int) { return trimText (v); })
                    .withValueFromStringFunction ([] (const juce::String& t)
                    {
                        if (t.trim().startsWithIgnoreCase ("null")) return cc::m1176::kTrimNull;
                        return juce::jlimit (0.0f, 1.0f, (cc::parseTypedValue (t, false, {}).value_or (33.8f) - 0.5f) / 100.0f);
                    })));
            layout.add (std::make_unique<AudioParameterFloat> (
                ParameterID { ParamIDs::slotParam (s, "1176", "qbias"), 1 }, prefix + "Q-Bias (Rest Loss)",
                NormalisableRange<float> { 0.2f, 3.0f, 0.05f }, 1.0f,
                AudioParameterFloatAttributes()
                    .withStringFromValueFunction ([] (float v, int) { return juce::String (v, 2) + " dB"; })
                    .withValueFromStringFunction (parser (1.0f))));
        }

        // the LA3A: as the LA2A's front panel, plus its rear GAIN switch and HF contour
        for (int c = 0; c < 2; ++c)
        {
            const auto prefix3 = String (s == 0 ? "A " : "B ") + "LA3A ";
            const auto suffix = c == 0 ? String() : String (" Ch 2");
            auto knob = [&] (const char* id, const char* name, float def)
            {
                layout.add (std::make_unique<AudioParameterFloat> (
                    ParameterID { ParamIDs::slotParam (s, "la3a", id, c), 1 }, prefix3 + name + suffix,
                    NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, def,
                    AudioParameterFloatAttributes()
                        .withStringFromValueFunction ([] (float v, int) { return plainNumber (v); })
                        .withValueFromStringFunction (parser (def))));
            };
            knob ("pr", "Peak Reduction", 40.0f);
            knob ("gain", "Gain", 40.0f);
            layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ParamIDs::slotParam (s, "la3a", "mode", c), 1 },
                                                                prefix3 + "Mode" + suffix, StringArray { "Compress", "Limit" }, 0));
        }
        {
            const auto prefix3 = String (s == 0 ? "A " : "B ") + "LA3A ";
            layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ParamIDs::slotParam (s, "la3a", "range"), 1 },
                                                                prefix3 + "Gain Range", StringArray { "30 dB", "50 dB" }, 0));
            layout.add (std::make_unique<AudioParameterFloat> (
                ParameterID { ParamIDs::slotParam (s, "la3a", "hf"), 1 }, prefix3 + "HF Contour",
                NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 0.0f,
                AudioParameterFloatAttributes()
                    .withStringFromValueFunction ([] (float v, int) { return v < 0.05f ? juce::String ("FLAT") : plainNumber (v) + " %"; })
                    .withValueFromStringFunction ([] (const juce::String& t)
                    {
                        if (t.trim().startsWithIgnoreCase ("flat")) return 0.0f;
                        return juce::jlimit (0.0f, 100.0f, cc::parseTypedValue (t, false, {}).value_or (0.0f));
                    })));
        }

        // the TG: Chandler's controls, all stepped, per channel; the input gain toggle once per unit. ATTACK and
        // RELEASE read in LIMIT's times here (the panel shows the mode's own)
        for (int c = 0; c < 2; ++c)
        {
            const auto prefixT = String (s == 0 ? "A " : "B ") + "TG ";
            const auto suffix = c == 0 ? String() : String (" Ch 2");
            auto id = [&] (const char* control) { return ParameterID { ParamIDs::slotParam (s, "tg", control, c), 1 }; };
            layout.add (std::make_unique<AudioParameterInt> (
                id ("in"), prefixT + "Input" + suffix, 1, cc::tg::kInputSteps, 15, AudioParameterIntAttributes()
                    .withStringFromValueFunction ([] (int v, int)
                    {
                        // the dial's number on the positions that carry one (every other: 1 .. 11), and the level
                        const int p = juce::jlimit (1, cc::tg::kInputSteps, v);
                        const float db = cc::tg::kInputDb[p - 1];
                        const String level = db > -0.05f ? String ("0 dB") : String::fromUTF8 ("\xe2\x88\x92") + String ((int) -db) + " dB";
                        return p % 2 == 1 ? String ((p + 1) / 2) + String::fromUTF8 (" \xc2\xb7 ") + level : level;
                    })
                    .withValueFromStringFunction ([] (const String& t)
                    {
                        // a level in dB (or anything not positive) picks the nearest step; a plain number is the dial's
                        const float v = cc::parseTypedValue (t, false, {}).value_or (8.0f);
                        if (t.containsIgnoreCase ("db") || v <= 0.0f)
                        {
                            int best = 1;
                            for (int k = 1; k <= cc::tg::kInputSteps; ++k)
                                if (std::abs (cc::tg::kInputDb[k - 1] - v) < std::abs (cc::tg::kInputDb[best - 1] - v)) best = k;
                            return best;
                        }
                        return juce::jlimit (1, cc::tg::kInputSteps, (int) std::lround (2.0f * v - 1.0f));
                    })));
            layout.add (std::make_unique<AudioParameterInt> (
                id ("out"), prefixT + "Output" + suffix, -10, 10, 0, AudioParameterIntAttributes()
                    .withStringFromValueFunction ([] (int v, int) { return v == 0 ? String ("0 dB") : (v > 0 ? "+" : String::fromUTF8 ("\xe2\x88\x92")) + String (std::abs (v)) + " dB"; })
                    .withValueFromStringFunction ([] (const String& t) { return juce::jlimit (-10, 10, (int) std::lround (cc::parseTypedValue (t, false, {}).value_or (0.0f))); })));
            layout.add (std::make_unique<AudioParameterInt> (
                id ("att"), prefixT + "Attack" + suffix, 1, cc::tg::kAttackSteps, 2, AudioParameterIntAttributes()
                    .withStringFromValueFunction ([] (int v, int) { const int p = juce::jlimit (1, cc::tg::kAttackSteps, v); return tgTimeText (p, cc::tg::kAttackMs[2][p - 1]); })
                    .withValueFromStringFunction ([] (const String& t) { return juce::jlimit (1, cc::tg::kAttackSteps, (int) std::lround (cc::parseTypedValue (t, false, {}).value_or (2.0f))); })));
            layout.add (std::make_unique<AudioParameterInt> (
                id ("rel"), prefixT + "Release" + suffix, 1, cc::tg::kReleaseSteps, 10, AudioParameterIntAttributes()
                    .withStringFromValueFunction ([] (int v, int) { const int p = juce::jlimit (1, cc::tg::kReleaseSteps, v); return tgTimeText (p, cc::tg::kReleaseMs[2][p - 1]); })
                    .withValueFromStringFunction ([] (const String& t) { return juce::jlimit (1, cc::tg::kReleaseSteps, (int) std::lround (cc::parseTypedValue (t, false, {}).value_or (10.0f))); })));
            layout.add (std::make_unique<AudioParameterChoice> (id ("mode"), prefixT + "Mode" + suffix, StringArray { "Comp 1", "Comp 2", "Limit" }, 2));
            layout.add (std::make_unique<AudioParameterBool> (id ("thd"), prefixT + "THD" + suffix, false));
        }
        layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ParamIDs::slotParam (s, "tg", "high"), 1 },
                                                            String (s == 0 ? "A " : "B ") + "TG Input Gain", StringArray { "Low", "High" }, 0));

        // the 670: INPUT GAIN (the bridged-T, 1 dB steps), THRESHOLD (continuous) and TIME CONSTANT per channel;
        // the DC THRESHOLD (a screwdriver adjustment inside, one per channel on the unit) once per unit here
        for (int c = 0; c < 2; ++c)
        {
            const auto prefixF = String (s == 0 ? "A " : "B ") + "670 ";
            const auto suffix = c == 0 ? String() : String (" Ch 2");
            auto id = [&] (const char* control) { return ParameterID { ParamIDs::slotParam (s, "670", control, c), 1 }; };
            layout.add (std::make_unique<AudioParameterInt> (
                id ("in"), prefixF + "Input Gain" + suffix, 1, cc::m670::kInputSteps, (int) cc::m670::defaults()[cc::m670::Input], AudioParameterIntAttributes()
                    .withStringFromValueFunction ([] (int v, int)
                    {
                        const int db = (int) cc::m670::inputDb (v);
                        return db == 0 ? String ("0 dB") : String::fromUTF8 ("\xe2\x88\x92") + String (-db) + " dB";
                    })
                    .withValueFromStringFunction ([] (const String& t)
                    {
                        // a level in dB (as attenuation: -7 or 7), or the position
                        const float v = cc::parseTypedValue (t, false, {}).value_or (-10.0f);
                        if (t.containsIgnoreCase ("db") || v <= 0.0f) return juce::jlimit (1, cc::m670::kInputSteps, cc::m670::kInputSteps - (int) std::lround (std::abs (v)));
                        return juce::jlimit (1, cc::m670::kInputSteps, (int) std::lround (v));
                    })));
            layout.add (std::make_unique<AudioParameterFloat> (
                id ("thr"), prefixF + "Threshold" + suffix, NormalisableRange<float> { 0.0f, 10.0f, 0.01f }, cc::m670::defaults()[cc::m670::Threshold],
                AudioParameterFloatAttributes()
                    .withStringFromValueFunction ([] (float v, int) { return String (v, 1); })
                    .withValueFromStringFunction ([] (const String& t) { return juce::jlimit (0.0f, 10.0f, cc::parseTypedValue (t, false, {}).value_or (5.0f)); })));
            layout.add (std::make_unique<AudioParameterInt> (
                id ("tc"), prefixF + "Time Constant" + suffix, 1, cc::m670::kTimeSteps, (int) cc::m670::defaults()[cc::m670::TimeConst], AudioParameterIntAttributes()
                    .withStringFromValueFunction ([] (int v, int) { return m670TimeText (v); })
                    .withValueFromStringFunction ([] (const String& t) { return juce::jlimit (1, cc::m670::kTimeSteps, (int) std::lround (cc::parseTypedValue (t, false, {}).value_or (3.0f))); })));
        }
        // the 33609: every control per channel, all stepped as the unit's switches are
        for (int c = 0; c < 2; ++c)
        {
            const auto prefixN = String (s == 0 ? "A " : "B ") + "33609 ";
            const auto suffix = c == 0 ? String() : String (" Ch 2");
            auto id = [&] (const char* control) { return ParameterID { ParamIDs::slotParam (s, "33609", control, c), 1 }; };
            const auto d = cc::n33609::defaults();
            auto recText = [] (bool limiter)
            {
                return [limiter] (int v, int)
                {
                    v = juce::jlimit (1, cc::n33609::kRecoverySteps, v);
                    if (v > 4) return String (v == 5 ? "A1" : "A2");
                    return String (juce::roundToInt (limiter ? cc::n33609::kLimRecoveryMs[v - 1] : cc::n33609::kCompRecoveryMs[v - 1])) + " ms";
                };
            };
            auto recParse = [] (bool limiter)
            {
                return [limiter] (const String& t)
                {
                    if (t.trim().startsWithIgnoreCase ("a")) return t.containsChar ('2') ? 6 : 5;
                    const float ms = cc::parseTypedValue (t, false, {}).value_or (100.0f);
                    int best = 1;
                    for (int k = 1; k <= 4; ++k)
                    {
                        const float r = limiter ? cc::n33609::kLimRecoveryMs[k - 1] : cc::n33609::kCompRecoveryMs[k - 1];
                        const float b = limiter ? cc::n33609::kLimRecoveryMs[best - 1] : cc::n33609::kCompRecoveryMs[best - 1];
                        if (std::abs (r - ms) < std::abs (b - ms)) best = k;
                    }
                    return best;
                };
            };
            auto dbText = [] (float db, bool unit)
            {
                const String num = String (std::abs (db), std::abs (db - std::round (db)) < 0.01f ? 0 : 1);
                return (db > 0.005f ? "+" : (db < -0.005f ? String::fromUTF8 ("\xe2\x88\x92") : String())) + num + (unit ? " dBu" : " dB");
            };
            layout.add (std::make_unique<AudioParameterInt> (
                id ("lthr"), prefixN + "Limit Threshold" + suffix, 1, cc::n33609::kLimThresholdSteps, (int) d[cc::n33609::LimThreshold], AudioParameterIntAttributes()
                    .withStringFromValueFunction ([dbText] (int v, int) { return dbText (cc::n33609::limThresholdDbu (v), true); })
                    .withValueFromStringFunction ([] (const String& t) { return juce::jlimit (1, cc::n33609::kLimThresholdSteps, 1 + (int) std::lround (2.0f * (cc::parseTypedValue (t, false, {}).value_or (12.0f) - 4.0f))); })));
            layout.add (std::make_unique<AudioParameterInt> (
                id ("lrec"), prefixN + "Limit Recovery" + suffix, 1, cc::n33609::kRecoverySteps, (int) d[cc::n33609::LimRecovery], AudioParameterIntAttributes()
                    .withStringFromValueFunction (recText (true)).withValueFromStringFunction (recParse (true))));
            layout.add (std::make_unique<AudioParameterBool> (id ("lfast"), prefixN + "Limit Attack Fast" + suffix, d[cc::n33609::LimFast] > 0.5f));
            layout.add (std::make_unique<AudioParameterBool> (id ("lim"), prefixN + "Limit In" + suffix, d[cc::n33609::LimIn] > 0.5f));
            layout.add (std::make_unique<AudioParameterInt> (
                id ("cthr"), prefixN + "Compress Threshold" + suffix, 1, cc::n33609::kCompThresholdSteps, (int) d[cc::n33609::CompThreshold], AudioParameterIntAttributes()
                    .withStringFromValueFunction ([dbText] (int v, int) { return dbText (cc::n33609::compThresholdDbu (v), true); })
                    .withValueFromStringFunction ([] (const String& t) { return juce::jlimit (1, cc::n33609::kCompThresholdSteps, 1 + (int) std::lround ((cc::parseTypedValue (t, false, {}).value_or (-2.0f) + 20.0f) / 2.0f)); })));
            layout.add (std::make_unique<AudioParameterInt> (
                id ("ratio"), prefixN + "Ratio" + suffix, 1, cc::n33609::kRatioSteps, (int) d[cc::n33609::CompRatio], AudioParameterIntAttributes()
                    .withStringFromValueFunction ([] (int v, int) { const float r = cc::n33609::kRatio[juce::jlimit (1, cc::n33609::kRatioSteps, v) - 1]; return String (r, r < 1.9f ? 1 : 0) + ":1"; })
                    .withValueFromStringFunction ([] (const String& t)
                    {
                        const float r = cc::parseTypedValue (t, false, {}).value_or (2.0f);
                        int best = 1;
                        for (int k = 1; k <= cc::n33609::kRatioSteps; ++k)
                            if (std::abs (cc::n33609::kRatio[k - 1] - r) < std::abs (cc::n33609::kRatio[best - 1] - r)) best = k;
                        return best;
                    })));
            layout.add (std::make_unique<AudioParameterInt> (
                id ("crec"), prefixN + "Compress Recovery" + suffix, 1, cc::n33609::kRecoverySteps, (int) d[cc::n33609::CompRecovery], AudioParameterIntAttributes()
                    .withStringFromValueFunction (recText (false)).withValueFromStringFunction (recParse (false))));
            layout.add (std::make_unique<AudioParameterInt> (
                id ("gain"), prefixN + "Gain Make-Up" + suffix, 0, cc::n33609::kGainSteps - 1, (int) d[cc::n33609::CompGain], AudioParameterIntAttributes()
                    .withStringFromValueFunction ([dbText] (int v, int) { return dbText (2.0f * (float) v, false); })
                    .withValueFromStringFunction ([] (const String& t) { return juce::jlimit (0, cc::n33609::kGainSteps - 1, (int) std::lround (cc::parseTypedValue (t, false, {}).value_or (0.0f) / 2.0f)); })));
            layout.add (std::make_unique<AudioParameterBool> (id ("comp"), prefixN + "Compress In" + suffix, d[cc::n33609::CompIn] > 0.5f));
        }

        // CLEAN: every control per channel
        for (int c = 0; c < 2; ++c)
        {
            const auto prefixC = String (s == 0 ? "A " : "B ") + "Clean ";
            const auto suffix = c == 0 ? String() : String (" Ch 2");
            auto id = [&] (const char* control) { return ParameterID { ParamIDs::slotParam (s, "clean", control, c), 1 }; };
            const auto d = cc::clean::defaults();
            layout.add (std::make_unique<AudioParameterFloat> (
                id ("in"), prefixC + "Input" + suffix, NormalisableRange<float> { -12.0f, 12.0f, 0.1f }, d[cc::clean::Input],
                AudioParameterFloatAttributes().withStringFromValueFunction (dbText).withValueFromStringFunction (parser (0.0f))));
            layout.add (std::make_unique<AudioParameterFloat> (
                id ("thr"), prefixC + "Threshold" + suffix, NormalisableRange<float> { -60.0f, 0.0f, 0.1f }, d[cc::clean::Threshold],
                AudioParameterFloatAttributes()
                    .withStringFromValueFunction ([] (float v, int) { return (v < -0.05f ? String::fromUTF8 ("\xe2\x88\x92") + String (-v, 1) : String ("0.0")) + " dBFS"; })
                    .withValueFromStringFunction ([] (const String& t) { const float v = cc::parseTypedValue (t, false, {}).value_or (-18.0f); return juce::jlimit (-60.0f, 0.0f, v > 0.0f ? -v : v); })));
            layout.add (std::make_unique<AudioParameterFloat> (
                id ("ratio"), prefixC + "Ratio" + suffix, cleanRatioRange(), d[cc::clean::Ratio],
                AudioParameterFloatAttributes()
                    .withStringFromValueFunction ([] (float v, int)
                    {
                        if (v >= 50.0f) return String::fromUTF8 ("\xe2\x88\x9e:1");
                        return String (v, v < 10.0f && std::abs (v - std::round (v)) > 0.05f ? 1 : 0) + ":1";
                    })
                    .withValueFromStringFunction ([] (const String& t)
                    {
                        if (t.containsIgnoreCase ("inf") || t.contains (String::fromUTF8 ("\xe2\x88\x9e")) || t.containsIgnoreCase ("lim")) return cc::clean::kRatioInf;
                        const float v = cc::parseTypedValue (t, false, {}).value_or (4.0f);
                        return v > 20.0f ? cc::clean::kRatioInf : juce::jlimit (1.0f, 20.0f, v);
                    })));
            layout.add (std::make_unique<AudioParameterFloat> (
                id ("att"), prefixC + "Attack" + suffix, logRange (0.1f, 100.0f), d[cc::clean::Attack],
                AudioParameterFloatAttributes()
                    .withStringFromValueFunction ([] (float v, int) { return msText (v); })
                    .withValueFromStringFunction ([] (const String& t) { return juce::jlimit (0.1f, 100.0f, parseMs (t, 10.0f)); })));
            layout.add (std::make_unique<AudioParameterFloat> (
                id ("rel"), prefixC + "Release" + suffix, logRange (10.0f, 2000.0f), d[cc::clean::Release],
                AudioParameterFloatAttributes()
                    .withStringFromValueFunction ([] (float v, int) { return msText (v); })
                    .withValueFromStringFunction ([] (const String& t) { return juce::jlimit (10.0f, 2000.0f, parseMs (t, 200.0f)); })));
            layout.add (std::make_unique<AudioParameterFloat> (
                id ("knee"), prefixC + "Knee" + suffix, NormalisableRange<float> { 0.0f, 12.0f, 0.1f }, d[cc::clean::Knee],
                AudioParameterFloatAttributes()
                    .withStringFromValueFunction ([] (float v, int) { return v < 0.05f ? String ("HARD") : String (v, std::abs (v - std::round (v)) < 0.05f ? 0 : 1) + " dB"; })
                    .withValueFromStringFunction ([] (const String& t) { return t.containsIgnoreCase ("hard") ? 0.0f : juce::jlimit (0.0f, 12.0f, cc::parseTypedValue (t, false, {}).value_or (6.0f)); })));
            layout.add (std::make_unique<AudioParameterFloat> (
                id ("look"), prefixC + "Lookahead" + suffix, NormalisableRange<float> { 0.0f, cc::clean::kMaxLookaheadMs, 0.01f }, d[cc::clean::Lookahead],
                AudioParameterFloatAttributes()
                    .withStringFromValueFunction ([] (float v, int) { return v < 0.005f ? String ("OFF") : String (v, 2) + " ms"; })
                    .withValueFromStringFunction ([] (const String& t) { return t.containsIgnoreCase ("off") ? 0.0f : juce::jlimit (0.0f, cc::clean::kMaxLookaheadMs, parseMs (t, 0.0f)); })));
            layout.add (std::make_unique<AudioParameterChoice> (id ("det"), prefixC + "Detector" + suffix, StringArray { "Peak", "RMS" }, 0));
        }
        layout.add (std::make_unique<AudioParameterFloat> (
            ParameterID { ParamIDs::slotParam (s, "670", "dc"), 1 }, String (s == 0 ? "A " : "B ") + "670 DC Threshold",
            NormalisableRange<float> { 0.0f, 10.0f, 0.01f }, cc::m670::kFactoryDc,
            AudioParameterFloatAttributes()
                .withStringFromValueFunction ([] (float v, int) { return String (v, 1); })
                .withValueFromStringFunction ([] (const String& t) { return juce::jlimit (0.0f, 10.0f, cc::parseTypedValue (t, false, {}).value_or (cc::m670::kFactoryDc)); })));

        const auto prefix = String (s == 0 ? "A " : "B ") + "LA2A ";
        layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ParamIDs::slotParam (s, "la2a", "voice"), 1 }, prefix + "Voice",
                                                            StringArray { "Vintage", "Reissue" }, 0));
        layout.add (std::make_unique<AudioParameterFloat> (
            ParameterID { ParamIDs::slotParam (s, "la2a", "hf"), 1 }, prefix + "HF Emphasis",
            NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 50.0f,
            AudioParameterFloatAttributes()
                .withStringFromValueFunction ([] (float v, int) { return plainNumber (v) + " %"; })
                .withValueFromStringFunction (parser (50.0f))));
    }

    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ParamIDs::quality, 1 }, "Quality", StringArray { "ECO", "STD", "HQ" }, 1));
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ParamIDs::renderQuality, 1 }, "Render Quality",
                                                        StringArray { "ECO", "STD", "HQ" }, 2));
    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamIDs::calibration, 1 }, "Calibration", NormalisableRange<float> { -24.0f, -6.0f, 0.5f }, -18.0f,
        AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float v, int)
                                          { return String::fromUTF8 ("\xe2\x88\x92") + String (std::abs (v), 1) + " dBFS"; })
            .withValueFromStringFunction ([] (const String& s)
                                          {
                                              const float v = cc::parseTypedValue (s, false).value_or (-18.0f);
                                              return v > 0.0f ? -v : v;   // "18" means -18 dBFS
                                          })));
    {
        NormalisableRange<float> r { kHpfOff, 500.0f, 1.0f };
        r.setSkewForCentre (100.0f);
        layout.add (std::make_unique<AudioParameterFloat> (
            ParameterID { ParamIDs::scHpf, 1 }, "SC HPF", r, kHpfOff,
            AudioParameterFloatAttributes()
                .withStringFromValueFunction ([] (float v, int) { return v < 19.5f ? String ("OFF") : String (roundToInt (v)) + " Hz"; })
                .withValueFromStringFunction ([] (const String& s)
                                              {
                                                  const float v = cc::parseTypedValue (s, true, kHpfOff).value_or (kHpfOff);
                                                  return v < 20.0f ? kHpfOff : v;
                                              })));
    }
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { ParamIDs::extKey, 1 }, "Ext Key", false));
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ParamIDs::stereo, 1 }, "Stereo", StringArray { "Link", "Dual", "M/S" }, 0));
    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamIDs::mix, 1 }, "Mix", NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float v, int) { return plainNumber (v) + " %"; })
            .withValueFromStringFunction (parser (100.0f))));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { ParamIDs::output, 1 }, "Output",
                                                       NormalisableRange<float> { -12.0f, 12.0f, 0.1f }, 0.0f,
                                                       AudioParameterFloatAttributes()
                                                           .withStringFromValueFunction (dbText)
                                                           .withValueFromStringFunction (parser (0.0f))));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { ParamIDs::autoGain, 1 }, "Auto Gain", true));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { ParamIDs::delta, 1 }, "Delta", false));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { ParamIDs::bypass, 1 }, "Bypass", false));
    return layout;
}

CompleteCompressorProcessor::CompleteCompressorProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)
                          .withInput ("Sidechain", juce::AudioChannelSet::stereo(), false)),
      apvts (*this, nullptr, "CompleteCompressorState", createLayout()),
      presets (apvts)
{
    raw.modelA = apvts.getRawParameterValue (ParamIDs::modelA);
    raw.modelB = apvts.getRawParameterValue (ParamIDs::modelB);
    raw.quality = apvts.getRawParameterValue (ParamIDs::quality);
    raw.renderQuality = apvts.getRawParameterValue (ParamIDs::renderQuality);
    raw.calibration = apvts.getRawParameterValue (ParamIDs::calibration);
    raw.scHpf = apvts.getRawParameterValue (ParamIDs::scHpf);
    raw.extKey = apvts.getRawParameterValue (ParamIDs::extKey);
    raw.stereo = apvts.getRawParameterValue (ParamIDs::stereo);
    raw.mix = apvts.getRawParameterValue (ParamIDs::mix);
    raw.output = apvts.getRawParameterValue (ParamIDs::output);
    raw.autoGain = apvts.getRawParameterValue (ParamIDs::autoGain);
    raw.delta = apvts.getRawParameterValue (ParamIDs::delta);
    raw.bypass = apvts.getRawParameterValue (ParamIDs::bypass);
    for (int s = 0; s < 2; ++s)
    {
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < 3; ++i)
                raw.la2a[s][c][i] = apvts.getRawParameterValue (ParamIDs::slotParam (s, "la2a", ParamIDs::la2aChannelControls[i], c));
        for (int i = 0; i < 2; ++i)
            raw.la2aUnit[s][i] = apvts.getRawParameterValue (ParamIDs::slotParam (s, "la2a", ParamIDs::la2aUnitControls[i]));
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < 5; ++i)
                raw.m1176[s][c][i] = apvts.getRawParameterValue (ParamIDs::slotParam (s, "1176", ParamIDs::m1176Controls[i], c));
        for (int i = 0; i < 2; ++i)
            raw.m1176Unit[s][i] = apvts.getRawParameterValue (ParamIDs::slotParam (s, "1176", ParamIDs::m1176UnitControls[i]));
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < 3; ++i)
                raw.la3a[s][c][i] = apvts.getRawParameterValue (ParamIDs::slotParam (s, "la3a", ParamIDs::la3aChannelControls[i], c));
        for (int i = 0; i < 2; ++i)
            raw.la3aUnit[s][i] = apvts.getRawParameterValue (ParamIDs::slotParam (s, "la3a", ParamIDs::la3aUnitControls[i]));
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < 6; ++i)
                raw.tg[s][c][i] = apvts.getRawParameterValue (ParamIDs::slotParam (s, "tg", ParamIDs::tgChannelControls[i], c));
        raw.tgUnit[s][0] = apvts.getRawParameterValue (ParamIDs::slotParam (s, "tg", ParamIDs::tgUnitControls[0]));
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < 3; ++i)
                raw.m670[s][c][i] = apvts.getRawParameterValue (ParamIDs::slotParam (s, "670", ParamIDs::m670ChannelControls[i], c));
        raw.m670Unit[s][0] = apvts.getRawParameterValue (ParamIDs::slotParam (s, "670", ParamIDs::m670UnitControls[0]));
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < 9; ++i)
                raw.n33609[s][c][i] = apvts.getRawParameterValue (ParamIDs::slotParam (s, "33609", ParamIDs::n33609Controls[i], c));
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < cc::clean::NumParams; ++i)
                raw.clean[s][c][i] = apvts.getRawParameterValue (ParamIDs::slotParam (s, "clean", ParamIDs::cleanControls[i], c));
    }
    bypassParam = apvts.getParameter (ParamIDs::bypass);
    setLatencySamples (cc::Engine::latencySamples());

    // a preset keeps the auto gain it was saved with, so it plays back at the same level
    presets.onSave = [this] (juce::XmlElement& xml)
    {
        xml.setAttribute ("agResidual", engine.autoGainResidual());
        xml.setAttribute ("agLocked", engine.autoGainLocked() ? 1 : 0);
    };
    presets.onLoad = [this] (juce::ValueTree& tree)
    {
        if (tree.hasProperty ("agResidual"))
            engine.restoreAutoGain ((float) (double) tree.getProperty ("agResidual", 0.0), (int) tree.getProperty ("agLocked", 0) != 0);
        for (auto* id : { "agResidual", "agLocked", "presetName" })
            tree.removeProperty (id, nullptr);
    };
}

bool CompleteCompressorProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet(), out = layouts.getMainOutputChannelSet();
    if (in != out) return false;
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo()) return false;
    if (layouts.inputBuses.size() > 1)
    {
        const auto sc = layouts.getChannelSet (true, 1);
        if (! sc.isDisabled() && sc != juce::AudioChannelSet::mono() && sc != juce::AudioChannelSet::stereo()) return false;
    }
    return true;
}

cc::EngineParams CompleteCompressorProcessor::readParams() const
{
    cc::EngineParams p;
    auto modelOrOff = [] (cc::ModelId m) { return cc::modelAvailable (m) ? m : cc::ModelId::Off; };
    p.slotModel[0] = modelOrOff ((cc::ModelId) juce::jlimit (0, cc::kNumModels - 1, (int) std::lround (raw.modelA->load())));
    const int b = juce::jlimit (0, cc::kNumModels, (int) std::lround (raw.modelB->load()));
    p.slotModel[1] = b == 0 ? cc::ModelId::Off : modelOrOff ((cc::ModelId) (b - 1));
    p.stereo = (cc::StereoMode) juce::jlimit (0, 2, (int) std::lround (raw.stereo->load()));
    const bool linked = p.stereo == cc::StereoMode::Link;
    for (int s = 0; s < 2; ++s)
    {
        auto& sp = p.slotParams[s][(int) cc::ModelId::LA2A];
        for (int c = 0; c < 2; ++c)
        {
            const int src = linked ? 0 : c;
            auto& v = sp.ch[c];
            v[cc::la2a::PeakReduction] = raw.la2a[s][src][0]->load();
            v[cc::la2a::Gain] = raw.la2a[s][src][1]->load();
            v[cc::la2a::Mode] = raw.la2a[s][src][2]->load();
            v[cc::la2a::Voice] = raw.la2aUnit[s][0]->load();
            v[cc::la2a::HfEmphasis] = raw.la2aUnit[s][1]->load();
        }
        auto& sq = p.slotParams[s][(int) cc::ModelId::M1176];
        for (int c = 0; c < 2; ++c)
        {
            const int src = linked ? 0 : c;
            auto& v = sq.ch[c];
            v[cc::m1176::Input] = raw.m1176[s][src][0]->load();
            v[cc::m1176::Output] = raw.m1176[s][src][1]->load();
            v[cc::m1176::Attack] = raw.m1176[s][src][2]->load();
            v[cc::m1176::Release] = raw.m1176[s][src][3]->load();
            v[cc::m1176::Ratio] = raw.m1176[s][src][4]->load();
            v[cc::m1176::DistTrim] = raw.m1176Unit[s][0]->load();
            v[cc::m1176::QBias] = raw.m1176Unit[s][1]->load();
        }
        auto& s3 = p.slotParams[s][(int) cc::ModelId::LA3A];
        for (int c = 0; c < 2; ++c)
        {
            const int src = linked ? 0 : c;
            auto& v = s3.ch[c];
            v[cc::la3a::PeakReduction] = raw.la3a[s][src][0]->load();
            v[cc::la3a::Gain] = raw.la3a[s][src][1]->load();
            v[cc::la3a::Mode] = raw.la3a[s][src][2]->load();
            v[cc::la3a::Range] = raw.la3aUnit[s][0]->load();
            v[cc::la3a::HfContour] = raw.la3aUnit[s][1]->load();
        }
        auto& st = p.slotParams[s][(int) cc::ModelId::TG];
        for (int c = 0; c < 2; ++c)
        {
            const int src = linked ? 0 : c;
            auto& v = st.ch[c];
            v[cc::tg::Input] = raw.tg[s][src][0]->load();
            v[cc::tg::Output] = raw.tg[s][src][1]->load();
            v[cc::tg::Attack] = raw.tg[s][src][2]->load();
            v[cc::tg::Release] = raw.tg[s][src][3]->load();
            v[cc::tg::Mode] = raw.tg[s][src][4]->load();
            v[cc::tg::Thd] = raw.tg[s][src][5]->load();
            v[cc::tg::InputGain] = raw.tgUnit[s][0]->load();
        }
        auto& sf = p.slotParams[s][(int) cc::ModelId::M670];
        for (int c = 0; c < 2; ++c)
        {
            const int src = linked ? 0 : c;
            auto& v = sf.ch[c];
            v[cc::m670::Input] = raw.m670[s][src][0]->load();
            v[cc::m670::Threshold] = raw.m670[s][src][1]->load();
            v[cc::m670::TimeConst] = raw.m670[s][src][2]->load();
            v[cc::m670::DcThreshold] = raw.m670Unit[s][0]->load();
        }
        auto& sn = p.slotParams[s][(int) cc::ModelId::N33609];
        for (int c = 0; c < 2; ++c)
        {
            const int src = linked ? 0 : c;
            auto& v = sn.ch[c];
            // the controls' order matches the model's indices
            for (int i = 0; i < 9; ++i) v[(size_t) i] = raw.n33609[s][src][i]->load();
        }
        auto& sc = p.slotParams[s][(int) cc::ModelId::Clean];
        for (int c = 0; c < 2; ++c)
        {
            const int src = linked ? 0 : c;
            for (int i = 0; i < cc::clean::NumParams; ++i) sc.ch[c][(size_t) i] = raw.clean[s][src][i]->load();
        }
    }
    p.quality = (int) std::lround (raw.quality->load());
    p.renderQuality = (int) std::lround (raw.renderQuality->load());
    p.nonRealtime = isNonRealtime();
    p.calibrationDbfs = raw.calibration->load();
    const float hpf = raw.scHpf->load();
    p.scHpfHz = hpf < 19.5f ? 0.0f : hpf;
    p.extKey = raw.extKey->load() > 0.5f;
    p.mixPct = raw.mix->load();
    p.outputDb = raw.output->load();
    p.autoGain = raw.autoGain->load() > 0.5f;
    p.delta = raw.delta->load() > 0.5f;
    p.bypass = raw.bypass->load() > 0.5f;
    return p;
}

void CompleteCompressorProcessor::copyChannelOneToTwo()
{
    auto copy = [this] (int s, const char* model, const char* id)
    {
        if (auto* from = apvts.getParameter (ParamIDs::slotParam (s, model, id, 0)))
            if (auto* to = apvts.getParameter (ParamIDs::slotParam (s, model, id, 1)))
                if (to->getValue() != from->getValue())
                {
                    to->beginChangeGesture();
                    to->setValueNotifyingHost (from->getValue());
                    to->endChangeGesture();
                }
    };
    for (int s = 0; s < 2; ++s)
    {
        for (auto* id : ParamIDs::la2aChannelControls) copy (s, "la2a", id);
        for (auto* id : ParamIDs::m1176Controls) copy (s, "1176", id);
        for (auto* id : ParamIDs::la3aChannelControls) copy (s, "la3a", id);
        for (auto* id : ParamIDs::tgChannelControls) copy (s, "tg", id);
        for (auto* id : ParamIDs::m670ChannelControls) copy (s, "670", id);
        for (auto* id : ParamIDs::n33609Controls) copy (s, "33609", id);
        for (auto* id : ParamIDs::cleanControls) copy (s, "clean", id);
    }
}

void CompleteCompressorProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    const int ch = std::max (1, std::min (2, getMainBusNumOutputChannels()));
    engine.setParams (readParams());
    engine.prepare (sampleRate, std::max (32, samplesPerBlock), ch);
    currentRate.store (sampleRate);
    setLatencySamples (cc::Engine::latencySamples());
}

void CompleteCompressorProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    auto io = getBusBuffer (buffer, false, 0);
    const int numIn = getMainBusNumInputChannels(), numOut = io.getNumChannels();
    for (int c = numIn; c < numOut; ++c) io.clear (c, 0, io.getNumSamples());

    const float* key[2] = { nullptr, nullptr };
    int keyCh = 0;
    if (getBusCount (true) > 1)
        if (auto* bus = getBus (true, 1); bus != nullptr && bus->isEnabled() && bus->getNumberOfChannels() > 0)
        {
            auto sc = getBusBuffer (buffer, true, 1);
            keyCh = std::min (2, sc.getNumChannels());
            for (int c = 0; c < keyCh; ++c) key[c] = sc.getReadPointer (c);
        }
    sidechainLive.store (keyCh > 0);

    auto p = readParams();
    if (keyCh == 0) p.extKey = false;   // EXT KEY with nothing connected: the unit hears its own input
    engine.setParams (p);
    const int nCh = std::min (2, numOut);
    if (nCh > 0)
        engine.process (io.getArrayOfWritePointers(), nCh, io.getNumSamples(), keyCh > 0 ? key : nullptr, keyCh);
}

void CompleteCompressorProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto st = apvts.copyState();
    st.setProperty ("presetName", presets.currentName, nullptr);
    st.setProperty ("presetFile", presets.currentFile.getFullPathName(), nullptr);
    st.setProperty ("uiScale", uiScale.load(), nullptr);
    st.setProperty ("uiSlot", uiSlot.load(), nullptr);
    st.setProperty ("uiMeter", uiMeter.load(), nullptr);
    st.setProperty ("uiChannel", uiChannel.load(), nullptr);
    st.setProperty ("agResidual", engine.autoGainResidual(), nullptr);
    st.setProperty ("agLocked", engine.autoGainLocked(), nullptr);
    st.setProperty ("version", CC_VERSION_STRING, nullptr);
    if (auto xml = st.createXml()) copyXmlToBinary (*xml, destData);
}

void CompleteCompressorProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
        {
            auto tree = juce::ValueTree::fromXml (*xml);
            presets.currentName = tree.getProperty ("presetName", "default").toString();
            const auto path = tree.getProperty ("presetFile", {}).toString();
            presets.currentFile = juce::File::isAbsolutePath (path) ? juce::File (path) : juce::File();
            uiScale.store ((float) (double) tree.getProperty ("uiScale", 1.0));
            uiSlot.store (juce::jlimit (0, 1, (int) tree.getProperty ("uiSlot", 0)));
            uiMeter.store (juce::jlimit (0, 2, (int) tree.getProperty ("uiMeter", 0)));
            uiChannel.store (juce::jlimit (0, 1, (int) tree.getProperty ("uiChannel", 0)));
            // the held auto gain comes back with the settings it was learned on (before them, so they
            // aren't taken as a change)
            if (tree.hasProperty ("agResidual"))
                engine.restoreAutoGain ((float) (double) tree.getProperty ("agResidual", 0.0), (bool) tree.getProperty ("agLocked", false));
            for (auto* id : { "presetName", "presetFile", "uiScale", "uiSlot", "uiMeter", "uiChannel", "agResidual", "agLocked", "version" })
                tree.removeProperty (id, nullptr);
            apvts.replaceState (tree);
        }
}

juce::AudioProcessorEditor* CompleteCompressorProcessor::createEditor()
{
    return new CompleteCompressorEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new CompleteCompressorProcessor();
}
