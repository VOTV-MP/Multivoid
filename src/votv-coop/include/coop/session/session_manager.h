// coop/session/session_manager.h -- the bridge between the multiplayer browser and the network
// layer. It drives the lobby client (discover, join) and the lobby announcer (host, heartbeat)
// on worker threads so the UI never blocks on a round trip, and turns a browser action into a
// ready coop::net::Config. Which master a new contact goes to is the player's chosen slot
// (coop/net/master_slots.h); a join goes through the chosen master, whose list the lobby was read from. Bringing
// the session up is the harness's job: it polls host_state::TakePendingStart and starts the session, which
// keeps UI, net and harness decoupled.

#pragma once

#include "coop/net/lobby_client.h"   // LobbyRow (returned to the browser)
#include "coop/net/lobby_facts.h"    // LobbyFacts (the heartbeat source)
#include "coop/net/session.h"        // coop::net::Config (the produced start request)

#include <cstdint>
#include <string>

#include <utility>
#include <vector>

namespace coop::session_manager {

// The mod's version identity is a pair: GameTarget names the VOTV cook this build targets, compiled
// in from the header generated out of coop/version.h.in; the build number is kProtocolVersion,
// which moves exactly when compatibility moves. DisplayVersion is the composite the menu shows.
const char* GameTarget();
std::string DisplayVersion();

// Our own announced lobby id, empty when not hosting an announced lobby. The browser filters
// this row out and JoinLobby refuses it, so a host never connects to itself. Read from the
// announcer, which holds the lobby it announced, re-announcements included. Thread-safe.
std::string OwnLobbyId();

// The local display nickname, seeded from config at boot and overwritten by the browser,
// applied at the next session start, so the browser value wins over the config default.
// Thread-safe. SetNickname strips the name's edge spaces and tabs; an empty or all-space name
// keeps the last good one and returns false.
std::string Nickname();
bool SetNickname(const std::string& nick);

// The password for the next join, from the prompt the player filled in; consumed by whichever
// join lane starts and never written to the ini, since it is a secret lent for somebody else's
// session and the ini is the file people paste into bug reports. Set it right before the Join
// or Connect call; a stale one is harmless, since a host wanting no password ignores it.
// Thread-safe.
void SetJoinPassword(const std::string& password);

// Browser actions: call from the render or game thread; each dispatches its blocking HTTP onto
// a worker.

// Async fetch of the chosen master's lobby list into the row snapshot, read via CopyRows: a join
// from those rows goes through the chosen master (coop/net/master_slots).
void Refresh();
uint64_t CopyRows(std::vector<coop::net::lobby::LobbyRow>& out);

// The fetch generation alone, for a screen that repaints only when new rows landed; asking
// every tick must not cost a copy of up to 64 rows of strings.
uint64_t RowsGeneration();

// The generation of the rows themselves, which moves only when a fetch succeeded: "how old is
// this data" keys on this, "should I repaint" on RowsGeneration.
uint64_t RowsDataGeneration();

// Whether the list shown has answered since it became the list shown (a switch to another master
// resets it): a pane says the list is awaited rather than dating one nothing fetched.
bool RowsHaveData();

// How many lobbies the master listed for the list shown: more than CopyRows returns when the
// client's 512 cap cut the list.
size_t RowsListed();

// How many list fetches in a row failed, 0 once one succeeds; the browser's cannot-reach-the-
// master alarm keys on this, never on the time since a success.
int FetchFailures();

// Join a master lobby by its opaque id (the join request on a worker), building a client
// Config and queuing a session start. `masterUrl` is the master the lobby was listed on, the
// chosen slot's: a lobby id means nothing on another master, and the relay the join is answered with is
// that master's. `displayName` is shown on the join's cover. Raises the
// browser-only loading state and drops it again on a master or HTTP failure. True when accepted
// (the browser should close); false when it is refused before it starts (the version gate, or a build
// that refuses every session; `refused`, reset on entry, gets the code, and the connect-failed notice is
// up) or another action is in flight. `hostProto` and `hostGame` are the row's announced identity pair
// and `hostGameBuild` the game build the host runs: the equality gate rejects here with the
// connect-failed popup, and 0 or empty (an older host, or a master older than the field) skips that
// tier, leaving the wire gate as the backstop.
bool JoinLobby(const std::string& masterUrl, const std::string& lobbyId,
               const std::string& displayName, int hostProto = 0,
               const std::string& hostGame = {}, const std::string& hostGameBuild = {},
               coop::net::Refusal* refused = nullptr);

// Which tier of JoinLobby's version gate refuses a host announcing this identity pair, the first that differs from ours:
// the game target, the game build the host runs, then the build number (older or newer than ours). Compatible when none
// does. The one place the equality rule is written: the join gate, the browser's red mark, its details line and its
// "Hide incompatible" box all read it. Same arguments and same skipped axes (empty or zero) as JoinLobby.
enum class VersionTier { Compatible, GameTarget, GameBuild, HostOlder, HostNewer };
VersionTier VersionMismatchTier(const std::string& hostGame, int hostProto, const std::string& hostGameBuild);

// Join by the game code a host gave, through the selected master (the same master for the code and for everything after it).
// `code` is what lobby_code::NormaliseForSend accepts; `password` is the one the host's window asked for, empty when it did
// not. The request runs on a worker and the answer takes the dial a lobby join takes. True when accepted (the window closes);
// false when the code is not a code, Online services are off for the selected Public list (refused as MV-J34, no request made),
// the selected master has no address, this build starts no session or another action is in flight. `refused` (reset on entry)
// then says why: a refusal with an end reason (a build that starts no session, Online services off) gets that `code`; one with
// none gets `detail`, the English text to look up, and another action in flight leaves both empty. The code is never logged and
// never stored; it lives in the worker's request only. The attempt is recorded as JoinRoute::CodeScreen.
bool JoinByCode(const std::string& code, const std::string& password, coop::net::Refusal* refused = nullptr);

// How a join by code ended, told once per join, on whatever thread ended it, for every way it can: the join completed, the player
// cancelled (or a cover was taken down with no other ending), the host's own code was typed (`OwnGame`), the server list or the
// host refused it (`reason` is the refusal: a code row, a password ask, a refused dial, a master fault), or the link ended before
// it completed (`reason` is the close). `reason` is None for the others.
enum class CodeJoinEnding { Joined, Cancelled, OwnGame, Refused, LinkEnded };
struct CodeJoinEnd {
    CodeJoinEnding       how = CodeJoinEnding::Cancelled;
    coop::net::EndReason reason = coop::net::EndReason::None;
};
using CodeJoinEndObserver = void (*)(const CodeJoinEnd& end);

// Registers an observer of every code join's end, once per function, before any join (the first four registered are kept). An
// observer must be quick, must not block and must not call JoinByCode or the join_progress writers.
void AddCodeJoinEndObserver(CodeJoinEndObserver observer);

// A join by code has begun and has not ended (its window is hidden meanwhile and keeps what was typed). Any thread.
bool CodeJoinInFlight();

// How a join attempt was started, which decides who answers its refusal: the Join by IP window and the Join by code window
// (each asks the player again for what the host wanted), a browser row (the end-reason dialog), or any other door (a drill, a
// scripted start).
enum class JoinRoute { Other, BrowserRow, DirectScreen, CodeScreen };

// The route of the attempt last begun, and for a direct one the address as typed. Set where the attempt's loading state
// begins, so it always describes the attempt a refusal belongs to. Safe from any thread.
struct JoinAttempt {
    JoinRoute   route = JoinRoute::Other;
    std::string address;
};
JoinAttempt CurrentJoinAttempt();

// Join by IP, which works with the master down: "host" or "host:port". Builds a direct
// client Config and queues a session start; raises the loading state on a good address. True
// when accepted; false on a bad address, a busy action, or a build that starts no session
// (`refused`, reset on entry, gets the code; the connect-failed notice is then up). `route` is how the attempt is recorded
// (CurrentJoinAttempt): the Join by IP window passes DirectScreen, every other caller leaves Other.
bool ConnectDirect(const std::string& hostPort, coop::net::Refusal* refused = nullptr,
                   JoinRoute route = JoinRoute::Other);

// Dial a host by identity over signaling with no master in the loop, the P2P twin of
// ConnectDirect. `hostIdentity` is the host's rendered identity (gen: and 64 hex, the dial line
// in its log); `p2pFields` supplies the resolved signaling and ICE server fields, from the config
// the caller read. False when either is missing, an action is in flight, or this build starts no
// session (`refused`, reset on entry, gets the code; the connect-failed notice is then up).
bool ConnectP2PDirect(const std::string& hostIdentity, const coop::net::Config& p2pFields,
                      coop::net::Refusal* refused = nullptr);

// Dev drills only: queues `cfg` exactly as a menu join does (the loading state raised, the start left to the timeline thread);
// the action latch applies. Refused, with one warn line, unless the dev switch is on and the offline_drill row is armed, so no
// product caller reaches it. False when refused or when an action is in flight.
bool QueueDrillStart(const coop::net::Config& cfg);

// Kick an async fetch of the latest version, triggered from the browser surface. Self-debounced:
// one worker in flight and a minimum interval between fetch starts. LatestVersionLine is empty
// until a check completes; an unreachable master keeps the last known verdict. It is worded once
// per catalogue, in the language in use.
void RefreshLatestVersion();
std::string LatestVersionLine(bool* outdated);
// What the last check found to say, for a surface that composes its own sentence: a newer build for this game target
// (Update); on a known other game build, the release made for that game (ForYourGame); on an untested build,
// the newest release and its game (Newest); or nothing.
struct LatestNote {
    enum class Kind { None, Update, ForYourGame, Newest } kind = Kind::None;
    std::string mod;   // the release's tag, or "b<N>"
    std::string game;  // the game it is made for (Newest)
};
LatestNote GetLatestNote();

// Install the source of the lobby's live player count, published on every heartbeat. Called
// once at boot by the harness, which owns the session object, above the scenario branch, so it
// precedes every announce site on every lane. `fn` runs on the announcer's heartbeat worker
// thread (a 30 s cadence), so it reads atomics only and touches no engine state; the stored
// pointer is atomic, because on the env-host lane that worker already exists when some callers
// would install. Without it the announcer's fallback reported one player in every lobby.
void SetPlayerCountSource(int (*fn)());

// Install the source of the lobby's players counted by the link the host measures on each, published on
// every heartbeat beside the count, under the same contract: the heartbeat worker thread calls it.
void SetLinksSource(net::lobby::LobbyLinks (*fn)());

// Install the source of the host's facts for the master (coop/net/announce_facts: the day, the mode, the description and the
// players), and the request that readies the game-thread reads of the next beat. Under the same contract: both run on the
// heartbeat worker thread, reading a snapshot and posting, never touching the engine.
void SetFactsSource(net::lobby::LobbyFacts (*facts)(), void (*prepare)());

// Ask the lobby's heartbeat to send its beat now (a change the master must hear before the next 30 s mark; see
// LobbyAnnouncer::RequestBeat for the bound on asked beats). Any thread; a no-op with no lobby.
void RequestLobbyBeat();

// How many beats asked for by RequestLobbyBeat the master has answered: the event a drill waits on. Any thread.
uint64_t RequestedBeatsSent();

// The last beat the master answered, with the facts it carried (the announcer logs each one): the event a drill waits on.
// Any thread.
net::lobby::AnsweredBeat LastAnsweredBeat();

// Host the env-configured session (net.role=host) the way a hosted Play does at its world's start: announce the lobby
// HIDDEN (the heartbeat keeps it alive, the browser never lists it: script and test lobbies must
// not pollute the list), choose the session Config from the master's answer (a P2P host takes its
// signaling token from it; a LanDirect host announces its listen port; no answer starts a
// LanDirect listen on `env.port`), and queue the start the harness drains. `env` keeps every field
// the environment set; only the transport fields come from the answer. Posts to the game thread, where
// host_start::StartHostingWorld runs; a master
// that is down is logged and hosting continues.
void HostFromEnv(const std::string& name, const std::string& world, const coop::net::Config& env);

}  // namespace coop::session_manager
