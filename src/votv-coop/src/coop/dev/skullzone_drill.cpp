// coop/dev/skullzone_drill.cpp -- see coop/dev/skullzone_drill.h.

#include "coop/dev/skullzone_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/actors/skullzone.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <string>

namespace coop::dev::skullzone_drill {
namespace {

namespace N  = coop::net;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;
namespace SZ = ue_wrap::skullzone;

enum class Arm { Off, Host, Client, Join };
Arm ArmOf() {
    static const Arm a = [] {
        const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::skullzone_drill);
        return v == "host" ? Arm::Host : v == "client" ? Arm::Client : v == "join" ? Arm::Join : Arm::Off;
    }();
    return a;
}

constexpr const char* kTag     = "skullzone";
constexpr const char* kHead    = "[SKULLZONE-DRILL] ";
constexpr uint32_t    kSettle  = 120;      // ticks from the host's edge to a client's read: the cue has crossed
constexpr uint64_t    kBoundMs = 240000;   // any wait: past it the run says INVALID, never a verdict

enum class Step { Wait, Active, Portal, Read, Done };
Step g_step = Step::Wait;
uint64_t g_stepMs = 0;
uint32_t g_ticks = 0;
std::string g_active;   // HOST: the client's word on its zone after the activation
bool g_saidActive = false;   // CLIENT: its read after the host's activation went out

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); g_ticks = 0; }
bool Expired() { return g_stepMs && ::GetTickCount64() - g_stepMs > kBoundMs; }
void End(RV::Outcome o, const std::string& why) {
    UE_LOGI("%s%s", kHead, why.c_str());
    RV::Say(kTag, o, "%s", why.c_str());
    Next(Step::Done);
}
std::string Bit(bool b) { return b ? "1" : "0"; }

// ---- HOST ----
void HostTick(N::Session& s, Arm arm) {
    void* const zone = SZ::Find();
    std::string rest;
    switch (g_step) {
    case Step::Wait:
        if (!coop::host_world_settle::Settled() || !s.IsSlotWorldReady(1) || !DC::SeenHas("skull c1 ready")) return;
        if (!zone) return End(RV::Outcome::Invalid, "the level holds no skull zone");
        if (SZ::IsActive(zone)) return End(RV::Outcome::Invalid, "the host's zone was active before the drill");
        if (arm == Arm::Client) {
            DC::Say("skull try");
            Next(Step::Read);
            return;
        }
        if (!SZ::CallActivate(zone)) return End(RV::Outcome::Invalid, "the host's Activate did not run");
        UE_LOGI("%shost: the zone activated", kHead);
        if (arm == Arm::Join) {   // the portal too, before slot 2 comes
            if (!SZ::CallBhole(zone)) return End(RV::Outcome::Invalid, "the host's bhole did not run");
            Next(Step::Read);
            return;
        }
        DC::Say("skull asked active");
        Next(Step::Active);
        return;
    case Step::Active:
        if (!DC::SeenRestOf("skull c1 active=", &g_active)) break;
        if (!SZ::CallBhole(zone)) return End(RV::Outcome::Invalid, "the host's bhole did not run");
        DC::Say("skull asked portal");
        Next(Step::Portal);
        return;
    case Step::Portal:
        if (!DC::SeenRestOf("skull c1 portal=", &rest)) break;
        return End(g_active == "1" && rest == "1" ? RV::Outcome::Pass : RV::Outcome::Fail,
                   "the host's zone activated and opened its portal: the client's zone active=" + g_active + " portal=" + rest);
    case Step::Read:
        if (arm == Arm::Client) {
            if (!DC::SeenRestOf("skull c1 own active=", &rest)) break;
            const bool host = SZ::IsActive(zone);
            return End(rest == "0" && !host ? RV::Outcome::Pass : RV::Outcome::Fail,
                       "the client ran its own zone's Activate: its zone active=" + rest + ", the host's=" + Bit(host));
        }
        if (s.IsSlotWorldReady(2) && !DC::SeenHas("skull asked2")) DC::Say("skull asked2");   // a joiner reads no older chat
        if (!DC::SeenRestOf("skull c2 ", &rest)) break;
        return End(rest == "active=1 portal=1" ? RV::Outcome::Pass : RV::Outcome::Fail,
                   "the host's ritual reached its portal before the join: the joiner's zone " + rest);
    default:
        return;
    }
    if (Expired()) End(RV::Outcome::Invalid, "the other side's word never came");
}

// ---- CLIENTS ----
void ClientTick(Arm arm, uint8_t me) {
    void* const zone = SZ::Find();
    if (g_step == Step::Wait) {
        if (!coop::net_pump::HasAnnouncedWorldReady() || !zone) return;
        if (me == 1) DC::Say("skull c1 ready");
        Next(Step::Read);
        return;
    }
    if (g_step != Step::Read) return;
    if (arm == Arm::Join) {
        if (me != 2 || !DC::SeenHas("skull asked2") || ++g_ticks < kSettle) return;
        DC::Say("skull c2 active=" + Bit(SZ::IsActive(zone)) + " portal=" + Bit(SZ::PortalOpen(zone)));
        Next(Step::Done);
        return;
    }
    if (me != 1) return;
    if (arm == Arm::Client) {
        if (!DC::SeenHas("skull try")) return;
        if (g_ticks == 0) SZ::CallActivate(zone);   // this client's own, as its gatherSkulls would at seven skulls
        if (++g_ticks < kSettle) return;
        DC::Say("skull c1 own active=" + Bit(SZ::IsActive(zone)));
        Next(Step::Done);
        return;
    }
    // Host arm: one read after each of the host's edges.
    const bool portal = DC::SeenHas("skull asked portal");
    if (!portal && !DC::SeenHas("skull asked active")) return;
    if (++g_ticks < kSettle) return;
    if (!g_saidActive) {
        DC::Say("skull c1 active=" + Bit(SZ::IsActive(zone)));
        g_saidActive = true;
        g_ticks = 0;
        return;
    }
    if (portal) {
        DC::Say("skull c1 portal=" + Bit(SZ::PortalOpen(zone)));
        Next(Step::Done);
    }
}

}  // namespace

void Tick(N::Session* s) {
    const Arm arm = ArmOf();
    if (arm == Arm::Off || !s || !s->running() || !s->connected() || g_step == Step::Done) return;
    if (s->role() == N::Role::Host) HostTick(*s, arm);
    else ClientTick(arm, coop::players::Registry::Get().LocalPeerId());
}

void OnDisconnect() {
    if (g_step == Step::Done) return;
    g_step = Step::Wait;
    g_stepMs = 0;
    g_ticks = 0;
    g_active.clear();
    g_saidActive = false;
}

}  // namespace coop::dev::skullzone_drill
