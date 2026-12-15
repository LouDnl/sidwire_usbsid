// Minimal fake C64U HTTP server for tests: answers PUT /v1/machine:writemem like the real
// device (Connection: close on every reply) and keeps the written memory. GET readmem returns it.
#pragma once

#include "msid/Net.h"

#include <algorithm>
#include <atomic>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace msid::test {

namespace net = msid::net;

class FakeC64U
{
public:
    explicit FakeC64U (int failFirstN = 0, int statusCode = 200, std::string replyBody = "{ \"errors\" : [  ] }")
        : failFirst (failFirstN), status (statusCode), body (std::move (replyBody))
    {
        fd = net::listenLoopback (8, port);
        mem[0x0314] = 0x31;   // KERNAL IRQ vector $EA31: idle at BASIC
        mem[0x0315] = 0xEA;
        th = std::thread ([this] { serve(); });
    }
    ~FakeC64U()
    {
        stop = true;
        net::shutdown (fd);
        net::close (fd);
        th.join();
        {
            std::lock_guard g (connMutex);
            for (auto c : clientFds)
                net::shutdown (c);   // e.g. a pre-opened socket nobody used
        }
        for (auto& t : clients)
            t.join();
    }

    int port = 0;
    std::vector<std::string> requests;
    // GET /v1/info (C64U Finder); set before the first request
    std::string infoBody = "{ \"product\" : \"C64 Ultimate\", \"firmware_version\" : \"1.2.1\", "
                           "\"hostname\" : \"C64-Ultimate-FAKE\", \"errors\" : [  ] }";
    int infoStatus = 200;
    std::atomic<int> refuseAudioStarts { 0 };   // answer this many audio:start requests with 503
    // GET /v1/configs/<category> replies, by URL-encoded category: two 6581s at $D400 / $D420 unless
    // a test changes them (set before connecting; a missing category gets the plain reply)
    std::map<std::string, std::string> configs {
        { "SID%20Addressing", "{ \"SID Addressing\" : { \"SID Socket 1 Address\" : \"$D400\", \"SID Socket 2 Address\" : \"$D420\", "
                              "\"UltiSID 1 Address\" : \"Unmapped\", \"UltiSID 2 Address\" : \"Unmapped\", "
                              "\"UltiSID Range Split\" : \"Off\" }, \"errors\" : [  ] }" },
        { "SID%20Sockets%20Configuration", "{ \"SID Sockets Configuration\" : { \"SID Socket 1\" : \"Enabled\", \"SID Socket 2\" : \"Enabled\", "
                                           "\"SID Detected Socket 1\" : \"6581\", \"SID Detected Socket 2\" : \"6581\" }, \"errors\" : [  ] }" },
    };
    std::map<int, uint8_t> mem;
    std::mutex m;
    // PUT /v1/configs/<category>/<item>?value=<value> changes the item in configs (decoded); an
    // item named in refuseItem (with refuseValue, or any value) is answered with an error and left as it was
    std::vector<std::pair<std::string, std::string>> configPuts;
    std::string refuseItem, refuseValue;

    std::string config (const std::string& category, const std::string& item)
    {
        std::lock_guard g (m);
        auto& reply = configs[category];
        auto k = reply.find ("\"" + item + "\" : \"");
        if (k == std::string::npos)
            return {};
        auto v = k + item.size() + 6;
        return reply.substr (v, reply.find ('"', v) - v);
    }

    uint8_t at (int addr) { std::lock_guard g (m); auto it = mem.find (addr); return it == mem.end() ? 0 : it->second; }

private:
    void serve()
    {
        // one thread per connection, like the real device: an idle pre-opened socket must not
        // block other clients
        while (! stop)
        {
            auto c = net::accept (fd);
            if (c == net::kNone)
                return;
            std::lock_guard g (connMutex);
            clientFds.push_back (c);
            clients.emplace_back ([this, c] { handle (c); });
        }
    }

