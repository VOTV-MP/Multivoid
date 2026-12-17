// coop/dev/building_state_drill_hit_host.cpp -- the building state drill's hit arms, the host's half: a long wall, the plan the
// client walks and aims by, the wait for the crowbar in its hand, the hit judged where the host serves it (hit_intent's
// observer), and the mark behind it. See coop/dev/building_state_drill.h; the client's half is building_state_drill_hit_client.cpp.

#include "building_state_drill_detail.h"

#include "coop/building/building_birth.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/building_state_drill.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/hit_intent.h"
#include "coop/player/players_registry.h"
#include "harness/autotest/peer_signal.h"
#include "ue_wrap/actors/custom_wall.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace coop::dev::building_state_drill::detail::hit {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace CW = ue_wrap::custom_wall;
namespace BS = coop::building_state;
namespace N  = coop::net;
using coop::rig_verdict::Outcome;
using ue_wrap::FVector;

constexpr uint64_t kBoundMs = 180000;   // a bound says INVALID, never a verdict
constexpr uint64_t kPollMs = 250;
constexpr float kAheadCm = 350.f;       // the wall's middle is this far ahead of the host's player
constexpr float kLongScaleX = 6.f;      // about 6 m (M2 measures it)
constexpr float kEndScaleX = 10.f;      // wall_hit_end's wall, long enough that its end is far from its origin
constexpr float kStandCm = 80.f;        // the client stands this far in front of the struck face
constexpr float kEndInCm = 150.f;       // and wall_hit_end strikes this far in from the wall's end
constexpr float kOldRuleCm = 300.f;     // the origin rule the wall's test replaced (hit_judge::kTargetRadiusCm)
constexpr float kOldRuleMarginCm = 30.f;
constexpr float kEyeAboveCm = 60.f;     // a player's eye above its capsule's centre
constexpr float kEdgeCm = 20.f;         // the struck height stays this far inside the wall's top and bottom
constexpr float kWallScaleZ = 3.f;      // the hit arms' wall is 300 cm tall, so it stands above the base's rising ground
constexpr float kAboveGroundCm = 100.f; // the struck height above the ground under the struck point
constexpr float kBelowWallCm = 200.f;   // the ground trace runs this far under the wall's bottom
constexpr float kBuriedCm = 30.f;       // a ground this close to the wall's top leaves no face to strike: the point is buried
constexpr float kHostFeetCm = 90.f;     // a player's capsule centre above its feet, when its bounds do not read
constexpr float kFaceBeyondCm = 10.f;   // the placement's line runs this far past the struck point, as the host's judge's does
constexpr int kPlacements = 4;          // the wall is placed at most this many times around the host
constexpr uint8_t kVisibilityChannel = 0;   // TraceTypeQuery1: the channel the player's own swing traces
constexpr float kDegToRad = 0.017453292f;
constexpr float kMinDet = 0.2f;         // |cos 2 yaw| the wall's bounds need to give its half length and thickness apart
constexpr const wchar_t* kCrowbar = L"crowbar";

enum class Phase : uint8_t { WaitClient, WallSent, ReplacedSent, ReplacedTold, WallOk, PlanTold, Swinging, Told };

Phase    g_phase = Phase::WaitClient;
uint64_t g_phaseMs = 0;
uint64_t g_polledMs = 0;

ue_wrap::CachedObjRef g_wall;
uint32_t g_targetEid = 0;   // the element id the observer reads for: the wall's, or the nail's of the nail hit arms (WatchTarget)
std::wstring g_wallKey;
float    g_preHealth = 0.f;
bool     g_hitPosted = false;

// The host as the wall was first placed from it: each later placement turns the wall's direction a quarter turn about it.
FVector  g_hostAt;
float    g_headingDeg = 0.f;
float    g_feetZ = 0.f;
float    g_wallYaw = 0.f;
int      g_tries = 0;

