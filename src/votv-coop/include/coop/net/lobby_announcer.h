// coop/net/lobby_announcer.h -- the host side of the master plane.
//
// MTA is the precedent: CMasterServerAnnouncer and CMasterServer announce on host start, then keep the
// lobby alive with a periodic heartbeat. We diverge in four ways: one master rather than a redundant list,
// a 30 s heartbeat -- three to the master's 90 s lobby expiry --, an explicit leave on stop, and a
// re-announce when the master answers that it forgot the session (the announcer owns the lifecycle).
//
//   POST /v1/host        (after /v1/host/challenge) sessionId, an opaque lobbyId, the host token, identities, ICE
//   POST /v1/heartbeat   every 30 s: the lobby kept alive, its player count, their links, whether a password is asked
//                        and the host's facts (day, mode, description, players), the TURN credential reported and renewed
//   POST /v1/visibility  the "hide from the browser" toggle; POST /v1/leave on stop
//
// Threading: Host() blocks, so call it on a worker. On success it spawns the heartbeat worker thread, and
// Stop() signals and joins it. The credentials are mutex-guarded, since the heartbeat thread reads them
// while SetListed writes listed_ and a re-announce replaces them.

#pragma once

#include "coop/net/lobby_facts.h"
#include "coop/net/lobby_links.h"
#include "coop/net/relay_ping.h"
#include "coop/net/turn_credential.h"
#include "coop/subscription/subscriber_list.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace coop::net::lobby {

// The selftest of the beat's `locked` (announce_body): said when the host knows it, on a hidden row as on a listed one,
// and left out when it does not. Run once per session start.
bool RunAnnounceBodySelftest();

// What POST /v1/host returns: the host's session creds + identities + ICE block.
// Everything needed to build a P2P host coop::net::Config and to keep the lobby
// alive (sessionId + token). ok=false on any failure. A DIRECT lobby's answer
// carries no signaling or ICE block (the master's h_host never gives one to a
// direct host), so its ok needs only the session, the token and the identity.
struct HostInfo {
    bool ok = false;
    bool servicesOff = false;    // not announced: the online services switch is off (ok is false too)
    // The master refused this host for a reason waiting cannot clear: any 4xx but 408, 409, 410 and 429 (400 bad-proof, 403
    // build-too-old or blocked, a 404 ...). Its status and its error word, or the status as text when the master gave none. Both
    // stay empty for everything that may clear -- a network failure, a 5xx, those four -- which reads as unreachable and is retried
    // (KeepTrying).
    int refusedStatus = 0;
    std::string refusedWord;
    // The announcer's generation as this announce left it: what KeepTrying takes, so a lobby whose session ended meanwhile is
    // never kept. Zero when nothing was asked of the master (services off, or `sinceGen` was stale).
    uint64_t gen = 0;
    std::string sessionId;
    std::string lobbyId;         // opaque public id (browser key)
    std::string token;           // host bearer (heartbeat/leave/visibility auth)
    std::string hostIdentity;    // our signaling identity (the host listens under it)
    std::string signalingUrl;    // "host:port"
    std::string signalingToken;  // shared signaling bearer
    std::string stun;            // "host:port" or ""
    TurnCredential turn;         // the relay credential minted for this host, or empty
};

// What a hosting knows of its master's TURN relays: asked and measured once, then carried by every retry and re-announce of
// the same hosting, so a game keeps its relay and a running lobby makes no new contact.
struct RelayChoice {
    bool asked = false;                           // a challenge was answered: the list is as known as it will be
    std::vector<relay_ping::Relay> relays;        // the master's list, as far as it is taken (relay_ping::Accept)
    std::vector<std::pair<std::string, int>> ms;  // id and least round trip, of the relays that answered
    std::string wish;                             // the relay the host asked for; empty: the nearest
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
    RelayChoice relay;
};

// What the master's own check found of this host, as its answers say it (`reach` in a create and every beat answer).
// Unknown until an answer carries the word, and again when one does not (an old master: no notice is ever raised).
enum class Reach { Unknown, Checking, Reached, Unreachable, NotRegistered };

