// coop/net/announce_body.h -- the host's facts as they ride a create or a beat: the fields, and the byte budget that
// keeps the whole body under the master's 4 KiB cap.
//
// INTERNAL to the lobby plane, as json_util.h is: include only from lobby_announcer.cpp and announce_body.cpp. The
// master reads at most 4096 bytes of a POST (server/src/http_transport.rs MAX_BODY) and refuses more; a create's base
// (identity, proof, build claim) is about 2 KiB, so the body is cut to 3800 bytes before it is sent, and the room left
// under the cap is the master's own headroom, not a figure to spend.

#pragma once

#include "coop/net/lobby_facts.h"
#include "json_util.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace coop::net::lobby {

// A beat's `locked`, only when the host knows it: with no value the beat says nothing and the master keeps what the
// create said. It says the same of a hidden row as of a listed one.
void AddLocked(jsonu::Json& body, std::optional<bool> locked);

// The most bytes of a body the host sends.
inline constexpr size_t kBodyBudget = 3800;

// What a body's budget cut, for the host's one log line a session.
struct BodyCuts {
    bool descDropped = false;
    size_t playersDropped = 0;
    size_t playersTotal = 0;
    bool any() const { return descDropped || playersDropped != 0; }
};

// Adds the facts to `body` and serializes it. day and mode only when read; `custom`, `cheats` and `started` always;
// `names` always, and with it off `players` is empty (the master clears what it held); `desc` on every body, so a change
// the master refused for its rate is carried
// again by the next beat. Each player is {"n", "s"} (seconds in the game), the host's with "h": 1; a guest whose name has
// not arrived is left out. Past the budget the description goes first, then players from the end one at a time; the
// count `players_cur` is the caller's and stays true. `nowMs` is the steady-clock time the seconds are measured to.
// A body that is not `listed` adds only `started`, `names` false and an empty `desc`, and no day, mode, custom, cheats or players:
// the master holds the row for its code and its address, learns no player's name and no description from it, and empties both it held.
std::string DumpWithFacts(jsonu::Json& body, const LobbyFacts& facts, bool listed, int64_t nowMs, BodyCuts& cuts);

}  // namespace coop::net::lobby