// What hit_intent's observer said of the target's intents, as it said it: the first that is served or refused for no timing reason
// (the forge legs' verdict), whether any was served, the first refusal that is no timing one (the green legs' failure), and the
// counts the bound's INVALID names.
struct Said {
    bool        seen = false, served = false;
    const char* reason = nullptr;
} g_first;
bool        g_servedSeen = false;
const char* g_badReason = nullptr;
uint32_t    g_judged = 0, g_refused = 0;
const char* g_lastRefusal = nullptr;

// A refusal of the pose the host held when the swing arrived (no eye yet, the aim a tick behind): the client's next swing is
// judged again.
bool IsTimingRefusal(const char* reason) {
    return reason && (std::strcmp(reason, "no eye") == 0 || std::strcmp(reason, "not facing") == 0);
}

void OnServed(uint32_t eid, bool served, const char* reason) {
    if (eid != g_targetEid || g_targetEid == 0) return;
    ++g_judged;
    if (!served) {
        ++g_refused;
        g_lastRefusal = reason ? reason : "no reason";
    }
    // A forge leg is decided by a served intent or a refusal that is no timing one; a timing refusal is swung again.
    if (!g_first.seen && (served || !IsTimingRefusal(reason))) g_first = Said{true, served, reason};
    if (served) g_servedSeen = true;
    else if (!IsTimingRefusal(reason) && !g_badReason) g_badReason = reason ? reason : "no reason";
}

void Enter(Phase p) {
    g_phase = p;
    g_phaseMs = coop::net::NowMs();
    ForgetSends();
}

bool Bounded(uint64_t now, const char* what) {
    if (now - g_phaseMs < kBoundMs) return false;
    End(Outcome::Invalid, "%s within %llu s", what, static_cast<unsigned long long>(kBoundMs / 1000));
    return true;
}

// The bound of the swinging phase: its INVALID names what the host judged, so a refusal that keeps coming reads as such.
bool BoundedSwinging(uint64_t now, const char* what) {
    char text[200];
    std::snprintf(text, sizeof(text), "%s (%s)", what, JudgedText().c_str());
    return Bounded(now, text);
}

// The dev knob of the retry leg (host only): the first placement is taken as blocked, whatever stands in its way.
bool ForceBlock() {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::building_state_drill_force_block);
    return on;
}

bool IsForgeArm() { return CurrentArm() == Arm::WallHitFar || CurrentArm() == Arm::WallHitAir; }

const char* ForgeReason() { return CurrentArm() == Arm::WallHitFar ? "out of reach" : "not on target"; }

std::string HitName(uint32_t eid) { return std::string("bsd-hit-") + std::to_string(eid); }

// The lowest point of the host's player's body, else its centre less a capsule's half height.
float FeetZ(void* player, float centreZ) {
    FVector o, e;
    return E::GetActorBounds(player, true, o, e) ? o.Z - e.Z : centreZ - kHostFeetCm;
}

// One point the client strikes: where it stands, what it aims at, the ground under that point, and whether the wall is buried there.
struct Strike {
    FVector stand{}, target{};
    float   groundZ = 0.f;
    bool    buried = false;
};

// The ground under a point of the wall's face: the first thing a Visibility line meets, going down from the wall's top to
// `bottomZ` less kBelowWallCm, the wall itself ignored; the wall's bottom when the line meets nothing. False when it cannot run.
bool GroundUnder(void* player, void* wall, float x, float y, float topZ, float bottomZ, float& groundZ) {
    void* const ignore[] = {wall};
    ue_wrap::trace::Hit hit;
    if (!ue_wrap::trace::LineHitChannel(player, {x, y, topZ}, {x, y, bottomZ - kBelowWallCm}, kVisibilityChannel, ignore, 1,
                                        &hit)) {
        End(Outcome::Invalid, "the host could not trace the ground under the wall's face");
        return false;
    }
    groundZ = hit.blocked ? hit.point.Z : bottomZ;
    return true;
}

