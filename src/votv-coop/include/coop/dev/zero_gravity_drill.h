// coop/dev/zero_gravity_drill.h -- [dev] the drill of the zero-gravity event (ini zero_gravity_drill= / env
// VOTVCOOP_ZERO_GRAVITY_DRILL; every peer of the run).
//
// The event (trigger_agrav_C) shows a ship and takes the gravity off the props round a player, one by one, then gives
// it back; the host alone runs it. Each peer notes where every shared prop within 100 m of the base's bed lies and
// says, every 5 s, how far the ship is shown, whether its light shows and its hum plays, and where each prop that left
// its place is, by element id, with the tick count, which is one clock on one machine: the logs are compared by id and
// time. `look` is that alone: both stand at the bed, the host fires, and `[AGRAV] host DONE` ends it once its props lie
// still again; no verdict but `[AGRAV] INVALID`, a step that could not run.

#pragma once

// The three arms with a verdict end on `rig: VERDICT zero-gravity-<arm> PASS|FAIL|INVALID`, said by the host:
//   join    the host fires as a guest arrives; the guest sees the show and the float, walks among the floaters
//           without moving one, throws one and gets the host's row back.  Reds: zero_gravity_show_off, zero_gravity_off.
//   circle  the host stays where a fresh game starts, the guest at the bed: the props gather round the guest, its
//           photo of the ship counts once and one of the floor not at all, and the prop the base trasher throws has its
//           row.  Reds: zero_gravity_circle_off, zero_gravity_aim_off, trasher_push_off.
//   alone   a host with no guest (`mp.py menudrill --host-world`): no row opens and every prop has its gravity back.
// The drill earns no achievement: the event, its photo, the reputation and the trasher call no progressAchievement.

namespace coop::net { class Session; }

namespace coop::dev::zero_gravity_drill {

// Cache the session, for the role. Idempotent; no-op when off.
void Install(coop::net::Session* session);

// Advance this peer's part. Every pump tick in a world. Game thread.
void Tick();

// The session ended: back to the start.
void OnDisconnect();

}  // namespace coop::dev::zero_gravity_drill
