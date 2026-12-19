// coop/net/lobby_announcer.h -- the host side of the master plane.
//
// MTA is the precedent: CMasterServerAnnouncer and CMasterServer announce on host start, then keep the
// lobby alive with a periodic heartbeat. We diverge in four ways: one master rather than a redundant list,
// a 30 s heartbeat -- three to the master's 90 s lobby expiry --, an explicit leave on stop, and a
// re-announce when the master answers that it forgot the session (the announcer owns the lifecycle).
//
//   POST /v1/host        (after /v1/host/challenge) sessionId, an opaque lobbyId, the host token, identities, ICE
//   POST /v1/heartbeat   every 30 s: the lobby kept alive, its player count, their links and the host's facts
//                        (day, mode, description, players), the TURN credential reported and renewed
//   POST /v1/visibility  the "hide from the browser" toggle; POST /v1/leave on stop
//
// Threading: Host() blocks, so call it on a worker. On success it spawns the heartbeat worker thread, and
// Stop() signals and joins it. The credentials are mutex-guarded, since the heartbeat thread reads them
// while SetListed writes listed_ and a re-announce replaces them.

#pragma once

#include "coop/net/lobby_facts.h"
#include "coop/net/lobby_links.h"
#include "coop/net/turn_credential.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

namespace coop::net::lobby {

// What POST /v1/host returns: the host's session creds + identities + ICE block.
// Everything needed to build a P2P host coop::net::Config and to keep the lobby
// alive (sessionId + token). ok=false on any failure. A DIRECT lobby's answer
// carries no signaling or ICE block (the master's h_host never gives one to a
// direct host), so its ok needs only the session, the token and the identity.
struct HostInfo {
    bool ok = false;
    bool servicesOff = false;    // not announced: the online services switch is off (ok is false too)
    std::string sessionId;
    std::string lobbyId;         // opaque public id (browser key)
    std::string token;           // host bearer (heartbeat/leave/visibility auth)
    std::string hostIdentity;    // our signaling identity (the host listens under it)
    std::string signalingUrl;    // "host:port"
    std::string signalingToken;  // shared signaling bearer
    std::string stun;            // "host:port" or ""
    TurnCredential turn;         // the relay credential minted for this host, or empty
};

// What a lobby was announced with. Kept by the announcer so it can announce the same game again
// when the master forgets it; timeoutMs bounds every POST of the request, the re-announce's too.
// The lobby's player limit is not kept here: every create and every heartbeat reads the host's row
// through coop/net/player_limit.h, so a change of the row reaches the master within one beat.
struct AnnounceRequest {
    std::string masterUrl;
    std::string name;
    std::string world;
    bool locked = false;
    int timeoutMs = 0;
    int directPort = 0;   // positive: a DIRECT lobby, announced with this listen port
    // The join code and its tag the master last told this host, sent back with every re-create so the code survives
    // the master's restart. Empty when the master told none (an old master): the create then carries none.
    std::string heldCode;
    std::string heldCodeTag;
};

// What the master's own check found of this host, as its answers say it (`reach` in a create and every beat answer).
// Unknown until an answer carries the word, and again when one does not (an old master: no notice is ever raised).
enum class Reach { Unknown, Checking, Reached, Unreachable, NotRegistered };

// A lobby id as a log line may carry it: whole for a listed lobby, the first four characters and "..." for a hidden one, whose
// id is the capability a stranger could join by.
std::string LogId(const std::string& lobbyId, bool listed);

// The outcome of one re-announce POST (heartbeat thread). `listed` is the value the POSTed body
// carried.
struct ReannounceResult {
    bool ok = false;        // the master answered 200 with a session, a token and a lobby id
    bool stopped = false;   // Stop() or shutdown was seen before the first POST: nothing was POSTed.
                            // Seen between the create's POSTs, the create is abandoned and reads reached=false
    bool reached = false;   // the master answered at all
    int status = 0;
    bool listed = false;
    std::string refused;    // the master's word of a refusal no retry can clear ("bad-proof",
                            // "build-too-old", "blocked"); empty for every other outcome
    std::string lobbyId;    // the new lobby's id when ok
};

// The announcer owns the lobby's lifecycle: it keeps the request it announced with, and when the
// master answers a heartbeat that it no longer knows the session (a restart, a reap), the heartbeat
// thread announces the same game again, the master minting a new session and lobby id.
//
// The announce body carries the mod identity itself -- the version pair, game from coop::version::kGameTarget and proto
// from kProtocolVersion -- so there is a single authority and no caller-passed version string, which is what once let a
// stale duplicate ride.
class LobbyAnnouncer {
public:
    ~LobbyAnnouncer();

    // Blocking POST /v1/host (after its challenge, see lobby_proof.h). CALL ON A WORKER THREAD. On
    // success it stashes the credentials and STARTS the 30 s heartbeat thread that keeps the lobby
    // alive; a prior lobby is Stop()ped first. Returns the HostInfo, with ok=false on failure, in
    // which case nothing was started.
    //
    // A Stop() that begins while this runs (the session ended under the worker) ends the create at
    // its next POST; a lobby it had already made is left again and no heartbeat is started.
    //
    // A POSITIVE `directPort` announces a DIRECT lobby: the master records conn="direct" with this
    // LISTEN port and advertises the announce's source ip, so /v1/join returns {conn, addr} for a
    // plain UDP connect instead of ICE credentials. Zero is the normal P2P lobby.
    //
    // `listed` is the visibility the lobby is CREATED with, so a hidden lobby is never in the master's list, not even
    // for one beat. The first beat is asked for as the create answers (the master checks a row from its first started beat).
    HostInfo Host(const std::string& masterUrl, const std::string& name,
                  const std::string& world,
                  bool locked, bool listed, int timeoutMs, int directPort = 0);