// Where the client stands and the point it strikes, from the wall's own bounds. The wall stands turned a quarter turn from the
// host's facing, so it is long along its own axis `u` (its local X) and thin along `n`, and its world bounds are the box's
// axis-aligned hull: half extents e.X = |cos| a + |sin| b and e.Y = |sin| a + |cos| b, solved for the box's half length a and
// half thickness b. Near a diagonal the two equations are one, and the wall is not measured. The client's side is the host's.
// `strike` is the one point the client strikes: wall_hit_end's end, else the wall's middle. Its height is a hand's reach
// (kAboveGroundCm) above the ground under it, inside the wall's bounds.
bool Measure(void* player, void* wall, const FVector& here, Strike& strike) {
    FVector o, e, loc;
    ue_wrap::FRotator rot;
    if (!E::GetActorBounds(wall, true, o, e) || !E::TryGetActorLocation(wall, loc) || !E::TryGetActorRotation(wall, rot)) {
        End(Outcome::Invalid, "the host could not read the wall's bounds");
        return false;
    }
    const float rad = rot.Yaw * kDegToRad;
    const float ux = std::cos(rad), uy = std::sin(rad);   // the wall's long axis, and its thin axis n = (-uy, ux)
    const float c = std::fabs(ux), s = std::fabs(uy), det = c * c - s * s;
    if (!(std::fabs(det) >= kMinDet)) {
        End(Outcome::Invalid, "the host faces within a few degrees of a diagonal, so the wall's bounds do not give its own axes "
                              "(yaw %.1f)", static_cast<double>(rot.Yaw));
        return false;
    }
    const float a = (c * e.X - s * e.Y) / det, b = (c * e.Y - s * e.X) / det;
    if (!(a > 0.f && b > 0.f)) {
        End(Outcome::Invalid, "the wall's bounds give no box (half length %.0f, half thickness %.0f)", static_cast<double>(a),
            static_cast<double>(b));
        return false;
    }
    const float nx = -uy, ny = ux;
    const float side = (here.X - o.X) * nx + (here.Y - o.Y) * ny >= 0.f ? 1.f : -1.f;
    float t = 0.f;   // along u from the bounds' centre
    if (CurrentArm() == Arm::WallHitEnd) {
        // The end whose struck point is further from the wall's origin: the origin may sit at either end or at the middle.
        const float originAlong = (o.X - loc.X) * ux + (o.Y - loc.Y) * uy;
        t = std::fabs(originAlong - a) >= std::fabs(originAlong + a) ? -(a - kEndInCm) : (a - kEndInCm);
    }
    const float zMin = o.Z - e.Z + kEdgeCm, zMax = o.Z + e.Z - kEdgeCm;
    if (!(zMin <= zMax)) {
        End(Outcome::Invalid, "the wall is too low to strike: its bounds span %.0f cm", static_cast<double>(2.f * e.Z));
        return false;
    }
    const float topZ = o.Z + e.Z;
    const auto pointAt = [&](float along, Strike& st) {
        const float faceX = o.X + along * ux + side * b * nx, faceY = o.Y + along * uy + side * b * ny;
        if (!GroundUnder(player, wall, faceX, faceY, topZ, o.Z - e.Z, st.groundZ)) return false;
        st.buried = st.groundZ >= topZ - kBuriedCm;
        st.stand = {faceX + side * kStandCm * nx, faceY + side * kStandCm * ny, here.Z};
        st.target = {faceX, faceY, std::clamp(st.groundZ + kAboveGroundCm, zMin, zMax)};
        return true;
    };
    if (!pointAt(t, strike)) return false;
    const FVector& target = strike.target;
    const float dx = target.X - loc.X, dy = target.Y - loc.Y, dz = target.Z - loc.Z;
    const float fromOrigin = std::sqrt(dx * dx + dy * dy + dz * dz);
    UE_LOGI("building-state: M2 the wall's yaw %.1f, half length %.0f, half thickness %.0f, bounds x %.0f..%.0f y %.0f..%.0f z "
            "%.0f..%.0f, its origin (%.0f,%.0f,%.0f); the struck point is %.0f cm from the origin (the old rule's limit is %.0f cm: %s)",
            static_cast<double>(rot.Yaw), static_cast<double>(a), static_cast<double>(b), static_cast<double>(o.X - e.X),
            static_cast<double>(o.X + e.X), static_cast<double>(o.Y - e.Y), static_cast<double>(o.Y + e.Y),
            static_cast<double>(o.Z - e.Z), static_cast<double>(o.Z + e.Z), static_cast<double>(loc.X),
            static_cast<double>(loc.Y), static_cast<double>(loc.Z), static_cast<double>(fromOrigin),
            static_cast<double>(kOldRuleCm), fromOrigin > kOldRuleCm ? "refused" : "passed");
    if (CurrentArm() == Arm::WallHitEnd && !(fromOrigin > kOldRuleCm + kOldRuleMarginCm)) {
        End(Outcome::Invalid, "the end is within 300 cm of the origin, so the old rule cannot be told apart (%.0f cm)",
            static_cast<double>(fromOrigin));
        return false;
    }
    return true;
}

