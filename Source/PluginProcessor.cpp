// Complete Compressor — Sound Aquarium
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "ParamText.h"
#include "models/La2a.h"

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
} // namespace

juce::AudioProcessorValueTreeState::ParameterLayout CompleteCompressorProcessor::createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout layout;

    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ParamIDs::modelA, 1 }, "Slot A Model",
                                                        StringArray { "1176", "LA2A", "LA3A", "670", "TG" }, 1));
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ParamIDs::modelB, 1 }, "Slot B Model",
                                                        StringArray { "OFF", "1176", "LA2A", "LA3A", "670", "TG" }, 0));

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
            knob ("gain", "Gain", 40.0f);
            layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ParamIDs::slotParam (s, "la2a", "mode", c), 1 },
                                                                prefix + "Mode" + suffix, StringArray { "Compress", "Limit" }, 0));
        }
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
    p.slotModel[0] = modelOrOff ((cc::ModelId) juce::jlimit (0, 4, (int) std::lround (raw.modelA->load())));
    const int b = juce::jlimit (0, 5, (int) std::lround (raw.modelB->load()));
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
    for (int s = 0; s < 2; ++s)
        for (auto* id : ParamIDs::la2aChannelControls)
            if (auto* from = apvts.getParameter (ParamIDs::slotParam (s, "la2a", id, 0)))
                if (auto* to = apvts.getParameter (ParamIDs::slotParam (s, "la2a", id, 1)))
                    if (to->getValue() != from->getValue())
                    {
                        to->beginChangeGesture();
                        to->setValueNotifyingHost (from->getValue());
                        to->endChangeGesture();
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
