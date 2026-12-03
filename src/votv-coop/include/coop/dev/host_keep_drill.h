// coop/dev/host_keep_drill.h -- [dev] the host-keeps drill: a host whose last client left keeps what it owns, so a client that
// rejoins ALONE is told it as before. Ini host_keep_drill / env VOTVCOOP_HOST_KEEP_DRILL on BOTH peers, a New Game,
// mp.py --rejoin with --rejoin-marker 'host-keep: LIFE1 DONE' and the rejoined client's VOTVCOOP_HOST_KEEP_DRILL_REJOIN=1,
// and VOTVCOOP_CAN_DIR (one absolute folder) on both. Events only; a time bound says INVALID, never a verdict.
//   fixture        once the first client's join is over the host makes two warp arrows (the picnic's, one of the
//                  ambient fixtures), waits until the lane has sent both, and ends the first: the second keeps a
//                  number that a lane starting its count again could not give it. Life 1 says `host-keep: LIFE1 DONE`
//                  when its copy of the second is made. When the last client leaves, the next joiner's connect snapshot is judged at the
//                  event: the second arrow must be sent with the SAME number (else FAIL), and the rejoiner says PASS
//                  when its copy has it.
// Every arm's red is the dispatcher's host_alone_wipe=1 on the host (--host-config): its last-client edge runs the session
// end's teardown, the number is given again and the host's verdict is FAIL. A host FAIL or INVALID is left as a peer
// signal, and ends the client's wait. Game thread.

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::dev::host_keep_drill {

// Once at harness boot; a latched read when off. Starts the peer signal's clock (VOTVCOOP_CAN_DIR, the same folder on both
// peers): the host's FAIL or INVALID is left there, and the client's wait ends on it.
void Init();

// Every pump tick, any role. A latched read when off.
void Tick(coop::net::Session& session);

// HOST, net_pump's all-peers-gone branch, before its DisconnectAll (whichever edge that passes): the last client left.
void NoteHostAlone();

// HOST, ambient_fixture_sync: the fixture on `actor` was sent to a peer under `id` (family as on the wire).
void NoteFixtureSent(void* actor, uint32_t id, uint8_t family);

// HOST, ambient_fixture_sync: a joiner's census-end for `slot` was sent, after every fixture the host holds.
void NoteCensusEnd(int slot);

// CLIENT, ambient_fixture_sync: a copy of the host's fixture `id` was made.
void NoteFixtureCopy(uint32_t id, uint8_t family);

}  // namespace coop::dev::host_keep_drill
