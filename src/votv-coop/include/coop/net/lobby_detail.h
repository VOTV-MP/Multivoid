// coop/net/lobby_detail.h -- one listed lobby's detail as its master serves it (POST /v1/lobby): the host's description
// and who is playing. The browser asks when a row is opened and draws what is held.
//
// MTA's server list asks the picked server itself for its players when the row is selected (CServerInfo.cpp:507), and
// shows them in the row's detail; a NAT traversal host has no address to ask, and the master already holds the players
// (the host sends them on its heartbeat), so one master round trip answers.
//
// Threading: RequestDetail starts a detached worker (the round trip must not stall a frame) and returns at once; the
// answer lands in a mutex-guarded cache the render thread reads with CopyDetail. The cache is memory only, per
// (master, lobby id), and is dropped when the master shown changes (the lobby client's own switch), since an id means
// nothing on another master. Nothing the master sends is trusted: every text is length-capped and filtered as a
// stranger's name, at most 16 players are kept, and no nick or description is written to the log.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::net::lobby_detail {

enum class State {
    None,       // never asked for this lobby
    Loading,    // asked, no answer yet
    Ready,      // the master answered with a detail
    Gone,       // the master no longer lists the lobby
    OldMaster,  // a master that predates the route
    TooMany,    // the master's rate limit (429)
    Failed,     // no answer, or one that is not a detail
};

// The most players a detail holds: the master's own cap on a lobby's list, and the size of the browser's row pool.
inline constexpr size_t kMaxPlayers = 16;

struct Player {
    std::string nick;   // as the browser may draw it (name filter applied); empty only for the host, drawn as the lobby's name
    int seconds = 0;    // in the game, as of the host's last beat; 0..2678400
    bool host = false;  // the lobby's host
};

struct Detail {
    State state = State::None;
    bool refreshing = false;    // an ask is out while a held answer is still shown
    uint32_t answers = 0;       // answers that landed for this lobby, whatever they said: a caller tells a new one from a held one
    bool namesKnown = true;     // false: the host never said whether it lists names (a host that predates the field)
    bool namesHidden = false;   // the host (or the lobby's lock) keeps the player names out of the list
    std::string desc;           // the host's description, filtered
    std::vector<Player> players;
};

// Ask for `lobbyId`'s detail from `masterUrl` ("host:port"). Nothing is sent when an answer for the pair is in flight,
// or when the held one is under 30 s old. Cheap: it locks a mutex and may start a thread.
void RequestDetail(const std::string& masterUrl, const std::string& lobbyId);

// A copy of what is held for the pair (State::None when nothing is).
Detail CopyDetail(const std::string& masterUrl, const std::string& lobbyId);

// Drop everything held and make the answers still in flight land nowhere. Called when the master shown changes.
void ClearDetails();

// A counter that moves whenever an answer lands or the cache is cleared. An answer lands on a worker and nothing announces
// it to the game thread, so a screen that draws the detail reads this once per menu tick and repaints when it moved. Any thread.
uint64_t Generation();

}  // namespace coop::net::lobby_detail
