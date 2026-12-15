#include "msid/SidDetect.h"
#include "FakeC64U.h"

#include <catch2/catch_test_macros.hpp>

using msid::FoundSid;
using msid::test::FakeC64U;

namespace {

// As a C64U answers (firmware 1.2.1), with the socket / UltiSID addresses and states given.
std::string addressing (const char* s1, const char* s2, const char* u1, const char* u2, const char* split = "Off")
{
    return std::string ("{ \n  \"SID Addressing\" : { \n  \"SID Socket 1 Address\" : \"") + s1
         + "\",\n  \"SID Socket 2 Address\" : \"" + s2
         + "\",\n  \"Ext DualSID Range Split\" : \"Off\",\n  \"UltiSID 1 Address\" : \"" + u1
         + "\",\n  \"UltiSID 2 Address\" : \"" + u2
         + "\",\n  \"UltiSID Range Split\" : \"" + split + "\",\n  \"Paddle Override\" : \"Enabled\",\n"
           "  \"Auto Address Mirroring\" : \"Enabled\"\n},\n  \"errors\" : [  ]\n}";
}

std::string sockets (const char* on1, const char* on2, const char* chip1 = "6581", const char* chip2 = "6581")
{
    return std::string ("{ \n  \"SID Sockets Configuration\" : { \n  \"SID Socket 1\" : \"") + on1
         + "\",\n  \"SID Socket 2\" : \"" + on2 + "\",\n  \"SID Detected Socket 1\" : \"" + chip1
         + "\",\n  \"SID Detected Socket 2\" : \"" + chip2
         + "\",\n  \"SID Socket 1 1K Ohm Resistor\" : \"On\"\n},\n  \"errors\" : [  ]\n}";
}

} // namespace

TEST_CASE ("SID mapping: two real chips at D400 and D420 (the usual C64U)")
{
    auto found = msid::parseSidMapping (addressing ("$D400", "$D420", "Unmapped", "Unmapped"), sockets ("Enabled", "Enabled"));
    CHECK (found == std::vector<FoundSid> { { 0xD400, { "socket 1 (6581)" } }, { 0xD420, { "socket 2 (6581)" } } });
    CHECK (msid::describeSids (found) == "$D400 socket 1 (6581), $D420 socket 2 (6581)");
}

TEST_CASE ("SID mapping: one chip, disabled sockets, UltiSIDs, shared addresses, nothing")
{
    // one socket fitted and mapped
    CHECK (msid::parseSidMapping (addressing ("$D400", "Unmapped", "Unmapped", "Unmapped"), sockets ("Enabled", "Enabled", "8580", "6581"))
           == std::vector<FoundSid> { { 0xD400, { "socket 1 (8580)" } } });
    // a disabled socket doesn't count, even when mapped
    CHECK (msid::parseSidMapping (addressing ("$D400", "$D420", "Unmapped", "Unmapped"), sockets ("Enabled", "Disabled"))
           == std::vector<FoundSid> { { 0xD400, { "socket 1 (6581)" } } });
    // UltiSIDs only, listed by address
    CHECK (msid::parseSidMapping (addressing ("Unmapped", "Unmapped", "$D500", "$D400"), sockets ("Enabled", "Enabled"))
           == std::vector<FoundSid> { { 0xD400, { "UltiSID 2" } }, { 0xD500, { "UltiSID 1" } } });
    // a real chip and an UltiSID at one address: one SID, played by both
    auto layered = msid::parseSidMapping (addressing ("$D400", "$D420", "$D400", "Unmapped"), sockets ("Enabled", "Enabled"));
    CHECK (layered == std::vector<FoundSid> { { 0xD400, { "socket 1 (6581)", "UltiSID 1" } }, { 0xD420, { "socket 2 (6581)" } } });
    CHECK (msid::describeSids (layered) == "$D400 socket 1 (6581) + UltiSID 1, $D420 socket 2 (6581)");
    // emulated only: empty sockets (still enabled and mapped) don't add SIDs nobody hears
    CHECK (msid::parseSidMapping (addressing ("$D400", "$D500", "$D420", "$D440"), sockets ("Enabled", "Enabled", "None", "None"))
           == std::vector<FoundSid> { { 0xD420, { "UltiSID 1" } }, { 0xD440, { "UltiSID 2" } } });
    // ... but a socket the C64U didn't recognise is still played when it is the only SID
    CHECK (msid::parseSidMapping (addressing ("$D400", "Unmapped", "Unmapped", "Unmapped"), sockets ("Enabled", "Enabled", "None", "None"))
           == std::vector<FoundSid> { { 0xD400, { "socket 1 (none detected)" } } });
    // nothing mapped
    CHECK (msid::parseSidMapping (addressing ("Unmapped", "Unmapped", "Unmapped", "Unmapped"), sockets ("Enabled", "Enabled")).empty());
}

