#include "AudioOutputs.h"

namespace audioout {

namespace {

const juce::String kAsio ("ASIO");

/// The words of a device name that can tell one interface from another.
juce::StringArray distinctiveWords (const juce::String& name)
{
    static const juce::StringArray generic { "usb", "audio", "asio", "device", "driver", "input", "inputs", "output",
                                             "outputs", "microphone", "line", "analogue", "analog", "stereo", "digital",
                                             "interface", "speakers", "speaker", "headphones", "virtual", "mixer", "wave",
                                             "primary", "sound", "high", "definition", "rear", "front", "jack" };
    juce::StringArray words;
    for (auto w : juce::StringArray::fromTokens (name.toLowerCase(), " ()-_+/", {}))
        if (w.length() >= 3 && ! w.containsOnly ("0123456789") && ! generic.contains (w))
            words.addIfNotAlreadyThere (w);
    return words;
}

} // namespace

std::vector<Choice> choices (const TypeList& types, const juce::String& currentType)
{
    std::vector<Choice> out;
    auto add = [&] (const juce::String& type) {
        for (auto& [name, devices] : types)
            if (name == type)
                for (auto& d : devices)
                    out.push_back ({ name, d });
    };
    if (types.empty())
        return out;
    const auto own = types.front().first;
    add (own);
    if (own != kAsio)
        add (kAsio);
    if (currentType.isNotEmpty() && currentType != own && currentType != kAsio)
        add (currentType);
    return out;
}

std::vector<Choice> choices (juce::AudioDeviceManager& dm)
{
    TypeList types;
    for (auto* t : dm.getAvailableDeviceTypes())   // scanned by the manager when its devices change
        types.push_back ({ t->getTypeName(), t->getDeviceNames (false) });
    return choices (types, dm.getCurrentAudioDeviceType());
}

juce::StringArray asioDriversFor (const juce::String& output, const juce::StringArray& asioDrivers)
{
    const auto outputWords = distinctiveWords (output);
    struct Scored { int matched, unmatched; juce::String driver; };
    std::vector<Scored> scored;
    for (auto& driver : asioDrivers)
    {
        if (driver.containsIgnoreCase ("Realtek") || driver.containsIgnoreCase ("ASIO4ALL"))
            continue;
        Scored s { 0, 0, driver };
        for (auto& w : distinctiveWords (driver))
            ++(outputWords.contains (w) ? s.matched : s.unmatched);
        if (s.matched > 0)
            scored.push_back (s);
    }
    // most words in common first; then fewer other words ("Focusrite USB ASIO" before
    // "Focusrite Thunderbolt ASIO" for a Focusrite USB output)
    std::stable_sort (scored.begin(), scored.end(), [] (auto& a, auto& b) {
        return a.matched != b.matched ? a.matched > b.matched : a.unmatched < b.unmatched;
    });
    juce::StringArray out;
    for (auto& s : scored)
        out.add (s.driver);
    return out;
}

juce::String open (juce::AudioDeviceManager& dm, const Choice& choice)
{
    const auto oldType = dm.getCurrentAudioDeviceType();
    const auto oldSetup = dm.getAudioDeviceSetup();
    if (choice.type != oldType)
        dm.setCurrentAudioDeviceType (choice.type, true);
    auto setup = dm.getAudioDeviceSetup();
    setup.outputDeviceName = choice.device;
    setup.inputDeviceName = {};
    setup.useDefaultInputChannels = false;
    setup.inputChannels.clear();
    setup.useDefaultOutputChannels = true;
    setup.bufferSize = choice.type == kAsio ? 128 : 0;   // 0: the device's own default
    auto error = dm.setAudioDeviceSetup (setup, true);
    if (error.isEmpty() && dm.getCurrentAudioDevice() == nullptr)
        error = "The output didn't open.";
    if (error.isNotEmpty())
    {
        if (dm.getCurrentAudioDeviceType() != oldType)
            dm.setCurrentAudioDeviceType (oldType, true);
        dm.setAudioDeviceSetup (oldSetup, true);
    }
    return error;
}

bool pickAsio (juce::AudioDeviceManager& dm)
{
    juce::AudioIODeviceType* asio = nullptr;
    for (auto* t : dm.getAvailableDeviceTypes())
        if (t->getTypeName() == kAsio)
            asio = t;
    if (asio == nullptr || dm.getCurrentAudioDeviceType() == kAsio)
        return false;
    // only for the interface JUCE chose: never move the sound to a different device
    for (auto& driver : asioDriversFor (dm.getAudioDeviceSetup().outputDeviceName, asio->getDeviceNames (false)))
        if (open (dm, { kAsio, driver }).isEmpty())
            return true;   // a driver whose hardware isn't there fails to open: try the next
    return false;
}

} // namespace audioout
