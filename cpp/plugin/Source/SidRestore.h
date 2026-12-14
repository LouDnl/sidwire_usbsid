// While Voices is 24 or 30, SIDwire changes the C64U's "SID Addressing" (never saved to flash, so a
// power cycle also undoes it). The values it replaced are kept in a file, per C64U, until they are
// put back: a SIDwire that was killed or lost the C64U puts them back on its next connect.
#pragma once

#include "Migration.h"

#include "msid/SidDetect.h"

namespace sidrestore {

/// For tests: the file to use instead of the one in SIDwire's folder.
juce::File& fileOverride();
juce::File file();

/// What to put back on the C64U at host ("" = nothing).
msid::ConfigItems load (const juce::String& host);
void save (const juce::String& host, const msid::ConfigItems&);
void clear (const juce::String& host);

} // namespace sidrestore
