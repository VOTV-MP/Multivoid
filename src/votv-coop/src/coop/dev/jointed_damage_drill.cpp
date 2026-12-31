// coop/dev/jointed_damage_drill.cpp -- see coop/dev/jointed_damage_drill.h.

#include "coop/dev/jointed_damage_drill.h"

#include "pried_drill_detail.h"   // co-located private header: SpawnFixture, the radiator the game places static

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_ground.h"
#include "coop/dev/drill_hand.h"
#include "coop/dev/rest_compare.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/hit_intent.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/hit_target_prop.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/prop_drive_stream.h"
#include "coop/props/prop_pry_sync.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/world_load_episode.h"

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/prop_flags.h"
#include "ue_wrap/actors/prop_pry.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/engine_physics.h"
#include "ue_wrap/engine/hit_result.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace coop::dev::jointed_damage_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace DC = coop::dev::drill_chat;
namespace DG = coop::dev::drill_ground;
namespace RC = coop::dev::rest_compare;
namespace RV = coop::rig_verdict;
namespace PF = coop::dev::pried_drill_detail;
using ue_wrap::FVector;

constexpr const char* kVerdict = "jointed";
constexpr const char* kHead    = "[JOINTED-DRILL] ";
constexpr const wchar_t* kWall = L"prop_basementSecretWall_C";
constexpr float kAwayCm    = 150.f;     // the wall stands this far before slot 1
constexpr float kOneSwing  = 1.f;       // the wall's health: any swing spends it (the host's judge caps a crowbar's)
constexpr uint32_t kHeld   = 180;       // ticks the crowbar or the aim is held before a swing: the host's mirror has it
constexpr unsigned kAllJoints = (1u << ue_wrap::prop_pry::kJoints) - 1u;
constexpr float kRadSideCm = 110.f;     // the radiator stands beside slot 1, within its crowbar's reach, clear of the wall
constexpr float kRadHalfCm = 40.f;      // the clear floor it needs, and the height it drops from once pried
constexpr float kPushCmS   = 300.f, kPushUpCmS = 200.f;  // the game's attack pushes what it hits; the drill writes that
constexpr float kMovedCm   = 20.f;      // a push that moved the guest's copy less proves nothing
constexpr float kSameCm    = 5.f;       // the two copies' rests
constexpr uint64_t kBoundMs = 300000;   // any wait (slot 2's join is the longest); past it, INVALID

bool On() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::jointed_damage_drill) == "run";
    return on;
}

// HOST: Arm, Bind, Swing (served), Break (four joints), Copy1, RadBind, RadBreak, RadSwing, RadRest, Join, Done.
// CLIENT 1: Arm, Bind, Break, RadBind, RadSwing, RadRest, Done. CLIENT 2: Arm, Join, Done.
enum class Step : uint8_t { Arm, Bind, Swing, Break, Copy1, RadSpawn, RadBind, RadBreak, RadSwing, RadRest, Join, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0;
uint32_t g_ticks = 0;
ue_wrap::CachedObjRef g_wall, g_rad;
uint32_t g_wallEid = EL::kInvalidId, g_radEid = EL::kInvalidId;
bool g_held = false;         // CLIENT 1: the crowbar is in the hand
bool g_joinSaid = false;     // HOST: slot 2's marker was said
std::string g_said;          // HOST: the legs' readings
DG::Settle g_settle;
RC::Pose g_hostBefore;       // HOST: the radiator as it lay before slot 1's push

// HOST: the last intent the host served at the wall and at the radiator.
struct Served {
    bool seen = false, served = false;
    std::string why;
};
Served g_wallServe, g_radServe;

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); g_ticks = 0; DG::Restart(g_settle); }
bool Expired() { return g_stepMs && ::GetTickCount64() - g_stepMs > kBoundMs; }
std::string W(const char* s) { return std::string(kHead) + s; }

// A copy as this peer holds it: "<freed 0|1>,<joints broken, a mask>".
std::string Read(void* wall) {
    char b[24];
    std::snprintf(b, sizeof(b), "%d,%u", ue_wrap::prop::IsStatic(wall) ? 0 : 1, coop::prop_pry_sync::JointMask(wall));
    return b;
}

