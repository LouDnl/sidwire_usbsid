// Where Stream C64U audio plays in the standalone app: the outputs Setup's Audio output menu
// offers, and on Windows the ASIO driver a first run picks.
//
// On Windows, JUCE starts on Windows Audio (shared mode), which delays the stream far more than
// ASIO does: 168 ms against 29 ms from the C64U's analog out on a Scarlett 2i2 (NOTES.md,
// "Windows: Stream C64U audio's delay, and ASIO").
#pragma once

#include <juce_audio_devices/juce_audio_devices.h>

#include <utility>
#include <vector>

namespace audioout {

/// One entry of the Audio output menu: an output device of one device type.
struct Choice
{
    juce::String type, device;
    bool operator== (const Choice&) const = default;
};

/// Each device type's name and its output devices, in the device manager's order.
using TypeList = std::vector<std::pair<juce::String, juce::StringArray>>;

/// The menu's entries: the outputs of the system's own device type (Core Audio, Windows Audio:
/// the first one), then the ASIO drivers, then those of `currentType` if it's neither (a setup
/// saved with another type stays choosable).
std::vector<Choice> choices (const TypeList& types, const juce::String& currentType);
std::vector<Choice> choices (juce::AudioDeviceManager&);

/// ASIO drivers that are likely the same hardware as a Windows Audio output: they share a
/// distinctive word with its name ("Focusrite USB ASIO" for "Speakers (2- Focusrite USB Audio)"),
/// best match first. Realtek's driver and ASIO4ALL are never chosen.
juce::StringArray asioDriversFor (const juce::String& output, const juce::StringArray& asioDrivers);

/// Opens `choice`: ASIO at 128 samples, any other type at its default buffer. If it can't be
/// opened, the previous setup comes back and the error is returned.
juce::String open (juce::AudioDeviceManager&, const Choice&);

/// The first run on Windows: from JUCE's default output (Windows Audio), switch to the ASIO
/// driver of the same interface at 128 samples, if one opens. True if it switched.
bool pickAsio (juce::AudioDeviceManager&);

} // namespace audioout
