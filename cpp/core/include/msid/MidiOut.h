// MIDI out: encodes engine events as raw MIDI bytes for a USBSID-Pico firmware.
// Firmware channel n (1-16) plays SID n. Voice allocation stays in the Engine.
#pragma once

#include "msid/Engine.h"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace msid {

/// Firmware CC function ids (order of the firmware enum). Ids 0-63 are real, 64-95 are padding.
namespace ccfn {
enum : int
{
    NOTE = 0, PWM, NOIS, PULS, SAWT, TRIA, TEST, RMOD, SYNC, GATE, ATT, DEC, SUS, REL, FFC, RES,
    FLT1, FLT2, FLT3, FLTE, OFF3, HPF, BPF, LPF, VOL, SID1, SID2, SID3, SID4, VCE1, VCE2, VCE3,
    GTEN, SPLY, VELM, LFOW, LFOR, LFOD, LFOT, PORT, ARPM, ARPR, ARPO, ARPE, ARPT, LFO2W, LFO2R,
    LFO2D, LFO2T, UNIS, UDET, FMEN, CEN, CDI, CRE, BMSB, BLSB, MOD, MODL, ASOF, RACT, ANOF, MONO,
    POLY
};
}

constexpr int kCcFnCount = 64;
constexpr uint8_t kCcUnassigned = 0xFF;
constexpr int kCcMapPages = 4;

/// Function id -> CC number (0-127) or kCcUnassigned.
struct CcMap
{
    std::array<uint8_t, kCcFnCount> cc {};

    /// Compiled firmware defaults.
    static CcMap defaults();
    uint8_t operator[] (int fn) const { return cc[(size_t) fn]; }
    bool assigned (int fn) const { return cc[(size_t) fn] != kCcUnassigned; }
    bool operator== (const CcMap& o) const { return cc == o.cc; }
};

/// Request for one CC map page (0-3): F0 50 2D page F7.
std::vector<uint8_t> buildCcMapDumpRequest (int page);

/// Parse the four DATA replies (F0 50 2E page 48 nibbles F7), in any order. Empty when a page is
/// missing, malformed (size, header, nibble > 0x0F, trailer) or duplicated.
std::optional<CcMap> parseCcMapDump (const std::vector<std::vector<uint8_t>>& pages);

/// Scaling that inverts the firmware formula v * outMax / 127 (integer): smallest CC value v
/// with v * outMax / 127 == x, for x in 0..outMax. Round-trips every nibble with outMax 15.
int ccFromRange (int x, int outMax);

class MidiOutEncoder
{
public:
    using Sink = std::function<void (const std::vector<uint8_t>&)>;

    explicit MidiOutEncoder (Sink sink, CcMap map = CcMap::defaults());

    void setMap (const CcMap& m) { map = m; }
    const CcMap& ccMap() const { return map; }
    /// Semitones for a full pitch bend. Firmware default is 2.
    void setBendRange (double semitones) { bendRange = semitones; }
    /// Forget cached CC values (send all again), e.g. after a reconnect or firmware reset.
    void resetCache();

    /// Channel (1-16) of a SID index: sid + 1, capped at 16.
    static int channelFor (int sid) { return sid < 0 ? 1 : (sid > 14 ? 16 : sid + 1); }

    void noteOn (int sid, int note, int velocity);
    void noteOff (int sid, int note);
    void pitchBend (int sid, double semitones);
    /// Send CCs for the patch, only those changed since the last send on that channel.
    void patch (int sid, const Patch& p);
    /// Send CCs for the set fields of u, only those changed.
    void patch (int sid, const PatchUpdate& u);
    /// All notes off (firmware ANOF, device wide) and forget bend state.
    void allNotesOff();

    /// Engine hooks that feed this encoder. The encoder must outlive the engine's use of them.
    void attach (Engine& e);

private:
    void cc (int channel, int fn, int value);
    void send (std::vector<uint8_t> b) { if (sink) sink (b); }

    Sink sink;
    CcMap map;
    double bendRange = 2.0;
    std::array<std::array<int16_t, 128>, 16> last {};   // -1 = unknown
    std::array<int, 16> lastBend {};
};

} // namespace msid