// The wall's next placement, built: kAheadCm from the host along its facing turned a quarter turn per earlier try, the wall's long
// axis a quarter turn further, so the wall never runs through the host nor along its line of sight.
void PlaceWall() {
    const float heading = g_headingDeg + 90.f * static_cast<float>(g_tries);
    const float rad = heading * kDegToRad;
    const float yaw = heading + 90.f;
    const FVector at{g_hostAt.X + std::cos(rad) * kAheadCm, g_hostAt.Y + std::sin(rad) * kAheadCm, g_feetZ};
    const FVector scale{CurrentArm() == Arm::WallHitEnd ? kEndScaleX : kLongScaleX, kDrillWallScale.Y, kWallScaleZ};
    void* const wall = MakeWallAt(at, yaw, scale);
    if (!wall) {
        End(Outcome::Invalid, "the host could not build the long wall");
        return;
    }
    ++g_tries;
    g_wallYaw = yaw;
    g_wall.Set(wall);
    g_wallKey = ue_wrap::prop::GetInteractableKeyString(wall);
    coop::hit_intent::dev::SetServedObserver(&OnServed);
    UE_LOGI("building-state: the hit arm built a wall of scale x %.0f ahead of the host", static_cast<double>(scale.X));
    Enter(Phase::WallSent);
}

void Stage() {
    void* const player = coop::players::Registry::Get().Local();
    FVector here;
    if (!player || !E::TryGetActorLocation(player, here)) {
        End(Outcome::Invalid, "the host's player could not be read");
        return;
    }
    const FVector fwd = E::GetActorForwardVector(player);
    if (!(std::hypot(fwd.X, fwd.Y) > 0.1f)) {
        End(Outcome::Invalid, "the host's facing could not be read");
        return;
    }
    g_hostAt = here;
    g_headingDeg = std::atan2(fwd.Y, fwd.X) / kDegToRad;
    g_feetZ = FeetZ(player, here.Z);
    g_tries = 0;
    PlaceWall();
}

