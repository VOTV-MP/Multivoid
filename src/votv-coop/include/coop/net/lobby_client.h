// coop/net/lobby_client.h -- the server-browser feed and join (the master's client side).
// The MTA precedent is its server list (fetch, parse and cache the master list) and its row
// model; we diverge from its per-server UDP query (ping is measured after connect, not
// pre-listed). Talks to the master server over the HTTP client: a GET of the lobby list
// (async, coalesced) and a POST to join (the credentials and identities to dial the host).
// Threading: the refresh spawns a detached worker (the round-trip must not stall a frame);
// the parsed rows land in a mutex-guarded snapshot the render thread reads via CopyRows.
// Join is blocking; the session manager calls it on a worker.

#pragma once

#include "coop/net/lobby_links.h"
#include "coop/net/turn_credential.h"

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace coop::roster_ledger { enum class BuildMark : uint8_t; }  // coop/player/roster_ledger.h

namespace coop::net::lobby {

// One browser row, parsed from a lobby-list element. `lobbyId` is the opaque master handle
// (the join key).
struct LobbyRow {
    std::string lobbyId;
    std::string name;
    std::string version;    // the host's announced version label
    std::string game;       // the host's game target, e.g. "0.9.0n" (empty: a host that predates the field)
    std::string gameBuild;  // the game build the host runs (coop/game_build's key); empty: an older host or master
    std::string world;
    // The key the host advertises (`gen:` plus 64 hex), empty unless it has that shape, and whether
    // the MASTER checked the host's signature over it (`proved`). A row that is not proved is a
    // host's word about its key (a build that cannot sign); the list sorts proved rows first.
    std::string identity;
    bool proved = false;
    int  playersCur = 0;
    int  playersMax = 0;
    // The master's count says the host has no seat left (its own admission decides; a row a heartbeat
    // old can be wrong either way). A host that sent no limit (0) is never called full.
    bool Full() const { return playersMax > 0 && playersCur >= playersMax; }
    int  ageSec = 0;        // seconds since the host's last heartbeat
    int  proto = 0;         // the host's protocol version (0: a host that predates the field; the wire-level mismatch close stays the backstop)
    // An admission gate stands behind this: a joiner proves knowledge of the lobby password
    // inside the peer-admission exchange (coop/net/lobby_password.h for the construction,
    // peer_admission.cpp for the check), and a wrong or missing proof is refused before a seat
    // is spent. So this field is the browser's display of a real property. A host may still
    // announce whatever it likes: the master echoes this bool and does not verify it. The gate
    // is at the host's own admission, not at the listing.
    bool locked = false;
    bool direct = false;    // a port-forwarded UDP host (a browser badge; join returns ip:port, not relay credentials)
    // What the host told the master about its game, each -1 when the master's row carries no such key (a host or a
    // master that predates it): day 1..100000 of the save, mode 0..7 (the game's mode index), custom 0 or 1 (the host
    // offers custom content to download), cheats 0 or 1 (the host's cheats switch is on).
    int day = -1;
    int mode = -1;
    int custom = -1;
    int cheats = -1;
    // How the host's players reach it, as the host measures them (all zero when it has measured no one:
    // nobody has joined, or the host or its master predates the counts).
    LobbyLinks links;
    // What this build makes of the host's build claim (coop/build_trust's MarkOfLobby), judged once on the fetch
    // worker; Unknown (0) when the row carries none it can judge.
    coop::roster_ledger::BuildMark build{};
};

// Everything a joining client needs to dial the host, returned by the join POST. ok=false on
// any failure. Two shapes: direct=false is the peer-to-peer credential block below;
// direct=true is just `addr` for a plain direct UDP connect (the host forwarded its port;
// nothing to relay).
struct JoinInfo {
    bool ok = false;
    // The master's HTTP status (0: it never answered, or a refusal came before the request) and, for a join by code, the
    // word of its error body when it is one of the five the master speaks (empty otherwise).
    int status = 0;
    std::string error;
    bool direct = false;
    std::string addr;            // direct only: "ip:port" to ConnectDirect to
    std::string sessionId;
    // No peer identity: a joiner registers on the signalling server under its own durable
    // identity, so the master's per-session mint for the joining side has no reader. The master
    // still emits the field for older clients; we do not read it.
    std::string hostIdentity;    // the host's identity we dial (`gen:<64 hex>`)
    std::string signalingUrl;    // "host:port"
    std::string signalingToken;  // the shared signaling bearer
    std::string stun;            // "host:port" or ""
    TurnCredential turn;         // the relay credential minted for this joiner, or empty
};

// One game version's newest release, as /v1/latest lists it under `games`.
struct LatestGame {
    std::string game;  // the game version a Multivoid targets: "0.9.0n"
    int         proto = 0;
    std::string mod;   // the release's tag: "0.9.0n b221"
};

// The master's latest-released-mod record. ok=false when the master is unreachable or has no
// record; the caller stays silent then (never nag an offline player). The master also
// serves a release-page url and we deliberately do not parse it: the version label prints
// no address (a one-line label has no room for one), and the one place the mod names a
// download, the version-mismatch line on a refused join, uses the compiled releases url, so
// a field with no reader is retired. Re-add the parse only with a surface that renders it.
struct LatestInfo {
    bool ok = false;
    int proto = 0;     // legacy: the newest release of 0.9.0n, the game every client before b222 targets
    std::string mod;   // its tag
    bool hasGames = false;          // the master lists `games` (masters from b222 on)
    std::vector<LatestGame> games;  // the newest release per game version
};

// What the master said about the thanks list. "No list" is an answer (a 404: this master serves
// none), and is not the same as no answer: the first retires a copy the master served before, the
// second leaves everything as it was.
enum class ThanksFetch { Text, NoList, Unreachable };

class LobbyClient {
public:
    // Kick off an async lobby-list GET against `masterUrl` ("host:port"), optionally filtered to
    // `versionFilter` (empty: all). Non-blocking; a refresh already in flight is coalesced
    // (returns immediately). Results are readable via CopyRows. One master's list is held at a
    // time: a different master than the one shown drops the rows and the failure count at once and
    // is fetched at once; a fetch still out to the old master does not hold it up, and its answer
    // is dropped when it lands. Coalesced per master. An empty `masterUrl` (no master to ask) makes
    // the view the empty list and fetches nothing. `trustTestKey` is the dev row's answer, read by
    // the caller, for judging each row's build claim.
    void RefreshAsync(const std::string& masterUrl, const std::string& versionFilter, bool trustTestKey);

