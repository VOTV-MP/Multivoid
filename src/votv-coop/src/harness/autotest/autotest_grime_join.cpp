// harness/autotest/autotest_grime_join.cpp -- TEST-ONLY: the grime twin arms that prove a JOINER's drain and sweep (config
// spill_drill = layer_join_a, layer_join_b, mid_join_end, mid_join_born; the compare and the fences are autotest_grime_fence.cpp,
// the dispatch autotest_grime_twin.cpp).
//
// The host stages alone and says it is staged; the rig then launches the client (mp.py --client-after on that line). The client
// joins, and the host's drain of its decals is HELD (the host row grime_drain_hold) from the client's reset edge until the drill
// releases it, so the host's work during the hold is exactly what the drain must carry. A FAIL is said by the peer that read it, at
// once, and no later leg runs; a bound only says INVALID.

#include "autotest_grime_detail.h"   // co-located private header (src tree, not include/)

#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/interactables/grime_decal_client.h"
#include "coop/interactables/grime_decal_drain.h"
#include "coop/session/host_world_settle.h"
#include "ue_wrap/core/log.h"

#include <atomic>
#include <functional>
#include <string>

// layer_join_a   the layered marks of twin_layer stand (the first sponged to about 40, the second laid over them); the host strokes
//                under the hold; after its drain-done and the client's baseline, the host's marker fence: every decal bound on the
//                joiner, at the host's value NOW. Red: grime_drain_stale_value (the rows carry the value of the reset edge).
// layer_join_b   as a, then the host strokes on, a fence after each stroke, until an older mark ends. Red: grime_bit_off (a row sets
//                no bind bit, so no later stroke reaches the joiner).
// mid_join_end   a mark stands before the join; under the hold the host sponges it to its end, which no row and no end reaches the
//                joiner: its sweep destroys the mark. Red: grime_sweep_off.
// mid_join_born  the client says it is armed (the drill marker kGrime, kGrimeArmed) and the host, under the hold, lays a mark (its
//                word reaches the joiner) and sponges it to its end; the joiner's sweep destroys it. With the client row
//                grime_client_birth_index_hold the hub adds nothing to the index from the arming on, so the word's own insertion is
//                the only route. Red: grime_make_index_off (a word's decal is not put in the index).

