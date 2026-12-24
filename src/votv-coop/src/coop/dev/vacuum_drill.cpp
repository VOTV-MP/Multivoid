// coop/dev/vacuum_drill.cpp -- see coop/dev/vacuum_drill.h.

#include "coop/dev/vacuum_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_hand.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace coop::dev::vacuum_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;
using ue_wrap::FRotator;
using ue_wrap::FVector;

constexpr const char* kVerdict = "vacuum";
constexpr const char* kHead    = "[VACUUM-DRILL] ";
constexpr const wchar_t* kVacuum = L"prop_vacuum_C";
constexpr uint64_t kTickMs  = 50;
constexpr uint64_t kBoundMs = 60000;    // a step's bound; past it, INVALID
constexpr uint64_t kAimMs   = 1500;     // the view turned to the prop before the vacuum starts
constexpr uint64_t kPullMs  = 10000;    // how long the vacuum is held: a prop 1.5 m off is at the eye within a second
constexpr float    kEyeZ    = 60.f;     // the eye over the body's location
constexpr float    kAtEyeCm = 25.f;     // the vacuum asks for what is this near the eye
constexpr float    kDeg     = 57.29578f;

bool On() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::vacuum_drill) == "run";
    return on;
}

// HOST: Arm, Bound (its prop has an eid), Report, Done. CLIENT: Arm, Bound (its copy stands), Aim, Pull, Done.
enum class Step : uint8_t { Arm, Bound, Aim, Pull, Report, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0;
void* g_prop = nullptr;            // HOST: the prop, until its eid stands
uint32_t g_eid = EL::kInvalidId;
float g_nearest = -1.f;            // CLIENT: the nearest its copy came to the eye
bool g_handAsked = false;

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); }
uint64_t InStep() { return ::GetTickCount64() - g_stepMs; }
bool Expired() { return InStep() > kBoundMs; }
std::string W(const std::string& s) { return kHead + s; }

void HostEnds(RV::Outcome o, const std::string& why) {
    UE_LOGI("%shost: %s", kHead, why.c_str());
    RV::Say(kVerdict, o, "%s", why.c_str());
    if (void* const p = EL::LivePropActor(g_eid)) E::DestroyActor(p);
    Next(Step::Done);
}

void ClientEnds(const std::string& line) {
    UE_LOGI("%sclient: %s", kHead, line.c_str());
    DC::Say(W(line));
    coop::dev::drill_hand::TakeIntoHandNow(L"None", nullptr);
    Next(Step::Done);
}

// A screwdriver 1.5 m before slot 1's body.
bool SpawnBeforeSlot1() {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
    void* const body = rp && rp->valid() && rp->HasPose() ? rp->GetActor() : nullptr;
    FVector at{};
    FRotator rot{};
    if (!body || !E::TryGetActorLocation(body, at) || !E::TryGetActorRotation(body, rot)) return false;
    const float yaw = rot.Yaw / kDeg;
    g_prop = ue_wrap::item_spawn::Spawn(L"prop_screwdriver_C",
                                        FVector{at.X + 150.f * std::cos(yaw), at.Y + 150.f * std::sin(yaw), at.Z - 40.f});
    return g_prop != nullptr;
}

void HostTick(coop::net::Session* s) {
    std::string rest;
    if (DC::SeenRestOf(W("c1 void="), &rest)) return HostEnds(RV::Outcome::Invalid, "slot 1: " + rest);
    switch (g_step) {
    case Step::Arm:
        if (!coop::host_world_settle::Settled() || !s->IsSlotWorldReady(1) || !DC::SeenHas(W("c1 ready")) || !SpawnBeforeSlot1()) {
            if (Expired()) HostEnds(RV::Outcome::Invalid, "slot 1 never got ready, or its prop did not spawn");
            return;
        }
        Next(Step::Bound);
        return;
    case Step::Bound:
        g_eid = EL::Registry::Get().EidForActor(g_prop);
        if (g_eid == EL::kInvalidId) {
            if (Expired()) HostEnds(RV::Outcome::Invalid, "the host's prop never got an eid");
            return;
        }
        UE_LOGI("%shost: the screwdriver is eid %u", kHead, g_eid);
        DC::Say(W("host prop=" + std::to_string(g_eid)));
        Next(Step::Report);
        return;
    case Step::Report: {
        if (!DC::SeenRestOf(W("c1 pulled="), &rest)) {
            if (Expired()) HostEnds(RV::Outcome::Invalid, "slot 1 never vacuumed");
            return;
        }
        int gone = -1;
        float nearest = -1.f;
        std::sscanf(rest.c_str(), "%d %f", &gone, &nearest);
        const bool stands = EL::LivePropActor(g_eid) != nullptr;
        char why[200];
        std::snprintf(why, sizeof(why), "slot 1's copy %s after it came within %.0f cm of the eye; the host's %s",
                      gone == 1 ? "is gone" : "stands", nearest, stands ? "stands" : "is gone");
        HostEnds(!stands && gone == 1                                 ? RV::Outcome::Pass
                 : nearest >= 0.f && nearest <= kAtEyeCm              ? RV::Outcome::Fail
                                                                      : RV::Outcome::Invalid, why);
        return;
    }
    default:
        return;
    }
}