void OnServed(uint32_t eid, bool served, const char* reason) {
    Served* const s = eid == g_wallEid ? &g_wallServe : eid == g_radEid ? &g_radServe : nullptr;
    if (!s || s->seen) return;
    s->seen = true;
    s->served = served;
    s->why = reason ? reason : "";
}

void HostEnds(RV::Outcome o, const std::string& why) {
    coop::hit_intent::dev::SetServedObserver(nullptr);
    UE_LOGI("%shost: %s", kHead, why.c_str());
    RV::Say(kVerdict, o, "%s", why.c_str());
    Next(Step::Done);
}

// The wall as the placed one stands (static), one swing from broken.
bool Stand(void* wall) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(wall), L"health");
    if (off < 0 || !ue_wrap::prop::CallSetPropProps(wall, true, false, false, false)) return false;
    *reinterpret_cast<float*>(static_cast<char*>(wall) + off) = kOneSwing;
    return true;
}

// The middle of the target's colliding box: where the eye sees it, while a loose radiator's origin lies at floor height.
bool Middle(void* target, FVector& out) {
    FVector extent{};
    return E::GetActorBounds(target, /*onlyColliding=*/true, out, extent);
}

// The swing's end as the game's attack makes it: addDamage on what the crowbar met, at `at`, by the player.
bool SwingAt(void* target, const FVector& at) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return false;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(target), L"addDamage"));
    return f.valid() && f.Set<void*>(L"actor", me) && f.Set<float>(L"damage", 1000.f) &&
           ue_wrap::hit_result::Write(f, L"hit", target, E::RootComponentOf(target), at) && ue_wrap::Call(target, f);
}

// A refusal of HostApply's own is the election or the damage this drill tests; the judge's (reach, facing, sight, not
// ready, weapon) means the swing never reached it, so the run says nothing about the change.
RV::Outcome RefusedAs(const std::string& why) {
    return why == coop::hit_target_prop::kWhyNoElection || why == coop::hit_target_prop::kWhyNoDamage
               ? RV::Outcome::Fail
               : RV::Outcome::Invalid;
}

// The shove the game's attack gives a simulating body apart from its damage call, away from the player.
bool Push(void* target) {
    void* const me = coop::players::Registry::Get().Local();
    FVector at{}, from{};
    if (!me || !E::TryGetActorLocation(target, at) || !E::TryGetActorLocation(me, from)) return false;
    const float dx = at.X - from.X, dy = at.Y - from.Y;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 1.f) return false;
    return E::SetComponentLinearVelocity(ue_wrap::prop::GetStaticMesh(target), dx / len * kPushCmS, dy / len * kPushCmS,
                                         kPushUpCmS);
}

// HOST: a peer's reading: its copy freed, with every joint broken, as the host's is.
bool Judge(const char* line, const char* leg, bool& ok) {
    std::string rest;
    if (!DC::SeenRestOf(W(line), &rest)) return false;
    const std::string want = Read(g_wall.Get());
    ok = rest == want && want == "1," + std::to_string(kAllJoints);
    g_said += std::string(leg) + " " + rest + " host " + want + (ok ? "; " : " WRONG; ");
    return true;
}

// HOST: the radiator goes on clear floor to one side of slot 1 or the other; the client turns to it.
bool SpawnRadiator() {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
    FVector at{};
    if (!rp || !rp->valid() || !E::TryGetActorLocation(rp->GetActor(), at)) return false;
    const FVector f = E::GetActorForwardVector(rp->GetActor());
    for (const float side : {kRadSideCm, -kRadSideCm}) {
        FVector floor{};
        if (!DG::ClearFloorAt(rp->GetActor(), FVector{at.X - f.Y * side, at.Y + f.X * side, at.Z}, kRadHalfCm, kHead,
                              floor))
            continue;
        g_rad.Set(PF::SpawnFixture(PF::Fixture::Radiator, FVector{floor.X, floor.Y, floor.Z + kRadHalfCm}));
        return g_rad.Get() != nullptr;
    }
    return false;
}

