// coop/session/props_subsystems.h -- the props lanes' slice of the sync-module fan-out.
//
// The installs and ticks of the lanes whose asks the host serves from a queue, and the clean-up calls
// of every lane whose header sits under coop/props/: a leaver's snapshot drain,
// half assemblies and escrowed records, and each lane's session-end drop. subsystems.cpp calls each
// entry from the one place its own list reached the first of its calls, so the props calls keep
// their order among themselves. The calls whose order against the rest of the fan-out is written
// down (the trash mirrors before the generic mirror drain, the script gate's release before the
// lanes below it, the probes' verdicts before the prop seams reset, the park and the rider hold
// last) and the calls that hand a value back stay in subsystems.cpp.

#pragma once

#include "coop/session/disconnect_edge.h"

namespace coop::net { class Session; }

namespace coop::subsystems::props {

// The world-up installs of the lanes whose asks the host serves from a queue: a bunkhouse door, a pried board, a thrown
// blade's stick, the garbage gun, a held tool's flame and crank. Game thread only.
void Install(coop::net::Session& session);

// Their tick, in the fan-out's order. Game thread only.
void Tick(coop::net::Session& session);

// A peer left: what each props lane held for its slot is dropped. Game thread only.
void OnPeerLeft(int slot);

// A disconnect edge: each props lane's state, tallies and latches are dropped, in the fan-out's order; a lane
// that keeps the world's state while a host plays on alone reads the edge. Game thread only.
void OnDisconnect(DisconnectEdge edge);

}  // namespace coop::subsystems::props
