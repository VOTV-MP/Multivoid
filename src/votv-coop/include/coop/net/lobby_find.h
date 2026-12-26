// coop/net/lobby_find.h -- "which listed server has a player named X": the master's name search (POST /v1/find).
//
// The master holds each listed lobby's player names (the host sends them on its heartbeat, when it lists names) and
// answers a search with the ids of the lobbies that have a matching player, at most 20, proven hosts first. The search
// is sent only when the player asks (Enter in the browser's search box); nothing is sent per keystroke. The ids are
// the master's own handles: a caller keeps those that are rows of the list it shows and ignores the rest.
//
// MTA's master list carries no player names, and its browser's Players search (CServerBrowser.cpp:226) runs on the
// client over the servers it queried itself (CServerInfo.cpp:507). A NAT traversal host has no address to query, so the
// master, which holds the names a host chooses to list and a player chooses to be listed with (net.show_my_name), is
// asked instead: this search is ours, and the master's index holds only names offered to it.
//
// Threading: Search starts a detached worker and returns at once; the answer lands in a mutex-guarded slot the render
// thread reads with CopyFind. One search is held; a new one replaces it, and an answer to an older one lands nowhere; the
// same query asked while its worker is out starts nothing. The query is the player's own typing and is never logged.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::net::lobby_find {

enum class State {
    Idle,       // no search made (or cleared)
    TooShort,   // the query is under 3 characters: nothing was sent
    Searching,  // sent, no answer yet
    Ready,      // the master answered; `ids` may be empty
    BadQuery,   // the master refused the query's length
    TooMany,    // the master's rate limit (429)
    OldMaster,  // a master that predates the route
    Failed,     // no answer, or one that is not a result
};

struct Result {
    State state = State::Idle;
    std::vector<std::string> ids;   // at most 20, the master's order
    bool more = false;              // the master had more hits than it returned
};

inline constexpr size_t kMinChars = 3;
inline constexpr size_t kMaxChars = 20;

// Whether `query`, as Search prepares it (filtered, trimmed, cut to 20 characters), is long enough to be asked: the one rule
// a caller's Enter handler and Search itself both use.
bool Askable(const std::string& query);

// Search `masterUrl` ("host:port") for a player whose name contains `query`. The query is trimmed and cut to 20
// characters; under 3 sets State::TooShort and sends nothing. Replaces any search held.
void Search(const std::string& masterUrl, const std::string& query);

// A copy of the held search.
Result CopyFind();

// Drop the held search and make an answer still in flight land nowhere. Called when the master shown changes.
void ClearFind();

// A counter that moves whenever an answer lands or the held search is cleared. The answer lands on a worker and nothing
// announces it to the game thread, so a screen that draws the hits reads this once per menu tick and repaints when it moved.
// Any thread.
uint64_t Generation();

}  // namespace coop::net::lobby_find