void HostTick(coop::net::Session* s) {
    std::string rest;
    if (Expired()) return HostEnds(RV::Outcome::Invalid, g_said + "a wait ran out at step " + std::to_string(static_cast<int>(g_step)));
    if (DC::SeenRestOf(W("invalid "), &rest)) return HostEnds(RV::Outcome::Invalid, g_said + "a client: " + rest);
    if (g_step > Step::Bind && !g_wall.Get()) return HostEnds(RV::Outcome::Invalid, g_said + "the host's wall is gone");
    switch (g_step) {
    case Step::Arm: {
        if (!coop::host_world_settle::Settled() || !s->IsSlotWorldReady(1) || !DC::SeenHas(W("c1 ready"))) return;
        coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
        FVector at{};
        if (!rp || !rp->valid() || !rp->HasPose() || !E::TryGetActorLocation(rp->GetActor(), at)) return;
        const FVector f = E::GetActorForwardVector(rp->GetActor());
        coop::hit_intent::dev::SetServedObserver(&OnServed);
        g_wall.Set(ue_wrap::item_spawn::Spawn(kWall, FVector{at.X + f.X * kAwayCm, at.Y + f.Y * kAwayCm, at.Z + 20.f}));
        if (!g_wall.Get()) return HostEnds(RV::Outcome::Invalid, "the wall did not spawn");
        Next(Step::Bind);
        return;
    }
    case Step::Bind: {
        // Its element id comes with its announce, after its begin play.
        void* const wall = g_wall.Get();
        if (!wall) return HostEnds(RV::Outcome::Invalid, "the wall is gone before it was announced");
        const EL::ElementId eid = EL::Registry::Get().EidForActor(wall);
        if (eid == EL::kInvalidId) return;
        if (!Stand(wall)) return HostEnds(RV::Outcome::Invalid, "the wall could not be set static at one swing's health");
        g_wallEid = static_cast<uint32_t>(eid);
        UE_LOGI("%shost: the wall stands (%s), eid %u", kHead, Read(wall).c_str(), g_wallEid);
        DC::Say(W("host wall=") + std::to_string(g_wallEid));
        Next(Step::Swing);
        return;
    }
    case Step::Swing:
        // The judged swing is the one event after which the wall cannot change unless its break has begun.
        if (!g_wallServe.seen) return;
        if (!g_wallServe.served)
            return HostEnds(RefusedAs(g_wallServe.why), "the host refused slot 1's swing: " + g_wallServe.why);
        if (ue_wrap::prop::IsStatic(g_wall.Get()))
            return HostEnds(RV::Outcome::Fail, "the host served the swing and its wall still stands: no copy of it breaks");
        Next(Step::Break);
        return;
    case Step::Break:
        if (coop::prop_pry_sync::JointMask(g_wall.Get()) != kAllJoints) return;
        // The states went out as each joint broke, ahead of this line on the same lane.
        DC::Say(W("host broke=") + std::to_string(g_wallEid));
        Next(Step::Copy1);
        return;
    case Step::Copy1: {
        bool ok = false;
        if (!Judge("c1 copy=", "slot 1", ok)) return;
        if (!ok) return HostEnds(RV::Outcome::Fail, "freed,joints: " + g_said);
        Next(Step::RadSpawn);
        return;
    }
    case Step::RadSpawn:
        if (!SpawnRadiator())
            return HostEnds(RV::Outcome::Invalid, g_said + "no radiator: no clear floor beside slot 1, or no spawn");
        Next(Step::RadBind);
        return;
    case Step::RadBind: {
        void* const rad = g_rad.Get();
        if (!rad) return HostEnds(RV::Outcome::Invalid, g_said + "the radiator is gone before it was announced");
        const EL::ElementId eid = EL::Registry::Get().EidForActor(rad);
        if (eid == EL::kInvalidId || coop::prop_pry_sync::KeyOf(rad).empty()) return;
        g_radEid = static_cast<uint32_t>(eid);
        if (!coop::prop_pry_sync::RunOwn(rad)) return HostEnds(RV::Outcome::Invalid, g_said + "the radiator's pry did not run");
        Next(Step::RadBreak);
        return;
    }
    case Step::RadBreak: {
        void* const rad = g_rad.Get();
        FVector at{};
        if (!rad || !E::TryGetActorLocation(rad, at)) return HostEnds(RV::Outcome::Invalid, g_said + "the radiator is gone");
        if (coop::prop_pry_sync::JointMask(rad) != kAllJoints || coop::prop_drive_host::ContextOf(rad, g_radEid).open) {
            DG::Restart(g_settle);
            return;
        }
        if (!DG::Stable(g_settle, at, DG::Quiet(rad))) return;
        if (!RC::Read(rad, g_hostBefore)) return HostEnds(RV::Outcome::Invalid, g_said + "the radiator's pose is unreadable");
        DC::Say(W("host radloose=") + std::to_string(g_radEid));
        Next(Step::RadSwing);
        return;
    }
    case Step::RadSwing:
        if (!g_radServe.seen) return;
        if (!g_radServe.served)
            return HostEnds(RefusedAs(g_radServe.why), g_said + "the host refused slot 1's swing at the radiator: " + g_radServe.why);
        Next(Step::RadRest);
        return;
    case Step::RadRest: {
        if (!DC::SeenRestOf(W("c1 rad="), &rest)) return;
        void* const rad = g_rad.Get();
        RC::Pose guest, mine;
        FVector at{};
        if (!rad || !E::TryGetActorLocation(rad, at)) return HostEnds(RV::Outcome::Invalid, g_said + "the radiator is gone");
        if (!RC::Decode(rest, guest)) return HostEnds(RV::Outcome::Invalid, g_said + "slot 1's radiator line did not read");
        if (RC::Cm(g_hostBefore, guest) <= kMovedCm)
            return HostEnds(RV::Outcome::Invalid, g_said + "the push did not move slot 1's copy");
        // The host's copy ends once its row is closed (the guest's End) and it rests.
        if (coop::prop_drive_host::ContextOf(rad, g_radEid).open) {
            DG::Restart(g_settle);
            return;
        }
        if (!DG::Stable(g_settle, at, DG::Quiet(rad))) return;
        if (!RC::Read(rad, mine)) return HostEnds(RV::Outcome::Invalid, g_said + "the radiator's pose is unreadable");
        const float apart = RC::Cm(mine, guest);
        char line[120];
        std::snprintf(line, sizeof(line), "radiator: the two rests %.1f cm apart, pushed %.1f cm; ",
                      static_cast<double>(apart), static_cast<double>(RC::Cm(g_hostBefore, guest)));
        g_said += line;
        if (apart > kSameCm) return HostEnds(RV::Outcome::Fail, "freed,joints and the push: " + g_said);
        Next(Step::Join);
        return;
    }
    case Step::Join: {
        if (!g_joinSaid) {
            if (!s->IsSlotWorldReady(2) || !DC::SeenHas(W("c2 ready"))) return;
            // Said once slot 2's world is up: every row the host sent it is ahead of this line on the same lane.
            DC::Say(W("host join=") + std::to_string(g_wallEid));
            g_joinSaid = true;
            return;
        }
        bool ok = false;
        if (!Judge("c2 copy=", "slot 2", ok)) return;
        HostEnds(ok ? RV::Outcome::Pass : RV::Outcome::Fail, "freed,joints and the push: " + g_said);
        return;
    }
    default:
        return;
    }
}

