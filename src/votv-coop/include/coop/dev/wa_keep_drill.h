// coop/dev/wa_keep_drill.h -- [dev] the world-actor keep drill: a host whose last client left keeps its tracked world
// actors, so a client that rejoins alone is sent them. Ini wa_keep_drill / env VOTVCOOP_WA_KEEP_DRILL on BOTH peers, a
// New Game, mp.py --rejoin with --rejoin-marker 'wa-keep: LIFE1 DONE' and the rejoined client's
// VOTVCOOP_WA_KEEP_DRILL_REJOIN=1, and VOTVCOOP_CAN_DIR (one absolute folder) on both. Events only; a time bound says
// INVALID, never a verdict.
//   host    once the first client's join is over (its world ready, its prop bracket closed) it runs the jellyfish
//           path's spawn (the 18:00 roll's call), whose seven fish the world-actor lane tracks. When its last client leaves (world_actor_sync's teardown on a host
//           whose session lives on) it waits for the connect snapshot of the next joiner; at that event a live
//           jellyfish with no world actor sent is a FAIL.
//   client  life 1 says `wa-keep: LIFE1 DONE` when the first fish mirror is materialized (the rig's rejoin marker); life 2,
//           the lone rejoiner, says `rig: VERDICT wa-keep PASS` when its mirror is materialized.
//           A host FAIL or INVALID is left as a peer signal, and ends the client's wait.
// Values: off | green | wa_host_keep_off (the host's last-client edge drains its world actors as a session end does: the
// connect snapshot sends none, the host's verdict is FAIL). Game thread.

#pragma once

#include <cstddef>

namespace coop::net { class Session; }

namespace coop::dev::wa_keep_drill {

// The red arm: true when the host's last-client edge must drain its world actors as a session end does. A latched read.
bool KeepIsOff();

// Once at harness boot; a latched read when off. Starts the peer signal's clock (VOTVCOOP_CAN_DIR, the same folder on both
// peers): the host's FAIL or INVALID is left there, and the client's wait ends on it.
void Init();

// Every pump tick, any role. A latched read when off.
void Tick(coop::net::Session& session);

// HOST, world_actor_sync's teardown on a host whose session lives on: its last client left.
void NoteHostAlone();

// HOST, world_actor_sync's connect snapshot for `slot` ended: `sent` spawns went out of `elements` tracked.
void NoteConnectSnapshot(int slot, int sent, std::size_t elements);

// CLIENT, world_actor_mirror: a mirror of `className` is materialized.
void NoteMirrorMaterialized(const wchar_t* className);

}  // namespace coop::dev::wa_keep_drill
