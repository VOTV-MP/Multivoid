// coop/dev/own_health_drill.cpp -- see coop/dev/own_health_drill.h.

#include "coop/dev/own_health_drill.h"

#include "explosion_drill_source.h"   // co-located private header: the held gun's fields and its hand verbs

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_hand.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/hit_intent.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/hit_target_prop.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/world_load_episode.h"
#include "coop/shots/shot_counters.h"

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/prop_flags.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace coop::dev::own_health_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace DC = coop::dev::drill_chat;
namespace DH = coop::dev::drill_hand;
namespace RV = coop::rig_verdict;
namespace XD = coop::dev::explosion_drill::detail;
using ue_wrap::FVector;

constexpr const char* kVerdict = "own-health";
constexpr const char* kHead    = "[OWN-HEALTH] ";
constexpr const wchar_t* kShotgun = L"prop_funGun_shotgun_C";
constexpr float kAwayCm = 130.f;        // a target stands this far from slot 1, within its crowbar's reach
constexpr float kDropCm = 50.f;         // below the middle of slot 1's body: a copy that falls stays near the host's
constexpr float kPlenty = 1000000.f;    // a wound leg's health on the host: no hit spends it
constexpr float kOneHit = 0.5f;         // a kill leg's: any hit spends it
constexpr float kPellets = 30.f;        // the shot grunt's: no one pellet spends it (the row's cap is 7)
constexpr uint32_t kHeld = 180;         // ticks the item and the aim are held before a hit: the host's mirror has them
constexpr uint32_t kGrace = 120;        // ticks slot 1's copy is watched behind the host's line: a grunt dies in a few
constexpr uint32_t kPressEvery = 90;    // ticks between two presses of the shotgun
constexpr int kMaxPresses = 12;
constexpr uint64_t kBoundMs = 300000;   // any wait (slot 2's join is the longest); past it, INVALID

struct Leg {
    const char* name;
    const wchar_t* cls;
    float health;      // the host's copy's
    bool fresh;        // a new target is laid
    bool kill;
    bool gun;
    float fwd, side;   // where, from slot 1, in kAwayCm
};
constexpr Leg kLegs[] = {
    {"fish wound", L"prop_fish_C", kPlenty, true, false, false, 1.f, 0.f},
    {"fish kill", L"prop_fish_C", kOneHit, false, true, false, 1.f, 0.f},
    {"grunt wound", L"prop_grunt_C", kPlenty, true, false, false, 0.f, 1.f},
    {"grunt kill", L"prop_grunt_C", kOneHit, false, true, false, 0.f, 1.f},
    {"grunt shot", L"prop_grunt_C", kPellets, true, true, true, 0.f, -1.f},
};
constexpr int kLegCount = static_cast<int>(sizeof(kLegs) / sizeof(kLegs[0]));

bool On() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::own_health_drill) == "run";
    return on;
}

// HOST: Arm, then Lay, Bind, Hit, End, Copy for each leg, Join, Done. CLIENT 1: Arm, then Lay, Hit, Copy. CLIENT 2: Arm, Join.
enum class Step : uint8_t { Arm, Lay, Bind, Hit, End, Copy, Join, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0;
uint32_t g_ticks = 0;
int g_leg = 0;
ue_wrap::CachedObjRef g_target, g_fish;
uint32_t g_eid = EL::kInvalidId, g_fishEid = EL::kInvalidId;
FVector g_base{}, g_fwd{};   // HOST: slot 1's place and facing at the start; its later turns do not move the targets
int g_presses = 0;
bool g_failed = false, g_joinSaid = false;
float g_before = 0.f;        // HOST: the target's health as the leg set it
uint64_t g_applied0 = 0;     // HOST: the shots lane's applied entries at the gun leg's start
std::string g_said;

// HOST: the intent served at the leg's target, and the target as it stood right then.
struct Served {
    bool seen = false, served = false, dead = false;
    float health = 0.f;
    std::string why;
};
Served g_serve;

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); g_ticks = 0; }
bool Expired() { return g_stepMs && ::GetTickCount64() - g_stepMs > kBoundMs; }
std::string W(const char* s) { return std::string(kHead) + s; }
std::string Of(const char* s, int leg) { return W(s) + std::to_string(leg) + "="; }

float* HealthAt(void* target) {
    static R::InstanceOffset s_health(L"health");
    const int32_t off = target ? s_health.Of(target) : -1;
    return off >= 0 ? reinterpret_cast<float*>(static_cast<char*>(target) + off) : nullptr;
}

