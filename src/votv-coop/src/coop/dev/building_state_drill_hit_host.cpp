// coop/dev/building_state_drill_hit_host.cpp -- the building state drill's hit arms, the host's half: a long wall, the plan the
// client walks and aims by, the wait for the crowbar in its hand, the hit judged where the host serves it (hit_intent's
// observer), and the mark behind it. See coop/dev/building_state_drill.h; the client's half is building_state_drill_hit_client.cpp.

#include "building_state_drill_detail.h"

#include "coop/building/building_birth.h"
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
constexpr float kEndInCm = 40.f;        // and wall_hit_end strikes this far in from the wall's end
constexpr float kOldRuleCm = 300.f;     // the origin rule the wall's test replaced (hit_judge::kTargetRadiusCm)
constexpr float kOldRuleMarginCm = 30.f;
constexpr float kEyeAboveCm = 60.f;     // a player's eye above its capsule's centre
constexpr float kEdgeCm = 20.f;         // the struck height stays this far inside the wall's top and bottom
constexpr float kHostFeetCm = 90.f;     // a player's capsule centre above its feet, when its bounds do not read
constexpr const wchar_t* kCrowbar = L"crowbar";

enum class Phase : uint8_t { WaitClient, WallSent, WallOk, PlanTold, Swinging, Told };

Phase    g_phase = Phase::WaitClient;
uint64_t g_phaseMs = 0;
uint64_t g_polledMs = 0;

ue_wrap::CachedObjRef g_wall;
uint32_t g_wallEid = 0;
std::wstring g_wallKey;
float    g_preHealth = 0.f;
bool     g_hitPosted = false;

// What hit_intent's observer said of the wall's intents, as it said it: the first of them (the forge legs' verdict), whether
// any was served, and the first refusal that is no timing one (the green legs' failure).
struct Said {
    bool        seen = false, served = false;
    const char* reason = nullptr;
} g_first;
bool        g_servedSeen = false;
const char* g_badReason = nullptr;

// A refusal of the pose the host held when the swing arrived (no eye yet, the aim a tick behind): the client's next swing is
// judged again.
bool IsTimingRefusal(const char* reason) {
    return reason && (std::strcmp(reason, "no eye") == 0 || std::strcmp(reason, "not facing") == 0);
}