void ClientEnds(const char* why) {
    DC::Say(W("invalid ") + why);
    Next(Step::Done);
}

// The actor of the host's prop named after `line`, when this peer holds it.
void* HostNamed(const char* line, uint32_t& eid) {
    std::string rest;
    if (!DC::SeenRestOf(W(line), &rest)) return nullptr;
    eid = static_cast<uint32_t>(std::strtoul(rest.c_str(), nullptr, 10));
    return EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Prop);
}

void ClientOneTick() {
    if (g_step == Step::Bind) {
        void* const wall = HostNamed("host wall=", g_wallEid);
        if (!wall) return;
        g_wall.Set(wall);
        if (!g_held) {
            g_held = coop::dev::drill_hand::TakeIntoHandNow(L"crowbar", L"prop_crowbar_C");
            if (!g_held) return ClientEnds("the crowbar could not be taken into the hand");
            g_ticks = 0;
        }
        if (++g_ticks < kHeld) return;
        FVector wallAt{};
        const bool ran = E::TryGetActorLocation(wall, wallAt) && SwingAt(wall, wallAt);
        UE_LOGI("%sclient: the swing at its copy ran=%d", kHead, ran ? 1 : 0);
        if (!ran) return ClientEnds("the swing did not run");
        Next(Step::Break);
        return;
    }
    if (g_step == Step::Break) {
        // The host's line follows the states of its four joints, so this copy is read as they left it.
        uint32_t eid = 0;
        std::string rest;
        if (!DC::SeenRestOf(W("host broke="), &rest)) return;
        void* const wall = HostNamed("host broke=", eid);
        DC::Say(W("c1 copy=") + (wall ? Read(wall) : std::string("none freed")));
        Next(Step::RadBind);
        return;
    }
    if (g_step == Step::RadBind) {
        void* const rad = HostNamed("host radloose=", g_radEid);
        FVector at{};
        if (!rad || !E::TryGetActorLocation(rad, at)) return;
        if (coop::prop_drive_stream::IsParked(rad)) {
            DG::Restart(g_settle);
            return;
        }
        if (!DG::Stable(g_settle, at, DG::Quiet(rad))) return;
        void* const me = coop::players::Registry::Get().Local();
        void* const controller = me ? E::GetController(me) : nullptr;
        if (!controller) return ClientEnds("no controller to turn to the radiator");
        g_rad.Set(rad);
        FVector seen{};
        if (!Middle(rad, seen)) return ClientEnds("the radiator has no box to turn to");
        E::SetControlRotation(controller, coop::director::LookAt(E::GetCameraLocation(), seen));
        Next(Step::RadSwing);
        return;
    }
    if (g_step == Step::RadSwing) {
        if (++g_ticks < kHeld) return;   // the aim is on the pose stream before the swing reaches the host
        void* const rad = g_rad.Get();
        FVector seen{};
        if (!rad || !Middle(rad, seen) || !SwingAt(rad, seen) || !Push(rad))
            return ClientEnds("the swing at the radiator or its push did not run");
        UE_LOGI("%sclient: it hit its radiator and pushed it", kHead);
        Next(Step::RadRest);
        return;
    }
    if (g_step == Step::RadRest) {
        void* const rad = g_rad.Get();
        FVector at{};
        if (!rad || !E::TryGetActorLocation(rad, at)) return ClientEnds("the radiator is gone before it rested");
        if (!DG::Stable(g_settle, at, DG::Quiet(rad))) return;
        RC::Pose mine;
        if (!RC::Read(rad, mine)) return ClientEnds("the radiator's pose is unreadable");
        DC::Say(W("c1 rad=") + RC::Encode(mine));
        Next(Step::Done);
    }
}

