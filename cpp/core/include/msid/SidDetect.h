// SidDetect: which SIDs the C64U answers with, and where. Its "SID Addressing" and "SID Sockets
// Configuration" settings map the two sockets (real chips) and the two UltiSIDs (the FPGA's
// emulated SIDs) to addresses; several can share one address (they then play together).
// The same rules as bridge.py's detect_sids.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace msid {

struct FoundSid
{
    uint16_t base = 0;
    std::vector<std::string> sources;   // "socket 1 (6581)", "UltiSID 2"
    bool operator== (const FoundSid&) const = default;
};

/// From the two config replies: a socket counts when it is enabled and mapped, an UltiSID when
/// mapped; a socket that reports no chip ("None") only when nothing else is. Sorted by address;
/// sources at one address share one entry.
/// "UltiSID Range Split" makes each UltiSID 2 or 4 independent SIDs, at its address with the split
/// address lines added ("1/4 (A7,A8)": +$80, +$100, +$180). With expandSplit every part is listed
/// ("UltiSID 1.1" .. "UltiSID 1.4"); without, only the part at the UltiSID's own address.
std::vector<FoundSid> parseSidMapping (const std::string& addressingBody, const std::string& socketsBody,
                                       bool expandSplit = false);

/// Asks the C64U (two GETs). False with error set when it can't be read; true otherwise, even
/// when nothing is mapped (out is then empty).
bool detectSids (const std::string& host, int port, const std::string& password,
                 std::vector<FoundSid>& out, std::string& error, bool expandSplit = false);

/// More voices from the UltiSIDs, each split in four by "UltiSID Range Split" = "1/4 (A5,A6)"
/// (checked on a C64U, firmware 1.2.1). Both layouts leave no gap between SIDs, so one DMA write
/// can cover them all (a gap might be a mirror of another SID: Auto Address Mirroring):
///   ultiSids    8 UltiSIDs, 24 voices, $D400-$D4FF: UltiSID 1 at $D400 / $D420 / $D440 / $D460,
///               UltiSID 2 at $D480 / $D4A0 / $D4C0 / $D4E0; the sockets unmapped
///   withSockets 10 SIDs, 30 voices, $D440-$D57F: the sockets at $D440 / $D460, UltiSID 1 at
///               $D480 .. $D4E0, UltiSID 2 at $D500 .. $D560
enum class MultiSid { off, ultiSids, withSockets };

using ConfigItems = std::vector<std::pair<std::string, std::string>>;   // item, value

/// The "SID Addressing" items and values that give the mode (none for off).
ConfigItems multiSidSettings (MultiSid);

/// How many UltiSID parts the mode plays (8; 0 for off).
int multiSidUltiSids (MultiSid);

/// The current values in a config reply of the items named in items (their values are ignored).
ConfigItems configValues (const std::string& body, const ConfigItems& items);

/// Sets "SID Addressing" items on the C64U (not saved to flash: a power cycle undoes them). Stops
/// at the first that fails: false with error set.
bool putSidAddressing (const std::string& host, int port, const std::string& password,
                       const ConfigItems& items, std::string& error);

/// GETs "SID Addressing" (the whole reply in body). False with error set when it can't.
bool getSidAddressing (const std::string& host, int port, const std::string& password,
                       std::string& body, std::string& error);

/// "$D400 socket 1 (6581), $D420 UltiSID 1"
std::string describeSids (const std::vector<FoundSid>&);

} // namespace msid
