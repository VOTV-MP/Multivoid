// coop/dev/mannequin_walker_steps_b.cpp -- see coop/dev/mannequin_walker_steps_b.h.
//
// THE PEERS. Steps 6, 5 and 7 run on walker B, and the order of the marks is the order of the steps:
//   host: hit_go ................. client: hit_done           (6: "ok ..." or "nohit <cm> ...", the host judges which it is)
//   host: loss_go ................ client: left, host: loss_seen   (5: the client leaves; the host hears the target lost)
//   client (second life): rejoin_ready, host: join_expect, client: rejoin_done   (7: the row the client holds for B's key)
// A mark counts only when written since the reader's own start (peer_signal), which is what lets the second life, a new process
// with a new start, read nothing the first life's host wrote before it.

#include "coop/dev/mannequin_walker_steps_b.h"

#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/net/session.h"
#include "coop/creatures/walker_gaze.h"
#include "coop/creatures/walker_gaze_host.h"
#include "coop/creatures/walker_state_client.h"
#include "coop/creatures/walker_target.h"
#include "coop/dev/director/director.h"
#include "coop/dev/mannequin_walker_geometry.h"
#include "coop/dev/mannequin_walker_statue.h"
#include "coop/player/player_hit.h"
#include "coop/player/players_registry.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_ready.h"

#include "ue_wrap/actors/ambient_creature.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <utility>

