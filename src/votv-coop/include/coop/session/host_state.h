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
#include "coop/subscription/subscriber_list.h"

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

// The refusal every session start owes on this build, or None. A game whose script loop could not be hooked at boot
// (ue_wrap/core/script_gate), or whose prop key watches were refused (coop/props/prop_key_index), never has a prop's key seen
// written, so a session would duplicate a joiner's props in silence. A game with no folder of the player's files this time
// (coop/mod_data/data_place) has no key and no ban list of its own, so it neither hosts nor joins; filesAwayRefused then
// fires. Asked first by every join and host action, before any cover,
// server-list call or world load, and by harness::session_runtime::StartCoopSession for the doors that start a session directly.
// MTA stops the whole process at load on a module it cannot use (reference/mtasa-blue/Client/core/CCore.cpp:1095-1107); this mod
// augments a single-player game, which keeps running, so only the session is refused. Any thread.
net::Refusal SubstrateRefusal();

// A start was refused because the player's files are not there. On the refusing caller's thread; ui/data_place_dialogs adds
// at its Init, and owes the player its dialog again.
extern subscription::SubscriberList<> filesAwayRefused;

// One queued session start (last action wins until the harness consumes it). `worldGeneration` is the world a HOST start was made
// for (ue_wrap::world_identity::Generation() when it began): the drain discards the start when that world is gone. A client start
// passes 0, which is no check.
void QueueStart(const net::Config& cfg, uint32_t worldGeneration);

// Whether the world a host start was made for (`worldGeneration`, 0 = none) is gone: an announce takes seconds, and a player who
// quit or loaded elsewhere meanwhile must not get a session, or a word about one, in the world they went to. Any thread.
bool HostWorldGone(uint32_t worldGeneration);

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

// Whether the session an announce was made for is still the current one, from the announcer's generation now: unmoved since the session
// began (a Host() that stopped before its own Stop()), or moved by exactly that Stop() (`hostGen`, 0 when there was none).
constexpr bool SessionStillCurrent(uint64_t now, uint64_t sessionGen, uint64_t hostGen) {
    return now == sessionGen || (hostGen != 0 && now == hostGen);
}

// A host whose announce did not run (Online services are off) or failed is not known to the master, and what that announce needs is kept
// here: so it can be made later, by the Retry on the Players page, by Online services coming on (host_code watches the switch) or by a
// Show tick. Armed for every such host, hidden or listed, and cleared once the announce is made and when the lobby ends. A
// NAT traversal host that fell back to a LanDirect listen is armed as the Direct listener it now is. The master is not kept: the
// announce asks master_slots for the chosen slot at that moment (with services off at the start the Public address was hidden
// anyway).
struct DeferredAnnounce {
    bool armed = false;       // a hosted session is live that the master has not been told of
    std::string name;
    std::string world;
    bool locked = false;
    int directPort = 0;       // the listen port the lobby is announced with
    bool listed = false;      // the visibility the host chose
    bool direct = false;      // announced as a Direct listener (directPort is the port)
};
void ArmDeferredAnnounce(const std::string& name, const std::string& world, bool locked, int directPort, bool listed, bool direct);
// The same, for a start's worker whose announce failed: armed only while the session it was made for is still the current one, under
// the listing mutex the lobby's end holds while it moves the announcer's generation. `sessionGen` is the generation read as the session
// began; `hostGen` is HostInfo::gen of the failed Host() (its own Stop() moves the generation by one). False, and nothing armed, when
// the session ended meanwhile: a late end's disarm has run, and an arm after it would outlive its session.
bool ArmDeferredAnnounceIfCurrent(const std::string& name, const std::string& world, bool locked, int directPort, bool listed, bool direct,
                                  uint64_t sessionGen, uint64_t hostGen);
void DisarmDeferredAnnounce();
bool PeekDeferredAnnounce(DeferredAnnounce& out);
// The host changed its password with no lobby up: the announce made later says so. Nothing when nothing is armed.
void SetArmedLocked(bool locked);

// The kept announce, made now: blocking (call from a worker), one at a time. `showTick` is the Players page's Show with no lobby up, which
// announces listed; otherwise the lobby is announced as the host chose. host_code is told each step. Does nothing when nothing is armed
// or a lobby is up (a Show tick then shows it). The network call holds no lock the lobby's end takes: an end that comes meanwhile is not
// waited on. It is told to the announcer as the generation read with the session's epoch: the end moves both, so the announce either
// never starts or is retracted by the end's own Stop(), and its answer is dropped.
void AnnounceFromArm(bool showTick);

// An announce that did not make a lobby, for a reason that may clear (HostInfo: not ok, no refusal, services not off): the announcer keeps
// trying by itself on its re-create schedule with the armed request, `masterUrl` being the master that failed. Anything else, and a
// session that ended meanwhile, does nothing. Blocking (may join the announcer's thread): call from a worker.
void KeepTryingArmed(const net::lobby::HostInfo& info, const std::string& masterUrl);

// The lobby's listed state, mirrored for the UI (the Players page's toggle renders it; the start seeds it, SetListed flips it).
// True with no lobby.
extern std::atomic<bool> g_listedState;

