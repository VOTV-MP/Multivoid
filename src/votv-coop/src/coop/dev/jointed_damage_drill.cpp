// coop/dev/jointed_damage_drill.cpp -- see coop/dev/jointed_damage_drill.h.

#include "coop/dev/jointed_damage_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_hand.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_pry_sync.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/world_load_episode.h"

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/prop_flags.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/hit_result.h"

#include <windows.h>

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
namespace RV = coop::rig_verdict;
using ue_wrap::FVector;

constexpr const char* kVerdict = "jointed";
constexpr const char* kHead    = "[JOINTED-DRILL] ";
constexpr const wchar_t* kWall = L"prop_basementSecretWall_C";
constexpr float kAwayCm    = 150.f;     // the wall stands this far before slot 1
constexpr float kOneSwing  = 1.f;       // the wall's health: any swing spends it (the host's judge caps a crowbar's)
constexpr uint32_t kHeld   = 180;       // ticks the crowbar is in the hand before the swing: the host's mirror has it
constexpr uint32_t kSettle = 900;       // ticks from the swing to the reads: the break waits 1.5 to 3 s between joints
constexpr uint64_t kBoundMs = 300000;   // any wait (slot 2's join is the longest); past it, INVALID

bool On() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::jointed_damage_drill) == "run";
    return on;
}

enum class Step : uint8_t { Arm, Bind, Swing, Join, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0;
uint32_t g_ticks = 0;
void* g_wall = nullptr;
bool g_held = false;    // CLIENT 1: the crowbar is in the hand
bool g_ok = true;       // HOST: every leg so far held
std::string g_said;     // HOST: the legs' readings

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); g_ticks = 0; }
bool Expired() { return g_stepMs && ::GetTickCount64() - g_stepMs > kBoundMs; }
std::string W(const char* s) { return std::string(kHead) + s; }

// A copy as this peer holds it: "<freed 0|1>,<joints broken, a mask>".
std::string Read(void* wall) {
    char b[24];
    std::snprintf(b, sizeof(b), "%d,%u", ue_wrap::prop::IsStatic(wall) ? 0 : 1, coop::prop_pry_sync::JointMask(wall));
    return b;
}

void HostEnds(RV::Outcome o, const std::string& why) {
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

// The swing's end as the game's attack makes it: addDamage on what the crowbar met, by the player.
bool SwingAt(void* wall) {
    void* const me = coop::players::Registry::Get().Local();
    FVector at{};
    if (!me || !E::TryGetActorLocation(wall, at)) return false;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(wall), L"addDamage"));
    return f.valid() && f.Set<void*>(L"actor", me) && f.Set<float>(L"damage", 1000.f) &&
           ue_wrap::hit_result::Write(f, L"hit", wall, E::RootComponentOf(wall), at) && ue_wrap::Call(wall, f);
}

// HOST: a peer's reading: its copy freed, with the joints the host's has broken.
bool Judge(const char* line, const char* leg) {
    std::string rest;
    if (!DC::SeenRestOf(W(line), &rest)) return false;
    const std::string want = Read(g_wall);
    const bool ok = rest == want && want.rfind("1,", 0) == 0 && want != "1,0";
    g_ok = g_ok && ok;
    g_said += std::string(leg) + " " + rest + " host " + want + (ok ? "; " : " WRONG; ");
    return true;
}

