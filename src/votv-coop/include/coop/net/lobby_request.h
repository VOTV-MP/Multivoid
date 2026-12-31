// coop/net/lobby_request.h -- what a lobby is announced with, below both the create (lobby_create) and the announcer
// (lobby_announcer): the request a hosting keeps, whether its code may cross to a master, and the record of the field names
// each body carried.

#pragma once

#include "coop/net/relay_ping.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace coop::net::lobby {

// What a hosting knows of its master's TURN relays: asked and measured by its create, then said again by every re-announce of
// the lobby, so a game keeps its relay and a running lobby makes no new contact.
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

// Whether this host may send a join code to this master, and keep one from it. A code and its tag cross only a connection that stays on
// this machine or is TLS: to a cleartext master off this machine the host sends none and keeps none (K4's rule for a joiner, applied to
// a host). host_code reads the same predicate for its Insecure state. The drill's `k2_insecure_local` makes an http:// master on this
// machine count as one off it, so the rule is measured against a master that answers.
bool CodesAllowedFor(const std::string& masterUrl);

// The field NAMES of a request body (never a value), as one log line, and the count of those that carried a code to a
// master that must not have one (create and beat).
void NoteFields(const char* route, const std::string& masterUrl, const std::string& body, std::string* lastFields);

// How many requests carried a join code or its tag to a cleartext master off this machine, since boot. A real announce never does
// (the code is withheld by the same predicate that gives host_code its Insecure state); the host-code drill's insecure arm reads it,
// and its red arm makes one in the create. The log names each request's fields, never a value of one.
uint32_t CodeFieldsSentToCleartext();

// The field NAMES of the last body this process sent on a route, comma-joined, empty before one: "host" for a create, "beat" for a
// heartbeat. Never a value; an empty description is not a name in it. The host-code drill reads what a hidden row carried.
std::string SentFieldNames(const std::string& route);

// Forgets the names of the last body sent on `route`, so a drill that made its own request judges only what a later one carries.
void ClearSentFields(const std::string& route);

}  // namespace coop::net::lobby
