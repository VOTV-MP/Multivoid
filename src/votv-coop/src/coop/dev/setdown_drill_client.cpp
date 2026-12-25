// coop/dev/setdown_drill_client.cpp -- the client's half of the set-down drill; see coop/dev/setdown_drill.h.
//
// After the host's ready line, find its own copy of the prop, then for each case: let the copy be free and still, walk to it,
// in press walk straight into it until the capsule stands against it, take it by the use key, say the case's name once the
// held prop lies still, let go, do the case's move (clear steps back; press walks into it until the host's stand line), say
// how it ended, and step back. A heavy prop is dragged, not carried, so nothing lifts or lowers it. The director blocks, so
// a walk runs on a worker. With setdown_held it goes as clear up to the still held prop, says so and keeps holding it.

#include "setdown_drill_detail.h"

#include "coop/dev/director/aimed_grab.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_ground.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_drive_stream.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

namespace coop::dev::setdown_drill::detail::client {
namespace {

namespace D  = coop::director;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace DC = coop::dev::drill_chat;
namespace DG = coop::dev::drill_ground;
using ue_wrap::FVector;

constexpr float kGrabReachCm   = 150.f;   // the use key's trace takes the prop from here
constexpr float kBackCm        = 150.f;
constexpr float kPastCm        = 100.f;   // a walk into the prop ends past its centre by this, so it never arrives
constexpr float kReachCm       = 25.f;    // the director's stop distance on a straight walk
constexpr int   kWalkDeadlineS = 300;     // a walk from a New Game start to the prop
constexpr int   kBackDeadlineS = 5;       // and the step back: below the director's 8 s stuck watch, which would teleport
constexpr int   kPushPieceS    = 2;       // the walk into the prop is pieces of this: no stuck answer of the walk's runs in one
constexpr int   kHandTicks     = 30;      // the held prop lies still this long before the case is said
constexpr int   kApproaches    = 3;       // press: the walks into the free prop before the guest never stood against it
constexpr float kLetGoCm       = 20.f;    // press: a let-go farther from the capsule than this measures nothing

enum class Step { WaitJoin, WaitReady, Find, WaitStill, Walk, Approach, Stand, Grab, Hold, Echo, Watch, Leave, StepBack, Done };

// One case on this peer, from its set-down.
struct Run {
    uint64_t t0 = 0, lastTickMs = 0, parkedMs = 0, freeSinceMs = 0;
    bool sawParked = false;
    bool standing = false;      // press: the host's stand line came
};

Step g_step = Step::WaitJoin;
int  g_case = 0;
bool g_armed = false;
FVector g_spot{};
std::wstring g_cls;          // the prop's class, from the host's ready line
uint64_t g_stepMs = 0;
int  g_findTicks = 0;
int  g_approaches = 0;       // press: the walks into the free prop so far
ue_wrap::CachedObjRef g_prop;
DG::Settle g_rest;
std::unique_ptr<D::AimedGrab> g_grab;
std::shared_ptr<D::BackgroundWalk> g_walk;
Run g_run;

void Next(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}
bool Expired(uint64_t boundMs) { return ::GetTickCount64() - g_stepMs > boundMs; }

Case Now() { return static_cast<Case>(g_case); }

bool WalkRunning() { return g_walk && g_walk->state.load() == 0; }

// The centre of the prop's colliding bounds.
bool Centre(void* prop, FVector& centre) {
    FVector extent{};
    return prop && E::GetActorBounds(prop, /*onlyColliding=*/true, centre, extent);
}

// The gap between this pawn's capsule and the prop's collision, measured as the host measures it; false when a read failed.
bool ReadGap(void* player, void* prop, float& gapCm) {
    FVector centre{};
    if (!Centre(prop, centre)) return false;
    const float dist = DistanceAtPropHeight(player, prop, centre.Z);
    if (dist < 0.f) return false;
    gapCm = dist - E::GetActorCharacterRadius(player);
    return true;
}

// A straight walk of this pawn on the flat line between the prop and it: to kBackCm farther from the prop, or with `into`
// through it to kPastCm past its centre.
bool StartStraight(void* player, void* prop, bool into) {
    FVector me{}, c{};
    if (!E::TryGetActorLocation(player, me) || !Centre(prop, c)) {
        Invalid('C', "the pawn or the copy could not be read for a walk of case %s", CaseName(g_case));
        return false;
    }
    const float dx = into ? c.X - me.X : me.X - c.X, dy = into ? c.Y - me.Y : me.Y - c.Y;
    const float len = std::hypot(dx, dy);
    if (len < 1.f) { Invalid('C', "this pawn stands on the copy in case %s", CaseName(g_case)); return false; }
    const FVector from = into ? c : me;
    const float onward = into ? kPastCm : kBackCm;
    const FVector goal{from.X + dx / len * onward, from.Y + dy / len * onward, me.Z};
    g_walk = D::StartBackgroundWalk(goal, kReachCm, into ? kPushPieceS : kBackDeadlineS, /*carry=*/false, prop,
                                    /*straight=*/true);
    return true;
}

void StepFind(void* player) {
    if (++g_findTicks % 30 != 1) return;   // a walk of the object array a few times a second at most
    FVector me{};
    if (!E::TryGetActorLocation(player, me)) return;
    void* prop = DG::NearestOf(g_cls.c_str(), g_spot, kFindCm);
    if (!prop) {
        Wait('C', "this client's copy of the spawned '%ls' to arrive", g_cls.c_str());
        if (Expired(kBindBoundMs)) Invalid('C', "this client's copy of the '%ls' was not found", g_cls.c_str());
        return;
    }
    g_prop.Set(prop);
    FVector at{};
    E::TryGetActorLocation(prop, at);
    UE_LOGI("[SETDOWN-DRILL] [C] found the '%ls' %.0f cm from this pawn", g_cls.c_str(), DG::Dist(at, me));
    DG::Restart(g_rest);
    Next(Step::WaitStill);
}

// The copy free and still, then the walk to it.
void StepWaitStill(void* prop) {
    FVector at{}, c{};
    if (!E::TryGetActorLocation(prop, at)) { Invalid('C', "the copy could not be read before case %s", CaseName(g_case)); return; }
    const bool parked = coop::prop_drive_stream::IsParked(prop);
    if (!DG::Stable(g_rest, at, !parked && DG::Quiet(prop))) {
        Wait('C', "the copy to be free and still before case %s (parked %d)", CaseName(g_case), parked ? 1 : 0);
        if (Expired(kBindBoundMs)) Invalid('C', "the copy was never free and still before case %s", CaseName(g_case));
        return;
    }
    if (!Centre(prop, c)) { Invalid('C', "the copy's bounds could not be read before case %s", CaseName(g_case)); return; }
    g_walk = D::StartBackgroundWalk(c, kGrabReachCm, kWalkDeadlineS, /*carry=*/false, prop);
    UE_LOGI("[SETDOWN-DRILL] [C] case %s: walking to the prop at (%.0f, %.0f, %.0f)", CaseName(g_case), c.X, c.Y, c.Z);
    Next(Step::Walk);
}

// The use key's grab, from where the pawn stands.
void BeginGrab(void* player, void* prop) {
    g_grab = std::make_unique<D::AimedGrab>(player, prop);
    g_grab->ByUseKey();
    g_grab->BySight();
    Next(Step::Grab);
}

// Press stands against the free prop before it takes it, so that the hand holds it close and lets it go beside the figure.
void StartApproach(void* player, void* prop) {
    if (g_approaches >= kApproaches) { Invalid('C', "never stood against it"); return; }
    ++g_approaches;
    if (StartStraight(player, prop, /*into=*/true)) Next(Step::Approach);
}

// One walk straight into the free prop, ended once the capsule stands against it.
void StepApproach(void* player, void* prop) {
    float gap = 0.f;
    if (!ReadGap(player, prop, gap)) {
        Invalid('C', "case %s: the copy could not be measured on the approach", CaseName(g_case));
        return;
    }
    if (WalkRunning()) {
        if (gap <= kNearCm) D::CancelBackgroundWalk(*g_walk);
        Wait('C', "the walk into the free prop to end, case %s", CaseName(g_case));
        if (Expired(kBindBoundMs)) Invalid('C', "case %s: the walk into the free prop never ended", CaseName(g_case));
        return;
    }
    g_walk.reset();
    DG::Restart(g_rest);
    Next(Step::Stand);
}

// The walk may have pushed the prop, which is this guest's own row: the copy free and still again, then the gap judged.
void StepStand(void* player, void* prop) {
    FVector at{};
    if (!E::TryGetActorLocation(prop, at)) {
        Invalid('C', "case %s: the copy could not be read after the approach", CaseName(g_case));
        return;
    }
    const bool parked = coop::prop_drive_stream::IsParked(prop);
    if (!DG::Stable(g_rest, at, !parked && DG::Quiet(prop))) {
        Wait('C', "the copy to be free and still after the approach, case %s (parked %d)", CaseName(g_case), parked ? 1 : 0);
        if (Expired(kBindBoundMs))
            Invalid('C', "case %s: the copy was never free and still after the approach", CaseName(g_case));
        return;
    }
    float gap = 0.f;
    if (!ReadGap(player, prop, gap)) {
        Invalid('C', "case %s: the copy could not be measured after the approach", CaseName(g_case));
        return;
    }
    UE_LOGI("[SETDOWN-DRILL] [C] case %s: approach %d of %d ended %.1f cm from it", CaseName(g_case), g_approaches,
            kApproaches, gap);
    if (gap <= kNearCm) BeginGrab(player, prop);
    else StartApproach(player, prop);
}

void StepGrab() {
    const D::GrabState gs = g_grab->Tick();
    if (gs == D::GrabState::Working) return;
    if (gs == D::GrabState::Failed) { Invalid('C', "case %s: %s", CaseName(g_case), g_grab->Why()); return; }
    g_grab.reset();
    UE_LOGI("[SETDOWN-DRILL] [C] case %s: the prop is in the hand", CaseName(g_case));
    DG::Restart(g_rest);
    Next(Step::Hold);
}

// A heavy prop is dragged, not carried: once the held prop lies still, say the case.
void StepHold(void* player, void* prop) {
    if (D::Grabbing(player) != prop) {
        Invalid('C', "case %s: the hand let the prop go before the set-down", CaseName(g_case));
        return;
    }
    FVector at{};
    if (!E::TryGetActorLocation(prop, at)) {
        Invalid('C', "case %s: the held prop could not be read", CaseName(g_case));
        return;
    }
    Wait('C', "the held prop to lie still, case %s", CaseName(g_case));
    if (Expired(kBindBoundMs)) {
        Invalid('C', "case %s: the held prop never lay still", CaseName(g_case));
        return;
    }
    if (!DG::Stable(g_rest, at, /*bodyAtRest=*/true, kHandTicks)) return;
    if (HeldCase()) {
        UE_LOGI("[SETDOWN-DRILL] [C] the held prop lies still; keeping it in the hand");
        DC::Say(HeldLine());
        Next(Step::Done);
        return;
    }
    // Judged before the case is said, so that the host judges nothing of a let-go away from the figure.
    if (Now() == Case::Press) {
        float gap = 0.f;
        if (!ReadGap(player, prop, gap)) {
            Invalid('C', "case %s: the held prop could not be measured", CaseName(g_case));
            return;
        }
        if (gap > kLetGoCm) { Invalid('C', "let go would be %.0f cm from it", gap); return; }
    }
    UE_LOGI("[SETDOWN-DRILL] [C] case %s: the held prop lies still; saying the case", CaseName(g_case));
    DC::Say(CaseLine(g_case));
    Next(Step::Echo);
}

// The set-down, once the host has the case's name, and the case's first move.
void SetDown(void* player, void* prop) {
    float gap = 0.f;
    if (!ReadGap(player, prop, gap)) {
        Invalid('C', "case %s: the held prop could not be measured", CaseName(g_case));
        return;
    }
    if (!D::CallOnPlayer(player, L"dropGrabObject")) {
        Invalid('C', "case %s: dropGrabObject did not run", CaseName(g_case));
        return;
    }
    if (D::Grabbing(player) == prop) { Invalid('C', "case %s: the hand still holds the prop", CaseName(g_case)); return; }
    g_run = Run{};
    g_run.t0 = g_run.lastTickMs = ::GetTickCount64();
    UE_LOGI("[SETDOWN-DRILL] [C] case %s: the prop is let go %.1f cm from this pawn's capsule", CaseName(g_case), gap);
    if (StartStraight(player, prop, /*into=*/Now() == Case::Press)) Next(Step::Watch);
}

void EndCase(const char* how) {
    if (Now() == Case::Press && WalkRunning()) D::CancelBackgroundWalk(*g_walk);
    char tail[40];
    std::snprintf(tail, sizeof(tail), "%s %llu", how, static_cast<unsigned long long>(g_run.parkedMs));
    DC::Say(DonePrefix(g_case) + tail);
    UE_LOGI("[SETDOWN-DRILL] [C] case %s: ended %s after %llu ms, the copy parked %llu ms", CaseName(g_case), how,
            static_cast<unsigned long long>(::GetTickCount64() - g_run.t0),
            static_cast<unsigned long long>(g_run.parkedMs));
    Next(Step::Leave);
}

void StepWatch(void* player, void* prop) {
    const uint64_t now = ::GetTickCount64();
    if (coop::prop_drive_stream::IsParked(prop)) {
        g_run.parkedMs += now - g_run.lastTickMs;
        g_run.sawParked = true;
        g_run.freeSinceMs = 0;
    } else if (g_run.sawParked && !g_run.freeSinceMs) {
        g_run.freeSinceMs = now;
    }
    g_run.lastTickMs = now;
    // The host's End of the let-go's row: stop walking and stand until the cap, while the host measures its body.
    if (Now() == Case::Press && !g_run.standing && DC::SeenHas(StandLine())) {
        g_run.standing = true;
        if (WalkRunning()) D::CancelBackgroundWalk(*g_walk);
        UE_LOGI("[SETDOWN-DRILL] [C] case press: the host ended the row; standing");
    }
    if (!g_run.standing && g_run.freeSinceMs && now - g_run.freeSinceMs >= kFreeMs) { EndCase("free"); return; }
    if (now - g_run.t0 >= kCaseCapMs) { EndCase("cap"); return; }
    if (WalkRunning() || g_run.standing) return;
    if (Now() == Case::Press) StartStraight(player, prop, /*into=*/true);   // the next piece of the walk into it
}

// The case's walk is over, and the host has the done line, before the next move: the step back is no part of the case the host
// sums. Then the step back, or the end.
void StepLeave(void* player, void* prop) {
    if (WalkRunning()) return;
    if (!DC::SeenHas(DonePrefix(g_case))) {
        Wait('C', "the done line of case %s to come back", CaseName(g_case));
        if (Expired(kBindBoundMs)) Invalid('C', "the done line of case %s never came back", CaseName(g_case));
        return;
    }
    g_walk.reset();
    if (g_case + 1 >= kCases) {
        UE_LOGI("[SETDOWN-DRILL] [C] DONE");
        Next(Step::Done);
        return;
    }
    if (StartStraight(player, prop, /*into=*/false)) Next(Step::StepBack);
}

// The held case's end on this peer: the hand keeps the prop until the run ends, so one that opens spoils the host's measure.
void KeepHolding() {
    void* player = coop::players::Registry::Get().Local();
    void* prop = g_prop.Get();
    if (!player || !R::IsLive(player) || !prop || D::Grabbing(player) != prop)
        Invalid('C', "the hand opened by itself before the host's verdict");
}

}  // namespace

void Tick(coop::net::Session& /*s*/) {
    if (!g_armed) {
        g_armed = true;
        DC::SeenHas(ReadyPrefix());   // the first read starts the feed's history
        UE_LOGI("[SETDOWN-DRILL] [C] started: the client's half is running and reading the chat history");
    }
    if (g_step == Step::Done) {
        if (HeldCase()) KeepHolding();
        return;
    }
    void* player = coop::players::Registry::Get().Local();
    if (g_step == Step::WaitJoin) {
        if (!coop::net_pump::HasAnnouncedWorldReady() ||
            coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle || !player || !R::IsLive(player)) {
            Wait('C', "this client's join to end and its pawn");
            return;
        }
        Next(Step::WaitReady);
        return;
    }
    if (g_step == Step::WaitReady) {
        std::string rest;
        if (DC::SeenRestOf(ReadyPrefix(), &rest)) {
            float sx = 0.f, sy = 0.f, sz = 0.f;   // the host's measured floor spot, where the prop stands
            char cls[128] = {};                   // and the prop's class
            if (sscanf_s(rest.c_str(), "%f %f %f %127s", &sx, &sy, &sz, cls, static_cast<unsigned>(sizeof(cls))) != 4) {
                Invalid('C', "the host's ready line could not be read: '%s'", rest.c_str());
                return;
            }
            g_spot = {sx, sy, sz};
            g_cls.assign(cls, cls + std::strlen(cls));
            UE_LOGI("[SETDOWN-DRILL] [C] the host's '%ls' stands at (%.0f, %.0f, %.0f)", g_cls.c_str(), sx, sy, sz);
            Next(Step::Find);
        } else {
            Wait('C', "the host's ready chat line");
            if (Expired(kStepBoundMs)) Invalid('C', "the host's ready line never came");
        }
        return;
    }
    if (!player || !R::IsLive(player)) return;
    if (g_step == Step::Find) { StepFind(player); return; }
    void* prop = g_prop.Get();
    if (!prop) { Invalid('C', "the copy died in case %s", CaseName(g_case)); return; }
    switch (g_step) {
    case Step::WaitStill: StepWaitStill(prop); return;
    case Step::Walk: {
        const int state = g_walk ? g_walk->state.load() : 2;
        if (state == 0) { Wait('C', "the director's walk to the prop, case %s", CaseName(g_case)); return; }
        g_walk.reset();
        if (state == 2) { Invalid('C', "the walk to the prop did not arrive, case %s", CaseName(g_case)); return; }
        if (Now() == Case::Press) {
            g_approaches = 0;
            StartApproach(player, prop);
        } else {
            BeginGrab(player, prop);
        }
        return;
    }
    case Step::Approach: StepApproach(player, prop); return;
    case Step::Stand: StepStand(player, prop); return;
    case Step::Grab: StepGrab(); return;
    case Step::Hold: StepHold(player, prop); return;
    case Step::Echo:   // this peer's own line in its chat is the host's commit of it
        if (D::Grabbing(player) != prop) {
            Invalid('C', "case %s: the hand let the prop go before the set-down", CaseName(g_case));
        } else if (DC::SeenHas(CaseLine(g_case))) {
            SetDown(player, prop);
        } else {
            Wait('C', "the case line of case %s to come back", CaseName(g_case));
            if (Expired(kBindBoundMs)) Invalid('C', "the case line of case %s never came back", CaseName(g_case));
        }
        return;
    case Step::Watch: StepWatch(player, prop); return;
    case Step::Leave: StepLeave(player, prop); return;
    case Step::StepBack: {
        const int state = g_walk ? g_walk->state.load() : 2;
        if (state == 0) return;
        UE_LOGI("[SETDOWN-DRILL] [C] case %s: the step back ended in state %d (1 reached, 2 failed)", CaseName(g_case), state);
        g_walk.reset();
        ++g_case;
        DG::Restart(g_rest);
        Next(Step::WaitStill);
        return;
    }
    default: return;
    }
}

void Reset() {
    g_step = Step::WaitJoin;
    g_case = 0;
    g_armed = false;
    g_findTicks = 0;
    g_cls.clear();
    g_approaches = 0;
    g_prop.Reset();
    DG::Restart(g_rest);
    g_grab.reset();
    g_walk.reset();
    g_run = Run{};
}

}  // namespace coop::dev::setdown_drill::detail::client