void HostTick(coop::net::Session* s) {
    std::string rest;
    if (Expired()) return HostEnds(RV::Outcome::Invalid, g_said + "a wait ran out at step " + std::to_string(static_cast<int>(g_step)));
    if (DC::SeenRestOf(W("invalid "), &rest)) return HostEnds(RV::Outcome::Invalid, g_said + "a client: " + rest);
    if (g_step > Step::Bind && !R::IsLive(g_wall)) return HostEnds(RV::Outcome::Invalid, g_said + "the host's wall is gone");
    switch (g_step) {
    case Step::Arm: {
        if (!coop::host_world_settle::Settled() || !s->IsSlotWorldReady(1) || !DC::SeenHas(W("c1 ready"))) return;
        coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
        FVector at{};
        if (!rp || !rp->valid() || !rp->HasPose() || !E::TryGetActorLocation(rp->GetActor(), at)) return;
        const FVector f = E::GetActorForwardVector(rp->GetActor());
        g_wall = ue_wrap::item_spawn::Spawn(kWall, FVector{at.X + f.X * kAwayCm, at.Y + f.Y * kAwayCm, at.Z + 20.f});
        if (!g_wall) return HostEnds(RV::Outcome::Invalid, "the wall did not spawn");
        Next(Step::Bind);
        return;
    }
    case Step::Bind: {
        // Its element id comes with its announce, after its begin play.
        if (!R::IsLive(g_wall)) return HostEnds(RV::Outcome::Invalid, "the wall is gone before it was announced");
        const EL::ElementId eid = EL::Registry::Get().EidForActor(g_wall);
        if (eid == EL::kInvalidId) return;
        if (!Stand(g_wall)) return HostEnds(RV::Outcome::Invalid, "the wall could not be set static at one swing's health");
        UE_LOGI("%shost: the wall stands (%s), eid %u", kHead, Read(g_wall).c_str(), static_cast<unsigned>(eid));
        DC::Say(W("host wall=") + std::to_string(static_cast<uint32_t>(eid)));
        Next(Step::Swing);
        return;
    }
    case Step::Swing:
        if (Judge("c1 copy=", "slot 1")) Next(Step::Join);
        return;
    case Step::Join:
        if (Judge("c2 copy=", "slot 2")) HostEnds(g_ok ? RV::Outcome::Pass : RV::Outcome::Fail, "freed,joints: " + g_said);
        return;
    default:
        return;
    }
}

void ClientEnds(const char* why) {
    DC::Say(W("invalid ") + why);
    Next(Step::Done);
}

void ClientTick(uint8_t me) {
    if (g_step == Step::Arm) {
        if (!coop::net_pump::HasAnnouncedWorldReady() || coop::world_load_episode::InReconcileWindow()) return;
        if (me == 1) DC::Say(W("c1 ready"));
        Next(me == 1 ? Step::Bind : me == 2 ? Step::Join : Step::Done);
        return;
    }
    if (g_step == Step::Bind) {
        std::string eid;
        if (!DC::SeenRestOf(W("host wall="), &eid)) return;
        g_wall = EL::LiveActorOfType(static_cast<EL::ElementId>(std::strtoul(eid.c_str(), nullptr, 10)), EL::ElementType::Prop);
        if (!g_wall) return;
        if (!g_held) {
            g_held = coop::dev::drill_hand::TakeIntoHandNow(L"crowbar", L"prop_crowbar_C");
            if (!g_held) return ClientEnds("the crowbar could not be taken into the hand");
            g_ticks = 0;
        }
        if (++g_ticks < kHeld) return;
        const bool ran = SwingAt(g_wall);
        UE_LOGI("%sclient: the swing at its copy ran=%d", kHead, ran ? 1 : 0);
        if (!ran) return ClientEnds("the swing did not run");
        Next(Step::Swing);
        return;
    }
    // Slot 1 after its swing; slot 2 from its world-ready, its copy the nearest secret wall it holds as a host's prop.
    if (++g_ticks < kSettle) return;
    if (g_step == Step::Join) {
        for (void* o : R::FindObjectsByClass(kWall))
            if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__") && !ue_wrap::prop::IsStatic(o)) g_wall = o;
    }
    if (g_step == Step::Swing || g_step == Step::Join) {
        const bool live = g_wall && R::IsLive(g_wall);
        DC::Say(W(me == 1 ? "c1 copy=" : "c2 copy=") + (live ? Read(g_wall) : std::string("none freed")));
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
    Next(Step::Arm);
    g_stepMs = 0;
    g_wall = nullptr;
    g_held = false;
    g_ok = true;
    g_said.clear();
}

}  // namespace coop::dev::jointed_damage_drill