TEST_CASE ("SID mapping: asked of a C64U over HTTP")
{
    FakeC64U fake;
    fake.configs["SID%20Addressing"] = addressing ("$D400", "Unmapped", "$D420", "Unmapped");
    fake.configs["SID%20Sockets%20Configuration"] = sockets ("Enabled", "Disabled");
    std::vector<FoundSid> found;
    std::string error;
    REQUIRE (msid::detectSids ("127.0.0.1", fake.port, "", found, error));
    CHECK (found == std::vector<FoundSid> { { 0xD400, { "socket 1 (6581)" } }, { 0xD420, { "UltiSID 1" } } });

    FakeC64U old;   // answers, but without the SID settings
    old.configs.clear();
    CHECK_FALSE (msid::detectSids ("127.0.0.1", old.port, "", found, error));
    CHECK (error == "this C64U doesn't report its SID mapping");

    FakeC64U locked (0, 403);
    CHECK_FALSE (msid::detectSids ("127.0.0.1", locked.port, "", found, error));
    CHECK (error == "the network password is wrong");

    CHECK_FALSE (msid::detectSids ("127.0.0.1", 1, "", found, error));   // nothing listening
    CHECK (error == "C64U not reachable");
}

namespace {

std::vector<uint16_t> basesOf (const std::vector<FoundSid>& found)
{
    std::vector<uint16_t> b;
    for (auto& f : found)
        b.push_back (f.base);
    return b;
}

} // namespace

TEST_CASE ("SID mapping: UltiSIDs split in parts by the range split")
{
    // the Ultimate manual's example: 8 SIDs, 24 voices
    auto eight = addressing ("Unmapped", "Unmapped", "$D400", "$D420", "1/4 (A7,A8)");
    auto found = msid::parseSidMapping (eight, sockets ("Enabled", "Enabled"), true);
    CHECK (basesOf (found) == std::vector<uint16_t> { 0xD400, 0xD420, 0xD480, 0xD4A0, 0xD500, 0xD520, 0xD580, 0xD5A0 });
    CHECK (found[0].sources == std::vector<std::string> { "UltiSID 1.1" });
    CHECK (found[2].sources == std::vector<std::string> { "UltiSID 1.2" });
    CHECK (found[7].sources == std::vector<std::string> { "UltiSID 2.4" });
    // not asked for: only the part at each UltiSID's own address, as before
    CHECK (msid::parseSidMapping (eight, sockets ("Enabled", "Enabled"))
           == std::vector<FoundSid> { { 0xD400, { "UltiSID 1" } }, { 0xD420, { "UltiSID 2" } } });

    // around the sockets: 10 SIDs, 30 voices
    auto ten = msid::parseSidMapping (addressing ("$D400", "$D420", "$D440", "$D460", "1/4 (A7,A8)"), sockets ("Enabled", "Enabled"), true);
    CHECK (basesOf (ten) == std::vector<uint16_t> { 0xD400, 0xD420, 0xD440, 0xD460, 0xD4C0, 0xD4E0, 0xD540, 0xD560, 0xD5C0, 0xD5E0 });

    // halves; a split line already set in the address gives nothing new
    CHECK (basesOf (msid::parseSidMapping (addressing ("Unmapped", "Unmapped", "$D400", "$D420", "1/2 (A6)"), sockets ("Enabled", "Enabled"), true))
           == std::vector<uint16_t> { 0xD400, 0xD420, 0xD440, 0xD460 });
    CHECK (basesOf (msid::parseSidMapping (addressing ("Unmapped", "Unmapped", "$D420", "Unmapped", "1/2 (A5)"), sockets ("Enabled", "Enabled"), true))
           == std::vector<uint16_t> { 0xD420 });
}

