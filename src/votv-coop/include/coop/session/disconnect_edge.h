// coop/session/disconnect_edge.h -- which edge an aggregate teardown (subsystems::DisconnectAll) runs on. Its own header, so
// a lane that takes the edge does not reach the dispatcher that calls it.

#pragma once

namespace coop::subsystems {

// SessionEnd is the stopped session's teardown (net_pump::TearDownSession), where everything goes.
// LastPeerLeft is a host whose last client left and whose session lives on: what the peers' presence held goes and
// what the host owns stays (MTA: a player's quit deletes that player's element alone). The dispatcher knows the edge
// and says it once; a lane that keeps host-owned state takes it as its OnDisconnect's parameter.
enum class DisconnectEdge { SessionEnd, LastPeerLeft };

}  // namespace coop::subsystems