    void handle (net::Socket c)
    {
        {
            std::string buf;
            char tmp[4096];
            while (buf.find ("\r\n\r\n") == std::string::npos)
            {
                auto n = net::recv (c, tmp, sizeof tmp);
                if (n <= 0)
                    break;
                buf.append (tmp, (size_t) n);
            }
            if (buf.empty()) { closeClient (c); return; }   // pre-opened socket closed unused
            auto line = buf.substr (0, buf.find ("\r\n"));
            {
                std::lock_guard g (m);
                requests.push_back (line);
            }
            if (failFirst > 0) { --failFirst; closeClient (c); return; }
            if (line.find ("audio:start") != std::string::npos && refuseAudioStarts > 0)
            {
                --refuseAudioStarts;
                std::string r = "HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
                net::send (c, r.data(), r.size());
                closeClient (c);
                return;
            }
            auto q = line.find ("address=");
            std::string reply = body;
            int code = status;
            if (line.rfind ("GET /v1/info", 0) == 0)
            {
                std::lock_guard g (m);
                reply = infoBody;
                code = infoStatus;
            }
            else if (status == 200 && line.rfind ("GET /v1/configs/", 0) == 0)
            {
                auto cat = line.substr (16, line.find (' ', 16) - 16);
                std::lock_guard g (m);
                if (auto it = configs.find (cat); it != configs.end())
                    reply = it->second;
            }
            else if (status == 200 && line.rfind ("PUT /v1/configs/", 0) == 0)
            {
                auto path = line.substr (16, line.find (' ', 16) - 16);
                auto slash = path.find ('/'), qm = path.find ("?value=");
                auto cat = path.substr (0, slash);
                auto item = decode (path.substr (slash + 1, qm - slash - 1));
                auto value = decode (path.substr (qm + 7));
                std::lock_guard g (m);
                configPuts.push_back ({ item, value });
                if (item == refuseItem && (refuseValue.empty() || value == refuseValue))
                    reply = "{ \"errors\" : [ \"Bad value\" ] }";
                else
                {
                    auto& b = configs[cat];
                    auto k = b.find ("\"" + item + "\" : \"");
                    if (k != std::string::npos)
                    {
                        auto v = k + item.size() + 6;
                        b.replace (v, b.find ('"', v) - v, value);
                    }
                    reply = "{ \"errors\" : [  ] }";
                }
            }
            else if (status == 200 && q != std::string::npos && line.rfind ("GET", 0) == 0)
            {
                int addr = std::stoi (line.substr (q + 8, 4), nullptr, 16);
                int len = std::stoi (line.substr (line.find ("length=") + 7));
                std::lock_guard g (m);
                reply.clear();
                for (int i = 0; i < len; ++i)
                    reply += (char) mem[addr + i];
            }
            else if (status == 200 && q != std::string::npos)
            {
                int addr = std::stoi (line.substr (q + 8, 4), nullptr, 16);
                auto d = line.find ("data=") + 5;
                auto e = line.find (' ', d);
                std::lock_guard g (m);
                for (size_t i = d; i + 1 < e; i += 2)
                    mem[addr++] = (uint8_t) std::stoi (line.substr (i, 2), nullptr, 16);
            }
            auto resp = "HTTP/1.1 " + std::to_string (code) + " X\r\nConnection: close\r\n"
                        "Content-Type: application/json\r\nContent-Length: " + std::to_string (reply.size())
                        + "\r\n\r\n" + reply;
            net::send (c, resp.data(), resp.size());
            closeClient (c);
        }
    }

    static std::string decode (const std::string& s)
    {
        std::string out;
        for (size_t i = 0; i < s.size(); ++i)
            if (s[i] == '%' && i + 2 < s.size())
            {
                out += (char) std::stoi (s.substr (i + 1, 2), nullptr, 16);
                i += 2;
            }
            else
                out += s[i];
        return out;
    }

    void closeClient (net::Socket c)
    {
        std::lock_guard g (connMutex);
        clientFds.erase (std::remove (clientFds.begin(), clientFds.end(), c), clientFds.end());
        net::close (c);
    }

    net::Socket fd = net::kNone;
    std::atomic<int> failFirst;
    int status;
    std::string body;
    std::atomic<bool> stop { false };
    std::thread th;
    std::mutex connMutex;
    std::vector<net::Socket> clientFds;
    std::vector<std::thread> clients;
};

} // namespace msid::test
