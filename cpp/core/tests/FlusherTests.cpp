// Ports of the Flusher parts of tests/test_transport.py and test_phase5.py
#include "msid/Flusher.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <functional>
#include <map>
#include <thread>

using namespace msid;
using namespace std::chrono_literals;

TEST_CASE ("knob sweep coalesces into one write", "[flusher]")
{
    DryRunTransport t;
    Flusher fl (t, { SidState() });
    {
        auto e = fl.edit();
        for (int fc = 0; fc < 2048; fc += 7)
            fl.states[0].setCutoff (fc);
    }
    CHECK (fl.flush() == 1);
    auto w = t.take();
    REQUIRE (w.size() == 1);
    CHECK (w[0] == Write { 0xD415, { 2044 & 7, 2044 >> 3 } });
    CHECK (fl.flush() == 0);
}

TEST_CASE ("retrigger inside one window is not lost", "[flusher]")
{
    DryRunTransport t;
    Flusher fl (t, { SidState() });
    {
        auto e = fl.edit();
        fl.states[0].setWaveform (0, TRI);
    }
    fl.gate (0, 0, true);
    fl.flush();
    t.take();
    fl.gate (0, 0, false);
    fl.gate (0, 0, true);
    fl.flush();
    auto w = t.take();
    REQUIRE (w.size() == 2);
    CHECK (w[0] == Write { 0xD404, { 0x10 } });
    CHECK (w[1] == Write { 0xD404, { 0x11 } });
}

TEST_CASE ("background thread sends", "[flusher]")
{
    DryRunTransport t;
    Flusher fl (t, { SidState() });
    fl.start();
    {
        auto e = fl.edit();
        fl.states[0].setVolume (9);
    }
    for (int i = 0; i < 200 && fl.writesSent == 0; ++i)
        std::this_thread::sleep_for (5ms);
    fl.stop();
    auto w = t.take();
    REQUIRE (w.size() == 1);
    CHECK (w[0] == Write { 0xD418, { 0x09 } });
}

namespace {
struct Flaky : Transport
{
    std::atomic<bool> down { false };
    DryRunTransport inner;
    void write (uint16_t a, const std::vector<uint8_t>& d) override
    {
        if (down)
            throw TransportError ("unreachable");
        inner.write (a, d);
    }
};
} // namespace

TEST_CASE ("reconnect resyncs every register", "[flusher]")
{
    Flaky t;
    Flusher fl (t, { SidState() });
    fl.backoffMin = fl.backoffMax = 0.02;
    std::atomic<bool> reconnected { false };
    fl.onReconnect = [&] { reconnected = true; };
    fl.start();
    t.down = true;
    {
        auto e = fl.edit();
        fl.states[0].setVolume (9);
    }
    for (int i = 0; i < 200 && fl.connected; ++i)
        std::this_thread::sleep_for (5ms);
    REQUIRE_FALSE (fl.connected);
    {
        auto e = fl.edit();
        fl.states[0].setCutoff (100);
    }
    t.down = false;
    for (int i = 0; i < 200 && ! reconnected; ++i)
        std::this_thread::sleep_for (5ms);
    fl.stop (false);
    REQUIRE (reconnected);
    bool full = false;
    for (auto& w : t.inner.take())
        if (w.address == 0xD400 && w.data.size() == 25)
        {
            full = true;
            CHECK (w.data[0x18] == 9);
            CHECK ((w.data[0x16] << 3 | w.data[0x15]) == 100);
        }
    CHECK (full);
}

namespace {
// what the C64U's memory holds after the writes
void land (std::map<int, uint8_t>& mem, const std::vector<Write>& ws)
{
    for (auto& w : ws)
        for (size_t i = 0; i < w.data.size(); ++i)
            mem[w.address + (int) i] = w.data[i];
}

std::vector<SidState> eightSids()
{
    std::vector<SidState> s;
    for (int i = 0; i < 8; ++i)
        s.emplace_back ((uint16_t) (0xD400 + 0x20 * i));
    return s;
}
} // namespace

TEST_CASE ("merged span: one write per batch, the same registers as one write per SID", "[flusher]")
{
    DryRunTransport perSid, merged;
    Flusher a (perSid, eightSids()), b (merged, eightSids());
    REQUIRE (b.setMergeSpan (true));
    std::map<int, uint8_t> memA, memB;
    uint32_t rng = 12345;
    auto rnd = [&] (int n) { rng = rng * 1103515245u + 12345u; return (int) ((rng >> 16) % (uint32_t) n); };
    for (int round = 0; round < 300; ++round)
    {
        int edits = 1 + rnd (6);
        std::vector<std::function<void (Flusher&)>> ops;
        for (int k = 0; k < edits; ++k)
        {
            int sid = rnd (8), voice = rnd (3), kind = rnd (6), v = rnd (4096);
            ops.push_back ([=] (Flusher& f) {
                auto& st = f.states[(size_t) sid];
                switch (kind)
                {
                    case 0: st.setFreq (voice, v * 13); break;
                    case 1: st.setCutoff (v / 2); break;
                    case 2: st.setAdsr (voice, v & 15, (v >> 4) & 15, (v >> 8) & 15, v & 15); break;
                    case 3: st.setPulseWidth (voice, v); break;
                    case 4: st.setVolume (v & 15); break;
                    default: st.setGate (voice, v & 1); break;
                }
            });
        }
        for (auto* f : { &a, &b })
        {
            {
                auto e = f->edit();
                for (auto& op : ops)
                    op (*f);
            }
            f->flush();
        }
        land (memA, perSid.take());
        auto wb = merged.take();
        CHECK (wb.size() <= 2);
        land (memB, wb);
        for (auto& [addr, val] : memA)
            REQUIRE (memB[addr] == val);
    }
}

TEST_CASE ("merged span: a gate waiting for its rates still comes second", "[flusher]")
{
    DryRunTransport t;
    Flusher fl (t, eightSids());
    REQUIRE (fl.setMergeSpan (true));
    {
        auto e = fl.edit();
        fl.states[2].setFreq (0, 0x1234);
        fl.states[5].setAdsr (1, 3, 4, 5, 6);   // rates change ...
        fl.states[5].setGate (1, true);         // ... under a new note
    }
    fl.flush();
    auto w = t.take();
    REQUIRE (w.size() == 2);
    // first: from SID 3's frequency to SID 6's release, the gate still off
    CHECK (w[0].address == 0xD440);
    CHECK (w[0].data.size() == 0xA0 + 7 + 7 - 0x40);
    CHECK ((w[0].data[0xA0 + 7 + 4 - 0x40] & GATE) == 0);
    CHECK ((w[0].data[0] | w[0].data[1] << 8) == 0x1234);
    CHECK (w[0].data[0xA0 + 7 + 6 - 0x40] == 0x56);
    // then the gate
    CHECK (w[1] == Write { 0xD4A0 + 7 + 4, { GATE } });
}

TEST_CASE ("merged span: only for SIDs next to each other", "[flusher]")
{
    DryRunTransport t;
    Flusher gap (t, { SidState (0xD400), SidState (0xD440) });
    CHECK_FALSE (gap.setMergeSpan (true));
    CHECK_FALSE (gap.mergeSpan());
    Flusher two (t, { SidState (0xD420), SidState (0xD400) });
    CHECK (two.setMergeSpan (true));
}