bool FishDead(void* fish) {
    static R::BoolOffset s_dead(L"dead");
    int32_t off = -1;
    uint8_t mask = 0;
    return fish && s_dead.Of(fish, off, mask) && (*(static_cast<const uint8_t*>(fish) + off) & mask) != 0;
}

bool IsFish(const Leg& leg) { return std::wstring(leg.cls) == L"prop_fish_C"; }

// A copy as this peer holds it: "gone", "dead" (a fish's own flag) or "alive".
const char* Read(void* target, const Leg& leg) {
    return !target ? "gone" : IsFish(leg) && FishDead(target) ? "dead" : "alive";
}
const char* Wanted(const Leg& leg) { return !leg.kill ? "alive" : IsFish(leg) ? "dead" : "gone"; }

void OnServed(uint32_t eid, bool served, const char* reason) {
    if (eid != g_eid || g_serve.seen) return;
    g_serve.seen = true;
    g_serve.served = served;
    g_serve.why = reason ? reason : "";
    void* const target = g_target.Get();
    const float* const h = HealthAt(target);
    g_serve.health = h ? *h : g_before;
    g_serve.dead = IsFish(kLegs[g_leg]) && FishDead(target);
}

void HostEnds(RV::Outcome o, const std::string& why) {
    coop::hit_intent::dev::SetServedObserver(nullptr);
    XD::Unguard();
    UE_LOGI("%shost: %s", kHead, why.c_str());
    RV::Say(kVerdict, o, "%s", why.c_str());
    Next(Step::Done);
}
void HostInvalid(const std::string& why) { HostEnds(RV::Outcome::Invalid, g_said + kLegs[g_leg].name + ": " + why); }

// A leg's reading, kept for the verdict's text.
void Note(const std::string& text, bool ok) {
    const std::string line = std::string(kLegs[g_leg].name) + ": " + text + (ok ? "; " : " WRONG; ");
    UE_LOGI("%shost: %s", kHead, line.c_str());
    g_said += line;
    if (!ok) g_failed = true;
}

// The leg is judged on the host: slot 1 is told, and reads its own copy.
void TellDone() {
    DC::Say(Of("host done", g_leg) + "1");
    Next(Step::Copy);
}

// The next leg; past the last, or at the gun's after a failure (a red's host takes no shot either), the verdict.
void NextLeg() {
    ++g_leg;
    if (g_failed && (g_leg >= kLegCount || kLegs[g_leg].gun)) {
        g_leg = kLegCount - 1;
        return HostEnds(RV::Outcome::Fail, g_said);
    }
    if (g_leg < kLegCount) return Next(Step::Lay);
    g_leg = kLegCount - 1;
    Next(Step::Join);
}

