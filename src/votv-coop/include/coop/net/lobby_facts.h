// coop/net/lobby_facts.h -- what a host tells the master about its game beyond the session: the save's day, the game
// mode, the server's description and its players, as the announcer carries them on the create and on every beat.
//
// A plain value, copied out under a lock by its owner (coop/net/announce_facts) and read by the announcer's threads, which
// reach no engine object. Every time is std::chrono::steady_clock milliseconds, so a joined-at stamp and the beat's
// "now" never meet a wall clock. A fact the host has not read is its "unknown" (day 0, mode -1) and is left out of the
// body, so the master keeps what it holds.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace coop::net::lobby {

// The last beat the master answered, as the host built it: the event a drill waits on ("the master took a beat that carried
// this"). `count` is how many beats it has answered; the rest is the facts that beat carried (day 0 and mode -1: none).
struct AnsweredBeat {
    uint64_t count = 0;
    int day = 0;
    int mode = -1;
    bool custom = false;
    bool cheats = false;
};

// One player the host lists. An empty `nick` is a player whose name has not arrived.
struct LobbyPlayer {
    std::string nick;       // UTF-8
    int64_t joinedMs = 0;   // steady_clock ms at which the seat was taken
    bool host = false;
};

struct LobbyFacts {
    int day = 0;            // the day the game's screens show, saveSlot.savedtime.Z + 1, as last read (1 or more); 0 = not read yet
    int mode = -1;          // the game mode's ordinal; -1 = not read yet
    bool namesOn = false;   // the host's list-names switch: off sends no players and tells the master why
    bool custom = false;    // the host's offer list holds custom content a joiner would be offered (content_policy/host_offer)
    bool cheats = false;    // the host's cheats switch, as its net.cheats row holds it
    std::string desc;       // UTF-8, already cut to its byte cap
    // The host's session has started and listens: false until Session::Start returns, then true. The master probes a Direct
    // host's address, or asks the relay for a Brokered host's key, only once it says so, and a build that never says is checked
    // from its first beat.
    bool started = false;
    std::vector<LobbyPlayer> players;
};

}  // namespace coop::net::lobby
