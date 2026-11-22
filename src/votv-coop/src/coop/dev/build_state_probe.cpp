// coop/dev/build_state_probe.cpp -- the building-state probe's arming, its world edge and its step sequence; see
// coop/dev/build_state_probe.h.

#include "coop/dev/build_state_probe.h"

#include "build_state_probe_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/props/prop_snapshot.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "harness/autotest/peer_signal.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/world_identity.h"

#include <cstdint>
#include <string>

namespace coop::dev::build_state_probe {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace D  = detail;
using D::Res;

enum class Role : uint8_t { Solo, Host, Client };
enum class Phase : uint8_t { WaitJoin, Keys, Nails, Walls, NailsB, NailsC, NailsD, NailsE, P3a, WaitClient, WaitHost, Done };

constexpr uint64_t kJoinBoundMs = 300000;     // the host: a client's join is over within this
constexpr uint64_t kClientBoundMs = 180000;   // the host: the client's key readings come within this of its own acts' end
constexpr uint64_t kHostBoundMs = 900000;     // the client: the host ends its acts within this of the client's own
constexpr const char* kEndSignal = "build_state_probe_end";   // host to client: every act is over

Phase    g_phase = Phase::WaitJoin;
bool     g_armed = false;
int      g_generation = 0;
void*    g_censusWorld = nullptr;
uint64_t g_phaseMs = 0;

bool On() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::build_state_probe);
    return s;
}

// The role this process has or will have: its running session's, else the one its net.role row names (a host's world
// loads before its session runs), else solo.
Role RoleOf(const coop::net::Session& session) {
    if (session.running()) return session.role() == coop::net::Role::Host ? Role::Host : Role::Client;
    static const std::string configured = coop::config::ResolveEnum(::coop::config_registry::rows::net_role);
    return configured == "host" ? Role::Host : configured == "client" ? Role::Client : Role::Solo;
}

const char* RoleName(Role r) { return r == Role::Host ? "host" : r == Role::Client ? "client" : "solo"; }

void To(Phase p, uint64_t now) {
    g_phase = p;
    g_phaseMs = now;
}

// The world's edge, per role: the host's settled world, the client's announced one.
bool EdgeReached(Role role) {
    if (role == Role::Host) return coop::host_world_settle::Settled();
    return role == Role::Client && coop::net_pump::HasAnnouncedWorldReady();
}

// Every peer ends on one DONE line, the marker the rig waits for; an act that could not measure turns the verdict to INVALID.
void Finish(Role role) {
    if (role == Role::Host) PS::Mark(kEndSignal, "done");
    const uint32_t unmeasured = D::UnmeasuredCount();
    UE_LOGI("%s: DONE role=%s worlds=%d unmeasured=%u", D::kTag, RoleName(role), g_generation, unmeasured);
    if (unmeasured == 0) UE_LOGI("rig: VERDICT %s DONE -- measured, nothing judged", D::kTag);
    else coop::rig_verdict::Say(D::kTag, coop::rig_verdict::Outcome::Invalid, "%u act(s) could not measure", unmeasured);
    g_phase = Phase::Done;
}