// What the listing tells whoever follows it (host_code adds at its Install; host_state includes none of them). Each is called on the
// thread that made the step, outside no lock but the listing mutex.
extern subscription::SubscriberList<const std::string&> announceBegan;                 // an announce is about to ask this master url
extern subscription::SubscriberList<const net::lobby::HostInfo&> announceFailed;       // the kept announce was not made
extern subscription::SubscriberList<> lobbyEnded;                                      // EndHostedLobby: the hosted session is over

// The host's Show / Hide toggle. On a running lobby it is the master's visibility flag and nothing else: Hide does not take the lobby,
// or the host's address, off the master, it only stops the list showing it. With no lobby up, Show makes the kept announce. Mirrored for
// ListedState; the work runs on a worker (Stop must not run on the game thread).
//
// Hide = told to the master but not shown. MTA's `ase 0` and Source's SetAdvertiseServerActive(false) / hide_server both mean the master
// is never told (reference/mtasa-blue/Server/mods/deathmatch/logic/CMainConfig.h:71-73,
// reference/source-sdk-2013/src/public/steam/isteamgameserver.h:147); TF2's `hidden` tag registers a server and keeps it out of the browser
// (reference/source-sdk-2013/src/game/server/tf/tf_gc_server.cpp:2647), the nearest shape.
// Here a join code is a lookup in the master, so the master must hold the row: its address, the game's name and version, whether it is
// locked and how many are playing, and no player's name, no description, no day or mode and no world (announce_body).
void SetListed(bool listed);
bool ListedState();

// Retire the announced lobby: the leave request, stop the heartbeat thread, and clear the lobby's listing state. The lobby's
// lifetime is the host session's, and the callers are its end-of-life edges: a host start the session layer refused, and the
// harness's host-session stopped edge (death, quit to menu), without which the heartbeat keeps a dead lobby listed forever. A safe
// no-op if nothing was announced. Blocking (HTTP plus a thread join): call from a worker, never the game thread. It does not wait for
// an announce in flight: the announcer's own Stop() cancels it, and the session's epoch (bumped here) makes the announce drop its answer.
void EndHostedLobby();

}  // namespace coop::host_state

namespace coop::host_notice {

// One outcome of hosting, said in one place: the log, then the host window's status line while the window is open, otherwise
// the hint feed (coop/notice/hint_feed, as a HostNotice row: a failure is an error hint), which reads at the main menu as well as in
// a world. Any thread; the window and the hint are reached on the game thread. `text` is in the player's language already.
void Say(const std::string& text, host_state::HostStatusKind kind = host_state::HostStatusKind::Info);

// The window's side of Say: `paint` is asked on the game thread with each notice and returns true when it showed `text` on its
// status line (the window is open), false to let the notice go to the hint feed. `failed` is a notice that is an error. The
// window registers it once; null clears. The window is in ui/, which this layer does not include, so it is reached by this
// function pointer. Game thread.
using WindowSink = bool (*)(const std::string& text, bool failed);
void SetWindowSink(WindowSink paint);

// "Could not start multiplayer: <sentence>" in the player's language: the words a refusal is shown in, for the settings window that
// paints them itself. A refusal said by its code's own sentence ends in the code's id in brackets; no internal detail stands in
// any of them: whoever shows it logs RefusalForLog. A UDP port that is held (UdpPortInUse) or that Windows would not open is its
// own sentence alone, with no prefix: the port and what to do. Any thread.
std::string CouldNotStartText(const net::Refusal& refusal);

// The same refusal for a log line: its code and its detail, without the name of a program that holds the port. Any thread.
std::string RefusalForLog(const net::Refusal& refusal);

// `said` with a line of its own about the way back to hosting, for a start refused after the world has loaded: the host
// window is gone by then. Any thread.
std::string WithHostAgain(std::string said);

// A start the session layer refused or failed, after the world has loaded: CouldNotStartText with that line, as a failure.
// Any thread.
void SayCouldNotStart(const net::Refusal& refusal);

// The announce was refused by the master (an HTTP 4xx), said as an unlisted host, with RefusalPhrase's words in brackets when it
// has them. Any thread.
void SayRefused(const net::lobby::HostInfo& info);

// The master's word of that refusal, its status when it gave none: what a refusal's detail and the Players page's state keep, for
// RefusalPhrase to word. Any thread.
std::string RefusalWord(const net::lobby::HostInfo& info);

// The master's word of a refusal in the player's language, to stand in brackets inside the sentence that says the refusal; empty
// for a word with no phrase of its own, where the sentence stands without them and the word is in the log only. Any thread.
std::string RefusalPhrase(const std::string& word);

// The boot selftest of those phrases. Logs `host_notice refusal phrase selftest: 4/4 PASS` or FAIL.
bool RunRefusalPhraseSelftest();

// A host start discarded because its world is gone: "Multiplayer cancelled: you left the world." as a failure. Any thread.
void SayCancelled();

// A hosted Play that ended with no session, told in the world that stands: that this game is not hosted and the player is alone in
// it, with WithHostAgain's line, as a failure. Any thread.
void SayPlayingAlone();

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