void HostTick(coop::net::Session* s) {
    const Leg& leg = kLegs[g_leg];
    std::string rest;
    if (Expired()) return HostInvalid("a wait ran out at step " + std::to_string(static_cast<int>(g_step)));
    if (DC::SeenRestOf(W("invalid "), &rest)) return HostInvalid("a client: " + rest);
    switch (g_step) {
    case Step::Arm: {
        if (!coop::host_world_settle::Settled() || !s->IsSlotWorldReady(1) || !DC::SeenHas(W("c1 ready"))) return;
        coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
        if (!rp || !rp->valid() || !rp->HasPose() || !E::TryGetActorLocation(rp->GetActor(), g_base)) return;
        g_fwd = E::GetActorForwardVector(rp->GetActor());
        coop::hit_intent::dev::SetServedObserver(&OnServed);
        Next(Step::Lay);
        return;
    }
    case Step::Lay:
        // A story game's guns fire only once its save unlocked them: both sides hold that open for the gun's leg.
        if (leg.gun && XD::Guard(true)) return HostInvalid("the guns could not be unlocked");
        if (leg.fresh) {
            const float x = g_fwd.X * leg.fwd - g_fwd.Y * leg.side, y = g_fwd.Y * leg.fwd + g_fwd.X * leg.side;
            g_target.Set(ue_wrap::item_spawn::Spawn(leg.cls, FVector{g_base.X + x * kAwayCm, g_base.Y + y * kAwayCm,
                                                                           g_base.Z - kDropCm}));
            if (!g_target.Get()) return HostInvalid("the target did not spawn");
        }
        Next(Step::Bind);
        return;
    case Step::Bind: {
        // A target that a failed leg ended leaves nothing to hit.
        void* const target = g_target.Get();
        if (!target) return HostInvalid("the host's target is gone before the hit");
        const EL::ElementId eid = EL::Registry::Get().EidForActor(target);
        if (eid == EL::kInvalidId) return;   // it comes with the announce, after the begin play
        // A fish flops about and a grunt rights itself and tumbles: each is held where it lies, within slot 1's reach.
        if (leg.fresh && !ue_wrap::prop::CallSetPropProps(target, true, false, false, false))
            return HostInvalid("the target could not be held still");
        float* const health = HealthAt(target);
        if (!health || (IsFish(leg) && FishDead(target))) return HostInvalid("the target's health is unreadable, or the fish is dead already");
        *health = g_before = leg.health;
        g_eid = static_cast<uint32_t>(eid);
        if (IsFish(leg)) {
            g_fish.Set(target);
            g_fishEid = g_eid;
        }
        g_serve = Served{};
        g_applied0 = coop::shots::GetCounters().entriesApplied;
        DC::Say(Of("host hit", g_leg) + std::to_string(g_eid));
        Next(Step::Hit);
        return;
    }
    case Step::Hit: {
        if (leg.gun) {
            // An entry the judge applied is the event; the pellets it counted are in the health.
            void* const target = g_target.Get();
            const float* const h = HealthAt(target);
            const uint64_t applied = coop::shots::GetCounters().entriesApplied - g_applied0;
            if (applied == 0 && target) return;
            const float took = h ? g_before - *h : g_before;
            if (h && *h > 0.f && took > 0.f) return;   // it stands: another shot comes
            char line[96];
            std::snprintf(line, sizeof(line), "%u shot entries took %.1f of %.1f health", static_cast<unsigned>(applied),
                          static_cast<double>(took), static_cast<double>(g_before));
            const bool ok = took > 0.f && applied > 0;
            Note(line, ok);
            if (!ok) return TellDone();
            Next(Step::End);
            return;
        }
        if (!g_serve.seen) return;
        if (!g_serve.served && g_serve.why != coop::hit_target_prop::kWhyNoDamage)
            return HostInvalid("the host refused slot 1's swing: " + g_serve.why);
        const bool took = g_serve.health < g_before;
        const bool ok = leg.kill && IsFish(leg) ? g_serve.dead : took && !g_serve.dead;
        Note(ok ? "the host's copy took it" : "the host's copy took nothing", ok);
        if (!ok || !leg.kill) return TellDone();
        Next(Step::End);
        return;
    }
    case Step::End:
        // A grunt whose health is spent ends itself a few frames later.
        if (!IsFish(leg) && g_target.Get()) return;
        TellDone();
        return;
    case Step::Copy:
        if (!DC::SeenRestOf(Of("c1 copy", g_leg), &rest)) return;
        Note("slot 1's copy is " + rest, rest == Wanted(leg));
        if (!leg.kill && rest == "gone") ++g_leg;   // no copy is left for the kill
        NextLeg();
        return;
    case Step::Join:
        if (!g_joinSaid) {
            if (!s->IsSlotWorldReady(2) || !DC::SeenHas(W("c2 ready"))) return;
            // Said once slot 2's world is up: every row the host sent it is ahead of this line on the same lane.
            if (!FishDead(g_fish.Get())) return HostInvalid("the host's dead fish is gone or alive before slot 2 came");
            DC::Say(W("host join=") + std::to_string(g_fishEid));
            g_joinSaid = true;
            return;
        }
        if (!DC::SeenRestOf(W("c2 copy="), &rest)) return;
        g_said += "slot 2's fish is " + rest;
        HostEnds(rest == "dead" ? RV::Outcome::Pass : RV::Outcome::Fail, g_said);
        return;
    default:
        return;
    }
}

void ClientEnds(const char* why) {
    DC::Say(W("invalid ") + why);
    Next(Step::Done);
}

// The actor of the host's prop `rest` names, when this peer holds it.
void* HostNamed(const std::string& rest, uint32_t& eid) {
    eid = static_cast<uint32_t>(std::strtoul(rest.c_str(), nullptr, 10));
    return EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Prop);
}

// The eye turned to the middle of the target's colliding box.
bool AimAt(void* target, FVector& seen) {
    void* const me = coop::players::Registry::Get().Local();
    void* const controller = me ? E::GetController(me) : nullptr;
    FVector extent{};
    if (!controller || !E::GetActorBounds(target, /*onlyColliding=*/true, seen, extent)) return false;
    E::SetControlRotation(controller, coop::director::LookAt(E::GetCameraLocation(), seen));
    return true;
}