void HostStep(coop::net::Session& s, uint64_t now) {
    switch (g_phase) {
    case Phase::WaitJoin:
        if (g_generation == 0 || !D::InstallWatches()) return;
        if (!(s.IsSlotWorldReady(1) && coop::prop_snapshot::IsBracketClosed(1))) {
            if (now - g_phaseMs >= kJoinBoundMs) {
                D::Unmeasured("all", "no client's join was over within %llu s",
                              static_cast<unsigned long long>(kJoinBoundMs / 1000));
                Finish(Role::Host);
            }
            return;
        }
        D::Info("host: slot 1's join is over; the acts begin");
        To(Phase::Keys, now);
        return;
    case Phase::Keys:
        if (D::TickKeysHost() == Res::Done) To(Phase::Nails, now);
        return;
    case Phase::Nails:
        if (D::TickNails() == Res::Done) To(Phase::Walls, now);
        return;
    case Phase::Walls:
        if (D::TickWalls() == Res::Done) To(Phase::NailsB, now);
        return;
    case Phase::NailsB:
        if (D::TickNailsBHost() == Res::Done) To(Phase::NailsC, now);
        return;
    case Phase::NailsC:
        if (D::TickNailsCHost() == Res::Done) To(Phase::NailsD, now);
        return;
    case Phase::NailsD:
        if (D::TickNailsDHost() == Res::Done) To(Phase::NailsE, now);
        return;
    case Phase::NailsE:
        if (D::TickNailsEHost() == Res::Done) To(Phase::P3a, now);
        return;
    case Phase::P3a:
        if (D::TickP3aHost() == Res::Done) To(Phase::WaitClient, now);
        return;
    case Phase::WaitClient:
        if (!D::KeysSent() || D::KeysHostReplied()) {
            Finish(Role::Host);
            return;
        }
        if (now - g_phaseMs >= kClientBoundMs) {
            D::Unmeasured("m3", "the client's key readings never came");
            Finish(Role::Host);
        }
        return;
    default:
        return;
    }
}

void ClientStep(uint64_t now) {
    switch (g_phase) {
    case Phase::WaitJoin:
        if (g_generation == 0 || !D::InstallWatches() ||
            coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle)
            return;
        D::Info("client: joined; waiting for the host's keys");
        To(Phase::Keys, now);
        return;
    case Phase::Keys:
        if (D::TickKeysClient() == Res::Done) To(Phase::NailsB, now);
        return;
    case Phase::NailsB:
        if (D::TickNailsBClient() == Res::Done) To(Phase::NailsC, now);
        return;
    case Phase::NailsC:
        if (D::TickNailsCClient() == Res::Done) To(Phase::NailsD, now);
        return;
    case Phase::NailsD:
        if (D::TickNailsDClient() == Res::Done) To(Phase::NailsE, now);
        return;
    case Phase::NailsE:
        if (D::TickNailsEClient() == Res::Done) To(Phase::P3a, now);
        return;
    case Phase::P3a:
        if (D::TickP3aClient() == Res::Done) To(Phase::WaitHost, now);
        return;
    case Phase::WaitHost: {
        // The client's DONE follows the host's, so a rig that ends on the first DONE has every act's lines.
        std::string text;
        if (PS::Peek(kEndSignal, text)) {
            Finish(Role::Client);
        } else if (now - g_phaseMs >= kHostBoundMs) {
            D::Unmeasured("all", "the host's end never came");
            Finish(Role::Client);
        }
        return;
    }
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session& session) {
    if (!On() || g_phase == Phase::Done) return;
    void* world = ue_wrap::world_identity::CurrentWorld();
    if (!world || ue_wrap::world_identity::CurrentWorldKind() != ue_wrap::world_identity::WorldKind::Gameplay) return;
    const Role role = RoleOf(session);
    const uint64_t now = coop::net::NowMs();
    D::NextTick();
    if (!g_armed) {
        g_armed = true;
        if (!PS::Begin(D::kTag)) {   // says its own INVALID line
            g_phase = Phase::Done;
            return;
        }
        g_phaseMs = now;
        D::Info("armed role=%s", RoleName(role));
    }
    if (role == Role::Solo) {
        D::Unmeasured("all", "the probe's acts run on a host and a client: this process has no role");
        Finish(role);
        return;
    }
    D::InstallWatches();
    if (world != g_censusWorld && EdgeReached(role)) {
        g_censusWorld = world;
        ++g_generation;
    }
    if (role == Role::Host) HostStep(session, now);
    else ClientStep(now);
}

void OnDisconnect() {
    if (!On()) return;
    D::ResetNails();
    D::ResetNailsB();
    D::ResetNailsC();
    D::ResetNailsD();
    D::ResetNailsE();
    D::ResetP3a();
    D::ResetWalls();
    D::ResetKeys();
    D::ResetLog();
    g_phase = Phase::WaitJoin;
    g_armed = false;
    g_phaseMs = 0;
}

}  // namespace coop::dev::build_state_probe
