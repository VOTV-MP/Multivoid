// coop/session/host_access.h -- the host's password as the running game holds it: what it is, and changing it while
// the game runs, so admission, the server list and the Players page follow one value. Game thread. Nothing here writes
// the config; the window that changes it saves the row itself.

#pragma once

#include <optional>
#include <string>

#include "coop/net/lobby_access.h"

namespace coop::net {
class Session;
}

namespace coop::host_access {

// StartCoopSession, once per session object.
void Install(net::Session* session);

// The live value; nullopt unless this machine hosts and its session runs.
std::optional<net::LobbyAccess::Value> Now();

// Change it. False unless Now() has a value; true also when the password is the same, and then nothing moves.
bool Change(const std::string& password);

// One listener, the Players page: called after a Change that moved the value.
void SetOnChanged(void (*fn)());

}  // namespace coop::host_access
