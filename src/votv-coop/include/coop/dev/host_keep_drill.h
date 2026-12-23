// coop/dev/host_keep_drill.h -- [dev] the host-keeps drill: a host whose last client left keeps what it owns, so a client that
// rejoins ALONE is told it as before. Ini host_keep_drill / env VOTVCOOP_HOST_KEEP_DRILL on BOTH peers, a New Game,
// mp.py --rejoin with --rejoin-marker 'host-keep: LIFE1 DONE' and the rejoined client's VOTVCOOP_HOST_KEEP_DRILL_REJOIN=1,
// and VOTVCOOP_CAN_DIR (one absolute folder) on both. Events only; a time bound says INVALID, never a verdict.
// Every arm's red is the dispatcher's host_alone_wipe=1 on the host (--host-config): its last-client edge runs the session
// end's teardown, and the host's verdict is FAIL at the next joiner's snapshot (atv_seat: once the host is alone). A host
// FAIL or INVALID is left as a peer signal, and ends the client's wait. Game thread. The arms are told in the config row
// host_keep_drill.

// fixture: two warp arrows, the first ended; the second keeps a number a count begun again could not give it, and the
// rejoiner's connect snapshot must send it under that number.
// event_elapsed: the game's alien sounds fired; the rejoiner's join snapshot must carry the time since they began.
// event_alone: the same, fired after the client left, with the host alone. Its red is event_begin_needs_peer=1 (host).
// atv_seat: the host rides a passenger seat of an ATV it spawned (the driver's row written for a slot nobody holds); once
// it is alone its record, the ATV's row and its own sit must stand, and the rejoiner's copy must hold its row.
// things: what the host made (coop/dev/host_keep_things) must reach the lone rejoiner, and the host's removals too.

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::dev::host_keep_drill {

// Once at harness boot; a latched read when off. Starts the peer signal's clock (VOTVCOOP_CAN_DIR, the same folder on both
// peers): the host's FAIL or INVALID is left there, and the client's wait ends on it.
void Init();

// Whether any arm is set: a latched read, for a caller that builds its arguments for a Note only when armed.
bool Armed();

// Every pump tick, any role. A latched read when off.
void Tick(coop::net::Session& session);

// HOST, net_pump's all-peers-gone branch, before its DisconnectAll (whichever edge that passes): the last client left.
void NoteHostAlone();

// HOST, join_capture: a joiner's save for `slot` was just cut.
void NoteCaptured(int slot);

// HOST, ambient_fixture_sync: the fixture on `actor` was sent to a peer under `id` (family as on the wire).
void NoteFixtureSent(void* actor, uint32_t id, uint8_t family);

// HOST, ambient_fixture_sync: a joiner's census-end for `slot` was sent, after every fixture the host holds.
void NoteCensusEnd(int slot);

// CLIENT, ambient_fixture_sync: the host's fixture `id` is held here, as a copy made or a loaded fixture bound to it.
void NoteFixtureHeld(uint32_t id, uint8_t family);

// HOST, event_active_sync: the game's setEvent began an event of list_events row `row` (null when it maps to none), with
// or without a peer; the lane records its begin time right after.
void NoteEventBegan(const char* row);

// HOST, event_active_sync: the join snapshot of the event row `row` was sent; `known` says it carried a begin time, and
// `elapsedSec` is the time sent.
void NoteEventSnapshotSent(const char* row, bool known, long long elapsedSec);

// HOST, event_active_sync: a joiner's join snapshot for `slot` ended, after every event in flight.
void NoteJoinSnapshotEnd(int slot);

// CLIENT, event_active_sync: the host's join snapshot of the event row `row` arrived, carrying `elapsedSec`.
void NoteEventSnapshot(const char* row, unsigned elapsedSec);

}  // namespace coop::dev::host_keep_drill