// The eye's distance to the copy, and the view turned to it.
bool AimAt(void* me, void* prop, bool turn, float& dist) {
    FVector p{}, eye{};
    if (!E::TryGetActorLocation(prop, p) || !E::TryGetActorLocation(me, eye)) return false;
    const float dx = p.X - eye.X, dy = p.Y - eye.Y, dz = p.Z - (eye.Z + kEyeZ);
    dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    void* const pc = turn ? E::GetController(me) : nullptr;
    if (pc) E::SetControlRotation(pc, FRotator{std::atan2(dz, std::hypot(dx, dy)) * kDeg, std::atan2(dy, dx) * kDeg, 0.f});
    return true;
}

// The vacuum's own right use, pressed or let go, as the player's hand calls it.
bool Hold(void* me, const wchar_t* fn) {
    void* const v = coop::hand_item::LocalHandActor();
    ue_wrap::ParamFrame f(v ? R::FindDispatchFunctionCached(R::ClassOf(v), fn) : nullptr);
    return f.valid() && f.Set<void*>(L"player", me) && ue_wrap::Call(v, f);
}

void ClientTick(uint8_t slot) {
    void* const me = coop::players::Registry::Get().Local();
    if (slot != 1 || !me) return;
    void* const prop = EL::LivePropActor(g_eid);
    std::string rest;
    float dist = 0.f;
    switch (g_step) {
    case Step::Arm: {
        if (!coop::net_pump::HasAnnouncedWorldReady()) return;
        if (!g_handAsked) g_handAsked = coop::dev::drill_hand::TakeIntoHandNow(L"vacuum", kVacuum);
        void* const v = coop::hand_item::LocalHandActor();
        if (!v || R::ClassNameOf(v) != kVacuum) {
            if (Expired()) ClientEnds("c1 void=the vacuum never came to the hand");
            return;
        }
        DC::Say(W("c1 ready"));
        Next(Step::Bound);
        return;
    }
    case Step::Bound:
        if (DC::SeenRestOf(W("host prop="), &rest)) g_eid = static_cast<uint32_t>(std::strtoul(rest.c_str(), nullptr, 10));
        if (prop) Next(Step::Aim);
        else if (Expired()) ClientEnds("c1 void=the host's prop never came");
        return;
    case Step::Aim:
        if (!prop) return ClientEnds("c1 void=its copy went before the vacuum ran");
        AimAt(me, prop, true, dist);
        if (InStep() < kAimMs) return;
        if (!Hold(me, L"playerHandUse_RMB")) return ClientEnds("c1 void=the vacuum's use did not run");
        UE_LOGI("%sclient: the vacuum runs", kHead);
        Next(Step::Pull);
        return;
    case Step::Pull: {
        if (prop && AimAt(me, prop, false, dist) && (g_nearest < 0.f || dist < g_nearest)) g_nearest = dist;
        if (prop && InStep() < kPullMs) return;
        Hold(me, L"playerHandRelease_RMB");
        char line[64];
        std::snprintf(line, sizeof(line), "c1 pulled=%d %.0f", prop ? 0 : 1, g_nearest);
        ClientEnds(line);
        return;
    }
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (!On() || !s || !s->running() || !s->connected() || g_step == Step::Done) return;
    static uint64_t s_next = 0;
    if (::GetTickCount64() < s_next) return;
    s_next = ::GetTickCount64() + kTickMs;
    if (!g_stepMs) g_stepMs = ::GetTickCount64();   // the first step's bound starts at the first connected tick
    if (s->role() == coop::net::Role::Host) HostTick(s);
    else ClientTick(coop::players::Registry::Get().LocalPeerId());
}

void OnDisconnect() {
    if (!On() || g_step == Step::Done) return;
    Next(Step::Arm);
    g_stepMs = 0;
    g_prop = nullptr;
    g_eid = EL::kInvalidId;
    g_nearest = -1.f;
    g_handAsked = false;
}

}  // namespace coop::dev::vacuum_drill
