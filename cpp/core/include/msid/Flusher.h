// Transport interface + Flusher (batches SID register writes from a background thread).
// C++ port of transport.py's Transport / DryRunTransport / Flusher.
#pragma once

#include "msid/Sid.h"

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace msid {

struct TransportError : std::runtime_error
{
    using std::runtime_error::runtime_error;
};

class Transport
{
public:
    virtual ~Transport() = default;
    virtual void write (uint16_t address, const std::vector<uint8_t>& data) = 0;
    // Flusher hooks; no-ops unless a transport needs pacing or keepalive (DmaSocketTransport).
    virtual void beginFlush() {}   // before each flush takes its snapshot; may block (backpressure)
    virtual void endFlush() {}     // after a flush has sent its writes
    virtual void idle() {}         // from the flush thread about every 100 ms while nothing is pending
    virtual void close() {}
};

/// Records writes (tests, --dry-run).
class DryRunTransport : public Transport
{
public:
    void write (uint16_t address, const std::vector<uint8_t>& data) override
    {
        std::lock_guard g (m);
        writes.push_back ({ address, data });
    }
    std::vector<Write> take()
    {
        std::lock_guard g (m);
        return std::exchange (writes, {});
    }
    std::vector<Write> writes;
    std::mutex m;
};

class Flusher
{
public:
    Flusher (Transport& t, std::vector<SidState> states, double intervalMs = 5.0, bool strictOrder = true);
    ~Flusher();

    Transport& transport;
    std::vector<SidState> states;

    /// RAII edit scope: holds the state lock, wakes the flush thread when it ends.
    class Edit
    {
    public:
        explicit Edit (Flusher& f) : fl (f), lk (f.lock) {}
        ~Edit() { lk.unlock(); fl.wake(); }
        std::vector<SidState>& states() { return fl.states; }
    private:
        Flusher& fl;
        std::unique_lock<std::recursive_mutex> lk;
    };
    Edit edit() { return Edit (*this); }

    void gate (int sidIndex, int voice, bool on);
    void barrier();
    /// One write per batch phase instead of one per SID: the span from the lowest to the highest
    /// changed address, the registers in between as last sent (the C64U takes a DMA write for
    /// about the same time whatever its size). Only when the SIDs sit next to each other, $20
    /// apart with no gap; false (and off) otherwise. Strict order still holds: a gate that waits
    /// for its rates goes in a second write.
    bool setMergeSpan (bool on);
    bool mergeSpan() const { return merge; }
    /// Soft mode/volume: $18 (filter mode + volume) and $17's routing never step on every SID
    /// at once (nor a silent SID at all): each step thumps (the 6581's DC), and ten together clip the C64U's mix.
    /// A silent SID (no gate, no frequency) moves one volume step at a time and changes its filter
    /// mode and routing at volume 0, which it can't be heard doing. A sounding SID takes a new
    /// volume at once (one such jump per kSoftJumpGapMs), and dips to 0 and back in kDuckStep
    /// steps for a new mode or routing (about 40 ms: the sound is changing anyway). The flush thread keeps
    /// going until all of it has landed.
    /// On for SIDwire's bridge (any number of SIDs, merged or not); off by default, so the
    /// Flusher writes exactly what bridge.py's does (golden vectors).
    void setSoftModeVol (bool on) { std::lock_guard g (lock); soft = on; }
    static constexpr int kSoftStepsPerWrite = 4;      // silent SIDs' volume steps in one write
    static constexpr double kSoftJumpGapMs = 4.5;     // between two sounding SIDs' jumps
    static constexpr int kDuckStep = 4;               // a sounding SID's volume step around a new mode
    static constexpr int kDuckStepsPerWrite = 8;      // ... and all of theirs in one write
    bool smoothing() const { return softPending; }
    int flush();   // throws on transport failure (after marking everything for resync)
    void idle();   // lets the transport keep its connection alive; throws like flush()

    void start();
    void stop (bool finalFlush = true);
    void wake();

    std::recursive_mutex lock;   // guards states + queue
    std::atomic<int> batchesSent { 0 }, writesSent { 0 }, errors { 0 };
    std::atomic<bool> connected { true };
    std::string lastError() const { std::lock_guard g (errMutex); return lastErr; }
    std::function<void (const std::string&)> onError;
    std::function<void()> onReconnect;
    double backoffMin = 0.25, backoffMax = 2.0;

private:
    void commitLocked();
    struct Held { size_t sid; int off; uint8_t want; };
    void softenModeVol (std::vector<Held>& restore);
    void putBack (const std::vector<Held>& restore);
    void failed (const std::exception&);
    bool pending();
    void run();

    double interval;
    bool strictOrder;
    bool merge = false;
    bool soft = false;
    std::atomic<bool> softPending { false };   // a $18 change was held back: flush again soon
    double lastJump = -1.0;                    // seconds (steady clock) of the last sounding SID's jump
    size_t softNext = 0;                       // round robin over the stepping SIDs
    std::vector<bool> ducking;                 // a sounding SID dipping for a new mode, until back up
    std::mutex io;               // serialises sends; always taken before `lock`
    std::vector<Batch> queue;
    std::thread thread;
    std::mutex wakeMutex;
    std::condition_variable wakeCv;
    bool wakeFlag = false;
    std::atomic<bool> stopFlag { false };
    mutable std::mutex errMutex;
    std::string lastErr;
};

} // namespace msid