namespace harness::autotest::spill_drill {
namespace {

namespace DM = coop::dev::drill_marker;
namespace GC = coop::grime_decal_client;
namespace GD = coop::grime_decal_drain;
namespace PS = harness::autotest::peer_signal;
using PS::Mark;

constexpr int kJoinBoundS = 480;    // a client process boots, loads and joins
constexpr int kHoldBoundS = 120;    // the host's drain begins holding once the client's world is ready
constexpr int kDrainBoundS = 240;   // the host's drain-done, and its application on the client
constexpr int kSweepBoundS = 120;   // the sweep waits on a full scan pass that begins after the client's announce
constexpr int kHoldStrokes = 2;     // the host's strokes under the hold
constexpr int kMaxStrokes = 80;     // a bound that only says INVALID

// Polls `pred` on the game thread until it holds or the other peer says stop; false when stopped or at the bound (INVALID said).
bool AwaitState(const char* what, int seconds, const std::function<bool()>& pred) {
    bool stopped = false;
    const bool got = PS::WaitFor(what, seconds, [&] {
        std::string s;
        if (PS::Peek("gt_stop", s)) return stopped = true;
        bool held = false;
        OnGameThread([&] { held = pred(); });
        return held;
    });
    return got && !stopped;
}

void SayStaged(const char* arm) { UE_LOGI("spill-drill: %s: the host is staged, the client may join", arm); }

// HOST: the drill marker door open, the drain held by its row, and the world settled.
bool HostUp(const char* arm) {
    DM::Enable();
    if (!coop::config::ResolveFlag(::coop::config_registry::rows::grime_drain_hold)) {
        Invalid(arm, "the host row grime_drain_hold is not set: the drain would run before the arm acts, and the arm would prove nothing");
        return false;
    }
    return AwaitState("the host's world to settle", kJoinBoundS, [] { return Me() && coop::host_world_settle::Settled(); });
}

// HOST: the client has joined and is up, and the host's drain of its decals holds.
bool HostMeet() {
    std::string up;
    if (!AwaitCarrier("client_up", up, kJoinBoundS)) return false;
    return AwaitState("the host's drain to hold", kHoldBoundS, [] { return GD::HoldingDrain(); });
}

// HOST: the hold released and the drain-done sent.
bool HostRelease() {
    uint32_t base = 0;
    OnGameThread([&] {
        base = GD::DrainsDone();
        GD::ReleaseHold();
    });
    return AwaitState("the host's drain-done", kDrainBoundS, [&] { return GD::DrainsDone() > base; });
}

// HOST: the client's drill marker that it is armed (it prints `grime: sweep armed`).
bool HostAwaitArmedMarker() {
    return AwaitState("the client's armed marker", kHoldBoundS, [] { return DM::Last(DM::Tag::kGrime) == DM::kGrimeArmed; });
}

// HOST: the arm's end, once the client has decided and said so (the carrier gt1_ok).
void HostEndAfterAck(const char* arm, const std::string& text) {
    std::string ack;
    if (!AwaitCarrier("gt1_ok", ack, kDrainBoundS)) return;
    HostEnd(arm, text);
    UE_LOGI("spill-drill: DONE on host fails=%d", g_fails);
}

std::atomic<bool> g_armedRefused{false};   // the session refused the armed marker (set on the game thread, read on the drill's)

// The lane's hook, called where it says `grime: sweep armed`: the drill marker behind everything sent so far.
void SendArmed() {
    if (!DM::Send(harness::session_runtime::Session(), DM::Tag::kGrime, DM::kGrimeArmed)) g_armedRefused = true;
}

// CLIENT: the drill marker door open and the world up; the host told. `birthIndexHold`: the arm proves nothing without the client
// row grime_client_birth_index_hold (the hub then adds nothing from the arming on), so its absence is said as INVALID at once.
bool ClientUp(const char* arm, bool birthIndexHold = false) {
    DM::Enable();
    OnGameThread([] { GC::SetArmedHook(&SendArmed); });   // says it is armed at the arming, or at once when that has passed
    if (!HostPuppetUp()) return false;
    Mark("client_up");
    UE_LOGI("spill-drill: %s: this client is up", arm);
    if (birthIndexHold && !coop::config::ResolveFlag(::coop::config_registry::rows::grime_client_birth_index_hold)) {
        Invalid(arm,
                "the client row grime_client_birth_index_hold is not set: the hub would index the host's mark, and the arm would prove nothing");
        return false;
    }
    return true;
}

// CLIENT: the host's drain of its decals applied here (the drain-done); ends on the host's verdict.
bool ClientAwaitDrainDone(const char* arm) {
    uint32_t seq = 0;
    if (!AwaitState("the host's drain of its decals to be applied here (DecalDrainDone)", kDrainBoundS,
                    [&] { return GC::DrainDoneApplied(seq) || g_armedRefused.load(); }))
        return false;
    if (g_armedRefused) {
        Invalid(arm, "the drill marker that says this client is armed was refused by the session");
        return false;
    }
    return true;
}

// CLIENT: the arm's place, as the host names it.
bool ClientPlace(const char* arm, Row& spot) {
    std::string place;
    if (!AwaitCarrier("gt_arm", place, kJoinBoundS)) return false;
    const auto rows = ParseRows(place);
    if (rows.empty()) {
        Invalid(arm, "the place of the marks could not be read");
        return false;
    }
    spot = rows.front();
    return true;
}

// ---- layer_join_a, layer_join_b ----------------------------------------------------------------------------------------------

void LayerJoinHost(const char* arm, bool strokeOn) {
    if (!HostUp(arm)) return;
    Stage st;
    if (!HostMarks(arm, 1, st, /*solo=*/true)) return;
    size_t second = 0;
    if (!HostLayer(arm, st, nullptr, second)) return;
    SayStaged(arm);
    if (!HostMeet()) return;
    SendPlace(st.spot);
    std::string why;
    for (int i = 0; i < kHoldStrokes; ++i)   // under the hold: what the drain must carry
        if (!StrokeOnce(st.spot, why)) {
            Invalid(arm, why);
            return;
        }
    if (!HostRelease() || !HostAwaitArmed()) return;
    int k = 0;
    if (!HostFence(arm, ++k, 0, st.spot.at, SpotDecals(st.spot))) return;
    if (strokeOn) {
        // Strokes on until an older mark ends while the newer stand: each stroke judged at its own fence.
        size_t before = 0;
        OnGameThread([&] { before = AtSpot(st.spot).size(); });
        for (int strokes = 0;; ++strokes) {
            size_t n = 0;
            OnGameThread([&] { n = AtSpot(st.spot).size(); });
            if (n < before) break;
            if (strokes >= kMaxStrokes) {
                Invalid(arm, "no older mark ended within " + std::to_string(kMaxStrokes) + " strokes");
                return;
            }
            if (!StrokeOnce(st.spot, why)) {
                Invalid(arm, why);
                return;
            }
            if (!HostFence(arm, ++k, 0, st.spot.at, SpotDecals(st.spot))) return;
        }
    }
    HostEnd(arm, std::to_string(k) + " fence(s) held: every decal at the place bound on the joiner, of the host's class and its value now");
    UE_LOGI("spill-drill: DONE on host fails=%d", g_fails);
}

void LayerJoinClient(const char* arm) {
    if (!ClientUp(arm)) return;
    Row spot;
    if (!ClientPlace(arm, spot) || !ClientAwaitDrainDone(arm)) return;
    ClientArmed();   // the baseline of the host's words, taken after the drain-done: the host's fence begins after this word
    if (ClientLoop(arm, false, &spot)) UE_LOGI("spill-drill: DONE on client fails=%d", g_fails);
}

// ---- mid_join_end, mid_join_born ---------------------------------------------------------------------------------------------

// HOST: the mark at `st.spot` sponged to its end, under the hold.
bool HostSpongesToEnd(const char* arm, const Stage& st) {
    std::string why;
    if (!StageSponge(st.spot, why) || !StrokeUntil(st.spot, [&] { return AtSpot(st.spot).empty(); }, why)) {
        Invalid(arm, why);
        return false;
    }
    return true;
}

void MidJoinEndRun() {
    const char* const arm = "mid_join_end";
    if (!HostUp(arm)) return;
    Stage st;
    if (!HostMarks(arm, 1, st, /*solo=*/true)) return;   // a mark before the join: the joiner's cut holds it
    SayStaged(arm);
    if (!HostMeet()) return;
    SendPlace(st.spot);
    if (!HostSpongesToEnd(arm, st) || !HostRelease()) return;
    HostEndAfterAck(arm, "the mark the host ended during the drain is gone on the joiner: its sweep destroyed it");
}

void MidJoinBornRun() {
    const char* const arm = "mid_join_born";
    if (!HostUp(arm)) return;
    SayStaged(arm);
    if (!HostMeet() || !HostAwaitArmedMarker()) return;
    Stage st;
    if (!HostMarks(arm, 1, st, /*solo=*/true)) return;   // laid under the hold: its word reaches the joiner, its bind never does
    SendPlace(st.spot);
    if (!HostSpongesToEnd(arm, st) || !HostRelease()) return;
    HostEndAfterAck(arm, "the mark the host laid and ended during the drain is gone on the joiner: its sweep destroyed it");
}

// CLIENT of both: after the sweep, the host's ended mark must not stand here.
void MidJoinClient(const char* arm, bool birthIndexHold) {
    if (!ClientUp(arm, birthIndexHold)) return;
    Row spot;
    if (!ClientPlace(arm, spot) || !ClientAwaitDrainDone(arm)) return;
    uint32_t candidates = 0, destroyed = 0;
    GC::SweepEnd end = GC::SweepEnd::Swept;
    if (!AwaitState("this client's sweep (a full scan pass that began after its announce)", kSweepBoundS,
                    [&] { return GC::SweepDone(candidates, destroyed, end); }))
        return;
    // A refused sweep: a drain that could not be measured cannot judge the feature (INVALID); one whose rows do not fit this copy is
    // the lane's own defect (FAIL).
    if (end == GC::SweepEnd::Unmeasured) {
        Invalid(arm, "the sweep was refused because the host's drain could not be measured (see this client's 'grime: no sweep' line)");
        return;
    }
    if (end == GC::SweepEnd::Mismatch) {
        Fail(arm, "the sweep was refused because the drain's rows do not fit this copy (see this client's 'grime: no sweep' or 'bind key "
                  "mismatch' line)");
        return;
    }
    size_t standing = 0;
    OnGameThread([&] { standing = AtSpot(spot).size(); });
    if (standing != 0) {
        Fail(arm, std::to_string(standing) + " decal(s) of " + Narrow(spot.cls) + " stand at the place the host ended; the sweep took " +
                      std::to_string(destroyed) + " of " + std::to_string(candidates) + " candidate(s)");
        return;
    }
    if (destroyed == 0) {
        Invalid(arm, "no decal stands at the place and the sweep destroyed none: it was never the host's ended decal that this client held");
        return;
    }
    UE_LOGI("spill-drill: %s: none stands at the place; the sweep destroyed %u of %u candidate(s)", arm, destroyed, candidates);
    Mark("gt1_ok", "ok");
    UE_LOGI("spill-drill: DONE on client fails=%d", g_fails);
}

}  // namespace

void LayerJoinAHost() { LayerJoinHost("layer_join_a", /*strokeOn=*/false); }
void LayerJoinAClient() { LayerJoinClient("layer_join_a"); }
void LayerJoinBHost() { LayerJoinHost("layer_join_b", /*strokeOn=*/true); }
void LayerJoinBClient() { LayerJoinClient("layer_join_b"); }
void MidJoinEndClient() { MidJoinClient("mid_join_end", /*birthIndexHold=*/false); }
void MidJoinBornClient() { MidJoinClient("mid_join_born", /*birthIndexHold=*/true); }
void MidJoinEndHost() { MidJoinEndRun(); }
void MidJoinBornHost() { MidJoinBornRun(); }

}  // namespace harness::autotest::spill_drill
