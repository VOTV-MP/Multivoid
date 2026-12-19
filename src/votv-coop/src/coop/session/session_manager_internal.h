// coop/session/session_manager_internal.h -- what the session manager's host lane
// (session_manager.cpp) and join lane (session_join.cpp) share: the one-action-at-a-time latch, the
// pending-start hand-off and a master answer's P2P config. Co-located, not a public header.

#pragma once

#include "coop/net/lobby_announcer.h"  // the announcer and a master answer (lobby::HostInfo)
#include "coop/net/session.h"  // net::Config

#include <atomic>
#include <cstdint>

namespace coop::session_manager::internal {

// Serialises the session-start actions (host, join, direct connect): one in flight at a time.
// Refresh is not gated.
extern std::atomic<bool> g_actionBusy;

// One queued session start (last action wins until the harness consumes it). `worldGeneration` is the world a HOST start was
// made for (ue_wrap::world_identity::Generation() when it began): the drain discards the start when that world is gone. A
// client start passes 0, which is no check.
void QueueStart(const net::Config& cfg, uint32_t worldGeneration);

// The process's one lobby announcer (leaked: no thread join runs at static destruction). The host start and the listing
// transitions announce through it.
net::lobby::LobbyAnnouncer& Announcer();

// The port a DIRECT host listens on: the player's net.port, read when the host starts, as MTA's server reads its listen port
// from its own config each time it starts (CMainConfig::Load, serverport).
uint16_t PlayerListenPort();

// The Config a host starts with, chosen from the master's answer to its announce (host_start.cpp).
net::Config HostSessionConfig(const net::lobby::HostInfo& info, bool direct, uint16_t port);

// A master lobby's P2P session Config, for the host and the joiner alike: the master's answer
// names the rendezvous (its signaling relay and token) and the ICE servers (STUN, the TURN
// credential it minted for this peer). lobby::HostInfo and lobby::JoinInfo carry the three fields
// and the credential this reads alike. The candidate policy is the player's, read at every session
// start (coop/net/ice_policy.h).
template <typename MasterAnswer>
net::Config LobbyP2PConfig(net::Role role, const MasterAnswer& info) {
    net::Config cfg;
    cfg.role = role;
    cfg.topology = net::Topology::P2P;
    cfg.signalingUrl = info.signalingUrl;
    cfg.signalingToken = info.signalingToken;
    cfg.stunList = info.stun;
    cfg.turnList = info.turn.uri;
    cfg.turnUser = info.turn.user;
    cfg.turnPass = info.turn.pass;
    cfg.turnTtlS = info.turn.ttlS;
    return cfg;
}

}  // namespace coop::session_manager::internal
