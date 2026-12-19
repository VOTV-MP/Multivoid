// coop/session/host_start.h -- how a hosted session starts once its world is up, and how a player is told of it.
//
// The game loads the world (its own Play, or the rig's own boot) and this module starts the session in it: it names the world
// the host serves, announces the lobby on a worker when the master is asked, chooses the session's transport from the master's
// answer, and queues the start the play loop drains (session_manager::TakePendingStart). Hosting never depends on a reachable
// master: AUTO with no answer falls back to a LanDirect listen. MTA precedent: the server runs regardless of the master list.
// The host's own state about the lobby's listing (listed or hidden, direct or brokered, the announce a hidden DIRECT lobby has
// not made) lives here, where the start seeds it and the scoreboard's toggle and the lobby's end read it.

#pragma once

#include "coop/net/end_reason.h"
#include "coop/net/lobby_announcer.h"
#include "coop/net/session_config.h"
#include "coop/session/session_manager.h"

#include <atomic>
#include <cstdint>
#include <string>

namespace coop::host_notice {

// One outcome of hosting, said in one place: the log, the host status line (session_manager::HostStatus, which a hosting
// window paints) and the game's own hint feed, so a player who is back in the world reads it too. Any thread; the hint is
// raised on the game thread. `text` is in the player's language already.
void Say(const std::string& text, session_manager::HostStatusKind kind = session_manager::HostStatusKind::Info);

// A start the session layer refused or failed, said as "Could not start multiplayer: [<code>] <sentence>" with the refusal's
// code for a report to quote, as a failure. Any thread.
void SayCouldNotStart(const net::Refusal& refusal);

// A host start discarded because its world is gone: "Multiplayer cancelled: you left the world." as a failure. Any thread.
void SayCancelled();

}  // namespace coop::host_notice

namespace coop::host_start {

// A hidden DIRECT lobby is never announced: the announce would hand the master the name, world, lock flag, cap, listen port,
// identity and source address, and a DIRECT Config is built from the listen port alone. The announce is deferred here instead,
// and the scoreboard's "Show in server browser" performs it when the player asks. P2P is not covered: there the master is the
// rendezvous, so hiding stays a flag.
struct DeferredAnnounce {
    bool armed = false;       // a DIRECT lobby is live that the master has not been told of
    std::string masterUrl;
    std::string name;
    std::string world;
    bool locked = false;
    int directPort = 0;
};
void ArmDeferredAnnounce(const std::string& masterUrl, const std::string& name, const std::string& world, bool locked,
                         int directPort);
void DisarmDeferredAnnounce();
bool PeekDeferredAnnounce(DeferredAnnounce& out);

// The lobby's listed state, mirrored for the UI (the scoreboard's toggle renders it; the start seeds it, SetListed flips it).
// True with no lobby.
extern std::atomic<bool> g_listedState;
// True while the live lobby is DIRECT: SetListed can then retract the lobby (/v1/leave) on an un-tick instead of settling for
// the visibility flag.
extern std::atomic<bool> g_hostIsDirect;

// Start hosting in the world that is up now. Game thread, once per world: it names `slot` the world this process serves
// (save_transfer::SetHostSlot; empty for a New Game that has no file yet), then:
//   - `direct` and not `listed`: no announce, nothing leaves the machine; a LanDirect start is queued at once;
//   - otherwise the announce runs on a worker, the master's answer chooses the Config (HostSessionConfig, with the dead-master
//     LanDirect fallback) and the start is queued, hidden after the announce when not `listed`.
// `announceHidden` makes an unlisted DIRECT host announce hidden all the same: the rig's env host does, so the master holds its
// lobby. `locked` with an empty `password` hosts open and says so. The start is queued with the world's generation
// (QueueStart), so a player who left the world meanwhile starts nothing. A refusal (this build's substrate, a lobby action in
// flight, the ICE policy on the chosen Config) is said through host_notice and ends any lobby it announced; the world stays
// single player. False when refused or busy before anything was announced.
bool StartHostingWorld(const std::wstring& slot, const std::string& name, bool listed, bool locked, const std::string& password,
                       bool direct, bool announceHidden = false);

}  // namespace coop::host_start
