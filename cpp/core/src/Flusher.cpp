#include "msid/Flusher.h"

#include <algorithm>
#include <chrono>
#include <thread>
#include <utility>

namespace msid {

using clock_t_ = std::chrono::steady_clock;

Flusher::Flusher (Transport& t, std::vector<SidState> s, double intervalMs, bool strict)
    : transport (t), states (std::move (s)), interval (intervalMs / 1000.0), strictOrder (strict)
{
}

Flusher::~Flusher() { stop (false); }

void Flusher::wake()
{
    {
        std::lock_guard g (wakeMutex);
        wakeFlag = true;
    }
    wakeCv.notify_one();
}

void Flusher::gate (int sidIndex, int voice, bool on)
{
    {
        std::lock_guard g (lock);
        auto& st = states[(size_t) sidIndex];
        if (on && st.gateOffPending (voice))
            commitLocked();
        st.setGate (voice, on);
    }
    wake();
}

void Flusher::barrier()
{
    {
        std::lock_guard g (lock);
        commitLocked();
    }
    wake();
}

bool Flusher::setMergeSpan (bool on)
{
    std::lock_guard g (lock);
    merge = false;
    if (! on || states.empty())
        return ! on;
    std::vector<int> bases;
    for (auto& st : states)
        bases.push_back (st.base);
    std::sort (bases.begin(), bases.end());
    for (size_t i = 1; i < bases.size(); ++i)
        if (bases[i] != bases[i - 1] + 0x20)
            return false;
    merge = true;
    return true;
}

void Flusher::softenModeVol (std::vector<Held>& restore)
{
    auto sounding = [] (const SidState& st) {
        for (int v = 0; v < kNumVoices; ++v)
            if ((st.getControl (v) & GATE) != 0 || st.getFreq (v) != 0)
                return true;
        return false;
    };
    // what changes the DC: $18 (mode, volume) and $17's routing nibble (not the resonance)
    auto volChange = [] (const SidState& st) { return has (st.dirty, MODE_VOL) && st.regs[MODE_VOL] != st.committed[MODE_VOL]; };
    auto shapeChange = [] (const SidState& st) {
        return (has (st.dirty, MODE_VOL) && ((st.regs[MODE_VOL] ^ st.committed[MODE_VOL]) & 0xF0) != 0)
            || (has (st.dirty, RES_FILT) && ((st.regs[RES_FILT] ^ st.committed[RES_FILT]) & 0x0F) != 0);
    };
    if (ducking.size() != states.size())
        ducking.assign (states.size(), false);
    double now = std::chrono::duration<double> (clock_t_::now().time_since_epoch()).count();
    int quiet = kSoftStepsPerWrite, duck = kDuckStepsPerWrite;
    bool held = false;
    auto hold = [&] (size_t i, int off, uint8_t send) {
        auto& st = states[i];
        uint8_t want = st.regs[(size_t) off];
        if (send == want)
            return;
        restore.push_back ({ i, off, want });
        st.regs[(size_t) off] = send;
        if (send == st.committed[(size_t) off])
            st.dirty &= ~bit (off);   // nothing to send for it this time
        held = true;
    };
    auto holdAll = [&] (size_t i) {
        hold (i, MODE_VOL, states[i].committed[MODE_VOL]);
        hold (i, RES_FILT, states[i].committed[RES_FILT]);
    };
    // sounding SIDs with a new volume only: heard, so they get it at once (one jump per gap)
    for (size_t i = 0; i < states.size(); ++i)
    {
        auto& st = states[i];
        if (! volChange (st) || shapeChange (st) || ducking[i] || ! sounding (st))
            continue;
        if (lastJump >= 0 && (now - lastJump) * 1000.0 < kSoftJumpGapMs)
            holdAll (i);
        else
            lastJump = now;
    }
    // the rest goes in volume steps, a new mode or routing at volume 0: a silent SID a step at a
    // time (it can't be heard doing it), a sounding one dipping quickly (kDuckStep a write)
    size_t start = softNext;
    for (size_t k = 0; k < states.size(); ++k)
    {
        size_t i = (start + k) % states.size();
        auto& st = states[i];
        bool shape = shapeChange (st);
        if (! (volChange (st) || shape))
        {
            ducking[i] = false;
            continue;
        }
        bool loud = sounding (st);
        if (loud && ! shape && ! ducking[i])
            continue;   // a jump, above
        if (loud && shape)
            ducking[i] = true;
        int& budget = loud ? duck : quiet;
        if (budget == 0)
        {
            holdAll (i);
            continue;
        }
        int stepMax = std::min (budget, loud ? kDuckStep : 1);
        softNext = (i + 1) % states.size();
        uint8_t want = st.regs[MODE_VOL], was = st.committed[MODE_VOL];
        int vol = was & 0x0F, mode = was & 0xF0;
        if (shape)
        {
            if (vol > 0)
            {
                int to = std::max (0, vol - stepMax);
                budget -= vol - to;
                hold (i, MODE_VOL, (uint8_t) (mode | to));
                hold (i, RES_FILT, st.committed[RES_FILT]);
            }
            else
            {
                budget -= 1;
                hold (i, MODE_VOL, (uint8_t) (want & 0xF0));   // the routing goes with it
            }
        }
        else
        {
            int target = want & 0x0F;
            int to = vol + std::clamp (target - vol, -stepMax, stepMax);
            budget -= std::abs (to - vol);
            hold (i, MODE_VOL, (uint8_t) (mode | to));
            if (to == target)
                ducking[i] = false;
        }
    }
    softPending = held;
}

void Flusher::commitLocked()
{
    if (merge)
    {
        std::vector<Held> restore;   // $17/$18 targets held back this time
        if (soft)
            softenModeVol (restore);
        // the span's image as last sent, then each SID's writes laid over it in two phases
        int lo = 0xFFFF, hi = 0;
        for (auto& st : states)
        {
            lo = std::min (lo, (int) st.base);
            hi = std::max (hi, (int) st.base + 0x20);
        }
        std::vector<uint8_t> image ((size_t) (hi - lo), 0);
        for (auto& st : states)
            std::copy (st.committed.begin(), st.committed.end(), image.begin() + (st.base - lo));
        int from[2] = { 0xFFFF, 0xFFFF }, to[2] = { -1, -1 };
        std::vector<Write> second;
        for (auto& st : states)
        {
            size_t first = 0;
            auto w = st.snapshot (strictOrder, &first);
            for (size_t i = 0; i < w.size(); ++i)
            {
                int ph = i < first ? 0 : 1;
                int a = w[i].address - lo, b = a + (int) w[i].data.size();
                from[ph] = std::min (from[ph], a);
                to[ph] = std::max (to[ph], b);
                if (ph == 0)
                    std::copy (w[i].data.begin(), w[i].data.end(), image.begin() + a);
                else
                    second.push_back (w[i]);
            }
        }
        Batch batch;
        if (to[0] >= 0)
            batch.push_back ({ (uint16_t) (lo + from[0]), std::vector<uint8_t> (image.begin() + from[0], image.begin() + to[0]) });
        if (to[1] >= 0)
        {
            for (auto& w : second)
                std::copy (w.data.begin(), w.data.end(), image.begin() + (w.address - lo));
            batch.push_back ({ (uint16_t) (lo + from[1]), std::vector<uint8_t> (image.begin() + from[1], image.begin() + to[1]) });
        }
        putBack (restore);
        if (! batch.empty())
            queue.push_back (std::move (batch));
        return;
    }
    std::vector<Held> restore;
    if (soft)
        softenModeVol (restore);
    Batch batch;
    for (auto& st : states)
    {
        auto w = st.snapshot (strictOrder);
        batch.insert (batch.end(), w.begin(), w.end());
    }
    putBack (restore);
    if (! batch.empty())
        queue.push_back (std::move (batch));
}

void Flusher::putBack (const std::vector<Held>& restore)
{
    for (auto& h : restore)
    {
        auto& st = states[h.sid];
        st.regs[(size_t) h.off] = h.want;
        st.dirty |= bit (h.off);
    }
}

bool Flusher::pending()
{
    std::lock_guard g (lock);
    if (! queue.empty())
        return true;
    for (auto& st : states)
        if (st.dirty)
            return true;
    return false;
}

int Flusher::flush()
{
    std::lock_guard ioGuard (io);
    int n = 0;
    try
    {
        transport.beginFlush();
        std::vector<Batch> batches;
        {
            std::lock_guard g (lock);
            commitLocked();
            batches = std::exchange (queue, {});
        }
        for (auto& batch : batches)
        {
            for (auto& w : batch)
            {
                transport.write (w.address, w.data);
                ++n;
            }
            ++batchesSent;
        }
        if (n > 0)
            transport.endFlush();
    }
    catch (const std::exception& e)
    {
        writesSent += n;
        failed (e);
        throw;
    }
    writesSent += n;
    if (! connected && n > 0)
    {
        connected = true;
        if (onReconnect)
            onReconnect();
    }
    return n;
}

void Flusher::failed (const std::exception& e)
{
    ++errors;
    {
        std::lock_guard g (errMutex);
        lastErr = e.what();
    }
    connected = false;
    {
        std::lock_guard g (lock);
        for (auto& st : states)
            st.markAllDirty();
    }
    if (onError)
        onError (e.what());
}

void Flusher::idle()
{
    std::lock_guard ioGuard (io);
    try
    {
        transport.idle();
    }
    catch (const std::exception& e)
    {
        failed (e);
        throw;
    }
}

void Flusher::run()
{
    auto last = clock_t_::now() - std::chrono::hours (1);
    double backoff = backoffMin;
    while (! stopFlag)
    {
        {
            std::unique_lock lk (wakeMutex);
            wakeCv.wait_for (lk, std::chrono::milliseconds (100), [this] { return wakeFlag || stopFlag.load() || softPending.load(); });
            wakeFlag = false;
        }
        if (stopFlag)
            continue;
        if (! pending())
        {
            try
            {
                idle();
            }
            catch (const std::exception&)   // recorded by failed(); the next flush resyncs
            {
                std::unique_lock lk (wakeMutex);
                wakeCv.wait_for (lk, std::chrono::duration<double> (backoff), [this] { return stopFlag.load(); });
                backoff = std::min (backoffMax, backoff * 2);
            }
            continue;
        }
        auto since = std::chrono::duration<double> (clock_t_::now() - last).count();
        if (since < interval)
            std::this_thread::sleep_for (std::chrono::duration<double> (interval - since));
        last = clock_t_::now();
        try
        {
            flush();
            backoff = backoffMin;
        }
        catch (const std::exception&)
        {
            std::unique_lock lk (wakeMutex);
            wakeCv.wait_for (lk, std::chrono::duration<double> (backoff), [this] { return stopFlag.load(); });
            backoff = std::min (backoffMax, backoff * 2);
        }
    }
}

void Flusher::start()
{
    if (! thread.joinable())
    {
        stopFlag = false;
        thread = std::thread ([this] { run(); });
    }
}

void Flusher::stop (bool finalFlush)
{
    stopFlag = true;
    wake();
    if (thread.joinable())
        thread.join();
    if (finalFlush)
    {
        try
        {
            flush();
            // what $18 smoothing held back lands too (a second at most)
            for (int i = 0; i < 400 && pending(); ++i)
            {
                std::this_thread::sleep_for (std::chrono::duration<double> (interval));
                flush();
            }
        }
        catch (...) {}
    }
}

} // namespace msid
