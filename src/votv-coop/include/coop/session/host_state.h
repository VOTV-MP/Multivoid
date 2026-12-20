// coop/session/host_state.h -- what the host lane, the join lane and the host start share: the
// one-action latch, the lobby announcer, the lobby's listing state and its end, the start the play loop drains, and the one way a
// player is told of an outcome.
//
// It sits below host_start, session_join and session_manager and includes none of them, so each reaches the others' common ground
// here and never each other. Thread: every function says its own; the state is guarded by its own mutex or atomic.

#pragma once

#include "coop/net/end_reason.h"
#include "coop/net/lobby_announcer.h"
#include "coop/net/online_services.h"
#include "coop/net/session.h"

#include <atomic>
#include <cstdint>
#include <string>

namespace coop::host_state {

// What kind of outcome a host notice reports: Info is a progress or success line, Unlisted a host nobody can find on the list,
// Failed a host that did not come up (the hint is raised as an error).
enum class HostStatusKind { Info, Unlisted, Failed };

// Serialises the session-start actions (host, join, direct connect): one in flight at a time. Refresh is not gated.
extern std::atomic<bool> g_actionBusy;

// The process's one lobby announcer (leaked: no thread join runs at static destruction). The host start and the listing
// transitions announce through it.
net::lobby::LobbyAnnouncer& Announcer();

// The refusal every session start owes on this build, or None: a game whose script loop could not be hooked at boot
// (ue_wrap/core/script_gate), or whose prop key watches were refused (coop/props/prop_key_index), never has a prop's key seen
// written, so a session would duplicate a joiner's props in silence. Asked first by every join and host action, before any cover,
// server-list call or world load, and by harness::session_runtime::StartCoopSession for the doors that start a session directly.
// MTA stops the whole process at load on a module it cannot use (reference/mtasa-blue/Client/core/CCore.cpp:1095-1107); this mod
// augments a single-player game, which keeps running, so only the session is refused. Any thread.
net::Refusal SubstrateRefusal();

// One queued session start (last action wins until the harness consumes it). `worldGeneration` is the world a HOST start was made
// for (ue_wrap::world_identity::Generation() when it began): the drain discards the start when that world is gone. A client start
// passes 0, which is no check.
void QueueStart(const net::Config& cfg, uint32_t worldGeneration);

// The harness seam: if an action queued a session start, move the Config into `out` and return true, clearing the pending flag.
// The harness polls this from its tick loop, then brings up the session, the sync modules and the pump. `worldGeneration`, when
// given, receives the world a HOST start was made for, 0 for a client start.
bool TakePendingStart(net::Config& out, uint32_t* worldGeneration = nullptr);

// A master lobby's P2P session Config, for the host and the joiner alike: the master's answer names the rendezvous (its signaling
// relay and token) and the ICE servers (STUN, the TURN credential it minted for this peer). lobby::HostInfo and lobby::JoinInfo
// carry the three fields and the credential this reads alike. The candidate policy is the player's, read at every session start
// (coop/net/ice_policy.h). `masterOrigin` is the slot of the master that answered; the Public one latches the session.
template <typename MasterAnswer>
net::Config LobbyP2PConfig(net::Role role, const MasterAnswer& info, net::online_services::Origin masterOrigin) {
    net::Config cfg;
    cfg.role = role;
    cfg.topology = net::Topology::P2P;
    cfg.signalingUrl = info.signalingUrl;
    cfg.signalingToken = info.signalingToken;
    cfg.signalingOrigin = masterOrigin;
    cfg.usesOnlineServices = (masterOrigin == net::online_services::Origin::Public);
    cfg.stunList = info.stun;
    cfg.turnList = info.turn.uri;
    cfg.turnUser = info.turn.user;
    cfg.turnPass = info.turn.pass;
    cfg.turnTtlS = info.turn.ttlS;
    return cfg;
}

// A hidden DIRECT lobby is never announced: the announce would hand the master the name, world, lock flag, cap, listen port,
// identity and source address, and a DIRECT Config is built from the listen port alone. The announce is deferred here instead,
// and the Players page's "Show in server browser" performs it when the player asks. P2P is not covered: there the master is the
// rendezvous, so hiding stays a flag.
struct DeferredAnnounce {
    bool armed = false;       // a DIRECT lobby is live that the master has not been told of
    std::string name;
    std::string world;
    bool locked = false;
    int directPort = 0;
};
// The master is not kept: the announce asks master_slots for the chosen slot at that moment.
void ArmDeferredAnnounce(const std::string& name, const std::string& world, bool locked, int directPort);
void DisarmDeferredAnnounce();
bool PeekDeferredAnnounce(DeferredAnnounce& out);

// The lobby's listed state, mirrored for the UI (the Players page's toggle renders it; the start seeds it, SetListed flips it).
// True with no lobby.
extern std::atomic<bool> g_listedState;
// True while the live lobby is DIRECT: SetListed can then retract the lobby (/v1/leave) on an un-tick instead of settling for
// the visibility flag.
extern std::atomic<bool> g_hostIsDirect;

// The host hide toggle, a visibility request; the session stays live. Mirrored for ListedState. The announce, the retract and the
// visibility call run on a worker (Stop must not run on the game thread), serialised.
void SetListed(bool listed);
bool ListedState();

// Retire the announced lobby: the leave request, stop the heartbeat thread, and clear the lobby's listing state. The lobby's
// lifetime is the host session's, and the callers are its end-of-life edges: a host start the session layer refused, and the
// harness's host-session stopped edge (death, quit to menu), without which the heartbeat keeps a dead lobby listed forever. A safe
// no-op if nothing was announced. Blocking (HTTP plus a thread join): call from a worker, never the game thread.
void EndHostedLobby();

}  // namespace coop::host_state

namespace coop::host_notice {

// One outcome of hosting, said in one place: the log, then the host window's status line while the window is open, otherwise
// the game's own hint feed, which reads at the main menu as well as in a world (the hint's context is the local player, or the
// Start game screen where no player exists). Any thread; the window and the hint are reached on the game thread. `text` is in
// the player's language already.
void Say(const std::string& text, host_state::HostStatusKind kind = host_state::HostStatusKind::Info);

// The window's side of Say: `paint` is asked on the game thread with each notice and returns true when it showed `text` on its
// status line (the window is open), false to let the notice go to the hint feed. `failed` is a notice that is an error. The
// window registers it once; null clears. The window is in ui/, which this layer does not include, so it is reached by this
// function pointer. Game thread.
using WindowSink = bool (*)(const std::string& text, bool failed);
void SetWindowSink(WindowSink paint);

// "Could not start multiplayer: [<code>] <sentence>" with the refusal's code for a report to quote, in the player's language: the
// words a refusal is shown in, for the settings window that paints them itself. Any thread.
std::string CouldNotStartText(const net::Refusal& refusal);

// A start the session layer refused or failed, said as CouldNotStartText, as a failure. Any thread.
void SayCouldNotStart(const net::Refusal& refusal);

// A host start discarded because its world is gone: "Multiplayer cancelled: you left the world." as a failure. Any thread.
void SayCancelled();

// What Say has said since boot, for the host-start drill: how many notices were failures (a refused, failed or discarded start,
// the text of the last in `lastFailed`) and how many said the host is unlisted (the announce got no answer, so the session is
// hosted by address). Any thread.
struct Said {
    unsigned    failed = 0;
    unsigned    unlisted = 0;
    std::string lastFailed;
};
Said SaidSoFar();

}  // namespace coop::host_notice