void ClientTick(uint8_t me) {
    if (g_step == Step::Arm) {
        if (!coop::net_pump::HasAnnouncedWorldReady() || coop::world_load_episode::InReconcileWindow()) return;
        if (me == 1) DC::Say(W("c1 ready"));
        else if (me == 2) DC::Say(W("c2 ready"));
        Next(me == 1 ? Step::Bind : me == 2 ? Step::Join : Step::Done);
        return;
    }
    if (me == 1) return ClientOneTick();
    if (g_step == Step::Join) {
        uint32_t eid = 0;
        void* const wall = HostNamed("host join=", eid);
        if (!wall) return;
        DC::Say(W("c2 copy=") + Read(wall));
        Next(Step::Done);
    }
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (!On() || !s || !s->running() || !s->connected() || g_step == Step::Done) return;
    if (!g_stepMs) g_stepMs = ::GetTickCount64();   // the first step's bound starts at the first connected tick
    if (s->role() == coop::net::Role::Host) HostTick(s);
    else ClientTick(coop::players::Registry::Get().LocalPeerId());
}

void OnDisconnect() {
    if (!On()) return;
    coop::hit_intent::dev::SetServedObserver(nullptr);
    Next(Step::Arm);
    g_stepMs = 0;
    g_wall.Set(nullptr);
    g_rad.Set(nullptr);
    g_wallEid = g_radEid = EL::kInvalidId;
    g_held = false;
    g_joinSaid = false;
    g_wallServe = Served{};
    g_radServe = Served{};
    g_said.clear();
}

}  // namespace coop::dev::jointed_damage_drill