// One press of the shotgun, its magazine filled. A press while it reloads only clicks.
bool PressShotgun() {
    void* const me = coop::players::Registry::Get().Local();
    void* const gun = me ? XD::HeldOf(me, kShotgun) : nullptr;
    int mag = 0;
    return gun && XD::ReadInt(gun, L"maxMagazine_primary", mag) && mag > 0 && XD::WriteInt(gun, L"ammo_primary", mag) &&
           XD::CallHandVerb(gun, me, L"playerHandUse_LMB") && XD::CallHandVerb(gun, me, L"playerHandRelease_LMB");
}

void ClientOneTick() {
    const Leg& leg = kLegs[g_leg];
    std::string rest;
    if (g_step == Step::Lay) {
        if (!DC::SeenRestOf(Of("host hit", g_leg), &rest)) {
            // A grunt that did not outlive its wound here has no kill leg: the host goes to the next one.
            if (g_leg + 1 < kLegCount && DC::SeenHas(Of("host hit", g_leg + 1))) ++g_leg;
            return;
        }
        void* const target = HostNamed(rest, g_eid);
        if (!target) return;
        g_target.Set(target);
        if (g_leg == 0 && !DH::TakeIntoHandNow(L"crowbar", L"prop_crowbar_C")) return ClientEnds("no crowbar in the hand");
        if (leg.gun && XD::Guard(false)) return ClientEnds("the guns could not be unlocked");
        if (leg.gun && !DH::TakeIntoHandNow(L"fungun_shotgun", kShotgun)) return ClientEnds("no shotgun in the hand");
        g_presses = 0;
        Next(Step::Hit);
        return;
    }
    if (g_step == Step::Hit) {
        void* const target = g_target.Get();
        FVector seen{};
        if (leg.gun && DC::SeenHas(Of("host done", g_leg))) return Next(Step::Copy);
        if (!target) return leg.gun ? void() : ClientEnds("the copy is gone before the hit");
        if (!AimAt(target, seen)) return ClientEnds("no controller, or no box to turn to");
        if (++g_ticks < kHeld) return;
        if (!leg.gun) {
            if (!DH::SwingAt(target, seen)) return ClientEnds("the swing did not run");
            UE_LOGI("%sclient: %s: the swing ran, the copy is %s", kHead, leg.name, Read(target, leg));
            return Next(Step::Copy);
        }
        if ((g_ticks - kHeld) % kPressEvery != 0) return;
        if (++g_presses > kMaxPresses) return ClientEnds("the shots never ended the grunt");
        if (!PressShotgun()) return ClientEnds("the shotgun could not be fired");
        UE_LOGI("%sclient: shotgun press %d", kHead, g_presses);
        return;
    }
    if (g_step == Step::Copy) {
        // The host's line follows what it told of its copy. A wounded copy is watched the whole grace: a grunt's own death
        // comes some frames after the blow. A killed one is read as soon as it is as the host's.
        if (!DC::SeenHas(Of("host done", g_leg))) return;
        const char* const now = Read(g_target.Get(), leg);
        ++g_ticks;
        if (leg.kill ? std::string(now) != Wanted(leg) && g_ticks < kGrace : g_ticks < kGrace) return;
        DC::Say(Of("c1 copy", g_leg) + now);
        if (++g_leg >= kLegCount) {
            XD::Unguard();
            return Next(Step::Done);
        }
        Next(Step::Lay);
    }
}

void ClientTick(uint8_t me) {
    if (g_step == Step::Arm) {
        if (!coop::net_pump::HasAnnouncedWorldReady() || coop::world_load_episode::InReconcileWindow()) return;
        if (me == 1) DC::Say(W("c1 ready"));
        else if (me == 2) DC::Say(W("c2 ready"));
        Next(me == 1 ? Step::Lay : me == 2 ? Step::Join : Step::Done);
        return;
    }
    if (me == 1) return ClientOneTick();
    std::string rest;
    if (g_step != Step::Join || !DC::SeenRestOf(W("host join="), &rest)) return;
    void* const fish = HostNamed(rest, g_fishEid);
    if (!fish) return;
    DC::Say(W("c2 copy=") + Read(fish, kLegs[0]));
    Next(Step::Done);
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
    g_leg = g_presses = 0;
    g_target.Reset();
    g_fish.Reset();
    g_eid = g_fishEid = EL::kInvalidId;
    g_failed = g_joinSaid = false;
    g_serve = Served{};
    g_said.clear();
}

}  // namespace coop::dev::own_health_drill