// Whether the swing's own line from `stand` at the eye to `target`, carried a little past it, meets the wall first. True when it
// does; else `who`, `at` and `dist` say what it met first, where, and how far that is from the struck point (`hasAt` false when it
// met nothing). False with `traced` false when it could not run.
bool LineMeetsWall(void* player, void* wall, const FVector& stand, const FVector& target, bool& traced, std::wstring& who,
                   FVector& at, bool& hasAt, float& dist) {
    hasAt = false;
    traced = true;
    const FVector eye{stand.X, stand.Y, stand.Z + kEyeAboveCm};
    const float dx = target.X - eye.X, dy = target.Y - eye.Y, dz = target.Z - eye.Z;
    const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (!(len > 1.f)) {   // a NaN, or a point on the eye, has no line
        traced = false;
        End(Outcome::Invalid, "the stand point and the struck point coincide (%.1f cm)", static_cast<double>(len));
        return false;
    }
    const float k = kFaceBeyondCm / len;
    const FVector end{target.X + dx * k, target.Y + dy * k, target.Z + dz * k};
    ue_wrap::trace::Hit first;
    if (!ue_wrap::trace::LineHitChannel(player, eye, end, kVisibilityChannel, nullptr, 0, &first)) {
        traced = false;
        End(Outcome::Invalid, "the host could not trace the line to the wall's face");
        return false;
    }
    if (first.blocked && first.actor == wall) return true;
    if (!first.blocked) {
        who = L"nothing";
        return false;
    }
    who = first.actor && R::IsLive(first.actor) ? R::ClassNameOf(first.actor) : std::wstring(L"an unreadable actor");
    at = first.point;
    hasAt = true;
    const float px = at.X - target.X, py = at.Y - target.Y, pz = at.Z - target.Z;
    dist = std::sqrt(px * px + py * py + pz * pz);
    return false;
}

// Whether the wall's face is clear at the point this arm strikes (wall_hit_end's end, else the middle), and nowhere else: a
// point no swing strikes does not decide the placement. Said as one line naming the point and, when blocked, what stands
// there; false with `traced` false when the drill is over.
bool PlacementClear(void* player, void* wall, const Strike& p, bool& traced) {
    const char* const name = CurrentArm() == Arm::WallHitEnd ? "end" : "middle";
    const double ground = static_cast<double>(p.groundZ);
    if (p.buried) {
        UE_LOGI("building-state: wall placement %d yaw %.1f: %s blocked: buried, ground z=%.0f", g_tries,
                static_cast<double>(g_wallYaw), name, ground);
        return false;
    }
    std::wstring who;
    FVector at{};
    bool hasAt = false;
    float dist = 0.f;
    const bool clear = LineMeetsWall(player, wall, p.stand, p.target, traced, who, at, hasAt, dist);
    if (!traced) return false;
    if (clear) {
        UE_LOGI("building-state: wall placement %d yaw %.1f: %s clear, ground z=%.0f", g_tries, static_cast<double>(g_wallYaw),
                name, ground);
    } else if (hasAt) {
        UE_LOGI("building-state: wall placement %d yaw %.1f: %s blocked by %ls at %.0f,%.0f,%.0f (%.0f cm from the struck "
                "point), ground z=%.0f",
                g_tries, static_cast<double>(g_wallYaw), name, who.c_str(), static_cast<double>(at.X), static_cast<double>(at.Y),
                static_cast<double>(at.Z), static_cast<double>(dist), ground);
    } else {
        UE_LOGI("building-state: wall placement %d yaw %.1f: %s blocked by %ls (the line met no face), ground z=%.0f", g_tries,
                static_cast<double>(g_wallYaw), name, who.c_str(), ground);
    }
    return clear;
}

Strike g_strike;   // the point the client strikes: wall_hit_end's end, else the wall's middle

// The hit was served: the wall's health must have fallen, and the client's copy is then told to say the host's.
void JudgeServed(uint64_t now) {
    if (!g_hitPosted) {
        g_hitPosted = true;
        PS::Mark(HitName(g_targetEid).c_str(), "served");
    }
    void* const wall = g_wall.Get();
    if (!wall) {   // one swing broke the wall: the leg's ending is the destroy
        if (!HasSent(N::kBuildingStateDestroy, g_targetEid)) {
            Bounded(now, "the hit broke the wall and the lane sent no destroy of it");
            return;
        }
        BS::Mark gone;
        gone.step = kStepGone;
        gone.present = false;
        gone.key = g_wallKey;
        if (SayMark(g_targetEid, gone)) Enter(Phase::Told);
        return;
    }
    float health = 0.f;
    if (!CW::ReadHealth(wall, health)) {
        End(Outcome::Invalid, "the host could not read its wall's health after the hit");
        return;
    }
    if (!(health < g_preHealth - 0.001f)) {
        End(Outcome::Fail, "the host served a client's swing at the wall and its health stayed %.2f", static_cast<double>(health));
        return;
    }
    if (health <= 0.f) {   // dying: the destroy follows
        Bounded(now, "the wall's health reached 0 and the wall was not destroyed");
        return;
    }
    if (!HasSent(N::kBuildingStateState, g_targetEid)) {
        Bounded(now, "the lane sent no state of the damaged wall");
        return;
    }
    UE_LOGI("building-state: the host served the hit: the wall's health fell from %.2f to %.2f", static_cast<double>(g_preHealth),
            static_cast<double>(health));
    if (SayMark(g_targetEid, MarkOf(kStepWallHit, wall))) Enter(Phase::Told);
}

