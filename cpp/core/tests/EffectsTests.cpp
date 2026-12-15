// Effects for many SIDs (Voices 24 / 30): layers, echo, unison per note, drift, filter sweep.
// C++ only: engine.py has none of this, so no golden vectors; these read the SID registers.
#include "msid/Engine.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <memory>

using namespace msid;

namespace {
struct Rig
{
    DryRunTransport t;
    std::unique_ptr<Flusher> fl;
    std::unique_ptr<Engine> e;
    double now = 0;

    explicit Rig (int sids, std::string layout = "poly", std::vector<Preset> presets = {}, std::string mode = "poly")
    {
        std::vector<SidState> states;
        for (int i = 0; i < sids; ++i)
            states.emplace_back ((uint16_t) (0xD400 + 0x20 * i));
        fl = std::make_unique<Flusher> (t, std::move (states));
        EngineConfig c;
        c.layout = layout;
        c.mode = mode;
        c.muteAfterRelease = false;
        e = std::make_unique<Engine> (*fl, c, std::move (presets));
        e->now = [this] { return now; };
        e->initChip();
    }
    SidState& sid (int i) { return fl->states[(size_t) i]; }
    bool gated (int s, int v) { return (sid (s).getControl (v) & GATE) != 0; }
    void on (int note, int vel = 127) { e->handle (MidiEvent::noteOn (0, note, vel)); }
    void off (int note) { e->handle (MidiEvent::noteOff (0, note)); }
    void at (double t) { now = t; e->service(); }
    /// the SIDs (index) with a voice gated at the note's pitch (offset in semitones)
    std::vector<int> playing (double note)
    {
        std::vector<int> out;
        for (int s = 0; s < (int) fl->states.size(); ++s)
            for (int v = 0; v < kNumVoices; ++v)
                if (gated (s, v) && sid (s).getFreq (v) == noteToSid (note))
                {
                    out.push_back (s);
                    break;
                }
        return out;
    }
};

Preset sawPreset()
{
    Preset p;
    p.name = "saw";
    p.waveform = "saw";
    p.cutoff = 600;
    return p;
}
} // namespace

TEST_CASE ("effects: the SIDs each layer and echo repeat get", "[effects]")
{
    auto b = sidBudget (8, 1, 0);
    REQUIRE (b);
    CHECK (b->layers == std::vector<std::vector<int>> { { 0, 1, 2, 3, 4, 5, 6, 7 } });
    b = sidBudget (8, 3, 2);   // 6 SIDs for 3 layers, then the repeats at the end
    REQUIRE (b);
    CHECK (b->layers == std::vector<std::vector<int>> { { 0, 1 }, { 2, 3 }, { 4, 5 } });
    CHECK (b->taps == std::vector<int> { 6, 7 });
    b = sidBudget (10, 4, 3);   // 7 for 4: the first layers get the spare ones
    REQUIRE (b);
    CHECK (b->layers == std::vector<std::vector<int>> { { 0, 1 }, { 2, 3 }, { 4, 5 }, { 6 } });
    CHECK (b->taps == std::vector<int> { 7, 8, 9 });
    for (int n : { 8, 10 })
        for (int l = 1; l <= 4; ++l)
            for (int r = 0; r <= 3; ++r)
            {
                auto x = sidBudget (n, l, r);
                REQUIRE (x);
                size_t total = x->taps.size();
                for (auto& sids : x->layers)
                {
                    CHECK_FALSE (sids.empty());
                    total += sids.size();
                }
                CHECK (total == (size_t) n);
            }
    CHECK_FALSE (sidBudget (4, 4, 3));
}