TEST_CASE ("SID mapping: the 24 and 30 voice settings give 8 and 10 SIDs")
{
    auto apply = [] (msid::MultiSid mode) {
        FakeC64U fake;
        std::string error;
        REQUIRE (msid::putSidAddressing ("127.0.0.1", fake.port, "", msid::multiSidSettings (mode), error));
        std::vector<FoundSid> found;
        REQUIRE (msid::detectSids ("127.0.0.1", fake.port, "", found, error, true));
        return basesOf (found);
    };
    // no gaps: one DMA write covers every SID
    CHECK (apply (msid::MultiSid::ultiSids) == std::vector<uint16_t> { 0xD400, 0xD420, 0xD440, 0xD460, 0xD480, 0xD4A0, 0xD4C0, 0xD4E0 });
    CHECK (apply (msid::MultiSid::withSockets)
           == std::vector<uint16_t> { 0xD440, 0xD460, 0xD480, 0xD4A0, 0xD4C0, 0xD4E0, 0xD500, 0xD520, 0xD540, 0xD560 });
    CHECK (msid::multiSidSettings (msid::MultiSid::off).empty());
}

TEST_CASE ("SID mapping: setting the C64U's SID addressing, and reading it back")
{
    FakeC64U fake;
    auto settings = msid::multiSidSettings (msid::MultiSid::ultiSids);
    std::string body, error;
    REQUIRE (msid::getSidAddressing ("127.0.0.1", fake.port, "", body, error));
    auto before = msid::configValues (body, settings);
    CHECK (before == msid::ConfigItems { { "SID Socket 1 Address", "$D400" }, { "SID Socket 2 Address", "$D420" },
                                         { "UltiSID 1 Address", "Unmapped" }, { "UltiSID 2 Address", "Unmapped" },
                                         { "UltiSID Range Split", "Off" } });
    REQUIRE (msid::putSidAddressing ("127.0.0.1", fake.port, "", settings, error));
    // values travel encoded: "$" and "/ (,)" too
    CHECK (fake.requests.back() == "PUT /v1/configs/SID%20Addressing/UltiSID%20Range%20Split?value=1%2F4%20%28A5%2CA6%29 HTTP/1.1");
    CHECK (fake.config ("SID%20Addressing", "UltiSID Range Split") == "1/4 (A5,A6)");
    REQUIRE (msid::putSidAddressing ("127.0.0.1", fake.port, "", before, error));
    REQUIRE (msid::getSidAddressing ("127.0.0.1", fake.port, "", body, error));
    CHECK (msid::configValues (body, settings) == before);

    // a value the C64U won't take stops there, with its reason
    fake.refuseItem = "UltiSID 1 Address";
    CHECK_FALSE (msid::putSidAddressing ("127.0.0.1", fake.port, "", settings, error));
    CHECK (error == "the C64U refused UltiSID 1 Address = $D400: \"Bad value\" ");
    CHECK (fake.configPuts.back().first == "UltiSID 1 Address");

    FakeC64U locked (0, 403);
    CHECK_FALSE (msid::putSidAddressing ("127.0.0.1", locked.port, "", settings, error));
    CHECK (error == "the network password is wrong");
}