// A forge leg: the first word of the host's judge on the wall's intent is the verdict.
void JudgeForge() {
    if (!g_hitPosted) {
        g_hitPosted = true;
        PS::Mark(HitName(g_targetEid).c_str(), "judged");
    }
    if (g_first.served) {
        End(Outcome::Fail, "the host served a swing claimed at a point it must refuse (%s)", ForgeReason());
    } else if (g_first.reason && std::strcmp(g_first.reason, ForgeReason()) == 0) {
        End(Outcome::Pass, "the host refused a client's swing claimed at a point it must refuse: %s", g_first.reason);
    } else {
        End(Outcome::Fail, "the host refused the forged swing for '%s', not '%s'", g_first.reason ? g_first.reason : "no reason",
            ForgeReason());
    }
}

}  // namespace

void WatchTarget(uint32_t eid) {
    g_targetEid = eid;
    coop::hit_intent::dev::SetServedObserver(&OnServed);
}

bool ServedSeen() { return g_servedSeen; }

const char* BadReason() { return g_badReason; }

std::string JudgedText() {
    char text[160];
    std::snprintf(text, sizeof(text), "%u swings judged, %u refused, last refusal: %s", g_judged, g_refused,
                  g_lastRefusal ? g_lastRefusal : "none");
    return text;
}

// The plan the client walks and aims by: the target's element id, where it stands, and the point it strikes.
void TellPlan(uint32_t eid, const FVector& stand, const FVector& target) {
    char text[200];
    std::snprintf(text, sizeof(text), "%u %.1f %.1f %.1f %.1f %.1f %.1f", eid, static_cast<double>(stand.X),
                  static_cast<double>(stand.Y), static_cast<double>(stand.Z), static_cast<double>(target.X),
                  static_cast<double>(target.Y), static_cast<double>(target.Z));
    PS::Mark("bsd-hit-plan", text);
}

void TellJudged(uint32_t eid, const char* what) { PS::Mark(HitName(eid).c_str(), what); }