namespace coop::dev::mannequin_walker_drill::steps_b {
namespace {

namespace AC  = ue_wrap::ambient_creature;
namespace E   = ue_wrap::engine;
namespace PS  = harness::autotest::peer_signal;
namespace R   = ue_wrap::reflection;
namespace V   = ue_wrap::vitals;
namespace WSC = coop::walker_state_client;
namespace WT  = coop::walker_target;
namespace WGH = coop::walker_gaze_host;
using ue_wrap::FVector;

std::atomic<bool> g_waitingForFrame{false};
std::mutex g_frameMutex;
std::condition_variable g_frameChanged;
std::function<bool()> g_frameCondition;

bool AwaitWorldState(int seconds, std::function<bool()> check) {
    std::unique_lock lock(g_frameMutex);
    g_frameCondition = std::move(check);
    g_waitingForFrame.store(true, std::memory_order_release);
    const bool met = g_frameChanged.wait_for(lock, std::chrono::seconds(seconds), [] { return !g_frameCondition; });
    g_waitingForFrame.store(false, std::memory_order_release);
    g_frameCondition = {};
    return met;
}

bool WalkForGaze(const FVector& at) {
    std::shared_ptr<coop::director::BackgroundWalk> walk;
    OnGameThread([&] { walk = coop::director::StartBackgroundWalk(at, 900.f, kWalkDeadlineS); });
    if (!walk) return false;
    if (!AwaitWorldState(kWalkWaitS, [&] { return walk->state.load() != 0; })) {
        coop::director::CancelBackgroundWalk(*walk);
        return false;
    }
    return walk->state.load() == 1;
}

bool ViewMatches(void* walker, bool watching) {
    if (!walker || !R::IsLive(walker)) return false;
    Aim(walker, watching);
    void* const controller = AC::WalkerGazeController(walker);
    return controller && AC::WalkerInView(walker, controller) == watching;
}

// This player's camera held on `copy` until the peer mark `until` appears: a view aimed once drifts over a long hold.
bool WatchUntil(void* copy, const char* until, int seconds) {
    return PS::WaitFor(until, seconds, [&] {
        OnGameThread([&] {
            if (copy && R::IsLive(copy)) Aim(copy, true);
        });
        std::string text;
        return PS::Peek(until, text);
    });
}

bool AfterViewerRelease(void* walker, uint8_t slot, int seconds) {
    if (!AwaitWorldState(seconds, [&] { return !WGH::SeenBy(walker, slot); })) return false;
    uint32_t reads = 0;
    OnGameThread([&] { reads = WGH::GazeReads(walker); });
    return AwaitWorldState(seconds, [&] { return WGH::GazeReads(walker) != reads; });
}

// `stillS`: how long the walker must stand. A check that follows a viewer turning away holds past kSawHoldS: the walker's own
// timer_saw keeps it frozen up to 20 s after the last sight whoever looks, so a shorter stop would prove nothing.
constexpr int kSawHoldS = 25;

bool CheckGazeStop(void* walker, bool hostWatching, int seconds, const char* what, int stillS = 2) {
    using Clock = std::chrono::steady_clock;
    const auto kStillFor = std::chrono::seconds(stillS);
    constexpr float kStillCm = 30.f;
    constexpr float kContinuedCm = 650.f;
    FVector start{}, anchor{};
    bool located = false;
    OnGameThread([&] { located = E::TryGetActorLocation(walker, start); });
    if (!located) return Invalid("the host could not read walker B's position before measuring the stop");

    bool frozen = false;
    bool continued = false;
    bool invalid = false;
    float slideCm = 0.f;
    Clock::time_point stillSince{};
    const bool measured = AwaitWorldState(seconds, [&] {
        if (!R::IsLive(walker) || WT::TargetOf(walker) != kClientSlot || ClientTo(walker) < kApproachEndCm) {
            invalid = true;
            return true;
        }
        FVector at{};
        if (!E::TryGetActorLocation(walker, at)) return false;
        const bool sceneMatches = ViewMatches(walker, hostWatching) && !WGH::SeenBy(walker, kClientSlot);
        const bool viewerMatches = WGH::SeenBy(walker, kObserverSlot) == !hostWatching;
        const bool looking = AC::ReadWalkerLooking(walker);
        const auto now = Clock::now();
        if (stillSince == Clock::time_point{}) {
            if (sceneMatches && viewerMatches && looking) {
                anchor = at;
                stillSince = now;
                return false;
            }
            continued = sceneMatches && !looking && Dist3(at, start) >= kContinuedCm;
            return continued;
        }
        if (!sceneMatches || !viewerMatches) {
            invalid = true;
            return true;
        }
        slideCm = (std::max)(slideCm, Dist3(at, anchor));
        if (!looking || slideCm > kStillCm) return true;
        frozen = now - stillSince >= kStillFor;
        return frozen;
    });
    UE_LOGI("mannequin-drill: step 9 (%s): stopped=%d continued=%d, maximum displacement %.1f cm",
            what, frozen ? 1 : 0, continued ? 1 : 0, slideCm);
    if (!measured || invalid) return Invalid("walker B did not hold the scene conditions for the stop measurement");
    return Check(frozen, "9", what) || Fail("9", what);
}

// Step 6: how long walker B has to reach the client and hit it, and how close to the client it counts as having reached it (a hit
// is an overlap, so a walker farther than this after the bound never got there: that is no measurement).
constexpr int   kHitBoundS = 90;
constexpr float kHitReachCm = 500.f;
constexpr int   kAngerBoundS = 5;   // from the fireDamage call to the walker's flag

// Step 5: how long the host gets, after the client left, to hear the walker's target lost, and how long the client's leaving takes.
constexpr int kLossBoundS = 3;
constexpr int kLeaveBoundS = 15;

// Step 7: the second life from its launch to its world, the most its state row for the walker may take from its own world-ready
// (the row comes with the join, before any later edge could bring one), and the slack of a peer's own wait on the other's mark.
constexpr int kRejoinBoundS = 400;
constexpr int kJoinRowBoundS = 5;
constexpr int kSlackS = 30;

constexpr const char* kRejoinEnv = "VOTVCOOP_MANNEQUIN_DRILL_REJOIN";

// ---- step 6 ----

bool HostHit(void* b) {
    uint8_t target = WT::kNoTarget;
    OnGameThread([&] { target = WT::TargetOf(b); });
    if (target != kClientSlot) return Invalid("walker B does not hunt the client when its hit is awaited");
    // A walker that is not angry never hits (its tick reaches the overlap only when `angry` is set), and its anger comes only from
    // fireDamage: the game's own route is called on the host's walker. An angry walker's `looking` is false, so it does not freeze
    // at the client's shoulder either.
    bool angry = false, read = false, called = false;
    OnGameThread([&] { called = AngerWalker(b); });
    WaitGT("walker B is angry", kAngerBoundS, [&] { return (read = ReadAngry(b, angry)) && angry; }, false);
    if (!called || !angry) {
        char why[200];
        std::snprintf(why, sizeof(why), "walker B did not become angry after fireDamage (call %s, angry flag %s)",
                      called ? "dispatched" : "not dispatched", !read ? "unread" : angry ? "set" : "clear");
        return Invalid(why);
    }
    UE_LOGI("mannequin-drill: step 6: walker B is angry (fireDamage), so its hit on the client can come");
    PS::Mark("hit_go");
    std::string word;
    if (!AwaitClient("hit_done", kHitBoundS + kSlackS, &word)) return false;
    char what[240];
    if (word.rfind("ok", 0) == 0) {
        std::snprintf(what, sizeof(what), "a walker's hit on the client lands on the client (%s)", word.c_str() + 2);
        Check(true, "6", what);
        return true;
    }
    // "nohit <cm> ...": the client waited kHitBoundS and counted none. A walker at the client's shoulder that hit is a hit lost on
    // the way; a walker that never got there is no measurement.
    float cm = -1.f;
    {
        std::istringstream in(word);
        std::string head;
        if (!(in >> head >> cm)) cm = -1.f;
    }
    if (cm >= 0.f && cm < kHitReachCm) {
        std::snprintf(what, sizeof(what), "a walker's hit on the client lands on the client (walker B stood %.0f cm from it for %d s and "
                      "none was counted: %s)", cm, kHitBoundS, word.c_str());
        Check(false, "6", what);
        return Fail("6", what);
    }
    std::snprintf(what, sizeof(what), "walker B did not reach the client within %d s: %.0f cm from it (%s)", kHitBoundS, cm, word.c_str());
    return Invalid(what);
}

bool ClientHit(const std::string& keyB) {
    if (!PS::Await("hit_go", 120)) return false;
    // The view stays away from the copy and the client stands: the walker walks to it, and its hit is the event waited on.
    const uint32_t before = coop::player_hit::AppliedWalkerCount();
    uint32_t hits = before;
    float    health0 = -1.f, lowest = -1.f, cm = -1.f;
    OnGameThread([&] { V::Read(V::Field::Health, &health0); });
    lowest = health0;
    const bool hit = WaitGT("walker B hits this client", kHitBoundS, [&] {
        if (void* c = ByKey(keyB)) {
            Aim(c, false);
            cm = PlayerTo(c);
        }
        float h = -1.f;
        if (V::Read(V::Field::Health, &h) && h >= 0.f) lowest = lowest < 0.f ? h : (std::min)(lowest, h);
        hits = coop::player_hit::AppliedWalkerCount();
        return hits > before && health0 >= 0.f && lowest < health0;
    }, false);
    char word[160];
    if (!hit) {
        std::snprintf(word, sizeof(word), "nohit %.0f hits=%u health=%.0f->%.0f", cm, hits - before, health0, lowest);
        UE_LOGW("mannequin-drill: step 6: no walker hit was counted on this client: %s", word);
        PS::Mark("hit_done", word);
        return true;
    }
    std::snprintf(word, sizeof(word), "ok hits=%u health=%.0f->%.0f", hits - before, health0, lowest);
    UE_LOGI("mannequin-drill: step 6: this client counted the walker's hit: %s", word);
    PS::Mark("hit_done", word);
    return true;
}

// ---- step 5 ----

// The walker's target-lost notices (walker_target::SubscribeTargetChanged, slot kNoTarget), counted for the walker under watch. Only
// OnPeerLeft and the walker's end send that slot: a later read of the players that picks again sends the new target instead, so the
// count tells the leave edge's effect from a re-pick that would hide a missing one.
std::atomic<void*>    g_watched{nullptr};
std::atomic<uint32_t> g_lostNotices{0};
bool                  g_lossSubscribed = false;

void OnTargetChanged(void* walker, uint8_t slot) {
    if (slot == WT::kNoTarget && walker == g_watched.load(std::memory_order_relaxed)) g_lostNotices.fetch_add(1, std::memory_order_relaxed);
}

bool HostLoss(void* b) {
    // The loss is told only by the leave edge: a walker that ended sends the same notice, and a target already chosen again was
    // not lost to the leaver, so either would let the step pass or fail for another reason. The client leaves on the first counted
    // hit, so the walker's punches do not reach it for long.
    bool alive = false;
    uint8_t target = WT::kNoTarget;
    OnGameThread([&] {
        alive = R::IsLive(b);
        target = alive ? WT::TargetOf(b) : WT::kNoTarget;
    });
    if (!alive) return Invalid("walker B ended before the client left: its end would send the target-lost notice");
    if (target != kClientSlot) return Invalid("walker B no longer hunts the client when it leaves: the leave edge has nothing to end");
    OnGameThread([] {
        if (!g_lossSubscribed) {
            g_lossSubscribed = true;
            WT::SubscribeTargetChanged(&OnTargetChanged);
        }
    });
    g_lostNotices.store(0, std::memory_order_relaxed);
    g_watched.store(b, std::memory_order_relaxed);
    PS::Mark("loss_go");
    if (!PS::Await("left", kLeaveBoundS + kSlackS)) return false;
    // The client is gone from the session: the walker that hunted it is told (walker_target::OnPeerLeft).
    const bool lost = PS::WaitFor("walker B's target is lost with the client that left", kLossBoundS,
                                  [] { return g_lostNotices.load(std::memory_order_relaxed) > 0; }, false);
    g_watched.store(nullptr, std::memory_order_relaxed);
    char what[160];
    std::snprintf(what, sizeof(what), "walker B's hunt of the client ends with the client's leaving (told within %d s)", kLossBoundS);
    if (!Check(lost, "5", what)) return Fail("5", what);
    PS::Mark("loss_seen");
    return true;
}

// Leaves as a player's quit does, network first, so the host sees the slot empty at once; the rig restarts this process on the
// marker printed after the host has judged the loss.
bool ClientLeave() {
    if (!PS::Await("loss_go", 120)) return false;
    OnGameThread([] {
        auto& s = harness::session_runtime::Session();
        if (s.running()) coop::net_pump::FleeAfterNativeMenuTravel(s, "mannequin drill: life 1 leaves for the rejoin");
    });
    PS::WaitFor("this life's session stopped", kLeaveBoundS, [] { return !harness::session_runtime::Session().running(); }, false);
    PS::Mark("left");
    if (!PS::Await("loss_seen", kLossBoundS + kSlackS)) return false;
    UE_LOGI("mannequin-drill: REJOIN MARKER this client has left walker B's hunt and is restarted by the rig");
    return true;
}

// ---- step 7 ----

bool HostJoin(void* b, const std::string& keyB, int& clientFails) {
    if (!PS::Await("rejoin_ready", kRejoinBoundS)) return false;
    // The joiner is in its world: its state for B went with its ready edge. What the walker says now is what it said then (nobody
    // is near it, so neither its target nor its `looking` has an edge to move them).
    uint8_t target = WT::kNoTarget;
    bool    looking = false;
    OnGameThread([&] {
        target = WT::TargetOf(b);
        looking = AC::ReadWalkerLooking(b);
    });
    PS::Mark("join_expect", keyB);
    std::string word;
    if (!PS::AwaitText("rejoin_done", word, kJoinRowBoundS + kSlackS)) return false;
    int fails = 0, has = 0, rowTarget = 0, rowLooking = 0;
    std::istringstream in(word);
    if (!(in >> fails >> has >> rowTarget >> rowLooking)) return Invalid("the rejoined client's word for step 7 is not a reading");
    clientFails = fails;
    char what[240];
    if (!has) {
        std::snprintf(what, sizeof(what), "the rejoined client holds a state row for walker B (it holds none; the host's walker: target %d "
                      "looking %d)", target == WT::kNoTarget ? -1 : static_cast<int>(target), looking ? 1 : 0);
        Check(false, "7", what);
        return Fail("7", what);
    }
    const bool same = rowTarget == static_cast<int>(target) && (rowLooking != 0) == looking;
    std::snprintf(what, sizeof(what), "the rejoined client's state row for walker B equals the host's walker (row: target %d looking %d; "
                  "host: target %d looking %d)", rowTarget == 0xFF ? -1 : rowTarget, rowLooking, target == WT::kNoTarget ? -1 : static_cast<int>(target),
                  looking ? 1 : 0);
    if (!Check(same, "7", what)) return Fail("7", what);
    return true;
}

}  // namespace

void TickGazeWait() {
    if (!g_waitingForFrame.load(std::memory_order_acquire)) return;
    std::lock_guard lock(g_frameMutex);
    if (g_frameCondition && g_frameCondition()) {
        g_frameCondition = {};
        g_frameChanged.notify_one();
    }
}

bool StageGaze(void* walker, const std::string& key) {
    if (!PS::Await("gaze_observer_ready", 240)) return false;
    // Step 4's client stops at its first sight of the copy, which can lie past the walker's range, so the walker may have let it
    // go: it steps in, and B hunts it again before the others are placed beside it.
    PS::Mark("gaze_target_close");
    if (!PS::Await("gaze_target_closed", kWalkWaitS + 30)) return false;
    if (!AwaitWorldState(30, [&] { return WT::TargetOf(walker) == kClientSlot; }))
        return Invalid("walker B does not hunt its target again after it stepped in");
    FVector at{};
    bool located = false;
    OnGameThread([&] {
        if (void* target = WT::ClientBody(kClientSlot)) located = E::TryGetActorLocation(target, at);
    });
    if (!located) return Invalid("the target's position is unavailable for gaze staging");
    char spot[96];
    std::snprintf(spot, sizeof(spot), "%.1f %.1f %.1f", at.X, at.Y, at.Z);
    PS::Mark("gaze_stage", key + " " + spot);
    if (!WalkForGaze(at)) return Invalid("the host did not reach the gaze staging point");
    if (!AwaitWorldState(20, [&] { return ViewMatches(walker, false); }))
        return Invalid("walker B did not leave the host's view");
    if (!PS::Await("gaze_observer_staged", kWalkWaitS + 30)) return false;
    return AfterViewerRelease(walker, kObserverSlot, 20) || Invalid("the observer's view did not clear after staging");
}

bool HostGaze(void* walker) {
    constexpr int kViewSec = 20;
    constexpr int kReleaseSec = 35;
    const auto targetHeld = [&] { return WT::TargetOf(walker) == kClientSlot; };
    FVector start{};
    bool ready = false;
    OnGameThread([&] {
        ready = targetHeld() && ClientTo(walker) >= kApproachEndCm && ViewMatches(walker, false);
    });
    if (!ready) return Invalid("walker B is outside the conditions for the observer gaze check");
    // The first stop starts from a walking walker: a sight in the staging (the target's step-in) holds it by its own timer.
    if (!AwaitWorldState(kReleaseSec, [&] { return !AC::ReadWalkerLooking(walker); }))
        return Invalid("walker B did not walk again after the step 9 staging");
    PS::Mark("gaze_observer_aim");
    if (!PS::Await("gaze_observer_sees", kViewSec + 10)) return false;
    if (!CheckGazeStop(walker, false, kViewSec, "walker B freezes for a client other than its target")) return false;

    PS::Mark("gaze_target_aim");
    if (!PS::Await("gaze_target_sees", kViewSec + 10)) return false;
    if (!AwaitWorldState(kViewSec, [&] {
            return WGH::SeenBy(walker, kObserverSlot) && WGH::SeenBy(walker, kClientSlot) && AC::ReadWalkerLooking(walker);
        })) return Invalid("both client views did not reach walker B");
    PS::Mark("gaze_target_away");
    if (!PS::Await("gaze_target_clear", kViewSec + 10)) return false;
    if (!AfterViewerRelease(walker, kClientSlot, kViewSec)) return Invalid("walker B did not read the target's release");
    const char* const overlapWhat = "walker B stays frozen when one of its two client viewers turns away";
    if (!CheckGazeStop(walker, false, kViewSec + kSawHoldS, overlapWhat, kSawHoldS)) return false;

    // The host's own walker is not drawn as far out as a client's copy (measured: frustum=1 rendered=0 at 148 m, where the
    // clients' copies were in view at 150-190 m): the host closes in until it is seen, never within kApproachEndCm.
    float closeCm = -1.f;
    bool  closeSeen = false;
    CloseUntilSeen([walker] { return R::IsLive(walker) ? walker : nullptr; }, &InViewReportingParts, 90, closeCm, closeSeen);
    UE_LOGI("mannequin-drill: step 9: the host closed in to %.0f cm of walker B: in view=%d", closeCm, closeSeen ? 1 : 0);
    if (!AwaitWorldState(kViewSec, [&] { return ViewMatches(walker, true); })) {
        std::string parts;
        float cm = -1.f;
        OnGameThread([&] {
            parts = ViewPartsOf(walker);
            cm = PlayerTo(walker);
        });
        UE_LOGI("mannequin-drill: step 9: walker B, %.0f cm from the host, not in its view: %s", cm, parts.c_str());
        return Invalid("walker B did not enter the host's view");
    }
    PS::Mark("gaze_observer_away");
    if (!PS::Await("gaze_observer_clear", kViewSec + 10)) return false;
    if (!AfterViewerRelease(walker, kObserverSlot, kViewSec)) return Invalid("walker B did not read the observer's release");
    const char* const hostWhat = "the host alone keeps walker B frozen while it targets a client";
    if (!CheckGazeStop(walker, true, kViewSec + kSawHoldS, hostWhat, kSawHoldS)) return false;

    bool released = false;
    OnGameThread([&] { E::TryGetActorLocation(walker, start); Aim(walker, false); });
    if (!AwaitWorldState(kReleaseSec, [&] {
            FVector at{};
            if (!R::IsLive(walker) || !targetHeld()) return true;
            released = ViewMatches(walker, false) && !AC::ReadWalkerLooking(walker) &&
                       E::TryGetActorLocation(walker, at) && Dist3(at, start) >= 60.f;
            return released;
        }) || !released) return Invalid("walker B did not resume its pursuit after the final viewer turned away");
    return Check(true, "9", "walker B resumes pursuit after the final viewer turns away");
}

void RunObserver() {
    if (!AwaitWorldState(240, [] { return coop::net_pump::HasAnnouncedWorldReady(); })) {
        Invalid("the gaze observer did not become world-ready");
        return;
    }
    coop::rig_ready::Say("mannequin_observer");
    // It joined beside the host, which may stand at the bed anchor in some walker's range: it waits at the KPP gate, out of every
    // spawn point's range, so walker B never takes it.
    const FVector kpp{ue_wrap::profile::name::kKPPSpawnX, ue_wrap::profile::name::kKPPSpawnY, ue_wrap::profile::name::kKPPSpawnZ};
    if (!WalkTo(kpp, 1500.f, "the observer to the KPP gate")) {
        Invalid("the observer's walk to the KPP gate did not arrive");
        return;
    }
    PS::Mark("gaze_observer_ready");
    std::string stage;
    if (!PS::AwaitText("gaze_stage", stage, 2 * kWalkWaitS + 240)) return;
    std::istringstream in(stage);
    std::string key;
    FVector at{};
    if (!(in >> key >> at.X >> at.Y >> at.Z) || !WalkForGaze(at)) {
        Invalid("the observer did not reach the gaze staging point");
        return;
    }
    void* copy = nullptr;
    OnGameThread([&] { copy = ByKey(key); });
    if (!AwaitWorldState(20, [&] { return ViewMatches(copy, false); })) {
        Invalid("walker B did not leave the observer's view during staging");
        return;
    }
    PS::Mark("gaze_observer_staged");
    if (!PS::Await("gaze_observer_aim", kWalkWaitS + 90)) return;
    if (!AwaitWorldState(20, [&] {
            return ViewMatches(copy, true) && PlayerTo(copy) <= coop::walker_gaze::kWalkerGazeReachCm;
        })) {
        Invalid("walker B did not enter the observer's view within reporting distance");
        return;
    }
    PS::Mark("gaze_observer_sees");
    if (!WatchUntil(copy, "gaze_observer_away", 240)) return;
    if (!AwaitWorldState(20, [&] { return ViewMatches(copy, false); })) {
        Invalid("walker B did not leave the observer's view");
        return;
    }
    PS::Mark("gaze_observer_clear");
}

bool HostB(void* b, const std::string& keyB, int& clientFails) {
    return HostHit(b) && HostLoss(b) && HostJoin(b, keyB, clientFails) && statue::Host();
}

// Step 9's staging: this client walks toward walker B's copy, from where it stands, until it is within kGazeStageCm (in the
// walker's range with a margin), its view turned away at the end.
constexpr float kGazeStageCm = 15000.f;
constexpr int   kGazeStageS = 120;

static bool ClientStepIn(const std::string& keyB) {
    using Clock = std::chrono::steady_clock;
    const auto end = Clock::now() + std::chrono::seconds(kGazeStageS);
    float cm = -1.f;
    OnGameThread([&] { cm = PlayerTo(ByKey(keyB)); });
    while (cm > kGazeStageCm && Clock::now() < end) {
        FVector to{};
        bool    have = false;
        OnGameThread([&] {
            if (void* c = ByKey(keyB)) have = E::TryGetActorLocation(c, to);
        });
        if (!have) break;
        std::shared_ptr<coop::director::BackgroundWalk> walk;
        OnGameThread([&] { walk = coop::director::StartBackgroundWalk(to, kApproachEndCm, kWalkDeadlineS, false, nullptr, false, true); });
        if (!walk) break;
        AwaitWorldState(kGazeStageS, [&] {
            cm = PlayerTo(ByKey(keyB));
            return (cm >= 0.f && cm <= kGazeStageCm) || walk->state.load() != 0 || Clock::now() >= end;
        });
        coop::director::CancelBackgroundWalk(*walk);
        PS::WaitFor("the step-in walk lets go", kHuntGraceS, [&] { return walk->state.load() != 0; }, false);
    }
    UE_LOGI("mannequin-drill: step 9 staging: this client stands %.0f cm from walker B's copy", cm);
    if (cm < 0.f || cm > kGazeStageCm) return Invalid("this client did not step within the walker's range for step 9");
    void* copy = nullptr;
    OnGameThread([&] { copy = ByKey(keyB); });
    if (!AwaitWorldState(20, [&] { return ViewMatches(copy, false); }))
        return Invalid("walker B did not leave the target's view after the step-in");
    PS::Mark("gaze_target_closed");
    return true;
}

bool ClientB(const std::string& keyB) {
    if (!PS::Await("gaze_target_close", kWalkWaitS + 120)) return false;
    if (!ClientStepIn(keyB)) return false;
    if (!PS::Await("gaze_target_aim", kWalkWaitS + 120)) return false;   // the host stages step 9 first
    void* copy = nullptr;
    OnGameThread([&] { copy = ByKey(keyB); });
    if (!AwaitWorldState(20, [&] { return ViewMatches(copy, true); }))
        return Invalid("walker B did not re-enter the target's view");
    PS::Mark("gaze_target_sees");
    if (!WatchUntil(copy, "gaze_target_away", 60)) return false;
    if (!AwaitWorldState(20, [&] { return ViewMatches(copy, false); }))
        return Invalid("walker B did not leave the target's view");
    PS::Mark("gaze_target_clear");
    return ClientHit(keyB) && ClientLeave();
}

bool IsRejoinedLife() { return coop::config::ReadEnv(kRejoinEnv) == "1"; }

// The client's second life: a new process, a new load, and the host's state for B sent at its ready edge. It reads the row it holds
// for B's key (the host names the key at its mark) and reports it; the host judges. The row must be there within kJoinRowBoundS of
// this life's own world-ready, which is before any later edge of the walker could have brought one: a row that only came later
// would hide a join that sent none.
void RunRejoin() {
    if (!WaitGT("this rejoined client's world", 240, [] {
            return coop::players::Registry::Get().Local() && coop::net_pump::HasAnnouncedWorldReady();
        }))
        return;
    const auto worldReady = std::chrono::steady_clock::now();
    const auto sinceWorld = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - worldReady).count(); };
    PS::Mark("rejoin_ready");
    std::string key;
    if (!PS::AwaitText("join_expect", key, kSlackS)) return;
    if (sinceWorld() >= kJoinRowBoundS) {
        Invalid("the host's mark for step 7 came too late to judge the joiner's state row against its bound");
        return;
    }
    uint8_t target = 0xFF;
    bool    looking = false;
    bool    has = false;
    PS::WaitFor("the joiner holds a state row for walker B", kJoinRowBoundS + 1, [&] {
        OnGameThread([&] { has = WSC::RowOf(Widen(key), target, looking); });
        return has || sinceWorld() >= kJoinRowBoundS;
    }, false);
    UE_LOGI("mannequin-drill: REJOIN: this client's state row for walker '%s': %s, target %d looking %d", key.c_str(), has ? "held" : "none",
            target == 0xFF ? -1 : static_cast<int>(target), looking ? 1 : 0);
    char word[64];
    std::snprintf(word, sizeof(word), "%d %d %d %d", FailCount(), has ? 1 : 0, static_cast<int>(target), looking ? 1 : 0);
    PS::Mark("rejoin_done", word);
    statue::Client();   // step 8, on the rejoined client: the host judges it, so a failure is its word and not this return
    UE_LOGI("mannequin-drill: REJOIN DONE fails=%d", FailCount());
}

}  // namespace coop::dev::mannequin_walker_drill::steps_b
