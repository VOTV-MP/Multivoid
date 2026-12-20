// coop/net/lobby_announcer_internal.h -- the small predicate the announcer's two translation units share.
//
// INTERNAL to the lobby plane, as announce_body.h is: include only from lobby_announcer.cpp and lobby_announcer_code.cpp.

#pragma once

#include "coop/net/http_client.h"

#include <string>

namespace coop::net::lobby {

// The 403 a master answers a session it does not hold (h_heartbeat and h_code_renew say "unknown session or bad token"); a 403 from
// anything else, a proxy, is a plain failure and mints no duplicate lobby.
inline bool IsUnknownSession(const http::Response& resp) {
    return resp.ok && resp.status == 403 && resp.body.find("unknown session") != std::string::npos;
}

}  // namespace coop::net::lobby