// What a held-code notice says: the code the announcer holds now, as of an answered create or re-create, a renew, or a change of
// the master's reach word. The code is a capability: nothing here is ever logged.
// A re-create the heartbeat thread made that no answer came of (a refusal whatever is held, the rest while no code is held): the page
// tells it and offers Retry.
enum class HeldFailure : uint8_t {
    None,
    Unreachable,   // the master did not answer, or answered what may clear (a 5xx, a 429): the thread tries again by itself
    Refused,       // the master refused this host for a reason waiting cannot clear: the thread ended; RetryNow starts it again
};

struct HeldCodeEvent {
    std::string code;               // empty when the master told none (an old master) or the pair was cleared (answerOk false)
    bool codeTagPresent = false;    // the tag that proves the code to the master came with it
    bool answerOk = true;           // false: a renew's answer was lost, the held pair was cleared and a re-create follows
    Reach reach = Reach::Unknown;   // the master's check of this host as of the event
    // Two publishers (the announce worker and the heartbeat thread) tell this list and no lock spans a delivery, so two events
    // may arrive in the other order than they were made: `seq` rises with every one, and a subscriber drops an older.
    uint64_t seq = 0;
    bool reachOnly = false;         // only the reach word changed: the code state is not told (code is empty)
    HeldFailure failure = HeldFailure::None;   // not None: answerOk is false and `refusedWord` names a refusal
    std::string refusedWord;
    // The first create of a lobby that was announced by the heartbeat thread's own retry (KeepTrying), with the visibility it was
    // made with: the Players page's toggle follows it.
    bool created = false;
    bool listed = false;
};

// Told on the thread that read the answer (the announce worker or the heartbeat thread), in Add order, never under the announcer's
// own locks: a subscriber only records and posts, and calls none of Host, Stop, RenewCode. Add sites: join_code_handoff::Install and
// host_code::Install, at boot, before any lobby. The load peer, which has no such thing, adds none.
extern subscription::SubscriberList<const HeldCodeEvent&> heldCodeEvents;

// The outcome of one RenewCode.
enum class RenewOutcome {
    Applied,   // the master issued a new code: the held pair is replaced and the list told
    Refused,   // the master answered with a refusal (4xx): nothing changed, the old pair stands
    Forgotten, // the master no longer holds this session (403 "unknown session"): the lobby is re-created at once, the pair stands
    Lost,      // no usable answer: the master may or may not have swapped, so the pair is cleared and the lobby re-created
    NoLobby,   // nothing was sent or applied: no lobby, a cleartext master, or the lobby ended or was replaced meanwhile
    Busy,      // another renew is in flight
};

// A lobby id as a log line may carry it: whole for a listed lobby, the first four characters and "..." for a hidden one, whose
// id is the capability a stranger could join by.
std::string LogId(const std::string& lobbyId, bool listed);

// How many requests carried a join code or its tag to a cleartext master off this machine, since boot. A real announce never does
// (the code is withheld by the same predicate that gives host_code its Insecure state); the host-code drill's insecure arm reads it,
// and its red arm makes one in the create. The log names each request's fields, never a value of one.
uint32_t CodeFieldsSentToCleartext();

// Whether this host may send a join code to this master, and keep one from it. A code and its tag cross only a connection that stays on
// this machine or is TLS: to a cleartext master off this machine the host sends none and keeps none (K4's rule for a joiner, applied to
// a host). host_code reads the same predicate for its Insecure state. The drill's `k2_insecure_local` makes an http:// master on this
// machine count as one off it, so the rule is measured against a master that answers.
bool CodesAllowedFor(const std::string& masterUrl);

// The field NAMES of the last body this process sent on a route, comma-joined, empty before one: "host" for a create, "beat" for a
// heartbeat. Never a value; an empty description is not a name in it. The host-code drill reads what a hidden row carried.
std::string SentFieldNames(const std::string& route);

// Forgets the names of the last body sent on `route`, so a drill that made its own request judges only what a later one carries.
void ClearSentFields(const std::string& route);