    // The heartbeat publishes a live player count from this callback (host wires it to
    // the session's connected-peer count + 1). null -> publishes the host alone (1).
    // ATOMIC because the heartbeat worker may ALREADY be running when this is
    // installed: the env-host lane announces (spawning HeartbeatLoop) before the
    // harness reaches its install point, so the std::thread constructor's
    // happens-before edge does not cover this write. Benign in practice on x86-64
    // and the first beat is 30 s out, but an unsynchronised raw function pointer
    // read from another thread is UB, and this module's own callers decline
    // cheaper races than that one.
    void SetPlayerCountFn(int (*fn)()) { playerCountFn_.store(fn, std::memory_order_release); }

    // The heartbeat publishes the host's players counted by the link it measures on each from this
    // callback (the host wires it to the session's links); null publishes none. Atomic for the reason
    // the player count's is.
    void SetLinksFn(LobbyLinks (*fn)()) { linksFn_.store(fn, std::memory_order_release); }

    // The host's facts for the master (lobby_facts.h): `facts` returns a copy, called on the announcer's threads, so it
    // reads a snapshot under its own lock and never the engine; null sends none (the load peer). `prepare` is called by the
    // heartbeat thread just before each beat is built, and asks the game thread for the reads only it may make, so the
    // beat sends the last answer. Atomic for the reason the player count's is.
    void SetFactsFns(LobbyFacts (*facts)(), void (*prepare)()) {
        factsFn_.store(facts, std::memory_order_release);
        prepareFn_.store(prepare, std::memory_order_release);
    }

    // Ask the heartbeat thread to send its beat now rather than at the next 30 s mark (a switch whose change must reach
    // the master within a round trip). Any thread; a no-op while no lobby is announced. The cadence restarts after it.
    void RequestBeat();
    // How many requested beats the master has answered (a drill's event: "the beat I asked for is in").
    uint64_t RequestedBeatsSent() const { return requestedBeats_.load(std::memory_order_acquire); }
    // The last beat the master answered, requested or not, with the facts it carried (a drill's event: "the master took a
    // beat that held this day"). Any thread.
    AnsweredBeat LastAnsweredBeat() const;

    // What the master's check found, as of the last create or beat answer. Any thread.
    Reach ReachState() const { return reach_.load(std::memory_order_acquire); }

    // Hide / show the lobby in the public browser (POST /v1/visibility, async). The
    // session stays live -- this only flips `listed`. (design 5.6)
    void SetListed(bool listed);

    // POST /v1/leave + stop/join the heartbeat thread. Idempotent. Blocks briefly
    // (joins the worker) -- call off the game thread.
    void Stop();

    bool active() const { return active_.load(); }

    // The lobby this announcer holds; empty while it holds none, from the start of a Stop() and
    // through an announce's POST. Any thread.
    std::string OwnLobbyId() const;

    // The join code the master last told this host, empty while it holds no lobby or the master told none (an older master).
    // A capability: the caller shows it to its own player and logs none of it. Any thread.
    std::string HeldCode() const;

    // The held code changed: told with it (empty when the master told none) each time a create or a re-create is answered, on
    // the thread that read the answer. A program with something to do with the code sets this once, before any lobby; null
    // removes it, and a program with no such thing (the load peer) leaves it null. The observer logs none of the code.
    using HeldCodeObserver = void (*)(const std::string& code);
    static void SetHeldCodeObserver(HeldCodeObserver observer);

private:
    void HeartbeatLoop();
    // Heartbeat thread: POSTs the kept request again.
    ReannounceResult Reannounce();
    void StopHeartbeatLocked();   // caller holds threadMu_; signals + joins hbThread_

    std::mutex threadMu_;         // serializes hbThread_ start/stop (a concurrent Host
                                  // must never move-assign over a joinable thread)
    mutable std::mutex mu_;       // guards the creds snapshot, listed_, request_
    AnnounceRequest request_;     // what the live lobby was announced with
    std::string sessionId_;
    std::string token_;
    std::string lobbyId_;
    // The last two TURN credentials the master handed this lobby's host: while its session holds one of
    // them, the session is this lobby's, and a beat reports it and takes a renewal.
    std::string turnCur_;
    std::string turnPrev_;
    bool listed_ = true;

    std::atomic<bool> active_{false};
    std::atomic<bool> stop_{false};
    std::atomic<uint64_t> gen_{0};   // bumped first by every Stop(): a Host() that sees it move beyond its own Stop() was cancelled
    std::thread hbThread_;
    std::atomic<int (*)()> playerCountFn_{nullptr};
    std::atomic<LobbyLinks (*)()> linksFn_{nullptr};
    std::atomic<LobbyFacts (*)()> factsFn_{nullptr};
    std::atomic<void (*)()> prepareFn_{nullptr};
    std::atomic<bool> beatNow_{false};   // RequestBeat's flag: the heartbeat thread's wait ends at once
    std::atomic<uint64_t> requestedBeats_{0};
    std::atomic<Reach> reach_{Reach::Unknown};
    AnsweredBeat answered_;              // guarded by mu_

    LobbyFacts CurrentFacts() const;     // factsFn_'s copy, empty with none
};

}  // namespace coop::net::lobby
