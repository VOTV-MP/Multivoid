// coop/dev/building_state_drill_hit_client.cpp -- the building state drill's hit arms, the client's half: the walk to 80 cm in
// front of the host's long wall (or out from a nail's head), the aim at its copy, a crowbar in the hand, and the player's own swing
// every 600 ms until the host says its judge has spoken. The nail hit arms run it too, aiming by a probe line instead of the
// wall's use trace. See coop/dev/building_state_drill.h; the host's half is building_state_drill_hit_host.cpp.

#include "building_state_drill_detail.h"
#include "building_state_drill_nail_host.h"

#include "coop/building/hit_target_building.h"
#include "coop/dev/building_state_drill.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_hand.h"
#include "coop/element/building.h"
#include "coop/element/mirror_managers.h"
#include "coop/net/net_clock.h"
#include "coop/player/hit_judge.h"
#include "coop/player/players_registry.h"
#include "harness/autotest/peer_signal.h"
#include "ue_wrap/actors/custom_wall.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/engine_player_verbs.h"
#include "ue_wrap/engine/hit_result.h"
#include "ue_wrap/world/weapon_catalog.h"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>

namespace coop::dev::building_state_drill {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace E  = ue_wrap::engine;
namespace CW = ue_wrap::custom_wall;
namespace R  = ue_wrap::reflection;
using ue_wrap::FVector;

constexpr float kForgeFarCm = 100.f;   // wall_hit_far claims this far past the reach the judge allows
constexpr float kForgeAirCm = 50.f;    // wall_hit_air claims this far in front of the struck point
constexpr float kForgeBesideCm = 30.f; // nail_hit_air claims this far to the side of the struck point, across the nail's axis

// The swing the forge legs move the claim of: set only around the drill's own attack call, with the point it aims at.
bool    g_forging = false;
FVector g_aimAt{};
float   g_crowbarLength = 0.f;

FVector Unit(const FVector& from, const FVector& to) {
    const float dx = to.X - from.X, dy = to.Y - from.Y, dz = to.Z - from.Z;
    const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
    return len > 0.f ? FVector{dx / len, dy / len, dz / len} : FVector{};
}

}  // namespace

bool ForgeHitPoint(FVector& hitLoc) {
    if (!g_forging || !detail::IsForgeArm()) return false;
    const FVector eye = E::GetCameraLocation();
    const FVector aim = Unit(eye, g_aimAt);
    if (detail::IsForgeFarArm()) {
        const float reach = g_crowbarLength + coop::hit_judge::kReachSlackCm + kForgeFarCm;
        hitLoc = {eye.X + aim.X * reach, eye.Y + aim.Y * reach, eye.Z + aim.Z * reach};
    } else if (detail::IsNailHitArm()) {
        // Beside the nail: the stand lies on the nail's axis, so the flat perpendicular to the aim is the perpendicular to the nail.
        const float flat = std::hypot(aim.X, aim.Y);
        const FVector side = flat > 0.1f ? FVector{-aim.Y / flat, aim.X / flat, 0.f} : FVector{0.f, 1.f, 0.f};
        hitLoc = {hitLoc.X + side.X * kForgeBesideCm, hitLoc.Y + side.Y * kForgeBesideCm, hitLoc.Z};
    } else {
        hitLoc = {hitLoc.X - aim.X * kForgeAirCm, hitLoc.Y - aim.Y * kForgeAirCm, hitLoc.Z - aim.Z * kForgeAirCm};
    }
    UE_LOGI("building-state: the claim's point is forged to (%.0f,%.0f,%.0f)", static_cast<double>(hitLoc.X),
            static_cast<double>(hitLoc.Y), static_cast<double>(hitLoc.Z));
    return true;
}

