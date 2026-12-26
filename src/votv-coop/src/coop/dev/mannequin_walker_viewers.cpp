// coop/dev/mannequin_walker_viewers.cpp -- see coop/dev/mannequin_walker_viewers.h.
//
// THE ORDER OF THE MARKS. observer: gaze_observer_ready; host: gaze_target_close; client: gaze_target_closed; host: gaze_stage
// (B's key and the spot); observer: gaze_observer_staged; host: gaze_observer_aim; observer: gaze_observer_sees; host:
// gaze_target_aim; client: gaze_target_sees; host: gaze_target_away; client: gaze_target_clear; host: gaze_observer_away;
// observer: gaze_observer_clear; host: gaze_over; observer: gaze_observer_home.

#include "coop/dev/mannequin_walker_viewers.h"

#include "harness/autotest/peer_signal.h"

#include "coop/creatures/walker_gaze_host.h"
#include "coop/creatures/walker_target.h"
#include "coop/dev/director/director.h"
#include "coop/dev/mannequin_walker_geometry.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/actors/ambient_creature.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <sstream>
#include <string>

namespace coop::dev::mannequin_walker_drill::viewers {
namespace {

namespace AC  = ue_wrap::ambient_creature;
namespace DIR = coop::director;
namespace E   = ue_wrap::engine;
namespace GT  = ue_wrap::game_thread;
namespace PS  = harness::autotest::peer_signal;
namespace R   = ue_wrap::reflection;
namespace WGH = coop::walker_gaze_host;
namespace WT  = coop::walker_target;
using ue_wrap::FVector;

constexpr float kSpotReachCm = 900.f;       // a walk to the staging spot, beside the target
constexpr float kStepInCm = 15000.f;        // the target's step-in ends within this of walker B: in its range, with a margin
constexpr int   kStepInS = 120;
constexpr int   kViewS = 20;                // a view to turn and a word to reach the host
constexpr int   kReleaseS = 35;             // the walker's own timer_saw lets go within 20 s
constexpr int   kSawHoldS = 25;             // a stop held this long outlasts that timer
constexpr int   kFirstHoldS = 2;            // a stop of a walker that no timer holds
constexpr float kKppReachCm = 1500.f;
constexpr float kPollStillCm = 2.f;          // a walker that moved less since the last reading stands still
constexpr float kStillCm = 30.f;
constexpr float kContinuedCm = 650.f;       // walked this far with the viewer's word on the host: it did not stop
constexpr float kResumedCm = 60.f;

// Turns this player's view on `walker` or away from it, and whether the walker's own view test says the same. Game thread.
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

// Until the host holds no look of `slot` on walker `b`, and two more game-thread ticks have passed: the walker reads its gaze in
// every tick, so by then it has read without that look.
bool AfterViewerRelease(void* b, uint8_t slot) {
    unsigned long long releasedAt = 0;
    return WaitGT("walker B reads its gaze without the viewer that turned away", kViewS, [&] {
        if (WGH::SeenBy(b, slot)) {
            releasedAt = 0;
            return false;
        }
        const unsigned long long frame = GT::FrameSerial();
        if (releasedAt == 0) releasedAt = frame;
        return frame >= releasedAt + 2;
    }, false);
}

// A stop of walker `b` while the one viewer named holds it: the observer, or the host when `hostWatching`; the target's look is
// off it. PASS when the walker stood `stillS` with `looking` set, counted from the first reading it no longer moved in (a freeze
// in a jump slides out); FAIL when it moved on kContinuedCm with that word on the host, or moved after it had stopped. A scene
// that does not hold, or the bound, is an INVALID.
bool CheckStop(void* b, bool hostWatching, int seconds, const char* what, int stillS) {
    using Clock = std::chrono::steady_clock;
    FVector from{}, last{}, anchor{};
    bool    haveFrom = false, stood = false, frozen = false, broken = false;
    float   slideCm = 0.f;
    Clock::time_point since{};
    const bool done = WaitGT(what, seconds, [&] {
        if (!R::IsLive(b) || WT::TargetOf(b) != kClientSlot || ClientTo(b) < kApproachEndCm) {
            broken = true;
            return true;
        }
        FVector at{};
        if (!E::TryGetActorLocation(b, at)) return false;
        const bool scene = ViewMatches(b, hostWatching) && !WGH::SeenBy(b, kClientSlot) &&
                           WGH::SeenBy(b, kObserverSlot) == !hostWatching;
        const bool looking = AC::ReadWalkerLooking(b);
        if (!stood) {
            if (!scene) return false;
            if (looking && haveFrom && Dist3(at, last) <= kPollStillCm) {
                anchor = at;
                since = Clock::now();
                stood = true;
                return false;
            }
            if (!haveFrom) from = at;
            haveFrom = true;
            last = at;
            return Dist3(at, from) >= kContinuedCm;
        }
        if (!scene) {
            broken = true;
            return true;
        }
        slideCm = (std::max)(slideCm, Dist3(at, anchor));
        if (!looking || slideCm > kStillCm) return true;
        frozen = Clock::now() - since >= std::chrono::seconds(stillS);
        return frozen;
    }, false);
    UE_LOGI("mannequin-drill: step 9 (%s): held=%d stopped at all=%d, moved %.0f cm from where it stopped", what, frozen ? 1 : 0,
            stood ? 1 : 0, slideCm);
    if (!done || broken) return Invalid("walker B did not hold the scene's conditions for the stop measurement");
    if (!Check(frozen, "9", what)) return Fail("9", what);
    return true;
}

// The hunted client walks toward walker B's copy, from where it stands, until it is within kStepInCm, and turns its view away.
bool StepIn(const std::string& keyB) {
    using Clock = std::chrono::steady_clock;
    const Clock::time_point end = Clock::now() + std::chrono::seconds(kStepInS);
    float cm = -1.f;
    OnGameThread([&] { cm = PlayerTo(ByKey(keyB)); });
    while (cm > kStepInCm && Clock::now() < end) {
        FVector to{};
        bool    have = false;
        OnGameThread([&] {
            if (void* c = ByKey(keyB)) have = E::TryGetActorLocation(c, to);
        });
        if (!have) break;
        std::shared_ptr<DIR::BackgroundWalk> walk;
        // From here, never staged: a stand placed near the walker would skip the crossing of its range this walk is for.
        OnGameThread([&] { walk = DIR::StartBackgroundWalk(to, kApproachEndCm, kWalkDeadlineS, false, nullptr, false, true); });
        WaitGT("the step-in walk closes in on walker B", kStepInS, [&] {
            cm = PlayerTo(ByKey(keyB));
            return (cm >= 0.f && cm <= kStepInCm) || walk->state.load() != 0;
        }, false);
        DIR::CancelBackgroundWalk(*walk);
        PS::WaitFor("the step-in walk lets go", kHuntGraceS, [&] { return walk->state.load() != 0; }, false);
    }
    UE_LOGI("mannequin-drill: step 9 staging: this client stands %.0f cm from walker B's copy", cm);
    if (cm < 0.f || cm > kStepInCm) return Invalid("this client did not step within walker B's range for step 9");
    void* copy = nullptr;
    OnGameThread([&] { copy = ByKey(keyB); });
    if (!WaitGT("walker B's copy leaves this view after the step-in", kViewS, [&] { return ViewMatches(copy, false); }, false))
        return Invalid("walker B did not leave the target's view after the step-in");
    return true;
}

// The host's staging: the target steps in, B hunts it again, and the host and the observer walk beside it, their views away.
// Step 4's client stops at its first sight of the copy, which can lie past the walker's range, so the walker may have let it go.
bool Stage(void* b, const std::string& keyB) {
    PS::Mark("gaze_target_close");
    if (!PS::Await("gaze_target_closed", kWalkWaitS + 30)) return false;
    if (!WaitGT("walker B hunts its target again", 30, [&] { return WT::TargetOf(b) == kClientSlot; }, false))
        return Invalid("walker B does not hunt its target again after it stepped in");
    FVector at{};
    bool    located = false;
    OnGameThread([&] {
        if (void* target = WT::ClientBody(kClientSlot)) located = E::TryGetActorLocation(target, at);
    });
    if (!located) return Invalid("the target's position is unavailable for the gaze staging");
    char spot[96];
    std::snprintf(spot, sizeof(spot), "%.1f %.1f %.1f", at.X, at.Y, at.Z);
    PS::Mark("gaze_stage", keyB + " " + spot);
    if (!WalkTo(at, kSpotReachCm, "the host to the gaze staging point"))
        return Invalid("the host did not reach the gaze staging point");
    if (!WaitGT("walker B leaves the host's view", kViewS, [&] { return ViewMatches(b, false); }, false))
        return Invalid("walker B did not leave the host's view");
    if (!PS::Await("gaze_observer_staged", kWalkWaitS + 30)) return false;
    return AfterViewerRelease(b, kObserverSlot) || Invalid("the observer's view did not clear after the staging");
}

FVector KppGate() {
    return {ue_wrap::profile::name::kKPPSpawnX, ue_wrap::profile::name::kKPPSpawnY, ue_wrap::profile::name::kKPPSpawnZ};
}

// Everyone looks away: walker B walks again. Then the host and the observer go back to the KPP gate, out of its range: the next
// steps anger it, and it would hunt whoever it finds beside it once its target leaves.
bool ReleaseAndLeave(void* b) {
    FVector start{};
    bool    released = false;
    OnGameThread([&] {
        E::TryGetActorLocation(b, start);
        Aim(b, false);
    });
    WaitGT("walker B walks once no one looks", kReleaseS, [&] {
        if (!R::IsLive(b) || WT::TargetOf(b) != kClientSlot) return true;
        FVector at{};
        released = ViewMatches(b, false) && !AC::ReadWalkerLooking(b) && E::TryGetActorLocation(b, at) &&
                   Dist3(at, start) >= kResumedCm;
        return released;
    }, false);
    if (!released) return Invalid("walker B did not resume its pursuit after the final viewer turned away");
    Check(true, "9", "walker B resumes pursuit after the final viewer turns away");
    PS::Mark("gaze_over");
    if (!WalkTo(KppGate(), kKppReachCm, "the host back to the KPP gate"))
        return Invalid("the host did not get back to the KPP gate after step 9");
    return PS::Await("gaze_observer_home", kWalkWaitS + 30);
}

}  // namespace

bool Host(void* b, const std::string& keyB) {
    if (!Stage(b, keyB)) return false;
    bool ready = false;
    OnGameThread([&] { ready = WT::TargetOf(b) == kClientSlot && ClientTo(b) >= kApproachEndCm && ViewMatches(b, false); });
    if (!ready) return Invalid("walker B is outside the conditions for the observer's gaze check");
    // The first stop starts from a walking walker: a sight in the staging holds it by its own timer.
    if (!WaitGT("walker B walks again after the staging", kReleaseS, [&] {
            return ViewMatches(b, false) && !AC::ReadWalkerLooking(b);
        }, false))
        return Invalid("walker B did not walk again after the step 9 staging");
    PS::Mark("gaze_observer_aim");
    if (!PS::Await("gaze_observer_sees", kViewS + 10)) return false;
    if (!CheckStop(b, false, kViewS, "walker B freezes for a client other than its target", kFirstHoldS)) return false;

    PS::Mark("gaze_target_aim");
    if (!PS::Await("gaze_target_sees", kViewS + 10)) return false;
    if (!WaitGT("both clients' looks hold walker B", kViewS, [&] {
            return WGH::SeenBy(b, kObserverSlot) && WGH::SeenBy(b, kClientSlot) && AC::ReadWalkerLooking(b);
        }, false))
        return Invalid("both clients' views did not reach walker B");
    PS::Mark("gaze_target_away");
    if (!PS::Await("gaze_target_clear", kViewS + 10)) return false;
    if (!AfterViewerRelease(b, kClientSlot)) return Invalid("walker B did not read the target's release");
    if (!CheckStop(b, false, kViewS + kSawHoldS, "walker B stays frozen when one of its two client viewers turns away", kSawHoldS))
        return false;

    // The host's walker is not drawn as far out as a client's copy (measured: frustum=1 rendered=0 at 148 m, where the clients'
    // copies were in view at 150-190 m): the host closes in until it is seen, never within kApproachEndCm.
    float closeCm = -1.f;
    bool  closeSeen = false;
    CloseUntilSeen([b] { return R::IsLive(b) ? b : nullptr; }, &InViewReportingParts, 90, closeCm, closeSeen);
    UE_LOGI("mannequin-drill: step 9: the host closed in to %.0f cm of walker B: in view=%d", closeCm, closeSeen ? 1 : 0);
    if (!WaitGT("walker B in the host's view", kViewS, [&] { return ViewMatches(b, true); }, false)) {
        std::string parts;
        float       cm = -1.f;
        OnGameThread([&] {
            parts = ViewPartsOf(b);
            cm = PlayerTo(b);
        });
        UE_LOGI("mannequin-drill: step 9: walker B, %.0f cm from the host, not in its view: %s", cm, parts.c_str());
        return Invalid("walker B did not enter the host's view");
    }
    PS::Mark("gaze_observer_away");
    if (!PS::Await("gaze_observer_clear", kViewS + 10)) return false;
    if (!AfterViewerRelease(b, kObserverSlot)) return Invalid("walker B did not read the observer's release");
    if (!CheckStop(b, true, kViewS + kSawHoldS, "the host alone keeps walker B frozen while it targets a client", kSawHoldS))
        return false;
    return ReleaseAndLeave(b);
}

bool Client(const std::string& keyB) {
    if (!PS::Await("gaze_target_close", kWalkWaitS + 120)) return false;
    if (!StepIn(keyB)) return false;
    PS::Mark("gaze_target_closed");
    if (!PS::Await("gaze_target_aim", kWalkWaitS + 120)) return false;   // the host stages step 9 first
    void* copy = nullptr;
    OnGameThread([&] { copy = ByKey(keyB); });
    if (!WaitGT("walker B's copy in this view again", kViewS, [&] { return ViewMatches(copy, true); }, false))
        return Invalid("walker B did not re-enter the target's view");
    PS::Mark("gaze_target_sees");
    if (!WatchUntil(copy, "gaze_target_away", 60)) return false;
    if (!WaitGT("walker B's copy leaves this view", kViewS, [&] { return ViewMatches(copy, false); }, false))
        return Invalid("walker B did not leave the target's view");
    PS::Mark("gaze_target_clear");
    return true;
}

void RunObserver() {
    if (!WaitGT("the observer's world", 240, [] { return coop::net_pump::HasAnnouncedWorldReady(); })) return;
    // It joined beside the host, which may stand in some walker's range: it waits at the KPP gate, out of every spawn point's
    // range, so walker B never takes it.
    if (!WalkTo(KppGate(), kKppReachCm, "the observer to the KPP gate")) {
        Invalid("the observer's walk to the KPP gate did not arrive");
        return;
    }
    PS::Mark("gaze_observer_ready");
    std::string stage;
    if (!PS::AwaitText("gaze_stage", stage, 2 * kWalkWaitS + 240)) return;
    std::istringstream in(stage);
    std::string key;
    FVector     at{};
    if (!(in >> key >> at.X >> at.Y >> at.Z) || !WalkTo(at, kSpotReachCm, "the observer to the gaze staging point")) {
        Invalid("the observer did not reach the gaze staging point");
        return;
    }
    void* copy = nullptr;
    OnGameThread([&] { copy = ByKey(key); });
    if (!WaitGT("walker B's copy leaves the observer's view", kViewS, [&] { return ViewMatches(copy, false); }, false)) {
        Invalid("walker B did not leave the observer's view during the staging");
        return;
    }
    PS::Mark("gaze_observer_staged");
    if (!PS::Await("gaze_observer_aim", kWalkWaitS + 90)) return;
    if (!WaitGT("walker B's copy in the observer's view", kViewS, [&] {
            return ViewMatches(copy, true) && PlayerTo(copy) <= WGH::kWalkerGazeReachCm;
        }, false)) {
        Invalid("walker B did not enter the observer's view within the reach");
        return;
    }
    PS::Mark("gaze_observer_sees");
    if (!WatchUntil(copy, "gaze_observer_away", 240)) return;
    if (!WaitGT("walker B's copy leaves the observer's view", kViewS, [&] { return ViewMatches(copy, false); }, false)) {
        Invalid("walker B did not leave the observer's view");
        return;
    }
    PS::Mark("gaze_observer_clear");
    if (!PS::Await("gaze_over", 120)) return;
    if (!WalkTo(KppGate(), kKppReachCm, "the observer back to the KPP gate")) {
        Invalid("the observer did not get back to the KPP gate after step 9");
        return;
    }
    PS::Mark("gaze_observer_home");
    UE_LOGI("mannequin-drill: DONE on the observer");
}

}  // namespace coop::dev::mannequin_walker_drill::viewers
