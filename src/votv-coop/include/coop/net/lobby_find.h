// coop/net/lobby_find.h -- "which listed server has a player named X": the master's name search (POST /v1/find).
//
// The master holds each listed lobby's player names (the host sends them on its heartbeat, when it lists names) and
// answers a search with the ids of the lobbies that have a matching player, at most 20, proven hosts first. The search
// is sent only when the player asks (Enter in the browser's search box); nothing is sent per keystroke. The ids are
// the master's own handles: a caller keeps those that are rows of the list it shows and ignores the rest.
//
// MTA's master keeps no index of player names (its list is per server, ASE.cpp:491-509); here the host chooses to
// list its names and a player chooses to be listed (net.show_my_name), so the master's index holds only names
// offered to it.
//
// Threading: Search starts a detached worker and returns at once; the answer lands in a mutex-guarded slot the render
// thread reads with CopyFind. One search is held; a new one replaces it, and an answer to an older one lands nowhere.
// The query is a stranger's-eyes text of the player's own typing and is never logged.

#pragma once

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

// Search `masterUrl` ("host:port") for a player whose name contains `query`. The query is trimmed and cut to 20
// characters; under 3 sets State::TooShort and sends nothing. Replaces any search held.
void Search(const std::string& masterUrl, const std::string& query);

// A copy of the held search.
Result CopyFind();

// Drop the held search and make an answer still in flight land nowhere. Called when the master shown changes.
void ClearFind();

}  // namespace coop::net::lobby_find
