// coop/dev/director/proc_walkgrab.cpp -- the walked-grab process set (Baritone
// IBaritoneProcess analogs), three units the brain arbitrates by priority:
//   ClearHandProcess (prio 100), while the hand is FULL: drop the held prop at the
//     input seam (InpActEvt_drop), effect-seam backstop if the stub is inert. It
//     PREEMPTS the other two -- the bot cannot walk while holding a prop.
//   GotoProcess (prio 50), while out of reach: FindPath over the baked NavMesh, a
//     partial route walked as a leg and asked again from its end, and per-tick
//     AddMovementInput steering along the waypoints, with waypoint-progress stuck
//     detection (distance-to-pile alone false-fails a winding route); a slope too
//     steep for the body is walked round (director/detour).
//   GrabProcess (prio 40), while in reach and not yet grabbed: settle, aim, then the
//     proven chippile grab (force lookAtActor + InpActEvt_use + playerGrabbed).
// A prop on the route's leg is deleted by Goto (blocker_delete.h).
// Every action is at the human-INPUT seam. All OnTick runs on the game thread
// (inside the ControlManager's per-tick closure), so engine calls are direct.

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/blocker_delete.h"
#include "coop/dev/director/body_floor.h"
#include "coop/dev/director/clear_hand.h"
#include "coop/dev/director/detour.h"
#include "coop/dev/director/director.h"
#include "coop/dev/director/input_stub.h"
#include "coop/dev/director/leg_blocker.h"
#include "coop/dev/director/routes.h"
#include "coop/dev/director/stuck_watch.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/devices/door.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cwctype>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace coop::director {
namespace {
namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace P = ue_wrap::profile;
namespace D = ue_wrap::door;

float HorizDist(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y;
    return std::sqrt(dx * dx + dy * dy);
}

// The reason a walk ended on a prop it was not to delete: goal.failReason points here, so it outlives the process that
// wrote it (a background walk's drill reads it after the worker is gone). The drills run one walker per process and
// read the reason once its goal has failed, so the one buffer is enough; a later failing goal overwrites it.
char g_blockedReason[96];

// How far from the walker's capsule (flat, cm, to the closest point of the prop's box) a prop may be and still be the
// prop that holds it. The leg's trace names the first prop anywhere along the leg, which may lie metres on or behind
// the walker; only a prop within this reach is acted on (deleted, or with the deleter off, the goal failed). The
// figure is a stated heuristic, not a measured one.
constexpr float kHoldReachCm = 150.f;

constexpr float kAdvanceCm      = 70.f;   // hug the path: advance only when CLOSE, so the straight line to
                                          // the next waypoint stays on the walkable navmesh segment (a wide
                                          // radius cuts corners into walls -- the door-pin bug)
constexpr float kStuckImproveCm = 2.f;   // accept SLOW progress: shoving physics boxes out of the path
                                         // creeps forward a few cm at a time ("almost slid through" -- keep
                                         // pushing, don't quit). A real wall makes zero progress -> still stuck.
constexpr int   kStuckTicks     = 200;   // ~0.8 s of ZERO progress before an unstick attempt (patient)
constexpr float kDoorReachCm    = 320.f; // a closed door within this of the stuck bot is the blocker -> open it
constexpr int   kMaxDoorOpens   = 20;    // grind: keep opening doors as needed (never-give-up rule)
constexpr int   kUnstickTicks   = 70;    // ~0.28 s of sideways juke to slide off a box before re-checking
constexpr int   kSettleTicks    = 12;    // ~0.25 s braking before the grab
constexpr int   kMaxDetours     = 24;    // ways round a spot the body cannot pass, per walk (detour.h): a slope too
                                         // steep for it, or a prop the NavMesh does not know that blocks it
constexpr float kMinLegCm       = 100.f; // a leg ending no nearer the goal than this is no leg: the stuck handler takes it
constexpr int   kRouteRetryTicks = 50;   // a walker with no route here asks again this often while it stands
// A walk this far from its goal holds the run key (mainPlayer's InpActEvt_run: at least twice the walk
// speed, by the save's agility, and none on a hungry or tired save -- the game's updateSpeed), as a person
// crossing the map does, and lets it go this near, so the last metres are walked.
constexpr float kRunFromCm      = 3000.f;
constexpr float kRunUntilCm     = 1500.f;

// The keys the walk presses at the human-input seam: mainPlayer's input-action event stubs (input_stub.h).
InputStub g_drop{L"InpActEvt_drop_K2Node_InputActionEvent_1"};
InputStub g_runPress{L"InpActEvt_run_K2Node_InputActionEvent_8"};     // input_run = true
InputStub g_runRelease{L"InpActEvt_run_K2Node_InputActionEvent_9"};   // input_run = false
// A walk-to target is reached on its own level only: the walker's centre within this of the target's
// height, less than a storey. A route whose end the navmesh put on the floor below counts as
// horizontally there, 11 m under a door on the dish building's upper floor.
constexpr float kLevelCm        = 250.f;

bool OnLevel(const ue_wrap::FVector& a, const ue_wrap::FVector& b) { return std::fabs(a.Z - b.Z) <= kLevelCm; }

// A walk-to or carry-to goal is arrived at within its reach on its own level; a grab's reach is the
// hand's, which reaches up to a shelf, so a grab keeps the horizontal test.
bool Arrived(const PlayerContext& ctx, const DirectorGoal& goal) {
    return HorizDist(ctx.pos, goal.targetPos) <= goal.reachCm && OnLevel(ctx.pos, goal.targetPos);
}
constexpr int   kVerifyTicks    = 90;    // ~1.8 s polling for the held clump

// ---- ClearHandProcess ------------------------------------------------------------------
// The walk set's unit for ClearHand (clear_hand.h): it ticks the shared clearing while the hand is full.
// `usedEffectFallback` is surfaced in the verdict.
bool g_clearHandUsedEffectFallback = false;   // read by the scenario verdict (drive-at-seam honesty)

class ClearHandProcess : public IProcess {
public:
    explicit ClearHandProcess(DirectorGoal& goal) : goal_(goal) {}
    const char* Name() const override { return "ClearHand"; }
    int Priority() const override { return 100; }
    bool IsActive(const PlayerContext& ctx) const override {
        // Clear a PRE-EXISTING held item ONLY while walking to the target (out of grab range). Once
        // in range the held item is (or becomes) the GOAL grab -- clearing it there undid a
        // successful grab: the grabbed clump landed in grabbing_actor, and ClearHand woke and
        // dropped it.
        return !goal_.keepHand && ctx.HandFull() && !goal_.grabbed &&
               HorizDist(ctx.pos, goal_.targetPos) > goal_.reachCm;
    }
    ProcStatus OnTick(const PlayerContext& ctx) override {
        const ClearState st = clear_.Tick(ctx);
        if (clear_.UsedEffectFallback()) g_clearHandUsedEffectFallback = true;
        if (st == ClearState::Failed) {   // the run ends on this process's failure: the hand was not cleared
            failed_ = true;
            return ProcStatus::Failed;
        }
        return ProcStatus::Working;   // IsActive() flips false once the hand clears -> we yield
    }
    void OnLostControl() override {
        if (clear_.Ticks() > 0 && !failed_) clear_.LogCleared();
    }
private:
    DirectorGoal& goal_;
    ClearHand clear_;
    bool failed_ = false;
};

// What stands between a stuck walker and its waypoint, named: a trace at knee and at chest height
// toward the waypoint (2 m at most) and one down for the floor's slope. The NavMesh routes through
// what the capsule cannot pass, and this line says what that is. On a persistent stuck only. True with
// `spot` the hit point of the nearer of the knee and chest hits when either is blocked: the blocker to go round.
// It decides as well as logs: its answer starts the detour search, and a false sends the walker to the old grind.
bool BlockerAhead(const PlayerContext& ctx, const ue_wrap::FVector& wp, ue_wrap::FVector* spot) {
    ue_wrap::FVector d{wp.X - ctx.pos.X, wp.Y - ctx.pos.Y, 0.f};
    const float h = std::sqrt(d.X * d.X + d.Y * d.Y);
    if (h < 1.f) return false;
    d.X /= h; d.Y /= h;
    const float reach = (std::min)(h + 50.f, 200.f);
    bool found = false;
    float nearest = 0.f;
    const auto describe = [&](const char* what, const ue_wrap::FVector& a, const ue_wrap::FVector& b, bool ahead) {
        ue_wrap::trace::Hit hit;
        if (!ue_wrap::trace::LineHitStatDyn(ctx.player, a, b, &hit)) {
            UE_LOGW("director/Goto:   %s trace unresolved", what);
        } else if (!hit.blocked) {
            UE_LOGW("director/Goto:   %s trace clear for %.0f cm", what, reach);
        } else {
            const float away = std::hypot(hit.point.X - a.X, hit.point.Y - a.Y);
            if (ahead && (!found || away < nearest)) {
                found = true;
                nearest = away;
                *spot = hit.point;
            }
            const std::wstring actor = hit.actor ? R::ToString(R::NameOf(hit.actor)) : L"?";
            const std::wstring actorCls = hit.actor ? R::ClassNameOf(hit.actor) : L"?";
            const std::wstring comp = hit.component ? R::ToString(R::NameOf(hit.component)) : L"?";
            const std::wstring compCls = hit.component ? R::ClassNameOf(hit.component) : L"?";
            UE_LOGW("director/Goto:   %s trace hits '%ls' (%ls) component '%ls' (%ls) at (%.0f,%.0f,%.0f), "
                    "%.0f cm ahead, normal (%.2f,%.2f,%.2f)", what, actor.c_str(), actorCls.c_str(), comp.c_str(),
                    compCls.c_str(), hit.point.X, hit.point.Y, hit.point.Z,
                    away, hit.normal.X, hit.normal.Y, hit.normal.Z);
        }
    };
    UE_LOGW("director/Goto: blocked at (%.0f,%.0f,%.0f) toward the waypoint (%.0f,%.0f,%.0f), %.0f cm away",
            ctx.pos.X, ctx.pos.Y, ctx.pos.Z, wp.X, wp.Y, wp.Z, h);
    static bool s_limitsSaid = false;   // both sets of limits, once: what a route may take against what the body can
    if (!s_limitsSaid) {
        s_limitsSaid = true;
        E::WalkLimits w;
        E::NavLimits n;
        const bool wOk = E::ReadWalkLimits(ctx.player, &w), nOk = E::ReadNavLimits(&n);
        UE_LOGW("director/Goto:   the walker: floor normal z >= %.3f (%.1f deg), steps %.0f cm%s; the NavMesh's build: "
                "%.1f deg, steps %.0f cm, radius %.0f cm%s", w.floorZ,
                std::acos((std::max)(-1.f, (std::min)(1.f, w.floorZ))) * (180.f / 3.14159265358979323846f), w.stepCm,
                wOk ? "" : " (unread)", n.maxSlopeDeg, n.stepCm, n.radiusCm, nOk ? "" : " (unread)");
    }
    for (const float dz : {-50.f, 30.f}) {
        const ue_wrap::FVector a{ctx.pos.X, ctx.pos.Y, ctx.pos.Z + dz};
        describe(dz < 0.f ? "knee" : "chest", a, {a.X + d.X * reach, a.Y + d.Y * reach, a.Z}, true);
    }
    describe("floor", ctx.pos, {ctx.pos.X, ctx.pos.Y, ctx.pos.Z - 300.f}, false);
    return found;
}

bool ContainsNoCase(std::wstring hay, const wchar_t* needle) {
    for (wchar_t& c : hay) c = static_cast<wchar_t>(std::towlower(c));
    return hay.find(needle) != std::wstring::npos;
}

// What a persistent block stands on, said once per run at the first RE-PATH: every waypoint of the route
// followed, a knee-height trace along each leg, the door-like actors round the walker, and how near the
// route's last point came to the goal. The traces start at the walker's own knee height above the floor,
// carried to each waypoint (which sits on the floor).
void SayWhatBlocks(const PlayerContext& ctx, const std::vector<ue_wrap::FVector>& route, size_t current,
                   const char* kind, const ue_wrap::FVector& goal) {
    static bool s_said = false;
    if (s_said) return;
    s_said = true;
    UE_LOGW("director/diag: route kind=%s, %zu points, the walker at (%.0f,%.0f,%.0f) heads for point %zu", kind,
            route.size(), ctx.pos.X, ctx.pos.Y, ctx.pos.Z, current);
    for (size_t i = 0; i < route.size(); ++i)
        UE_LOGW("director/diag: wp[%zu]=(%.0f,%.0f,%.0f)", i, route[i].X, route[i].Y, route[i].Z);
    SayWhatBodyStandsOn(ctx);

    ue_wrap::trace::Hit under;
    const bool floorOk = ue_wrap::trace::LineHitStatDyn(ctx.player, ctx.pos,
                                                         {ctx.pos.X, ctx.pos.Y, ctx.pos.Z - 300.f}, &under) && under.blocked;
    if (!floorOk) {
        UE_LOGW("director/diag: the floor under the walker is unread -- no leg traced");
    } else {
        const float kneeLift = (ctx.pos.Z - 50.f) - under.point.Z;
        UE_LOGW("director/diag: knee height %.0f cm above the floor (walker centre %.0f cm above it)", kneeLift,
                ctx.pos.Z - under.point.Z);
        for (size_t i = 0; i + 1 < route.size(); ++i) {
            const ue_wrap::FVector a{route[i].X, route[i].Y, route[i].Z + kneeLift};
            const ue_wrap::FVector b{route[i + 1].X, route[i + 1].Y, route[i + 1].Z + kneeLift};
            const float len = HorizDist(a, b);
            ue_wrap::trace::Hit hit;
            if (!ue_wrap::trace::LineHitStatDyn(ctx.player, a, b, &hit)) {
                UE_LOGW("director/diag: seg[%zu] (%.0f,%.0f,%.0f)->(%.0f,%.0f,%.0f) len=%.0f unresolved", i, a.X, a.Y,
                        a.Z, b.X, b.Y, b.Z, len);
            } else if (!hit.blocked) {
                UE_LOGW("director/diag: seg[%zu] (%.0f,%.0f,%.0f)->(%.0f,%.0f,%.0f) len=%.0f clear", i, a.X, a.Y, a.Z,
                        b.X, b.Y, b.Z, len);
            } else {
                const std::wstring actor = hit.actor ? R::ToString(R::NameOf(hit.actor)) : L"?";
                const std::wstring comp = hit.component ? R::ToString(R::NameOf(hit.component)) : L"?";
                UE_LOGW("director/diag: seg[%zu] (%.0f,%.0f,%.0f)->(%.0f,%.0f,%.0f) len=%.0f hit=%ls/%ls at=%.0f", i,
                        a.X, a.Y, a.Z, b.X, b.Y, b.Z, len, actor.c_str(), comp.c_str(),
                        std::hypot(hit.point.X - a.X, hit.point.Y - a.Y));
            }
        }
    }

    // One pass over every object, here only (a persistent block is rare and already a WARN).
    void* actorCls = R::FindClass(L"Actor");
    const bool doorsOk = D::EnsureResolved();
    int found = 0;
    const int32_t n = R::NumObjects();
    for (int32_t i = 0; actorCls && i < n; ++i) {
        void* o = R::ObjectAt(i);
        if (!o || !R::IsLive(o)) continue;
        if (R::NameStartsWith(R::NameOf(o), L"Default__")) continue;
        const std::wstring cls = R::ClassNameOf(o);
        if (!ContainsNoCase(cls, L"door") && !ContainsNoCase(cls, L"hatch") && !ContainsNoCase(cls, L"gate") &&
            !ContainsNoCase(cls, L"lid"))
            continue;
        if (!R::IsDescendantOfAny(R::ClassOf(o), &actorCls, 1)) continue;
        ue_wrap::FVector at{};
        if (!E::TryGetActorLocation(o, at)) continue;
        const float dist = HorizDist(at, ctx.pos);
        if (dist > 900.f) continue;
        bool open = false;
        const int openRead = doorsOk && D::TryReadOpenIntent(o, open) ? (open ? 1 : 0) : -1;
        UE_LOGW("director/diag: doorlike %ls %ls at=(%.0f,%.0f,%.0f) dist=%.0f dz=%.0f isDoor=%d open=%d", cls.c_str(),
                R::ToString(R::NameOf(o)).c_str(), at.X, at.Y, at.Z, dist, at.Z - ctx.pos.Z,
                doorsOk && D::IsDoor(o) ? 1 : 0, openRead);
        ++found;
    }
    UE_LOGW("director/diag: %d door-like actors within 900 cm", found);
    if (!route.empty())
        UE_LOGW("director/diag: NavMesh last-point vs goal=%.0f", HorizDist(route.back(), goal));
}

// ---- GotoProcess -----------------------------------------------------------------------
class GotoProcess : public IProcess {
public:
    // `onLevel`: the goal is arrived at on its own level (a walk-to, a carry-to), so a walker the route
    // left under or over it keeps going -- stuck there, it re-paths from where it stands.
    // `carry`: the walker holds a prop, which the game's teleport would drop (stuck_watch.h).
    GotoProcess(DirectorGoal& goal, bool onLevel, bool carry = false) : goal_(goal), onLevel_(onLevel), carry_(carry) {}
    const char* Name() const override { return "Goto"; }
    int Priority() const override { return 50; }
    bool IsActive(const PlayerContext& ctx) const override {
        return onLevel_ ? !Arrived(ctx, goal_) : HorizDist(ctx.pos, goal_.targetPos) > goal_.reachCm;
    }
    ProcStatus OnTick(const PlayerContext& ctx) override {
        ++tick_;
        if (!injectRead_) {
            injectRead_ = true;
            inject_ = coop::config::ResolveFlag(coop::config_registry::rows::director_stuck_inject);
        }
        bool isRagdoll = false, dead = false;
        if (E::ReadMainPlayerRagdollState(ctx.player, isRagdoll, dead) && !dead) {
            if (isRagdoll) {   // down: no steering, no stuck count, no run key until it is up
                fell_ = true;
                sinceProgress_ = 0;
                watch_.Pause();
                LetRunGo();
                return ProcStatus::Working;
            }
            if (fell_) {   // a walker knocked down gets up somewhere else, and a route followed from the spot it
                fell_ = false;   // fell would steer it at the waypoint it was heading for, through whatever stands between
                UE_LOGI("director/Goto: the walker got up at (%.0f,%.0f,%.0f) after a fall -- re-path from here (toPile=%.0f)",
                        ctx.pos.X, ctx.pos.Y, ctx.pos.Z, HorizDist(ctx.pos, goal_.targetPos));
                pathed_ = false; waypoints_.clear(); wp_ = 0; lastWp_ = 0; bestWp_ = 1e9f; bestPile_ = 1e9f;
                detour_.Cancel();   // a search begun before the fall would install a route from the pre-fall start
            }
        }
        if (detour_.Active()) {   // looking for a way round a slope the body cannot climb: stand while it does
            watch_.Pause();
            std::vector<ue_wrap::FVector> route;
            const detour::Search::Step step = detour_.Advance(ctx.player, &route);
            if (step == detour::Search::Step::Working) return ProcStatus::Working;
            if (step == detour::Search::Step::Found) {
                // The held way, to the via point and on: a leg like any route, re-pathed at its end when short.
                waypoints_.assign(route.begin() + 1, route.end());
                partial_ = HorizDist(waypoints_.back(), goal_.targetPos) > goal_.reachCm;
                // The way round goes sideways first: its onward leg is measured from the via point.
                legFrom_ = HorizDist(detour_.LastVia(), goal_.targetPos);
                goal_.route = std::move(route);
                ahead_.Reset(goal_.route);
                wp_ = 0; lastWp_ = 0; bestWp_ = 1e9f; bestPile_ = 1e9f; sinceProgress_ = 0;
                pathed_ = true;
                routeKind_ = "NavMesh";
            } else {
                jukeSign_ = -jukeSign_;   // no way round held: back to grinding
                unstickTicks_ = kUnstickTicks;
            }
        }
        if (pathed_ && retryRouteAt_ >= 0 && tick_ >= retryRouteAt_) {   // standing with no route: ask again
            pathed_ = false; waypoints_.clear(); wp_ = 0; lastWp_ = 0; bestWp_ = 1e9f; bestPile_ = 1e9f;
        }
        if (!pathed_) {   // compute the route (after the hand is clear, so from the real start), again per leg
            pathed_ = true;
            std::vector<ue_wrap::FVector> path;
            const bool ok = !goal_.straight && RouteFrom(ctx.player, ctx.pos, goal_.targetPos, &path);
            const bool midWalk = routed_ && !goal_.straight && !ok;
            if (ok && path.size() >= 2) for (size_t i = 1; i < path.size(); ++i) waypoints_.push_back(path[i]);
            else if (midWalk) waypoints_.push_back(ctx.pos);   // stand and ask again shortly, no beeline
            else waypoints_.push_back(goal_.targetPos);   // the straight line, asked for or the first route's fallback
            routed_ = routed_ || ok;
            routeKind_ = ok ? "NavMesh" : "beeline";
            retryRouteAt_ = midWalk ? tick_ + kRouteRetryTicks : -1;
            goal_.route.assign(1, ok && !path.empty() ? path.front() : ctx.pos);
            goal_.route.insert(goal_.route.end(), waypoints_.begin(), waypoints_.end());
            // A route that stops short of the goal is PARTIAL (the path query's bounded search on a long walk):
            // its end is a leg boundary, re-planned from there on arrival rather than by the stuck detector.
            partial_ = ok && HorizDist(waypoints_.back(), goal_.targetPos) > goal_.reachCm;
            legFrom_ = HorizDist(ctx.pos, goal_.targetPos);
            ahead_.Reset(ok ? goal_.route : std::vector<ue_wrap::FVector>());
            UE_LOGI("director/Goto: route %zu waypoints (%s), dist=%.0fcm", waypoints_.size(),
                    ok ? "NavMesh route" : goal_.straight ? "straight line, as asked"
                       : midWalk ? "no route here, left to the stuck handler" : "straight-line fallback",
                    HorizDist(ctx.pos, goal_.targetPos));
            if (floorZ_ < 0.f) {   // the body's floor limit, read once: what the NavMesh's routes are held to
                E::WalkLimits w;
                floorZ_ = E::ReadWalkLimits(ctx.player, &w) ? w.floorZ : 0.f;
            }
            const int spot = ok && floorZ_ > 0.f && detours_ < kMaxDetours ? detour_.PassedSpot(goal_.route) : -1;
            if (spot >= 0 && detour_.BeginRound(ctx.pos, goal_.targetPos, static_cast<size_t>(spot), floorZ_)) {
                ++detours_;   // the route climbs a slope this walk already found too steep: round it at once
                return ProcStatus::Working;
            }
        }
        const float toPile = HorizDist(ctx.pos, goal_.targetPos);
        if (runHeld_ && runPlayer_.Get() != ctx.player) runHeld_ = false;   // a new pawn (a revive) holds no key
        if (!runHeld_ && toPile > kRunFromCm && PressInputEvent(ctx.player, g_runPress)) {
            runHeld_ = true;
            runPlayer_.Set(ctx.player);
            UE_LOGI("director/Goto: the run key held (toPile=%.0f)", toPile);
        } else if (runHeld_ && toPile < kRunUntilCm) {
            LetRunGo();
        }
        while (wp_ + 1 < waypoints_.size() && HorizDist(ctx.pos, waypoints_[wp_]) < kAdvanceCm) ++wp_;
        const float toWp = HorizDist(ctx.pos, waypoints_[wp_]);
        // The floor ahead, checked before the walker gets there: a slope too steep for the body found
        // while it can still go round, not from the foot of it (detour::Lookahead).
        ue_wrap::FVector steepAhead{};
        if (floorZ_ > 0.f && detours_ < kMaxDetours &&
            ahead_.Advance(ctx.player, ahead_.Along(wp_ + 1, toWp), floorZ_, &steepAhead) &&
            detour_.Begin(ctx.pos, goal_.targetPos, steepAhead, floorZ_, detour::SpotKind::Slope)) {
            ++detours_;
            UE_LOGI("director/Goto: a slope too steep for the body ahead at (%.0f,%.0f,%.0f) -- going round before it",
                    steepAhead.X, steepAhead.Y, steepAhead.Z);
            return ProcStatus::Working;
        }
        if (partial_ && wp_ + 1 == waypoints_.size() && toWp < kAdvanceCm) {
            partial_ = false;
            if (toPile > legFrom_ - kMinLegCm) {   // no nearer: the route's end is no leg boundary, so no re-path loop
                UE_LOGW("director/Goto: a partial route ended no nearer the goal (toPile=%.0f) -- left to the stuck "
                        "handler", toPile);
                return ProcStatus::Working;
            }
            ++legs_;
            UE_LOGI("director/Goto: leg %d reached (toPile=%.0f) -- the route was partial, re-path from here", legs_, toPile);
            pathed_ = false; waypoints_.clear(); wp_ = 0; lastWp_ = 0; bestWp_ = 1e9f; bestPile_ = 1e9f;
            return ProcStatus::Working;
        }
        if (const float stuckS = watch_.Tick([&] { return RouteLeftCm(ctx.pos, waypoints_, wp_, goal_.targetPos); });
            stuckS > 0.f) {
            const StuckAnswer answer = HopPastStuck(goal_, ctx.player, ctx.pos, legs_ + 1, ++stuckHits_, carry_, stuckS,
                                                    waypoints_, wp_);
            if (answer == StuckAnswer::Ended) return ProcStatus::Failed;
            if (answer == StuckAnswer::Hopped) {   // the route is asked again from the stand
                inject_ = false;                   // the drill's stand-still (director_stuck_inject) is spent
                pathed_ = false; waypoints_.clear(); wp_ = 0; lastWp_ = 0; bestWp_ = 1e9f; bestPile_ = 1e9f;
                sinceProgress_ = 0;
                detour_.Cancel();
                return ProcStatus::Working;
            }
        }
        // The drill knob director_stuck_inject: the walker is given no input until the watchdog has hopped it. Nothing of
        // the walk's own stuck handling runs either, so the watchdog is the one thing that moves it.
        if (inject_) return ProcStatus::Working;
        // Progress = advanced a waypoint OR closer to the current waypoint OR closer to the pile.
        bool progressed = false;
        if (wp_ > lastWp_) { progressed = true; lastWp_ = wp_; bestWp_ = 1e9f; }
        if (toWp   < bestWp_   - kStuckImproveCm) { bestWp_   = toWp;   progressed = true; }
        if (toPile < bestPile_ - kStuckImproveCm) { bestPile_ = toPile; progressed = true; }
        if (progressed) sinceProgress_ = 0;
        else if (++sinceProgress_ >= kStuckTicks) {
            sinceProgress_ = 0;
            // FIRST: a slope too steep for the body, which the NavMesh routes over (detour.h)? Go round it.
            // One trace, so it goes before the door scan; a door is a wall, which this never takes.
            ue_wrap::FVector steep{};
            if (detours_ < kMaxDetours && floorZ_ > 0.f &&
                detour::SteepAhead(ctx.player, ctx.pos, waypoints_[wp_], floorZ_, &steep) &&
                detour_.Begin(ctx.pos, goal_.targetPos, steep, floorZ_, detour::SpotKind::Slope)) {
                ++detours_;
                return ProcStatus::Working;
            }
            // THEN: a CLOSED door? Open it as a player's press would and keep walking through.
            if (doorOpens_ < kMaxDoorOpens && TryOpenBlockingDoor(ctx)) { ++doorOpens_; return ProcStatus::Working; }
            // NEVER GIVE UP: grind past physics boxes and clutter. Alternate a sideways JUKE to
            // slide off the obstacle, and RE-PATH periodically. Goto returns Failed ONLY on a hard
            // engine problem -- reaching the pile (IsActive->false, Grab takes over) or the run
            // DEADLINE (>= 30 s of grinding) are the terminators, not an early stuck-count.
            ++stuckEpisodes_;
            if (stuckEpisodes_ % 4 == 0) {   // periodic fresh route from where we actually are
                // A prop the NavMesh does not know holds the body where a fresh route leads back to: the spot is
                // remembered like a slope, so a route that passes it again is sent round it (detour.h). The prop is
                // named on the route's leg, since a walker slid sideways along it ends against a wall, and the wall
                // is all its own line to the waypoint meets.
                ue_wrap::FVector blocker{}, legSpot{};
                void* legProp = nullptr;
                const bool onLeg = LegBlocker(ctx, goal_.route, wp_ + 1, &legProp, &legSpot);
                const bool ahead = BlockerAhead(ctx, waypoints_[wp_], &blocker);
                if (onLeg) blocker = legSpot;
                // Only the prop that holds the walker is acted on: its bounds ahead of the walker along the leg and
                // within reach of the body, and not the drill's own target. Any other prop on the leg goes to the
                // detour below, as before.
                bool holds = false;
                if (onLeg) {
                    float gap = 0.f;
                    const Hold hold = legProp == goal_.targetActor ? Hold::Unread
                        : PropHoldsWalker(ctx, goal_.route, wp_ + 1, legProp, kHoldReachCm, &gap);
                    if (legProp == goal_.targetActor) {
                        UE_LOGW("director/Goto: the prop on the route's leg is the goal's own target -- not deleted");
                    } else if (hold == Hold::Behind) {
                        UE_LOGW("director/Goto: the prop on the route's leg lies behind the walker -- not the one "
                                "holding it");
                    } else if (hold == Hold::TooFar) {
                        UE_LOGW("director/Goto: the prop on the route's leg is %.0f cm from the body -- a prop further "
                                "on the leg, not the one holding the walker", gap);
                    } else if (hold == Hold::Unread) {
                        UE_LOGW("director/Goto: the prop on the route's leg has unreadable bounds -- not deleted");
                    } else {
                        holds = true;
                    }
                }
                // A prop that holds the walker is deleted, the drill's answer to a box in a doorway
                // (blocker_delete.h); a keyless one, the delete switched off, or the bound spent goes to the detour.
                if (holds && DeleteBlocker(ctx.player, legProp, legSpot, "the route's leg")) {
                    pathed_ = false; waypoints_.clear(); wp_ = 0; lastWp_ = 0; bestWp_ = 1e9f; bestPile_ = 1e9f;
                    UE_LOGW("director/Goto: persistent stuck (toPile=%.0f) -- deleted the prop on the route's leg, "
                            "re-pathing (episode %d)", toPile, stuckEpisodes_);
                    return ProcStatus::Working;
                }
                if ((onLeg || ahead) && detours_ < kMaxDetours && floorZ_ > 0.f &&
                    detour_.Begin(ctx.pos, goal_.targetPos, blocker, floorZ_, detour::SpotKind::Blocker)) {
                    ++detours_;
                    UE_LOGW("director/Goto: persistent stuck (toPile=%.0f) at a blocker%s -- going round it (episode %d)",
                            toPile, onLeg ? " on the route's leg" : "", stuckEpisodes_);
                    return ProcStatus::Working;
                }
                if (holds && BlockerDeleteOff()) {
                    // A run that switched the delete off measures the walk against its props: a prop it holds and
                    // cannot go round ends the run here, where the deadline would end it minutes on.
                    std::snprintf(g_blockedReason, sizeof(g_blockedReason), "blocked by %ls with the deleter off",
                                  R::ClassNameOf(legProp).c_str());
                    goal_.failed = true;
                    goal_.failReason = g_blockedReason;
                    UE_LOGW("director/Goto: persistent stuck (toPile=%.0f) -- %s, no way round -- the goal FAILS",
                            toPile, g_blockedReason);
                    return ProcStatus::Failed;
                }
                SayWhatBlocks(ctx, goal_.route, wp_ + 1, routeKind_, goal_.targetPos);
                pathed_ = false; waypoints_.clear(); wp_ = 0; lastWp_ = 0; bestWp_ = 1e9f; bestPile_ = 1e9f;
                UE_LOGW("director/Goto: persistent stuck (toPile=%.0f) -- RE-PATH (episode %d, never give up)", toPile, stuckEpisodes_);
                return ProcStatus::Working;
            }
            jukeSign_ = -jukeSign_;            // try the other side each time
            unstickTicks_ = kUnstickTicks;
            UE_LOGW("director/Goto: stuck (toPile=%.0f) -- UNSTICK juke (episode %d, grinding, never give up)", toPile, stuckEpisodes_);
        }
        // Steer toward the current waypoint (horizontal) + FACE that direction (turns the body/camera, threads
        // doorways head-on). While UNSTICKING, add a sideways component to slide off a box instead of pinning.
        const ue_wrap::FVector wp = waypoints_[wp_];
        ue_wrap::FVector dir{ wp.X - ctx.pos.X, wp.Y - ctx.pos.Y, 0.f };
        float h = std::sqrt(dir.X * dir.X + dir.Y * dir.Y);
        if (h > 1.f) { dir.X /= h; dir.Y /= h; }
        if (unstickTicks_ > 0) {
            --unstickTicks_;
            const ue_wrap::FVector perp{ -dir.Y, dir.X, 0.f };   // horizontal perpendicular
            dir.X += perp.X * jukeSign_ * 0.9f; dir.Y += perp.Y * jukeSign_ * 0.9f;
            h = std::sqrt(dir.X * dir.X + dir.Y * dir.Y);
            if (h > 1.f) { dir.X /= h; dir.Y /= h; }
        }
        ue_wrap::FRotator face{};
        face.Yaw = std::atan2(dir.Y, dir.X) * (180.f / 3.14159265358979323846f);
        if (void* ctrl = E::GetController(ctx.player)) E::SetControlRotation(ctrl, face);
        E::AddMovementInput(ctx.player, dir, 1.0f, true);
        if ((++logTick_ % 60) == 0)
            UE_LOGI("director/Goto: toPile=%.0f toWp=%.0f wp=%zu/%zu ep=%d", toPile, toWp, wp_, waypoints_.size(), stuckEpisodes_);
        return ProcStatus::Working;
    }
    void OnLostControl() override { LetRunGo(); }
private:
    void LetRunGo() {
        if (!runHeld_) return;
        runHeld_ = false;
        void* pawn = runPlayer_.Get();   // slot-validated: never the bare liveness probe on a cached pointer
        runPlayer_.Reset();
        if (!pawn) {
            UE_LOGI("director/Goto: the run key's pawn is gone -- nothing to let go");
            return;
        }
        if (PressInputEvent(pawn, g_runRelease)) UE_LOGI("director/Goto: the run key let go");
        else UE_LOGW("director/Goto: the run key's release did not run -- the pawn may keep running");
    }
    // Find the nearest CLOSED door within reach of the stuck bot and press it as a player does: the door's
    // own press verb on this peer's copy. On a coop client the script gate turns it into a verb the host
    // runs (coop/interactables/door_verb_intent); as the host or in solo the door's own body decides it here.
    // A door the press does not open (unpowered, jammed) stays shut, as it does for a player. The open is
    // read as the swing's intent, which the host's answer sets at once, so a stuck check during the swing
    // does not press again -- a second press toggles it shut. One-shot GUObjectArray scan, only on STUCK
    // (perf rule).
    bool TryOpenBlockingDoor(const PlayerContext& ctx) {
        if (!D::EnsureResolved()) return false;
        void* best = nullptr; float bestDist = 1e9f;
        const int32_t n = R::NumObjects();
        for (int32_t i = 0; i < n; ++i) {
            void* o = R::ObjectAt(i);
            if (!o || !R::IsLive(o) || !D::IsDoor(o)) continue;
            if (R::NameStartsWith(R::NameOf(o), L"Default__")) continue;
            ue_wrap::FVector at{};
            if (!E::TryGetActorLocation(o, at)) continue;   // unreadable: not the blocker
            if (!OnLevel(at, ctx.pos)) continue;            // a door on another floor blocks nothing here
            const float d = HorizDist(at, ctx.pos);
            if (d < bestDist) { bestDist = d; best = o; }
        }
        if (!best || bestDist > kDoorReachCm) return false;
        bool open = false;
        if (D::TryReadOpenIntent(best, open) && open) return false;   // open or opening -> not the blocker
        const bool pressed = D::CallPress(best, ctx.player, D::kUseAction);
        UE_LOGI("director/Goto: pressed a closed door %p at %.0fcm (its own press verb, as a player's E), "
                "dispatched=%d -- walking through", best, bestDist, pressed ? 1 : 0);
        return pressed;
    }

