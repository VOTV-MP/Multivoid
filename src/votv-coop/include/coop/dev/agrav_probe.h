// coop/dev/agrav_probe.h -- probe: what a client sees of the zero-gravity event (ini agrav_probe=1 / env
// VOTVCOOP_AGRAV_PROBE; BOTH peers).
//
// The event (trigger_agrav_C) shows a ship and takes the gravity off the props round player 0, one by one, then gives
// it back; the host alone runs it. Each peer stands at the base's bed and notes where every shared prop within 100 m
// lies. Once a client stands there too, the host fires the event. Each peer then says, every 5 s, how far the ship is
// shown, whether its light shows and its hum plays, and where each prop that left its place is, by element id, with the
// tick count, which is one clock on one machine: the two logs are compared by id and time. The host says
// `[AGRAV] host DONE` once its props lie still again.
// A measurement: no verdict but `[AGRAV] INVALID`, a step that could not run.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::agrav_probe {

// Cache the session, for the role. Idempotent; no-op when off.
void Install(coop::net::Session* session);

// Advance this peer's part. Every pump tick in a world. Game thread.
void Tick();

// The session ended: back to the start.
void OnDisconnect();

}  // namespace coop::dev::agrav_probe
