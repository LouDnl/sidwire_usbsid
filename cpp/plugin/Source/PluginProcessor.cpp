#include "PluginProcessor.h"

#include "BinaryData.h"
#include "PluginEditor.h"

using namespace msid;

namespace {
int defaultFor (Param p)
{
    Patch d;
    return d.get (p);
}
} // namespace

juce::AudioProcessorValueTreeState::ParameterLayout SidBridgeProcessor::createLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    const char* labels[kNumParams] = { "Pulse Width", "Cutoff", "Resonance", "Attack",
                                       "Decay", "Sustain", "Release", "Volume" };
    for (int i = 0; i < kNumParams; ++i)
    {
        auto p = (Param) i;
        layout.add (std::make_unique<juce::AudioParameterInt> (juce::ParameterID { paramName (p), 1 },
                                                               labels[i], 0, paramMax (p), defaultFor (p)));
    }
    juce::StringArray waves, modes;
    for (auto& w : waveformNames()) waves.add (w);
    for (auto& m : filterModeNames()) modes.add (m);
    Patch d;
    layout.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { "waveform", 1 }, "Waveform",
                                                              waves, waves.indexOf (d.waveform)));
    layout.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { "filter_mode", 1 }, "Filter Mode",
                                                              modes, modes.indexOf (d.filterMode)));
    EngineConfig ec;
    layout.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { "velocity", 1 }, "Velocity",
                                                              velocityModes(), velocityModes().indexOf (ec.velocity)));
    layout.add (std::make_unique<juce::AudioParameterInt> (juce::ParameterID { "velocity_amount", 1 }, "Velocity Amount",
                                                           0, 100, (int) std::lround (ec.velocityAmount * 100),
                                                           juce::AudioParameterIntAttributes().withLabel ("%")));
    auto choices = [] (const std::vector<std::string>& v) {
        juce::StringArray a;
        for (auto& s : v) a.add (s);
        return a;
    };
    layout.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { "voice_mode", 1 }, "Voice Mode",
                                                              choices (voiceModeNames()), choices (voiceModeNames()).indexOf (ec.mode)));
    layout.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { "arp_rate", 1 }, "Arp Rate",
                                                              choices (arpRateNames()), choices (arpRateNames()).indexOf (ec.arpRate)));
    layout.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { "arp_pattern", 1 }, "Arp Pattern",
                                                              choices (arpPatternNames()), choices (arpPatternNames()).indexOf (ec.arpPattern)));
    layout.add (std::make_unique<juce::AudioParameterInt> (juce::ParameterID { "arp_octaves", 1 }, "Arp Octaves", 1, 3, ec.arpOctaves));
    layout.add (std::make_unique<juce::AudioParameterInt> (juce::ParameterID { "arp_gate", 1 }, "Arp Gate", 5, 100,
                                                           (int) std::lround (ec.arpGate * 100), juce::AudioParameterIntAttributes().withLabel ("%")));
    layout.add (std::make_unique<juce::AudioParameterInt> (juce::ParameterID { "arp_bpm", 1 }, "Arp Tempo", 40, 240,
                                                           (int) ec.bpm, juce::AudioParameterIntAttributes().withLabel ("BPM")));

    // effects (Voices 24 / 30): see msid::Effects
    Effects fx;
    auto addInt = [&] (const juce::String& id, const juce::String& name, int lo, int hi, int def, const juce::String& unit = {}) {
        layout.add (std::make_unique<juce::AudioParameterInt> (juce::ParameterID { id, 1 }, name, lo, hi, def,
                                                               juce::AudioParameterIntAttributes().withLabel (unit)));
    };
    addInt ("fx_layers", "Layers", 1, 4, fx.layers);
    for (int n = 1; n <= 4; ++n)
    {
        auto& lf = fx.layer[(size_t) n - 1];
        auto id = "fx_layer" + juce::String (n) + "_", name = "Layer " + juce::String (n) + " ";
        if (n > 1)
            addInt (id + "preset", name + "Preset", -1, 199, lf.preset);   // -1: same as layer 1
        addInt (id + "transpose", name + "Transpose", -24, 24, lf.transpose, "st");
        addInt (id + "detune", name + "Detune", -50, 50, lf.detune, "ct");
        addInt (id + "level", name + "Level", 0, 100, (int) std::lround (lf.level * 100), "%");
    }
    addInt ("fx_echo_repeats", "Echo Repeats", 0, 3, fx.echoRepeats);
    layout.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { "fx_echo_time", 1 }, "Echo Time",
                                                              choices (echoTimeNames()), choices (echoTimeNames()).indexOf (fx.echoTime)));
    addInt ("fx_echo_feedback", "Echo Feedback", 0, 100, (int) std::lround (fx.echoFeedback * 100), "%");
    addInt ("fx_echo_darken", "Echo Darken", 0, 100, (int) std::lround (fx.echoDarken * 100), "%");
    addInt ("fx_unison_voices", "Unison Voices", 1, 3, fx.unisonVoices);
    addInt ("fx_unison_spread", "Unison Spread", 0, 50, fx.unisonSpread, "ct");
    addInt ("fx_drift", "Drift", 0, 100, (int) std::lround (fx.drift * 100), "%");
    layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { "fx_filter_env", 1 }, "Filter Sweep", fx.filterEnv));
    addInt ("fx_env_amount", "Sweep Amount", 0, 100, (int) std::lround (fx.envAmount * 100), "%");
    addInt ("fx_env_decay", "Sweep Decay", 20, 2000, (int) std::lround (fx.envDecay * 1000), "ms");
    return layout;
}