    DirectorGoal& goal_;
    const bool onLevel_;
    const bool carry_;
    bool   inject_ = false, injectRead_ = false;   // director_stuck_inject, read on the walk's first tick
    StuckWatch watch_;
    int    stuckHits_ = 0;     // STUCK said on this walk
    bool   pathed_ = false;
    bool   partial_ = false;   // the current route stops short of the goal: its end is a leg boundary
    int    legs_ = 0;
    float  legFrom_ = 0.f;     // the walker's distance to the goal where the current route began
    const char* routeKind_ = "none";   // the route followed, NavMesh or beeline: said on a persistent block
    bool   routed_ = false;    // a NavMesh route was had: a later failed query is no reason to beeline
    bool   fell_ = false;      // the last read found the walker in ragdoll: the edge to standing re-paths
    bool   runHeld_ = false;   // the run key is down (kRunFromCm), let go near the goal or on losing control
    ue_wrap::CachedObjRef runPlayer_;   // the pawn it was pressed on
    int    retryRouteAt_ = -1; // standing with no route: the tick to ask again at
    int    tick_ = 0;          // this process's own tick count
    std::vector<ue_wrap::FVector> waypoints_;
    size_t wp_ = 0, lastWp_ = 0;
    float  bestWp_ = 1e9f, bestPile_ = 1e9f;
    int    sinceProgress_ = 0, logTick_ = 0, doorOpens_ = 0;
    int    stuckEpisodes_ = 0, unstickTicks_ = 0;
    float  jukeSign_ = 1.f;
    float  floorZ_ = -1.f;   // the body's lowest floor normal Z; -1 unread, 0 unreadable (no detours)
    int    detours_ = 0;
    detour::Search detour_;
    detour::Lookahead ahead_;   // the floor ahead on the route followed
};

// ---- GrabProcess -----------------------------------------------------------------------
class GrabProcess : public IProcess {
public:
    explicit GrabProcess(DirectorGoal& goal) : goal_(goal) {}
    const char* Name() const override { return "Grab"; }
    int Priority() const override { return 40; }
    bool IsActive(const PlayerContext& ctx) const override {
        return !goal_.grabbed && HorizDist(ctx.pos, goal_.targetPos) <= goal_.reachCm;
    }
    ProcStatus OnTick(const PlayerContext& ctx) override {
        ++ticks_;
        if (ticks_ < kSettleTicks) return ProcStatus::Working;   // brake (no input) before grabbing
        if (!grabIssued_) {
            grabIssued_ = true;
            // Aim at the pile.
            const ue_wrap::FVector cam = E::GetCameraLocation();
            E::SetControlRotation(E::GetController(ctx.player), LookAt(cam, goal_.targetPos));
            // Arm the real recognition path + run the proven conversion (chippile sequence).
            void* cls = R::FindClass(P::name::MainPlayerClass);
            void* useFn = cls ? R::FindFunction(cls, P::name::MainPlayerUseInputEventFn) : nullptr;
            E::WriteMainPlayerLookAtActor(ctx.player, goal_.targetActor);
            bool armOk = false;
            if (useFn) {
                const int32_t fs = R::FunctionFrameSize(useFn);
                std::vector<uint8_t> f(fs > 0 ? static_cast<size_t>(fs) : 0, 0u);
                armOk = R::CallFunction(ctx.player, useFn, f.empty() ? nullptr : f.data());
            }
            void* pileCls = R::ClassOf(goal_.targetActor);
            void* grabFn = pileCls ? R::FindFunction(pileCls, L"playerGrabbed") : nullptr;
            bool callOk = false;
            if (grabFn) {
                ue_wrap::ParamFrame pf(grabFn);
                pf.Set<void*>(L"Player", ctx.player);
                callOk = ue_wrap::Call(goal_.targetActor, pf);   // the pile self-destructs here
            }
            UE_LOGI("director/Grab: settled, grabbing -- arm(InpActEvt_use)=%d playerGrabbed fn=%p call=%d",
                    armOk ? 1 : 0, grabFn, callOk ? 1 : 0);
            return ProcStatus::Working;
        }
        // Verify a clump landed in the grab state.
        E::MainPlayerGrabState gs{};
        if (E::ReadMainPlayerGrabState(ctx.player, gs)) {
            if ((gs.grabbingActor && ue_wrap::prop::IsGarbageClump(gs.grabbingActor)) ||
                (gs.holdingActor  && ue_wrap::prop::IsGarbageClump(gs.holdingActor))) {
                goal_.grabbed = true;
                UE_LOGI("director/Grab: VERIFIED -- clump in hand, goal GRABBED");
                return ProcStatus::Done;
            }
        }
        if (++verifyTicks_ >= kVerifyTicks) {
            UE_LOGW("director/Grab: no clump after %d verify ticks -- grab did not land", verifyTicks_);
            return ProcStatus::Failed;
        }
        return ProcStatus::Working;
    }
private:
    DirectorGoal& goal_;
    int  ticks_ = 0, verifyTicks_ = 0;
    bool grabIssued_ = false;
};

// ---- ReachProcess ----------------------------------------------------------------------
// The walk-TO terminal (no grab): once within reach, settle briefly (kill residual momentum so
// a later interaction is from a stationary body, mirroring the grab's SETTLE gate), then set
// goal.reached to terminate the run. The scenario does its OWN interaction after Run returns.
class ReachProcess : public IProcess {
public:
    explicit ReachProcess(DirectorGoal& goal) : goal_(goal) {}
    const char* Name() const override { return "Reach"; }
    int Priority() const override { return 40; }
    bool IsActive(const PlayerContext& ctx) const override {
        return !goal_.reached && Arrived(ctx, goal_);
    }
    ProcStatus OnTick(const PlayerContext& ctx) override {
        if (++ticks_ < kSettleTicks) return ProcStatus::Working;   // brake (no input) before yielding
        goal_.reached = true;
        UE_LOGI("director/Reach: within %.0fcm (dist=%.0f) + settled -- TARGET REACHED, yielding to the scenario",
                goal_.reachCm, HorizDist(ctx.pos, goal_.targetPos));
        return ProcStatus::Done;
    }
private:
    DirectorGoal& goal_;
    int ticks_ = 0;
};

}  // namespace