TEST_CASE ("effects: only with 8 SIDs or more, in poly layout", "[effects]")
{
    Effects fx;
    fx.layers = 2;
    for (auto [sids, layout] : { std::pair { 2, "poly" }, std::pair { 8, "split" } })
    {
        Rig r (sids, layout);
        r.e->setEffects (fx);
        CHECK_FALSE (r.e->effectsActive());
        CHECK (r.e->parts.size() == (layout == std::string ("split") ? 8u : 1u));
    }
    Rig r (8);
    CHECK (r.e->effectsActive());
    CHECK (r.e->parts.size() == 1);   // nothing switched on: one part, as before
    r.e->setEffects (fx);
    CHECK (r.e->parts.size() == 2);
}

TEST_CASE ("effects: layers play every note, each with its transpose and its sound", "[effects]")
{
    Rig r (8, "poly", { sawPreset() });
    Effects fx;
    fx.layers = 2;
    fx.layer[1].transpose = 12;
    r.e->setEffects (fx);
    REQUIRE (r.e->parts.size() == 2);
    CHECK (r.e->parts[0].sids == std::vector<int> { 0, 1, 2, 3 });
    CHECK (r.e->parts[1].sids == std::vector<int> { 4, 5, 6, 7 });
    r.on (60);
    CHECK (r.playing (60) == std::vector<int> { 0 });
    CHECK (r.playing (72) == std::vector<int> { 4 });
    r.off (60);
    CHECK (r.playing (60).empty());
    CHECK (r.playing (72).empty());

    // "same as layer 1": layer 1's sound changes, so does layer 2's
    PatchUpdate tri;
    tri.waveform = "tri";
    r.e->applyPatch (r.e->parts[0], tri);
    CHECK ((r.sid (5).getControl (0) & 0xF0) == TRI);
    CHECK (r.e->patchParts().size() == 1);   // the plugin's knobs edit layer 1

    // a preset of its own: it keeps it
    fx.layer[1].preset = 0;
    r.e->setEffects (fx);
    CHECK ((r.sid (5).getControl (0) & 0xF0) == SAW);
    CHECK (r.sid (5).getCutoff() == 600);
    r.e->applyPatch (r.e->parts[0], PatchUpdate { .waveform = "pulse" });
    CHECK ((r.sid (5).getControl (0) & 0xF0) == SAW);
    CHECK ((r.sid (0).getControl (0) & 0xF0) == PULSE);

    // level: the volume, live (no notes cut)
    r.on (64);
    fx.layer[1].level = 0.5;
    r.e->setEffects (fx);
    CHECK (r.sid (4).getVolume() == 8);
    CHECK (r.sid (0).getVolume() == 15);
    CHECK (r.playing (76).size() == 1);
}

TEST_CASE ("effects: echo repeats layer 1 later, quieter and darker", "[effects]")
{
    Rig r (8);
    Effects fx;
    fx.echoRepeats = 2;
    fx.echoTime = "1/8";   // 120 BPM: 0.25 s
    fx.echoFeedback = 0.5;
    fx.echoDarken = 0.3;
    r.e->setEffects (fx);
    REQUIRE (r.e->parts.size() == 3);
    CHECK (r.e->parts[0].sids == std::vector<int> { 0, 1, 2, 3, 4, 5 });
    CHECK (r.sid (6).getVolume() == 8);      // 15 x 0.5
    CHECK (r.sid (7).getVolume() == 4);      // 15 x 0.25
    CHECK (r.sid (0).getCutoff() == 2047);
    CHECK (r.sid (6).getCutoff() == 1740);   // 2047 x (1 - 0.15)
    CHECK (r.sid (7).getCutoff() == 1433);   // 2047 x (1 - 0.3)

    r.on (60);
    CHECK (r.playing (60) == std::vector<int> { 0 });
    r.at (0.24);
    CHECK (r.playing (60) == std::vector<int> { 0 });
    r.at (0.26);
    CHECK (r.playing (60) == std::vector<int> { 0, 6 });
    r.now = 0.3;
    r.off (60);
    r.at (0.51);
    CHECK (r.playing (60) == std::vector<int> { 6, 7 });
    r.at (0.56);
    CHECK (r.playing (60) == std::vector<int> { 7 });
    r.at (0.81);
    CHECK (r.playing (60).empty());

    // a quieter patch: the repeats follow layer 1's sound
    r.e->setParam (r.e->parts[0], Param::Volume, 10 / 15.0);
    CHECK (r.sid (6).getVolume() == 5);

    // panic: nothing more comes
    r.on (62);
    r.e->panic();
    r.at (2.0);
    CHECK (r.playing (62).empty());
}