void HostTick(coop::net::Session& session) {
    const uint64_t now = coop::net::NowMs();
    if (g_phaseMs == 0) g_phaseMs = now;
    if (now - g_polledMs < kPollMs) return;
    g_polledMs = now;
    WatchSends();
    std::string text;
    switch (g_phase) {
    case Phase::WaitClient:
        if (!session.IsSlotWorldReady(1) || !PS::Peek("bsd-ready-1", text)) {
            Bounded(now, "no word that the client's replay settled");
            return;
        }
        Stage();
        return;
    case Phase::WallSent: {
        void* const wall = g_wall.Get();
        g_targetEid = EidOf(wall);
        if (!wall || !g_targetEid || !HasSent(N::kBuildingStateBirth, g_targetEid)) {
            Bounded(now, "the lane sent no birth of the long wall");
            return;
        }
        void* const player = coop::players::Registry::Get().Local();
        FVector here;
        if (!player || !E::TryGetActorLocation(player, here)) {
            End(Outcome::Invalid, "the host's player could not be read");
            return;
        }
        if (!Measure(player, wall, here, g_strike)) return;
        bool traced = true;
        // The knob's leg: the first placement counts as blocked, so the retry below runs without a real blocker.
        const bool forced = g_tries == 1 && ForceBlock();
        if (forced) UE_LOGI("building-state: wall placement %d yaw %.1f: blocked (forced)", g_tries, static_cast<double>(g_wallYaw));
        if (forced || !PlacementClear(player, wall, g_strike, traced)) {
            if (!traced) return;
            if (g_tries >= kPlacements) {
                End(Outcome::Invalid, "no placement around the host left the wall's face clear (tries %d)", g_tries);
                return;
            }
            // Another quarter turn about the host, the blocked wall gone: the new wall is placed once the client has said its
            // copy of this one is gone (the destroy is sent, then a mark of it is judged where the client applied the destroy).
            if (!E::DestroyActor(wall)) {
                End(Outcome::Invalid, "the host could not destroy its blocked wall");
                return;
            }
            // Not Enter(): it forgets the sends, and the destroy may already have been sent from inside DestroyActor.
            g_phase = Phase::ReplacedSent;
            g_phaseMs = now;
            return;
        }
        if (SayMark(g_targetEid, MarkOf(kStepWall, wall))) Enter(Phase::WallOk);
        return;
    }
    case Phase::ReplacedSent: {
        if (!HasSent(N::kBuildingStateDestroy, g_targetEid)) {
            Bounded(now, "the lane sent no destroy of the blocked wall");
            return;
        }
        BS::Mark gone;
        gone.step = kStepReplacedGone;
        gone.present = false;
        gone.key = g_wallKey;
        if (SayMark(g_targetEid, gone)) Enter(Phase::ReplacedTold);
        return;
    }
    case Phase::ReplacedTold:
        // The client's word carries the eid it judged, so an earlier retry's word is not read for this one.
        if (PS::Peek("bsd-okrep-1", text) && text == std::to_string(g_targetEid)) {
            UE_LOGI("building-state: the client's copy of the blocked wall (eid=%u) is gone; the wall is placed again", g_targetEid);
            PlaceWall();
        } else {
            Bounded(now, "no word of the client's copy of the blocked wall being gone");
        }
        return;
    case Phase::WallOk:
        if (PS::Peek("bsd-ok2-1", text)) {
            TellPlan(g_targetEid, g_strike.stand, g_strike.target);
            Enter(Phase::PlanTold);
        } else {
            Bounded(now, "no word of the client judging the wall's mark");
        }
        return;
    case Phase::PlanTold: {
        // The client takes the crowbar only once it stands at the plan's point with its own trace on the wall's copy.
        void* const wall = g_wall.Get();
        if (coop::hand_item::HeldItem(1) != kCrowbar) {
            Bounded(now, "the crowbar never showed in the client's hand");
            return;
        }
        if (!wall || !CW::ReadHealth(wall, g_preHealth)) {
            End(Outcome::Invalid, "the host could not read its wall's health before the hit");
            return;
        }
        PS::Mark("bsd-crowbar-1");
        UE_LOGI("building-state: the host saw the crowbar in slot 1's hand; the wall's health is %.2f",
                static_cast<double>(g_preHealth));
        Enter(Phase::Swinging);
        return;
    }
    case Phase::Swinging:
        if (IsForgeArm()) {
            if (g_first.seen) JudgeForge();
            else BoundedSwinging(now, "the host judged no swing of the client's that decides the forged claim");
            return;
        }
        if (g_servedSeen) {
            JudgeServed(now);
        } else if (g_badReason) {
            End(Outcome::Fail, "the host refused a client's swing at the wall: %s", g_badReason);
        } else {
            BoundedSwinging(now, "the host served no swing of the client's");
        }
        return;
    case Phase::Told:
        if (PS::Peek("bsd-okhit-1", text) || PS::Peek("bsd-ok5-1", text)) {
            End(Outcome::Pass, "a client's swing at the host's long wall reached the host as a hit, the host's health fell, and "
                               "the client's copy says the host's health and crack");
        } else {
            Bounded(now, "no word of the client judging the hit's mark");
        }
        return;
    }
}

}  // namespace coop::dev::building_state_drill::detail::hit