    // Blocking GET of the latest record (the launch check). Call on a worker thread.
    static LatestInfo FetchLatest(const std::string& masterUrl, int timeoutMs);

    // Blocking GET of the master's copy of the thanks list (coop/thanks/thanks_list.h), the file's
    // text as served, into `outText` when the answer is Text. Silent either way: an older master
    // answers 404. The text is untrusted; the list's parser bounds it. Worker thread.
    static ThanksFetch FetchThanks(const std::string& masterUrl, int timeoutMs, std::string& outText);

    // Render or game thread: copy the latest fetched rows into `out`. They are one master's
    // (RefreshAsync), the chosen slot's (coop/net/master_slots), and a join goes through that
    // master and no other, since the lobby id is its, and so are the relay and the rendezvous the
    // join is answered with. Returns the fetch generation (increments on each completed refresh)
    // so the caller can tell new data from a re-read.
    uint64_t CopyRows(std::vector<LobbyRow>& out) const;

    // How many lobbies the master listed for the list shown: more than CopyRows returns when the
    // client's cap (512) cut it.
    size_t Listed() const;

    // The same generation without copying the rows. A screen that repaints only on new data has
    // to ask this every tick, and CopyRows is a full vector copy of up to 64 rows of strings;
    // the question "is there anything new" must not cost the answer.
    uint64_t Generation() const;

    // How many times the rows themselves changed, which is not the same question as Generation,
    // and conflating them shipped a real defect. Generation means an attempt completed, repaint:
    // it moves on a failure too, because the status line and the ages on screen did change. A
    // consumer that also used it to answer when the rows were last fetched re-stamped its age
    // clock every time the master failed to answer, so the rows never aged, the stale dim never
    // fired, and the pane printed "updated just now" under "cannot reach the server list". This
    // one moves only when the rows were replaced. Age and freshness key on this; repainting
    // keys on the other.
    uint64_t DataGeneration() const;

    // Whether the list shown has answered at least once since it became the list shown: false right
    // after a switch to another master and before the first fetch, so a pane says the list is
    // awaited instead of dating one nothing fetched.
    bool HasData() const;

    // How many fetches in a row have failed; 0 the moment one succeeds. The browser's
    // cannot-reach alarm keys on this and never on elapsed time since the last success, because
    // those are different claims: a player who alt-tabbed for a minute has an old list and a
    // working master, and telling them the master is down would be a claim the UI invented from
    // a clock. Two consecutive failures is a master that answered neither of the last two
    // attempts.
    int ConsecutiveFailures() const;

    // Blocking join POST. Call on a worker thread (it round-trips). Returns the join info
    // (ok=false on any failure).
    static JoinInfo Join(const std::string& masterUrl, const std::string& lobbyId,
                         int timeoutMs);

    // Blocking join POST by the game code a host gave (8 characters, as lobby_code::NormaliseForSend makes them). The code
    // reaches no log line, and an address that would carry it in clear off this machine is refused before anything is sent
    // (error "insecure"). The answer holds no lobby id, and the POST follows no redirect. Call on a worker thread.
    static JoinInfo JoinByCode(const std::string& masterUrl, const std::string& code, int timeoutMs);

private:
    // One fetch of `url`'s list, published only if `url` is still the list shown. A worker's body.
    void Fetch(const std::string& url, const std::string& versionFilter, bool trustTestKey);

    mutable std::mutex mu_;
    std::vector<LobbyRow> rows_;
    uint64_t generation_ = 0;      // completed attempts -- "repaint"
    uint64_t dataGeneration_ = 0;  // successful attempts -- "the rows changed"
    int consecutiveFailures_ = 0;
    std::string viewUrl_;          // the master whose list rows_ holds, or is being fetched
    bool hasData_ = false;         // viewUrl_'s list has answered since it became the view
    size_t listed_ = 0;            // what the master listed in the answer rows_ was cut from
    std::vector<std::string> inFlight_;  // the masters a worker is fetching right now
};

}  // namespace coop::net::lobby