std::vector<Preset> SidBridgeProcessor::builtinPresets()
{
    try
    {
        return parsePresets (std::string (BinaryData::presets_toml, (size_t) BinaryData::presets_tomlSize),
                             "built-in presets.toml");
    }
    catch ([[maybe_unused]] const std::exception& e)
    {
        DBG ("presets: " << e.what());
        return {};
    }
}

static BridgeParams makeParams (juce::AudioProcessorValueTreeState& s)
{
    BridgeParams bp;
    for (int i = 0; i < kNumParams; ++i)
        bp.ints[(size_t) i] = s.getParameter (paramName ((Param) i));
    bp.waveform = s.getParameter ("waveform");
    bp.filterMode = s.getParameter ("filter_mode");
    bp.velocity = s.getParameter ("velocity");
    bp.velocityAmount = s.getParameter ("velocity_amount");
    bp.voiceMode = s.getParameter ("voice_mode");
    bp.arpRate = s.getParameter ("arp_rate");
    bp.arpPattern = s.getParameter ("arp_pattern");
    bp.arpOctaves = s.getParameter ("arp_octaves");
    bp.arpGate = s.getParameter ("arp_gate");
    bp.arpBpm = s.getParameter ("arp_bpm");
    auto& f = bp.fx;
    f.layers = s.getParameter ("fx_layers");
    for (int n = 1; n <= 4; ++n)
    {
        auto id = "fx_layer" + juce::String (n) + "_";
        auto i = (size_t) n - 1;
        f.preset[i] = s.getParameter (id + "preset");   // none for layer 1 (the preset bar's)
        f.transpose[i] = s.getParameter (id + "transpose");
        f.detune[i] = s.getParameter (id + "detune");
        f.level[i] = s.getParameter (id + "level");
    }
    f.echoRepeats = s.getParameter ("fx_echo_repeats");
    f.echoTime = s.getParameter ("fx_echo_time");
    f.echoFeedback = s.getParameter ("fx_echo_feedback");
    f.echoDarken = s.getParameter ("fx_echo_darken");
    f.unisonVoices = s.getParameter ("fx_unison_voices");
    f.unisonSpread = s.getParameter ("fx_unison_spread");
    f.drift = s.getParameter ("fx_drift");
    f.filterEnv = s.getParameter ("fx_filter_env");
    f.envAmount = s.getParameter ("fx_env_amount");
    f.envDecay = s.getParameter ("fx_env_decay");
    return bp;
}

SidBridgeProcessor::SidBridgeProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMS", createLayout())
{
    controller = std::make_unique<BridgeController> (makeParams (apvts), builtinPresets());
    controller->setStandalone (wrapperType == wrapperType_Standalone);
    controller->setSettings (withEnvOverrides ({}));
    startTimerHz (30);
}