TEST_CASE ("effects: echo follows the arpeggiator", "[effects]")
{
    Rig r (8, "poly", {}, "arp");
    Effects fx;
    fx.echoRepeats = 1;
    fx.echoTime = "1/4";   // 0.5 s
    r.e->setEffects (fx);
    r.e->setArp ("1/8", "up", 1, 0.5, 120);   // a step each 0.25 s
    r.on (60);
    r.at (0.01);
    CHECK (r.playing (60) == std::vector<int> { 0 });
    r.at (0.51);
    CHECK (r.playing (60) == std::vector<int> { 0, 7 });   // the step plays again, and its echo (SID 8)
}

TEST_CASE ("effects: unison per note, each note on a SID of its own", "[effects]")
{
    Rig r (8);
    Effects fx;
    fx.unisonVoices = 3;
    fx.unisonSpread = 20;
    r.e->setEffects (fx);
    r.on (60);
    // one SID, its 3 voices 0.2 semitones apart in all
    CHECK (r.gated (0, 0));
    CHECK (r.gated (0, 1));
    CHECK (r.gated (0, 2));
    CHECK (r.sid (0).getFreq (0) == noteToSid (60, -0.1));
    CHECK (r.sid (0).getFreq (1) == noteToSid (60));
    CHECK (r.sid (0).getFreq (2) == noteToSid (60, 0.1));
    r.on (64);
    CHECK (r.playing (64) == std::vector<int> { 1 });
    for (int n = 65; n < 71; ++n)
        r.on (n);
    CHECK (r.playing (70) == std::vector<int> { 7 });
    r.on (72);   // a 9th note: the oldest note's SID
    CHECK (r.playing (72) == std::vector<int> { 0 });
    CHECK (r.playing (60).empty());
    r.off (64);
    CHECK_FALSE (r.gated (1, 0));
    CHECK_FALSE (r.gated (1, 2));
}

TEST_CASE ("effects: drift is a small fixed offset per SID", "[effects]")
{
    auto freqs = [] (double drift) {
        Rig r (8);
        Effects fx;
        fx.drift = drift;
        fx.unisonVoices = 2;   // a SID per note: notes land on SIDs in turn
        fx.unisonSpread = 0;
        r.e->setEffects (fx);
        std::vector<int> out;
        for (int s = 0; s < 8; ++s)
        {
            r.on (60);
            out.push_back (r.sid (s).getFreq (0));
            out.push_back (r.sid (s).getCutoff());
            r.off (60);   // the next note: the next SID
        }
        return out;
    };
    auto plain = freqs (0), a = freqs (1), b = freqs (1);
    CHECK (a == b);   // the same every run
    CHECK (a != plain);
    for (size_t i = 0; i < a.size(); i += 2)
    {
        double cents = 1200 * std::log2 ((double) a[i] / plain[i]);
        CHECK (std::abs (cents) <= 6.1);
        CHECK (std::abs (a[i + 1] - plain[i + 1]) <= 60);
    }
}