// The outcome of one re-announce POST (heartbeat thread). `listed` is the value the POSTed body
// carried.
struct ReannounceResult {
    bool ok = false;        // the master answered 200 with a session, a token and a lobby id
    bool stopped = false;   // Stop() or shutdown was seen before the first POST: nothing was POSTed.
                            // Seen between the create's POSTs, the create is abandoned and reads reached=false
    bool servicesOff = false;   // a first create (no session yet) found Online services off: nothing was POSTed
    bool created = false;   // ok, and this was the lobby's first create (KeepTrying's), not a re-create of a lobby the master forgot
    bool reached = false;   // the master answered at all
    int status = 0;
    bool listed = false;
    std::string refused;    // the master's word of a refusal no retry can clear ("bad-proof", "build-too-old", "blocked", or the
                            // status as text); empty for every other outcome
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
    // `sinceGen` is Generation() as the caller read it when its session began: a Stop() since then asks nothing
    // (HostInfo::gen zero). A Stop() that begins while this runs ends the create at its next POST; a lobby already made is left
    // again and no heartbeat is started.
    //
    // A POSITIVE `directPort` announces a DIRECT lobby: the master records conn="direct" with this
    // LISTEN port and advertises the announce's source ip, so /v1/join returns {conn, addr} for a
    // plain UDP connect instead of ICE credentials. Zero is the normal P2P lobby.
    //
    // `listed` is the visibility the lobby is CREATED with, so a hidden lobby is never in the master's list, not even
    // for one beat. The first beat is asked for as the create answers (the master checks a row from its first started beat).
    HostInfo Host(const std::string& masterUrl, const std::string& name,
                  const std::string& world,
                  bool locked, bool listed, int timeoutMs, int directPort, uint64_t sinceGen);

    // The count of Stop() calls begun: what a caller takes before it decides to announce, and hands Host() as `sinceGen`. Any thread.
    uint64_t Generation() const { return gen_.load(); }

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

    // Whether the running host asks a password, read for every beat and every create made again: with no value the beat
    // leaves `locked` out and a create says what its request was made with. Atomic as the player count's is.
    void SetLockedFn(std::optional<bool> (*fn)()) { lockedFn_.store(fn, std::memory_order_release); }

    // The host's facts for the master (lobby_facts.h): `facts` returns a copy, called on the announcer's threads, so it
    // reads a snapshot under its own lock and never the engine; null sends none (the load peer). `prepare` is called by the
    // heartbeat thread just before each beat is built, and asks the game thread for the reads only it may make, so the
    // beat sends the last answer. Atomic for the reason the player count's is.
    void SetFactsFns(LobbyFacts (*facts)(), void (*prepare)()) {
        factsFn_.store(facts, std::memory_order_release);
        prepareFn_.store(prepare, std::memory_order_release);
    }

    // Ask the heartbeat thread to send its beat now rather than at the next 30 s mark (a switch whose change must reach
    // the master). Any thread; a no-op while no lobby is announced. At most two asked beats go in 5 s (coop/net/beat_gap):
    // a further one is kept and goes then. The cadence restarts after it.
    void RequestBeat();
    // How many requested beats the master has answered (a drill's event: "the beat I asked for is in").
    uint64_t RequestedBeatsSent() const { return requestedBeats_.load(std::memory_order_acquire); }
    // The last beat the master answered, requested or not, with the facts it carried (a drill's event: "the master took a
    // beat that held this day"). Any thread.
    AnsweredBeat LastAnsweredBeat() const;

    // What the master's check found, as of the last create or beat answer. Any thread.
    Reach ReachState() const { return reach_.load(std::memory_order_acquire); }

    // Hide / show the lobby in the public browser (POST /v1/visibility, async). The
    // session stays live -- this only flips `listed`. Either way a beat is asked for at once: a Show sends the facts and the names, a
    // Hide sends none and the master empties both. (design 5.6)
    void SetListed(bool listed);

    // POST /v1/leave + stop/join the heartbeat thread. Idempotent. Blocks briefly
    // (joins the worker) -- call off the game thread.
    void Stop();

    bool active() const { return active_.load(); }

    // The lobby this announcer holds; empty while it holds none, from the start of a Stop() and
    // through an announce's POST. Any thread.
    std::string OwnLobbyId() const;