ue_wrap::FRotator LookAt(const ue_wrap::FVector& from, const ue_wrap::FVector& to) {
    const float dx = to.X - from.X, dy = to.Y - from.Y, dz = to.Z - from.Z;
    const float kRad2Deg = 180.f / 3.14159265358979323846f;
    ue_wrap::FRotator r{};
    r.Yaw   = std::atan2(dy, dx) * kRad2Deg;
    r.Pitch = std::atan2(dz, std::sqrt(dx * dx + dy * dy)) * kRad2Deg;
    r.Roll  = 0.f;
    return r;
}

// Drive-at-input-seam FIRST: press InpActEvt_drop (the key a human presses), then
// MEASURE whether the hand actually cleared. Do NOT mask with a mutator blindly --
// that would be a workaround standing on an unmeasured fact. If the input seam is
// INERT (the reflection stub does not run the drop body, the same way the chippile
// InpActEvt_use body is inert), that is a HALT-fact we LABEL and record, then fall
// back to the proven effect-seam release so the run can proceed.
constexpr int kDropMeasureTicks = 20;   // ~0.4 s to MEASURE if the input-seam drop cleared the hand

ClearState ClearHand::Tick(const PlayerContext& ctx) {
    if (failed_) return ClearState::Failed;
    if (!ctx.HandFull()) {
        if (ticks_ > 0) LogCleared();
        return ClearState::Cleared;
    }
    ++ticks_;
    if (ticks_ == 1) {   // input seam ONLY -- the key a human presses to drop (measure it first)
        const bool pressed = PressInputEvent(ctx.player, g_drop);
        UE_LOGI("director/ClearHand: hand full (grabbing=%p holding=%p place=%d) -- input-seam "
                "InpActEvt_drop pressed=%d; MEASURING", ctx.held, ctx.holding, ctx.placeMode ? 1 : 0, pressed ? 1 : 0);
        return ClearState::Working;
    }
    if (ticks_ == kDropMeasureTicks) {   // MEASURED, the hand still full: the input-seam result, not assumed
        // MEASURED HALT-fact, LABELED (not a silent mask): the reflection input stub does not run the
        // drop body (chippile InpActEvt_use precedent) -> the drop is not input-seam-faithful. Clear at
        // the effect seam, ONE reasoned verb per slot: grabbing_actor -> PHC release; holding_actor
        // (the hand item / morph carry) -> throwHoldingProp (the SDK's "drop the held prop").
        usedEffectFallback_ = true;
        void* cls = R::FindClass(P::name::MainPlayerClass);
        void* throwFn = cls ? R::FindFunction(cls, L"throwHoldingProp") : nullptr;
        UE_LOGW("director/ClearHand: InpActEvt_drop INERT (measured) -- effect-seam clear: "
                "release(grabbing=%p) + throwHoldingProp(holding=%p) fn=%p", ctx.held, ctx.holding, throwFn);
        if (ctx.held) E::ReleaseMainPlayerGrabIfHolding(ctx.player, ctx.held);
        if (ctx.holding && throwFn) { ue_wrap::ParamFrame pf(throwFn); ue_wrap::Call(ctx.player, pf); }
        return ClearState::Working;
    }
    if (ticks_ >= kDropMeasureTicks * 2) {   // still full -> honest failure, not a silent deadline
        UE_LOGW("director/ClearHand: STILL full after effect-seam clear (grabbing=%p holding=%p place=%d) "
                "-- no known verb emptied the slot; failing the run", ctx.held, ctx.holding, ctx.placeMode ? 1 : 0);
        failed_ = true;
        why_ = "the drop key and the effect-seam release both left the hand full";
        return ClearState::Failed;
    }
    return ClearState::Working;
}