TEST_CASE ("effects: a filter sweep per note", "[effects]")
{
    Rig r (8);
    r.e->setParam (r.e->parts[0], Param::Cutoff, 1000 / 2047.0);
    Effects fx;
    fx.filterEnv = true;
    fx.envAmount = 0.5;
    fx.envDecay = 0.4;
    r.e->setEffects (fx);
    r.on (60);
    CHECK (r.sid (0).getCutoff() == 1524);   // 1000 + half the room above it
    CHECK (r.sid (1).getCutoff() == 1000);
    r.now = 0.05;
    r.on (64);   // its own SID, its own sweep
    CHECK (r.sid (1).getCutoff() == 1524);
    r.at (0.1);
    CHECK (r.sid (0).getCutoff() == Catch::Approx (1000 + 523.5 * std::exp (-0.1 / (0.4 / 3))).margin (8));
    r.at (0.3);
    CHECK (r.sid (0).getCutoff() < 1060);
    r.at (0.7);
    CHECK (r.sid (0).getCutoff() == 1000);
    CHECK (r.sid (1).getCutoff() == 1000);
    // the cutoff knob moves where it comes back to
    r.e->setParam (r.e->parts[0], Param::Cutoff, 500 / 2047.0);
    CHECK (r.sid (0).getCutoff() == 500);
}

TEST_CASE ("unison voice mode: 24 voices spread no wider than 6", "[effects]")
{
    Rig r (8, "poly", {}, "unison");
    double widest = 0;
    for (auto& s : r.e->parts[0].slots)
        widest = std::max (widest, std::abs (s.offset));
    CHECK (widest == Catch::Approx (3 * EngineConfig().unisonDetune / 100.0));
}

TEST_CASE ("effects: a unison note echoes once, at its own pitch", "[effects]")
{
    Rig r (8);
    Effects fx;
    fx.unisonVoices = 3;
    fx.unisonSpread = 20;
    fx.echoRepeats = 1;
    r.e->setEffects (fx);
    for (int n : { 60, 64, 67 })   // 9 unison voices
        r.on (n);
    r.at (0.26);
    int dry = 0;
    for (int n : { 60, 64, 67 })   // its own SID (the middle voice is on pitch) and the repeat's
        CHECK (r.playing (n) == std::vector<int> { dry++, 7 });
    for (int v = 0; v < 3; ++v)    // the chord fills the repeat's 3 voices, one each
        CHECK (r.gated (7, v));
}

TEST_CASE ("unison voice mode: many SIDs play quieter, so they don't clip together", "[effects]")
{
    Rig r (8);
    CHECK (r.sid (0).getVolume() == 15);
    r.e->setVoiceMode ("unison");
    for (int s = 0; s < 8; ++s)
        CHECK (r.sid (s).getVolume() == 5);   // 15 x 2.5 / 8
    r.e->setParam (r.e->parts[0], Param::Volume, 8 / 15.0);
    CHECK (r.sid (7).getVolume() == 2);       // 8 x 2.5 / 8 = 2.5 -> 2 (to even)
    r.e->setVoiceMode ("poly");
    CHECK (r.sid (7).getVolume() == 8);

    Rig ten (10, "poly", {}, "unison");
    ten.e->initChip();
    CHECK (ten.sid (9).getVolume() == 4);     // 15 x 0.25 = 3.75

    Rig two (2, "poly", {}, "unison");        // the C64U's own two SIDs: as before
    two.e->initChip();
    CHECK (two.sid (1).getVolume() == 15);
}

TEST_CASE ("effects: unison voices play a little quieter, so chords of them don't clip", "[effects]")
{
    Rig r (10);
    Effects f;
    f.echoRepeats = 1;
    r.e->setEffects (f);
    int echoVol = r.sid (9).getVolume();      // the echo's SID, at the end
    CHECK (r.sid (0).getVolume() == 15);
    f.unisonVoices = 3;
    r.e->setEffects (f);
    for (int s = 0; s < 9; ++s)
        CHECK (r.sid (s).getVolume() == 5);   // 15 / 3: a note peaks like one voice
    CHECK (r.sid (9).getVolume() == echoVol); // an echo plays one voice a note: as it was
    f.unisonVoices = 2;
    r.e->setEffects (f);
    CHECK (r.sid (0).getVolume() == 8);       // 15 / 2 = 7.5, rounded as Python does
    f.unisonVoices = 1;
    f.filterEnv = true;                       // a SID per note, one voice: full volume
    r.e->setEffects (f);
    CHECK (r.sid (0).getVolume() == 15);
}