    // POST /v1/code/renew: the master swaps this lobby's code for a new one, and the old one answers "no such code" at once.
    // Blocking: CALL ON A WORKER. A session-owned contact, as the heartbeat is. The answer is applied only if the lobby is still
    // the one that was renewed. A lost answer clears the held pair, so a later create can never send the old code back, and has
    // the heartbeat thread re-create the lobby at once: the master then names the code it holds.
    RenewOutcome RenewCode();

    // After a first announce that made no lobby for a reason that may clear (HostInfo: not ok, no refusal, services not off): the
    // heartbeat thread starts in its re-create state with this request and tries again by itself on the 30/60/120/240/300 s
    // schedule, until the master answers, a Stop() ends it, Online services go off, or the master refuses this host for good. The
    // first success makes the lobby, tells the list and goes on as any lobby. `sinceGen` is HostInfo::gen of the announce that
    // failed: a Stop() since then (the session ended) keeps nothing. Blocking (joins a prior thread): CALL ON A WORKER. False when
    // nothing was started.
    bool KeepTrying(const std::string& masterUrl, const std::string& name, const std::string& world, bool locked, bool listed,
                    int timeoutMs, int directPort, uint64_t sinceGen);

    // Try now: the next re-create goes at once and the schedule starts over. Restarts the heartbeat thread when it ended on a refusal.
    // False when nothing is failing. Blocking (may join a thread): CALL ON A WORKER.
    bool RetryNow();

    // A re-create is failing and RetryNow has something to run. Any thread.
    bool Failing() const { return failing_.load(std::memory_order_acquire); }

private:
    void HeartbeatThread();   // the thread's body: HeartbeatLoop, begun again when an exception ends it
    void HeartbeatLoop();
    void StartHeartbeatLocked();   // caller holds threadMu_ and hbThread_ is not joinable; throws when no thread could be made
    // Heartbeat thread: POSTs the kept request again.
    ReannounceResult Reannounce();
    void StopHeartbeatLocked();   // caller holds threadMu_; signals + joins hbThread_
    // Tells heldCodeEvents the held pair as it stands; call with no lock held. `reachOnly`: only the reach word changed, the code
    // state is not told. `created`: this is the retry loop's first create, told with its visibility.
    void PublishHeld(bool answerOk, bool reachOnly = false, bool created = false);
    // A re-create that failed: a refusal is told always, the rest only while no code is held.
    void PublishFailure(HeldFailure how, const std::string& refusedWord);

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
    std::string turnUri_;   // the relay's address as last said in the log
    bool listed_ = true;

    std::atomic<bool> active_{false};
    std::atomic<bool> stop_{false};
    std::atomic<uint64_t> gen_{0};   // bumped first by every Stop(): a Host() that sees it move beyond its own Stop() was cancelled
    std::thread hbThread_;
    std::atomic<int (*)()> playerCountFn_{nullptr};
    std::atomic<LobbyLinks (*)()> linksFn_{nullptr};
    std::atomic<std::optional<bool> (*)()> lockedFn_{nullptr};
    std::atomic<LobbyFacts (*)()> factsFn_{nullptr};
    std::atomic<void (*)()> prepareFn_{nullptr};
    std::atomic<bool> beatNow_{false};   // RequestBeat's flag: ends the heartbeat thread's wait, bounded by beat_gap.h
    std::atomic<bool> recreate_{false};  // a lost renew answer: the heartbeat thread re-creates the lobby at its next pass
    bool renewing_ = false;              // a RenewCode POST is in flight; guarded by mu_
    uint64_t heldSeq_ = 0;               // the last HeldCodeEvent::seq handed out; guarded by mu_
    bool codeless_ = false;              // the master's last answer to a create carried no code (an old master); guarded by mu_
    std::atomic<bool> failing_{false};   // a re-create is failing: set by KeepTrying and by a published failure, cleared by a success and Stop
    std::atomic<bool> loopRunning_{false};   // the heartbeat thread is alive: set by who starts it, cleared as it ends and before a refusal is told
    std::atomic<uint64_t> requestedBeats_{0};
    std::atomic<Reach> reach_{Reach::Unknown};
    AnsweredBeat answered_;              // guarded by mu_

    LobbyFacts CurrentFacts() const;     // factsFn_'s copy, empty with none
    std::optional<bool> LiveLocked() const;   // lockedFn_'s answer, no value with none
};

}  // namespace coop::net::lobby
