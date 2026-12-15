#include "msid/SidDetect.h"
#include "msid/RestGet.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace msid {

namespace {

/// "$D420" -> 0xD420; 0 for "Unmapped" and anything else.
uint16_t addressOf (const std::string& v)
{
    if (v.size() < 2 || v[0] != '$')
        return 0;
    return (uint16_t) std::strtol (v.c_str() + 1, nullptr, 16);
}

/// "1/4 (A7,A8)" -> { 0x80, 0x100 }; "Off" -> {}.
std::vector<uint16_t> splitLines (const std::string& v)
{
    std::vector<uint16_t> lines;
    for (size_t i = v.find ('A'); i != std::string::npos; i = v.find ('A', i + 1))
        if (i + 1 < v.size() && std::isdigit ((unsigned char) v[i + 1]))
            lines.push_back ((uint16_t) (1u << std::atoi (v.c_str() + i + 1)));
    return lines;
}

std::string statusError (int status)
{
    if (status == 0)
        return "C64U not reachable";
    if (status == 403)
        return "the network password is wrong";
    return "C64U answered HTTP " + std::to_string (status);
}

} // namespace

std::vector<FoundSid> parseSidMapping (const std::string& addressing, const std::string& sockets, bool expandSplit)
{
    std::vector<FoundSid> found;
    auto add = [&] (uint16_t base, const std::string& source) {
        if (base == 0)
            return;
        auto it = std::find_if (found.begin(), found.end(), [base] (const FoundSid& f) { return f.base == base; });
        if (it == found.end())
            found.push_back ({ base, { source } });
        else
            it->sources.push_back (source);
    };
    // an empty socket reports "None": it counts only when nothing else is mapped (the C64U
    // sometimes misses a real chip, which is then still played when it is the only SID)
    std::vector<std::pair<uint16_t, std::string>> undetected;
    auto lines = expandSplit ? splitLines (jsonString (addressing, "UltiSID Range Split")) : std::vector<uint16_t>();
    for (int n = 1; n <= 2; ++n)
    {
        auto num = std::to_string (n);
        if (jsonString (sockets, "SID Socket " + num) == "Enabled")
        {
            auto chip = jsonString (sockets, "SID Detected Socket " + num);
            auto base = addressOf (jsonString (addressing, "SID Socket " + num + " Address"));
            if (chip == "None")
                undetected.push_back ({ base, "socket " + num + " (none detected)" });
            else
                add (base, "socket " + num + " (" + (chip.empty() ? "?" : chip) + ")");
        }
        if (auto base = addressOf (jsonString (addressing, "UltiSID " + num + " Address")); lines.empty())
            add (base, "UltiSID " + num);
        else if (base != 0)
            for (size_t part = 0; part < (size_t (1) << lines.size()); ++part)
            {
                auto at = base;
                for (size_t l = 0; l < lines.size(); ++l)
                    if (part & (size_t (1) << l))
                        at = (uint16_t) (at | lines[l]);
                add (at, "UltiSID " + num + "." + std::to_string (part + 1));
            }
    }
    if (found.empty())
        for (auto& [base, source] : undetected)
            add (base, source);
    std::sort (found.begin(), found.end(), [] (const FoundSid& a, const FoundSid& b) { return a.base < b.base; });
    return found;
}

bool detectSids (const std::string& host, int port, const std::string& password,
                 std::vector<FoundSid>& out, std::string& error, bool expandSplit)
{
    std::string addressing, sockets;
    const std::pair<const char*, std::string*> gets[] { { "/v1/configs/SID%20Addressing", &addressing },
                                                        { "/v1/configs/SID%20Sockets%20Configuration", &sockets } };
    for (auto [path, body] : gets)
    {
        if (int status = httpGet (host, port, password, path, *body); status != 200)
        {
            error = statusError (status);
            return false;
        }
    }
    if (addressing.find ("\"SID Socket 1 Address\"") == std::string::npos)
    {
        error = "this C64U doesn't report its SID mapping";
        return false;
    }
    out = parseSidMapping (addressing, sockets, expandSplit);
    return true;
}

ConfigItems multiSidSettings (MultiSid mode)
{
    switch (mode)
    {
        case MultiSid::ultiSids:
            return { { "SID Socket 1 Address", "Unmapped" }, { "SID Socket 2 Address", "Unmapped" },
                     { "UltiSID 1 Address", "$D400" }, { "UltiSID 2 Address", "$D480" },
                     { "UltiSID Range Split", "1/4 (A5,A6)" } };
        case MultiSid::withSockets:
            return { { "SID Socket 1 Address", "$D440" }, { "SID Socket 2 Address", "$D460" },
                     { "UltiSID 1 Address", "$D480" }, { "UltiSID 2 Address", "$D500" },
                     { "UltiSID Range Split", "1/4 (A5,A6)" } };
        case MultiSid::off: break;
    }
    return {};
}

int multiSidUltiSids (MultiSid mode)
{
    return mode == MultiSid::off ? 0 : 8;
}

ConfigItems configValues (const std::string& body, const ConfigItems& items)
{
    ConfigItems out;
    for (auto& [item, value] : items)
        out.push_back ({ item, jsonString (body, item) });
    return out;
}

bool getSidAddressing (const std::string& host, int port, const std::string& password,
                       std::string& body, std::string& error)
{
    if (int status = httpGet (host, port, password, "/v1/configs/SID%20Addressing", body); status != 200)
    {
        error = statusError (status);
        return false;
    }
    return true;
}

bool putSidAddressing (const std::string& host, int port, const std::string& password,
                       const ConfigItems& items, std::string& error)
{
    for (auto& [item, value] : items)
    {
        std::string body;
        int status = httpPut (host, port, password,
                              "/v1/configs/SID%20Addressing/" + urlEncode (item) + "?value=" + urlEncode (value), body);
        if (status != 200)
        {
            error = statusError (status);
            return false;
        }
        // the C64U answers 200 with { "errors" : [ "..." ] } for a value it doesn't take
        auto e = body.find ("\"errors\"");
        auto open = e == std::string::npos ? e : body.find ('[', e);
        auto first = open == std::string::npos ? open : body.find_first_not_of (" \r\n\t", open + 1);
        if (first != std::string::npos && body[first] != ']')
        {
            auto close = body.find (']', first);
            error = "the C64U refused " + item + " = " + value + ": " + body.substr (first, close - first);
            return false;
        }
    }
    return true;
}

std::string describeSids (const std::vector<FoundSid>& sids)
{
    std::string s;
    for (auto& f : sids)
    {
        char addr[8];
        std::snprintf (addr, sizeof addr, "$%04X", f.base);
        s += (s.empty() ? "" : ", ") + std::string (addr);
        for (size_t i = 0; i < f.sources.size(); ++i)
            s += (i == 0 ? " " : " + ") + f.sources[i];
    }
    return s;
}

} // namespace msid