ClearState ClearHand::Tick() {
    PlayerContext ctx;
    if (!ctx.Refresh()) {
        why_ = "the local player is not possessed or its state could not be read";
        return ClearState::Failed;
    }
    return Tick(ctx);
}

void ClearHand::LogCleared() const {
    UE_LOGI("director/ClearHand: hand cleared after %d ticks (input-seam-faithful=%d)", ticks_,
            usedEffectFallback_ ? 0 : 1);
}

void AddWalkGrabProcesses(ControlManager& mgr, DirectorGoal& goal) {
    g_clearHandUsedEffectFallback = false;   // reset per run
    mgr.Add(std::make_unique<ClearHandProcess>(goal));
    mgr.Add(std::make_unique<GotoProcess>(goal, /*onLevel*/ false));
    mgr.Add(std::make_unique<GrabProcess>(goal));
}

void AddWalkToProcesses(ControlManager& mgr, DirectorGoal& goal) {
    g_clearHandUsedEffectFallback = false;   // reset per run
    mgr.Add(std::make_unique<ClearHandProcess>(goal));
    mgr.Add(std::make_unique<GotoProcess>(goal, /*onLevel*/ true));
    mgr.Add(std::make_unique<ReachProcess>(goal));
}

void AddCarryToProcesses(ControlManager& mgr, DirectorGoal& goal) {
    // A carry walk keeps the hand's prop, and the stage's teleport (the game's teleportWObackrooms) would drop
    // it, move the pawn and re-grab the prop with a null component: a release/re-grab pair and a prop jump in
    // the very stream the drill judges. The walker grabbed near the base, so there is little to save either.
    goal.walkFromHere = true;
    mgr.Add(std::make_unique<GotoProcess>(goal, /*onLevel*/ true, /*carry*/ true));
    mgr.Add(std::make_unique<ReachProcess>(goal));
}

// Honesty accessor for the verdict: did ClearHand have to fall back to the effect seam because
// the input-seam drop was measured inert (i.e. the drop was NOT authority-equivalent to a human)?
bool DidClearHandUseEffectFallback() { return g_clearHandUsedEffectFallback; }

}  // namespace coop::director