void OnServed(uint32_t eid, bool served, const char* reason) {
    if (eid != g_wallEid || g_wallEid == 0) return;
    if (!g_first.seen) g_first = Said{true, served, reason};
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

bool IsForgeArm() { return CurrentArm() == Arm::WallHitFar || CurrentArm() == Arm::WallHitAir; }

const char* ForgeReason() { return CurrentArm() == Arm::WallHitFar ? "out of reach" : "not on target"; }

std::string HitName(uint32_t eid) { return std::string("bsd-hit-") + std::to_string(eid); }

// The lowest point of the host's player's body, else its centre less a capsule's half height.
float FeetZ(void* player, float centreZ) {
    FVector o, e;
    return E::GetActorBounds(player, true, o, e) ? o.Z - e.Z : centreZ - kHostFeetCm;
}

// Where the client stands and the point it strikes, from the wall's own bounds. The wall stands at yaw 0, so its bounds are
// exact: it is long along X, and thin along Y. The client's side is the host's.
bool Measure(void* wall, const FVector& here, FVector& stand, FVector& target) {
    FVector o, e, loc;
    if (!E::GetActorBounds(wall, true, o, e) || !E::TryGetActorLocation(wall, loc)) {
        End(Outcome::Invalid, "the host could not read the wall's bounds");
        return false;
    }
    const float side = here.Y >= o.Y ? 1.f : -1.f;
    const float faceY = o.Y + side * e.Y;
    float x = o.X;
    if (CurrentArm() == Arm::WallHitEnd) {
        // The end whose struck point is further from the wall's origin: the origin may sit at either end or at the middle.
        const float lo = o.X - e.X, hi = o.X + e.X;
        x = std::fabs(lo - loc.X) >= std::fabs(hi - loc.X) ? lo + kEndInCm : hi - kEndInCm;
    }
    const float zMin = o.Z - e.Z + kEdgeCm, zMax = o.Z + e.Z - kEdgeCm;
    if (!(zMin <= zMax)) {
        End(Outcome::Invalid, "the wall is too low to strike: its bounds span %.0f cm", static_cast<double>(2.f * e.Z));
        return false;
    }
    const float z = std::clamp(here.Z + kEyeAboveCm, zMin, zMax);
    stand = {x, faceY + side * kStandCm, here.Z};
    target = {x, faceY, z};
    const float dx = target.X - loc.X, dy = target.Y - loc.Y, dz = target.Z - loc.Z;
    const float fromOrigin = std::sqrt(dx * dx + dy * dy + dz * dz);
    UE_LOGI("building-state: M2 the wall's bounds x %.0f..%.0f y %.0f..%.0f z %.0f..%.0f, its origin (%.0f,%.0f,%.0f); the struck "
            "point is %.0f cm from the origin (the old rule's limit is %.0f cm: %s)",
            static_cast<double>(o.X - e.X), static_cast<double>(o.X + e.X), static_cast<double>(o.Y - e.Y),
            static_cast<double>(o.Y + e.Y), static_cast<double>(o.Z - e.Z), static_cast<double>(o.Z + e.Z),
            static_cast<double>(loc.X), static_cast<double>(loc.Y), static_cast<double>(loc.Z),
            static_cast<double>(fromOrigin), static_cast<double>(kOldRuleCm), fromOrigin > kOldRuleCm ? "refused" : "passed");
    if (CurrentArm() == Arm::WallHitEnd && !(fromOrigin > kOldRuleCm + kOldRuleMarginCm)) {
        End(Outcome::Invalid, "the end is within 300 cm of the origin, so the old rule cannot be told apart (%.0f cm)",
            static_cast<double>(fromOrigin));
        return false;
    }
    return true;
}

void Stage() {
    void* const player = coop::players::Registry::Get().Local();
    FVector here;
    if (!player || !E::TryGetActorLocation(player, here)) {
        End(Outcome::Invalid, "the host's player could not be read");
        return;
    }
    const FVector fwd = E::GetActorForwardVector(player);
    const FVector at{here.X + fwd.X * kAheadCm, here.Y + fwd.Y * kAheadCm, FeetZ(player, here.Z)};
    const FVector scale{CurrentArm() == Arm::WallHitEnd ? kEndScaleX : kLongScaleX, kDrillWallScale.Y, kDrillWallScale.Z};
    void* const wall = MakeWallAt(at, 0.f, scale);
    if (!wall) {
        End(Outcome::Invalid, "the host could not build the long wall");
        return;
    }
    g_wall.Set(wall);
    g_wallKey = ue_wrap::prop::GetInteractableKeyString(wall);
    coop::hit_intent::dev::SetServedObserver(&OnServed);
    UE_LOGI("building-state: the hit arm built a wall of scale x %.0f ahead of the host", static_cast<double>(scale.X));
    Enter(Phase::WallSent);
}

// The plan the client walks and aims by: the wall's element id, where it stands, and the point it strikes.
void TellPlan(const FVector& stand, const FVector& target) {
    char text[200];
    std::snprintf(text, sizeof(text), "%u %.1f %.1f %.1f %.1f %.1f %.1f", g_wallEid, static_cast<double>(stand.X),
                  static_cast<double>(stand.Y), static_cast<double>(stand.Z), static_cast<double>(target.X),
                  static_cast<double>(target.Y), static_cast<double>(target.Z));
    PS::Mark("bsd-hit-plan", text);
}

FVector g_stand, g_target;

// The hit was served: the wall's health must have fallen, and the client's copy is then told to say the host's.
void JudgeServed(uint64_t now) {
    if (!g_hitPosted) {
        g_hitPosted = true;
        PS::Mark(HitName(g_wallEid).c_str(), "served");
    }
    void* const wall = g_wall.Get();
    if (!wall) {   // one swing broke the wall: the leg's ending is the destroy
        if (!HasSent(N::kBuildingStateDestroy, g_wallEid)) {
            Bounded(now, "the hit broke the wall and the lane sent no destroy of it");
            return;
        }
        BS::Mark gone;
        gone.step = kStepGone;
        gone.present = false;
        gone.key = g_wallKey;
        if (SayMark(g_wallEid, gone)) Enter(Phase::Told);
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
    if (!HasSent(N::kBuildingStateState, g_wallEid)) {
        Bounded(now, "the lane sent no state of the damaged wall");
        return;
    }
    UE_LOGI("building-state: the host served the hit: the wall's health fell from %.2f to %.2f", static_cast<double>(g_preHealth),
            static_cast<double>(health));
    if (SayMark(g_wallEid, MarkOf(kStepWallHit, wall))) Enter(Phase::Told);
}

// A forge leg: the first word of the host's judge on the wall's intent is the verdict.
void JudgeForge() {
    if (!g_hitPosted) {
        g_hitPosted = true;
        PS::Mark(HitName(g_wallEid).c_str(), "judged");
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
        g_wallEid = EidOf(wall);
        if (!wall || !g_wallEid || !HasSent(N::kBuildingStateBirth, g_wallEid)) {
            Bounded(now, "the lane sent no birth of the long wall");
            return;
        }
        void* const player = coop::players::Registry::Get().Local();
        FVector here;
        if (!player || !E::TryGetActorLocation(player, here)) {
            End(Outcome::Invalid, "the host's player could not be read");
            return;
        }
        if (!Measure(wall, here, g_stand, g_target)) return;
        if (SayMark(g_wallEid, MarkOf(kStepWall, wall))) Enter(Phase::WallOk);
        return;
    }
    case Phase::WallOk:
        if (PS::Peek("bsd-ok2-1", text)) {
            TellPlan(g_stand, g_target);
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
            else Bounded(now, "the host judged no swing of the client's");
            return;
        }
        if (g_servedSeen) {
            JudgeServed(now);
        } else if (g_badReason) {
            End(Outcome::Fail, "the host refused a client's swing at the wall: %s", g_badReason);
        } else {
            Bounded(now, "the host served no swing of the client's");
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