SidBridgeProcessor::~SidBridgeProcessor()
{
    stopTimer();
    controller.reset();   // panics and releases the C64U before the parameters go away
}

/// Development / test hook: MSID_HOST, MSID_PASSWORD, MSID_NOTE_PORT, MSID_ENCODER_PORT,
/// MSID_LAYOUT, MSID_TRANSPORT, MSID_HEAR_C64, MSID_PROFILE override the saved settings (used to drive the
/// standalone app from scripts).
BridgeSettings SidBridgeProcessor::withEnvOverrides (BridgeSettings s)
{
    auto env = [] (const char* name) { return juce::SystemStats::getEnvironmentVariable (name, {}); };
    if (auto v = env ("MSID_HOST"); v.isNotEmpty()) s.host = v;
    if (auto v = env ("MSID_PASSWORD"); v.isNotEmpty()) s.password = v;
    if (auto v = env ("MSID_NOTE_PORT"); v.isNotEmpty()) s.notePort = v;
    if (auto v = env ("MSID_ENCODER_PORT"); v.isNotEmpty()) s.encoderPort = v;
    if (auto v = env ("MSID_LAYOUT"); v.isNotEmpty()) s.layout = v;
    if (auto v = env ("MSID_TRANSPORT"); v.isNotEmpty()) s.transport = v;
    if (auto v = env ("MSID_HEAR_C64"); v.isNotEmpty()) s.hearC64 = v == "1";
    if (auto v = env ("MSID_PROFILE"); v.isNotEmpty()) s.profile = v;
    return s;
}

bool SidBridgeProcessor::envOverridesActive()
{
    for (auto* n : { "MSID_HOST", "MSID_PASSWORD", "MSID_NOTE_PORT", "MSID_ENCODER_PORT", "MSID_LAYOUT",
                     "MSID_TRANSPORT", "MSID_HEAR_C64", "MSID_PROFILE" })
        if (juce::SystemStats::getEnvironmentVariable (n, {}).isNotEmpty())
            return true;
    return false;
}

bool SidBridgeProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    auto out = layouts.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::stereo() || out == juce::AudioChannelSet::mono();
}

void SidBridgeProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    controller->audioStream().prepare (sampleRate, samplesPerBlock);
}

void SidBridgeProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    double bpm = 0;   // the host's tempo for the arpeggiator (none in the standalone app)
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
            if (auto b = pos->getBpm())
                bpm = *b;
    controller->setHostBpm (bpm);
    buffer.clear();   // the sound comes out of the C64 ...
    controller->audioStream().render (buffer, 0, buffer.getNumSamples());   // ... and back, if "C64 audio" is on
    for (const auto meta : midi)
        controller->pushHostMidi (meta.getMessage());
    midi.clear();
}

int SidBridgeProcessor::getNumPrograms()
{
    return juce::jmax (1, (int) controller->presets().size());
}

void SidBridgeProcessor::setCurrentProgram (int index)
{
    if (controller->presets().empty())
        return;
    currentProgram = juce::jlimit (0, getNumPrograms() - 1, index);
    controller->selectPreset (currentProgram);
}

const juce::String SidBridgeProcessor::getProgramName (int index)
{
    const auto& p = controller->presets();
    if (index < 0 || index >= (int) p.size())
        return {};
    return p[(size_t) index].name.value_or ("");
}

void SidBridgeProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto state = apvts.copyState();
    state.removeChild (state.getChildWithName ("Bridge"), nullptr);
    // test/script runs (MSID_* overrides) must not leave their settings in the user's saved state
    auto settings = envOverridesActive() ? stateSettings : controller->getSettings();
    state.appendChild (settings.toValueTree(), nullptr);
    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, dest);
}

void SidBridgeProcessor::setStateInformation (const void* data, int size)
{
    auto xml = getXmlFromBinary (data, size);
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType()))
        return;
    auto state = juce::ValueTree::fromXml (*xml);
    auto bridgeTree = state.getChildWithName ("Bridge");
    apvts.replaceState (state);
    stateSettings = BridgeSettings::fromValueTree (bridgeTree);
    controller->setSettings (withEnvOverrides (stateSettings));
}

juce::AudioProcessorEditor* SidBridgeProcessor::createEditor()
{
    return new SidBridgeEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new SidBridgeProcessor();
}
