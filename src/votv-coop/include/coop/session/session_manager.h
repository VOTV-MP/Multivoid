// coop/session/session_manager.h -- the bridge between the multiplayer browser and the network
// layer. It drives the lobby client (discover, join) and the lobby announcer (host, heartbeat)
// on worker threads so the UI never blocks on a round trip, and turns a browser action into a
// ready coop::net::Config. Which master a new contact goes to is the player's chosen slot
// (coop/net/master_slots.h); a join goes through the chosen master, whose list the lobby was read from. Bringing
// the session up is the harness's job: it polls TakePendingStart and starts the session, which
// keeps UI, net and harness decoupled.

#pragma once

#include "coop/net/lobby_client.h"   // LobbyRow (returned to the browser)
#include "coop/net/lobby_facts.h"    // LobbyFacts (the heartbeat source)
#include "coop/net/session.h"        // coop::net::Config (the produced start request)

#include <cstdint>
#include <string>

#include "coop/session/host_mode.h"
#include <utility>
#include <vector>

namespace coop::session_manager {

// The mod's version identity is a pair: GameTarget names the VOTV cook this build targets, compiled
// in from the header generated out of coop/version.h.in; the build number is kProtocolVersion,
// which moves exactly when compatibility moves. DisplayVersion is the composite the menu shows.
const char* GameTarget();
std::string DisplayVersion();

// The last host-action status for the browser and the host window to surface, empty until a Host
// action runs: success, unlisted (master unreachable) or failure. Thread-safe.
std::string HostStatus();
// What the status says about the host, set with the text and read by whoever colours or judges it: the text is in the
// player's language and is never matched. Info is a progress or success line, Unlisted a host nobody can find on the
// list, Failed a host that did not come up.
enum class HostStatusKind { Info, Unlisted, Failed };
void SetHostStatus(const std::string& status, HostStatusKind kind = HostStatusKind::Info);
HostStatusKind HostStatusKindNow();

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

// Host a lobby on the already-loaded world: the announce on a worker, then an immediate session
// start and the heartbeat. Distinct from HostWithSave, which loads a chosen save first; the
// Host a game button goes through the host window, and this primitive's one caller is the
// VOTVCOOP_TEST_HOST_LOBBY probe.
void HostLobby(const std::string& name, const std::string& world, bool locked);

// A save selection for the host window: an existing slot to load, or a New Game to
// create; `mode` is the gamemode ordinal (story is 0) for a new save.
struct SaveChoice {
    bool        newGame = false;
    std::string slot;       // existing slot to load          (newGame=false)
    std::string newName;    // base name for the new save      (newGame=true)
    uint8_t     mode = 0;   // enum_gamemode for the new save  (newGame=true)
    // The map a new SANDBOX world opens on: a name lib_getFunc_C::getSandboxMaps lists. Empty for every other mode,
    // and for a Sandbox world left on the game's default map.
    std::string mainMap;
    // Who authored `newName`, which decides whether a taken name may be silently disambiguated: a
    // name a person typed is a request for that exact name, and the create primitive refuses to
    // rename it; a name this mod derived (the native lane has no name field) carries no such
    // intent, and refusing it made the second New Game a player ever hosted impossible. On the
    // choice rather than in the consumer, because only the surface knows which it produced.
    bool        nameIsDerived = false;   // true only when no human typed `newName`
    // The world rules the player changed, (game_rules key, value text) as game_rules::WriteSavedRule takes
    // them. A new game's go into its fresh save; an existing save's are written into that save at menu
    // time, before the world loads from it, the way the game's own rules editor does. Only the rules that
    // differ from what the save (or the new-game default) holds; empty leaves every rule as it is.
    std::vector<std::pair<std::string, std::string>> gameRules;
};

// Host on a chosen save: the harness loads the world or creates the new save before starting the host session. The
// announce runs on a worker and queues a pending host-with-save the harness drains via TakePendingHostWithSave. True
// when accepted (raise the host-boot cover, close the host window); false when this build refuses every session
// (`refused`, reset on entry, gets the code; None when busy) or another action is in flight: the host window stays open,
// no cover is raised. `mode` says how the session is reachable: Brokered is master-brokered P2P, direct when NAT
// allows and the TURN relay as the automatic fallback, always listed since the master is a relay game's only
// rendezvous (`listed` is forced true rather than trusted); Direct is our own UDP listen on net.port on every
// interface, reached as-is on the same network or through a forwarded port, and when unlisted nothing leaves the
// machine (IsMasterFree). There is no LAN-only choice: an accept filter refusing non-private remotes did the
// router's job, and the password and the admission challenge are the controls on every lane. `password` is the
// secret the caller holds (the host window's field), dropped unless `locked`
// and passed because a re-read is ini file I/O the net thread must not do. The announce goes to the chosen
// master (coop/net/master_slots), which is then the lobby's relay.
bool HostWithSave(const SaveChoice& choice, const std::string& name, bool locked,
                  const std::string& password,
                  coop::session::HostMode mode = {}, coop::net::Refusal* refused = nullptr);

// The refusal every session start owes on this build, or None: a game whose script loop could not be hooked
// at boot (ue_wrap/core/script_gate), or whose prop key watches were refused (coop/props/prop_key_index), never
// has a prop's key seen written, so a session would duplicate a joiner's props in silence. Asked first by every
// join and host action here, before any cover, server-list call or world load, and by
// harness::session_runtime::StartCoopSession for the doors that start a session directly. Any thread.
coop::net::Refusal SubstrateRefusal();

// Join a master lobby by its opaque id (the join request on a worker), building a client
// Config and queuing a session start. `masterUrl` is the master the lobby was listed on, the
// chosen slot's: a lobby id means nothing on another master, and the relay the join is answered with is
// that master's. `displayName` is shown on the loading screen. Raises the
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

// How a join attempt was started, which decides who answers its refusal: the Join by address window (it asks the player
// again for what the host wanted), a browser row (the end-reason dialog), or any other door (a drill, a scripted start).
enum class JoinRoute { Other, BrowserRow, DirectScreen };

// The route of the attempt last begun, and for a direct one the address as typed. Set where the attempt's loading state
// begins, so it always describes the attempt a refusal belongs to. Safe from any thread.
struct JoinAttempt {
    JoinRoute   route = JoinRoute::Other;
    std::string address;
};
JoinAttempt CurrentJoinAttempt();

// Join by address, which works with the master down: "host" or "host:port". Builds a direct
// client Config and queues a session start; raises the loading state on a good address. True
// when accepted; false on a bad address, a busy action, or a build that starts no session
// (`refused`, reset on entry, gets the code; the connect-failed notice is then up). `route` is how the attempt is recorded
// (CurrentJoinAttempt): the Join by address window passes DirectScreen, every other caller leaves Other.
bool ConnectDirect(const std::string& hostPort, coop::net::Refusal* refused = nullptr,
                   JoinRoute route = JoinRoute::Other);

// Dial a host by identity over signaling with no master in the loop, the P2P twin of
// ConnectDirect. `hostIdentity` is the host's rendered identity (gen: and 64 hex, the dial line
// in its log); `p2pFields` supplies the resolved signaling and ICE server fields, from the config
// the caller read. False when either is missing, an action is in flight, or this build starts no
// session (`refused`, reset on entry, gets the code; the connect-failed notice is then up).
bool ConnectP2PDirect(const std::string& hostIdentity, const coop::net::Config& p2pFields,
                      coop::net::Refusal* refused = nullptr);

// Kick an async fetch of the latest version, triggered from the browser surface. Self-debounced:
// one worker in flight and a minimum interval between fetch starts. LatestVersionLine is empty
// until a check completes; an unreachable master keeps the last known line.
void RefreshLatestVersion();
std::string LatestVersionLine(bool* outdated);
// What the last check found to say, for a surface that composes its own sentence in the player's language
// (the line above stays English for the main menu's label and the log): a newer build for this game target
// (Update); on a known other game build, the release made for that game (ForYourGame); on an untested build,
// the newest release and its game (Newest); or nothing.
struct LatestNote {
    enum class Kind { None, Update, ForYourGame, Newest } kind = Kind::None;
    std::string mod;   // the release's tag, or "b<N>"
    std::string game;  // the game it is made for (Newest)
};
LatestNote GetLatestNote();

// The host hide toggle, a visibility request; the session stays live. Mirrored for ListedState.
void SetListed(bool listed);

// The lobby's listed state as last set by HostWithSave or SetListed, a UI mirror; the master
// owns the truth. True when not hosting.
bool ListedState();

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

// Ask the lobby's heartbeat to send its beat now (a change the master must hear within a round trip). Any thread; a no-op
// with no lobby.
void RequestLobbyBeat();

// How many beats asked for by RequestLobbyBeat the master has answered: the event a drill waits on. Any thread.
uint64_t RequestedBeatsSent();

// The last beat the master answered, with the facts it carried (the announcer logs each one): the event a drill waits on.
// Any thread.
net::lobby::AnsweredBeat LastAnsweredBeat();

// Host the env-configured session (net.role=host) the way the menu host does: announce the lobby
// HIDDEN (the heartbeat keeps it alive, the browser never lists it: script and test lobbies must
// not pollute the list), choose the session Config from the master's answer (a P2P host takes its
// signaling token from it; a LanDirect host announces its listen port; no answer starts a
// LanDirect listen on `env.port`), and queue the start the harness drains. `env` keeps every field
// the environment set; only the transport fields come from the answer. Posts to the game thread, where
// host_start::StartHostingWorld runs; a master
// that is down is logged and hosting continues.
void HostFromEnv(const std::string& name, const std::string& world, const coop::net::Config& env);

// Retire the announced lobby: the leave request, stop the heartbeat thread, and clear the
// host-side lobby state. The lobby's lifetime is the host session's, and the callers are its
// two end-of-life edges: an announced host whose world load or create failed (HostWithSave
// announces before the load), and the harness's host-session stopped edge (death, quit to
// menu), without which the heartbeat keeps a dead lobby listed forever. A safe no-op if nothing
// was announced. Blocking (HTTP plus a thread join): call from a worker, never the game thread.
void EndHostedLobby();

// The harness seam: if a browser action queued a session start, move the Config into `out` and
// return true, clearing the pending flag. The harness polls this from its tick loop, then
// brings up the session, the sync modules and the pump.
// `worldGeneration`, when given, receives the world a HOST start was made for (world_identity::Generation() at its queue), 0
// for a client start: the harness discards a host start whose world is gone.
bool TakePendingStart(coop::net::Config& out, uint32_t* worldGeneration = nullptr);

// The host-with-save seam: the queued Config and SaveChoice. The harness polls it, loads the
// chosen world or creates the new save first, then starts the session. Distinct from
// TakePendingStart, which starts on the loaded world.
struct PendingHost {
    coop::net::Config cfg;
    SaveChoice        save;
    bool              listed = true;  // false = master unreachable, hosting unlisted
};
bool TakePendingHostWithSave(PendingHost& out);

}  // namespace coop::session_manager