namespace detail::hit {
namespace {

using coop::rig_verdict::Outcome;

constexpr uint64_t kSwingGapMs = 600;       // a player's swing rate, inside the host's intent budget
constexpr uint64_t kAimBoundMs = 3000;      // the client's own trace must be on the wall's copy by then
constexpr uint64_t kBoundMs = 180000;       // a bound says INVALID, never a verdict
constexpr float    kReachCm = 40.f;         // the walk ends this close to the stand point
constexpr int      kWalkDeadlineS = 120;
constexpr int      kAimTicks = 2;           // the player's trace is read on a tick the aim has been held for
constexpr int      kMaxSwings = 40;          // the host's word must come within this many swings (24 s), else INVALID
constexpr int      kSaidSwings = 3;           // the swings of a leg whose struck object is logged
constexpr float    kHealthTol = 0.01f;
constexpr const wchar_t* kCrowbar = L"crowbar";
constexpr const wchar_t* kCrowbarClass = L"prop_crowbar_C";

enum class Phase : uint8_t { WaitPlan, Walking, Aiming, AwaitCrowbar, Swinging, Idle };

Phase    g_phase = Phase::WaitPlan;
uint64_t g_phaseMs = 0;
uint32_t g_eid = 0;
FVector  g_stand{}, g_target{};
std::shared_ptr<coop::director::BackgroundWalk> g_walk;
uint64_t g_swingMs = 0;
int      g_aimed = 0, g_swings = 0;
float    g_startHealth = 0.f;
bool     g_stopped = false;

void To(Phase p) {
    g_phase = p;
    g_phaseMs = coop::net::NowMs();
}

bool Expired(uint64_t bound) { return coop::net::NowMs() - g_phaseMs >= bound; }

// How long the client waits for the host's plan: the host's setup before it is bounded as its own steps are, so the nail hit arms
// wait as long as the nail host's bound (a slow, correct setup is not the client's INVALID).
uint64_t PlanWaitMs() { return IsNailHitArm() ? nail::host::kBoundMs : kBoundMs; }

void* CopyOf(uint32_t eid) {
    auto* row = coop::element::BuildingMirrors().Get(eid);
    return row ? row->LiveActor() : nullptr;
}

// Turn this player's own view to the struck point, as creature_hit_drill does: the control rotation only, the player stays.
void Face(void* me) {
    void* const ctrl = E::GetController(me);
    if (ctrl) E::SetControlRotation(ctrl, coop::director::LookAt(E::GetCameraLocation(), g_target));
}

// The player's own interaction trace (mainPlayer_C::hitResult) strikes `copy`.
bool TraceOnCopy(void* me, void* copy) {
    ue_wrap::hit_result::Hit h;
    return ue_wrap::hit_result::ReadField(me, L"hitResult", &h) && h.blocking && h.actor == copy;
}

void ReadPlan() {
    std::string text;
    if (!PS::Peek("bsd-hit-plan", text)) return;
    // "<eid> <stand x y z> <target x y z>", as the host wrote it.
    const char* at = text.c_str();
    char* end = nullptr;
    const unsigned long eid = std::strtoul(at, &end, 10);
    float v[6] = {};
    bool ok = end != at && eid != 0;
    for (float& f : v) {
        if (!ok) break;
        at = end;
        f = std::strtof(at, &end);
        ok = end != at && std::isfinite(f);
    }
    if (!ok) {
        End(Outcome::Invalid, "the host's plan did not read: '%s'", text.c_str());
        return;
    }
    g_eid = static_cast<uint32_t>(eid);
    g_stand = {v[0], v[1], v[2]};
    g_target = {v[3], v[4], v[5]};
    if (!CopyOf(g_eid)) {
        End(Outcome::Invalid, "the client holds no copy of the host's piece (eid=%u) at the plan", g_eid);
        return;
    }
    g_walk = coop::director::StartBackgroundWalk(g_stand, kReachCm, kWalkDeadlineS);
    UE_LOGI("building-state: the client walks to (%.0f,%.0f,%.0f), 80 cm in front of the piece", static_cast<double>(g_stand.X),
            static_cast<double>(g_stand.Y), static_cast<double>(g_stand.Z));
    To(Phase::Walking);
}

void Walk() {
    const int state = g_walk ? g_walk->state.load() : 2;
    if (state == 0) return;
    if (state == 2) {
        End(Outcome::Invalid, "the client could not walk to 80 cm in front of the piece");
        return;
    }
    g_aimed = 0;
    To(Phase::Aiming);
}

// The crowbar's reach, for the forge legs: the claimed point is placed from it.
bool ReadCrowbarLength() {
    ue_wrap::weapon_catalog::Swing sw;
    if (!ue_wrap::weapon_catalog::Lookup(kCrowbar, sw) || !sw.canSwing || !(sw.length > 0.f)) {
        End(Outcome::Invalid, "the crowbar's swing row could not be read");
        return false;
    }
    g_crowbarLength = sw.length;
    return true;
}

// The probe of the nail hit arms, before any swing claims anything: the client's own line on the Visibility channel from its camera
// along its aim, as far as the target and a little past (the attack's own line, mainPlayer_C::attack), meets `copy`. A nail is no
// use target, so the player's own hitResult is not the gate. `met` says what the line met when it is not the nail.
struct ProbeMet {
    std::wstring who;
    float        fromTarget = 0.f;
    bool         blocked = false;
};

bool ProbeNail(void* me, void* copy, ProbeMet& met) {
    const FVector eye = E::GetCameraLocation();
    const ue_wrap::FRotator rot = E::GetCameraRotation();
    const float pitch = rot.Pitch * kDegToRad, yaw = rot.Yaw * kDegToRad;
    const FVector aim{std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), std::sin(pitch)};
    const float dx = g_target.X - eye.X, dy = g_target.Y - eye.Y, dz = g_target.Z - eye.Z;
    const float reach = std::sqrt(dx * dx + dy * dy + dz * dz) + kLineBeyondCm;
    const FVector end{eye.X + aim.X * reach, eye.Y + aim.Y * reach, eye.Z + aim.Z * reach};
    ue_wrap::trace::Hit first;
    if (!ue_wrap::trace::LineHitChannel(me, eye, end, kVisibilityChannel, nullptr, 0, &first)) {
        End(Outcome::Invalid, "the client could not trace the nail probe's line");
        return false;
    }
    met = ProbeMet{};
    if (first.blocked && first.actor == copy) return true;
    met.blocked = first.blocked;
    if (first.blocked) {
        met.who = first.actor && R::IsLive(first.actor) ? R::ClassNameOf(first.actor) : std::wstring(L"an unreadable actor");
        const float px = first.point.X - g_target.X, py = first.point.Y - g_target.Y, pz = first.point.Z - g_target.Z;
        met.fromTarget = std::sqrt(px * px + py * py + pz * pz);
    }
    return false;
}

void Aim(void* me) {
    void* const copy = CopyOf(g_eid);
    const bool nail = IsNailHitArm();
    if (!copy) {
        End(Outcome::Invalid, "the client's copy of the %s is gone while it aims", nail ? "nail" : "wall");
        return;
    }
    Face(me);
    ProbeMet met;
    if (!(nail ? ProbeNail(me, copy, met) : TraceOnCopy(me, copy))) {
        if (Done()) return;
        g_aimed = 0;
        if (!Expired(kAimBoundMs)) return;
        if (!nail) {
            End(Outcome::Invalid, "the client's own trace does not hit the wall's copy from 80 cm in front of it");
        } else if (met.blocked) {
            End(Outcome::Invalid, "the stand does not see the nail: the client's own line meets %ls, %.0f cm from the nail's point",
                met.who.c_str(), static_cast<double>(met.fromTarget));
        } else {
            End(Outcome::Invalid, "the stand does not see the nail: the client's own line meets nothing");
        }
        return;
    }
    if (++g_aimed < kAimTicks) return;
    if (!nail) {
        float health = 0.f;
        if (!CW::ReadHealth(copy, health)) {
            End(Outcome::Invalid, "the client could not read its copy's health");
            return;
        }
        g_startHealth = health;
    }
    if (IsForgeArm() && !ReadCrowbarLength()) return;
    if (!coop::dev::drill_hand::TakeIntoHandNow(kCrowbar, kCrowbarClass)) {
        End(Outcome::Invalid, "the crowbar could not be taken into the client's hand");
        return;
    }
    UE_LOGI("building-state: the client's own %s is on the %s's copy and a crowbar is in its hand", nail ? "line" : "trace",
            nail ? "nail" : "wall");
    To(Phase::AwaitCrowbar);
}

// What the swing's own trace struck, said for the first kSaidSwings swings of the leg: the object the claim is asked about.
void SayStruck(bool hit, const ue_wrap::hit_result::Hit& struck) {
    if (g_swings > kSaidSwings) return;
    const bool live = struck.actor && R::IsLive(struck.actor);
    const bool comp = struck.component && R::IsLive(struck.component);
    const std::wstring actorCls = live ? R::ClassNameOf(struck.actor) : std::wstring();
    const std::wstring compName = comp ? R::ToString(R::NameOf(struck.component)) : std::wstring();
    UE_LOGI("building-state: swing %d struck hit=%d actor=%ls copy=%d component=%ls at (%.0f,%.0f,%.0f)", g_swings, hit ? 1 : 0,
            live ? actorCls.c_str() : L"null", live && struck.actor == CopyOf(g_eid) ? 1 : 0, comp ? compName.c_str() : L"null",
            static_cast<double>(struck.location.X), static_cast<double>(struck.location.Y), static_cast<double>(struck.location.Z));
}

// One swing through the player's own attack. The forge legs move the claim of this swing alone.
void Swing(void* me) {
    g_forging = true;
    bool hit = false;
    ue_wrap::hit_result::Hit struck;
    const bool ran = E::InvokeMainPlayerAttack(me, &hit, &struck);
    g_forging = false;
    ++g_swings;
    if (!ran) {
        End(Outcome::Invalid, "the client's attack call failed");
        return;
    }
    SayStruck(hit, struck);
    // The red: the claim declined the swing at the wall, so the host is asked nothing and the wall stays as it was.
    if (CurrentArm() == Arm::HitOff && coop::hit_target_building::DeclinedCount() > 0) {
        End(Outcome::Fail, "a client's swing at a wall was not claimed");
        return;
    }
    if (CurrentArm() == Arm::NailHitOff && coop::hit_target_building::DeclinedNailCount() > 0) {
        End(Outcome::Fail, "a client's swing at a nail was not claimed");
        return;
    }
    if (coop::hit_target_building::UnboundCount() > 0) {
        End(Outcome::Fail, "the client's copy of the piece is bound to no element, so its swing at it was lost");
        return;
    }
}

void Swinging(void* me) {
    std::string text;
    if (PS::Peek(("bsd-hit-" + std::to_string(g_eid)).c_str(), text)) {
        To(Phase::Idle);
        return;
    }
    void* const copy = CopyOf(g_eid);
    float health = 0.f;
    // The copy's own health falling says the host's state is in: no further swing, so the mark's health stays the copy's.
    if (!IsNailHitArm() && copy && CW::ReadHealth(copy, health) && health < g_startHealth - kHealthTol) g_stopped = true;
    if (!copy) g_stopped = true;   // broken: the destroy is the leg's ending
    Face(me);
    if (g_stopped) {
        if (Expired(kBoundMs)) End(Outcome::Invalid, "the host's word on the swing did not come");
        return;
    }
    const uint64_t now = coop::net::NowMs();
    if (now - g_swingMs < kSwingGapMs) return;
    // A swing the host judged by the pose it held (no eye, not facing) is made again; the host's word is a served intent or
    // the expected refusal, and it is awaited for this many swings.
    if (g_swings >= kMaxSwings) {
        namespace HTB = coop::hit_target_building;
        End(Outcome::Invalid,
            "the host's word did not come in %d swings (claims unbound %u, declined %u, nail declined %u; addDamage asked %u, on a "
            "piece %u, exits: not inert %u, not the local player's swing %u, not the live actor of its eid %u)",
            g_swings, HTB::UnboundCount(), HTB::DeclinedCount(), HTB::DeclinedNailCount(), HTB::AskedCount(), HTB::PieceEntryCount(),
            HTB::NotInertCount(), HTB::NotLocalSwingCount(), HTB::NotLiveActorCount());
        return;
    }
    g_swingMs = now;
    Swing(me);
}

void AwaitCrowbar(void* me) {
    Face(me);   // the pose stream carries the aim before the first swing
    std::string text;
    if (PS::Peek("bsd-crowbar-1", text)) {
        g_aimAt = g_target;
        g_swingMs = coop::net::NowMs() - kSwingGapMs;
        To(Phase::Swinging);
    } else if (Expired(kBoundMs)) {
        End(Outcome::Invalid, "the host never saw the crowbar in the client's hand");
    }
}

}  // namespace

void ClientTick() {
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return;
    switch (g_phase) {
    case Phase::WaitPlan:
        if (g_phaseMs == 0) g_phaseMs = coop::net::NowMs();
        ReadPlan();
        if (g_phase == Phase::WaitPlan && !Done() && Expired(PlanWaitMs())) End(Outcome::Invalid, "the host's plan did not come");
        return;
    case Phase::Walking: Walk(); return;
    case Phase::Aiming: Aim(me); return;
    case Phase::AwaitCrowbar: AwaitCrowbar(me); return;
    case Phase::Swinging: Swinging(me); return;
    case Phase::Idle: return;
    }
}

}  // namespace detail::hit
}  // namespace coop::dev::building_state_drill
