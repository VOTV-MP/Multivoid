// coop/session/host_start.h -- how a hosted session starts once its world is up, and how a player is told of it.
//
// The game loads the world (its own Play, or the rig's own boot) and this module starts the session in it: it names the world
// the host serves, announces the lobby on a worker when the master is asked, chooses the session's transport from the master's
// answer, and queues the start the play loop drains (host_state::TakePendingStart). Hosting never depends on a reachable
// master: AUTO with no answer falls back to a LanDirect listen. MTA precedent: the server runs regardless of the master list.
// The state it seeds (the listing mirrors, the deferred announce, the pending start) is host_state's.

#pragma once

#include "coop/net/lobby_announcer.h"
#include "coop/net/online_services.h"
#include "coop/net/session.h"
#include "coop/session/host_state.h"

#include <cstdint>
#include <string>

namespace coop::host_start {

// The port a DIRECT host listens on: the player's net.port, read when the host starts, as MTA's server reads its listen port
// from its own config each time it starts (CMainConfig::Load, serverport).
uint16_t PlayerListenPort();

// The name a hosted game is listed by when its host typed none: "<nick>'s game", or "Multivoid game" with no nickname or with
// Show my name in server lists off, so the name does not carry it; both in the host's language, and listed as the host reads them.
// Read where a host starts, so a change of the row or the language reaches the next game hosted. Any thread.
std::string DerivedName();

// The boot selftest of that name, with the row on and off. Logs `host_start name selftest: 3/3 PASS` or FAIL.
bool RunDerivedNameSelftest();

// Tells the host which UDP port to forward, through host_notice. Called once the listen on `port` has succeeded. Any thread.
void SayOpenPort(uint16_t port);

// The Config a host starts with, chosen from the master's answer to its announce. Hosting never depends on a reachable master (MTA
// precedent: the server runs regardless of the master list), so all three ways start a session: DIRECT hosts a plain LanDirect
// UDP listen on `port`; AUTO with the announce ok takes the master's P2P Config; AUTO with no answer falls back to a LanDirect
// listen on `port`, which the start refuses when the player chose the relay (net.ice).
net::Config HostSessionConfig(const net::lobby::HostInfo& info, bool direct, uint16_t port,
                              net::online_services::Origin masterOrigin);

// What a host action is refused for before anything is armed, so the host window can say so with Back still there, or None: this
// build's substrate (host_state::SubstrateRefusal), an ICE policy that cannot be read, which refuses whatever the policy
// governs, and for a port forwarding host a UDP port another process holds (coop/net/udp_port_holder). What needs the master's
// answer (a relay-only policy with no TURN server) is not knowable yet and is refused by
// StartHostingWorld on the Config the start takes. `direct` is a port forwarding host and `listed` whether it is shown; online
// services off refuses a NAT traversal or a listed host here, since both ask our master. Game thread.
net::Refusal PreArmRefusal(bool direct, bool listed);

// Start hosting in the world that is up now. Game thread, once per world: it names `slot` the world this process serves
// (save_transfer::SetHostSlot; empty for a New Game that has no file yet), then:
//   - `direct` and not `listed`: the start is queued at once on a LanDirect listen, and the lobby is announced HIDDEN on a worker
//     beside it, so the master holds a record and gives the host a join code (host_code). The announce never gates the start: a
//     port forwarding host whose announce is not made (online services off, the master unreachable or refusing) plays on,
//     joinable by address, and the announce is kept for a Retry, for Online services coming on, or for a Show tick;
//   - otherwise the announce runs on a worker, the master's answer chooses the Config (HostSessionConfig, with the dead-master
//     LanDirect fallback) and the start is queued, hidden after the announce when not `listed`. A NAT traversal host whose player
//     chose relay only (net.ice) has no such fallback: it is refused, since a direct listen shows the IP.
// A `password` that is not empty is asked of everyone who joins, and the server list shows the lock. The start is queued with the world's generation (QueueStart), so a
// player who left the world meanwhile starts nothing. A refusal (this build's substrate, a lobby action in flight, the ICE policy on
// the chosen Config, a held UDP port for a direct listen) is said through host_notice and ends any lobby it announced; the world stays single player. With online
// services off the announce is not made and the host falls back to a LanDirect listen, saying so (the window refused that case
// earlier, in PreArmRefusal; the env and rehost callers reach it). False when refused or busy before anything was announced.
bool StartHostingWorld(const std::wstring& slot, const std::string& name, bool listed, const std::string& password,
                       bool direct);

// Host the env-configured session (net.role=host) the way a hosted Play does at its world's start: StartHostingWorld in the save
// `world`, posted to the game thread. Its lobby is HIDDEN unless the dev row env_host_listed says otherwise: script and test
// lobbies stay out of the players' list. A master that is down is logged and hosting continues.
void HostFromEnv(const std::string& name, const std::string& world, const net::Config& env);

}  // namespace coop::host_start
