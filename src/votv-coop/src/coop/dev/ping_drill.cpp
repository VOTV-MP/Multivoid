// coop/dev/ping_drill.cpp -- see coop/dev/ping_drill.h.

#include "coop/dev/ping_drill.h"

#include "coop/comms/ping.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/world_load_episode.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::dev::ping_drill {
namespace {

namespace E  = ue_wrap::engine;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;

constexpr const char* kHead    = "[PING-DRILL] ";
constexpr uint64_t    kBoundMs = 60000;  // any step to its event; past it the run says INVALID
constexpr uint32_t    kSettleTicks = 120;  // the host's word of its ping to the client's read: the ping has crossed

enum class Step : uint8_t { Arm, Wait, Done };
Step     g_step = Step::Arm;
uint64_t g_stepMs = 0;
uint32_t g_ticks = 0;  // CLIENT: frames since the host said it pinged

void Next(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}
bool Expired() { return g_stepMs != 0 && ::GetTickCount64() - g_stepMs > kBoundMs; }

// A point 3 m before this player, at its feet's height.
bool PingAhead() {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!me || !E::TryGetActorLocation(me, at)) return false;
    const ue_wrap::FVector f = E::GetActorForwardVector(me);
    return coop::ping::PingAt(at.X + f.X * 300.f, at.Y + f.Y * 300.f, at.Z - 80.f);
}

void HostEnds(RV::Outcome o, const std::string& why) {
    UE_LOGI("%shost %s: %s", kHead, o == RV::Outcome::Pass ? "PASS" : o == RV::Outcome::Fail ? "FAIL" : "INVALID", why.c_str());
    RV::Say("ping", o, "%s", why.c_str());
    Next(Step::Done);
}

void HostTick(coop::net::Session* s) {
    if (g_step == Step::Arm) {
        if (!coop::host_world_settle::Settled() || !s->IsSlotWorldReady(1)) return;
        if (g_stepMs == 0) g_stepMs = ::GetTickCount64();
        // Slot 1's ping first: the host's own then follows it.
        if (coop::ping::GetCounts().received < 1) {
            if (Expired()) HostEnds(RV::Outcome::Invalid, "slot 1's ping never reached the host");
            return;
        }
        if (!PingAhead()) { HostEnds(RV::Outcome::Invalid, "the host's own ping did not run"); return; }
        UE_LOGI("%shost: slot 1's ping in, its own sent", kHead);
        DC::Say(std::string(kHead) + "host pinged");
        Next(Step::Wait);
        return;
    }
    if (g_step != Step::Wait) return;
    std::string rest;
    if (DC::SeenRestOf(std::string(kHead) + "c1 exit ", &rest)) {
        unsigned got = 0, rings = 0;
        const bool read = std::sscanf(rest.c_str(), "got=%u rings=%u", &got, &rings) == 2;
        const unsigned hostGot = coop::ping::GetCounts().received;
        char why[160];
        std::snprintf(why, sizeof(why), "pings received: host %u, client %u; rings the client projects %u (want 2, 2, 2)",
                      hostGot, got, rings);
        HostEnds(read && hostGot == 2 && got == 2 && rings == 2 ? RV::Outcome::Pass : RV::Outcome::Fail, why);
    } else if (DC::SeenRestOf(std::string(kHead) + "c1 done ", &rest)) {
        HostEnds(RV::Outcome::Invalid, "client: " + rest);
    } else if (Expired()) {
        HostEnds(RV::Outcome::Invalid, "the client never read its pings");
    }
}

void ClientTick() {
    void* const me = coop::players::Registry::Get().Local();
    if (g_step == Step::Arm) {
        if (!coop::net_pump::HasAnnouncedWorldReady() || !me || coop::world_load_episode::InReconcileWindow()) return;
        const bool sent = PingAhead();
        UE_LOGI("%sclient: pinged (sent=%d)", kHead, sent ? 1 : 0);
        if (!sent) { DC::Say(std::string(kHead) + "c1 done invalid the ping was not sent"); Next(Step::Done); return; }
        Next(Step::Wait);
        return;
    }
    if (g_step != Step::Wait) return;
    // The read follows the host's word of its own ping, by a settle: what has crossed by then is what is read.
    if (!DC::SeenHas(std::string(kHead) + "host pinged") || ++g_ticks < kSettleTicks) return;
    const unsigned got = coop::ping::GetCounts().received;
    coop::ping::Snapshot snap;
    coop::ping::GetSnapshot(snap);
    char line[64];
    std::snprintf(line, sizeof(line), "c1 exit got=%u rings=%d", got, snap.count);
    UE_LOGI("%sclient: %s", kHead, line);
    DC::Say(std::string(kHead) + line);
    Next(Step::Done);
}

}  // namespace

void Tick(coop::net::Session* s) {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::ping_drill);
    if (!on || !s || !s->running() || !s->connected() || g_step == Step::Done) return;
    if (s->role() == coop::net::Role::Host) HostTick(s);
    else if (coop::players::Registry::Get().LocalPeerId() == 1) ClientTick();
}

void OnDisconnect() {
    if (g_step == Step::Done) return;
    g_step = Step::Arm;
    g_stepMs = 0;
    g_ticks = 0;
}

}  // namespace coop::dev::ping_drill
