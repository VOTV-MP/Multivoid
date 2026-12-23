// dev_gate -- AUTHORITY for the dev features that write the shared world: only the host (or a solo
// game) writes the world, so points, the clock, events, NPC spawns, the vitals broadcast
// and the free camera's self-teleport ask Allowed(); the weather and teleporting clients check the
// host role themselves. A dev feature that touches only this machine (the free camera, the position
// readout, the overlays, one's own stamina) is a permission instead, granted by the host:
// coop/session/local_grants.

#pragma once

namespace coop::net {
class Session;
}

namespace coop::dev_gate {

// Wire the live session. Harness StartCoopSession, alongside the other
// dev-module SetSession calls. Thread-safe.
void SetSession(coop::net::Session* session);

// False iff a session is running and we are not its host. Thread-safe
// (atomic loads only) -- callable from the render thread, hotkey threads,
// and the game thread alike.
bool Allowed();

// Read the dev switch ([dev] devkeys, with the master switch on) once. Boot, game thread.
void ReadDevKeys();

// The dev switch as read at boot AND something to show: host authority or a local grant from the host. Thread-safe.
// A visibility switch, NOT an authority gate: a client holding a local grant is true here, so a host-only action
// asks Allowed().
bool DevKeysOn();

}  // namespace coop::dev_gate
