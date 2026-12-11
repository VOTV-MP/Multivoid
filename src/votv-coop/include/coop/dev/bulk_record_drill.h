// coop/dev/bulk_record_drill.h -- [dev] a record or a container's contents past the blob ceiling crosses as a bulk stream and lands
// as the sender's newest state (the bulk_record_drill row, VOTVCOOP_BULK_RECORD_DRILL, every peer, VOTVCOOP_CAN_DIR on all;
// MUTATES the world: the host drops a basket or a box).
//
// bigrecord: once the client is in, the host fills a box with two 30 KB photos and publishes its record, past the ceiling (a
// fresh game holds none). The feeder streams it; the client's apply of it must carry the host's hash. bigorder: the host fills a basket past the ceiling with
// photo-bearing drives, and as its stream begins takes all but one out with the game's extract and publishes the small contents;
// the client must take the stream first and the small contents after it. bigjoin: a second client joins while the host fills;
// each client's copy equals the host's at its stream's apply. bigdrop: a client fills a drive box with two photos and publishes
// its record, a client-to-host stream; the host's copy must hold both photos. bigput: the client puts one more drive into the
// host's full basket by the game's own put; the host says the verdict at its judgment (bulk_record_drill_put.cpp).
// Each arm says `rig: VERDICT bulkrecord-<arm> PASS|FAIL|INVALID -- <why>` at its event; a time bound says INVALID only. Reds:
// bulk_record_off (the body is refused: FAIL at the refusal), record_feeder_off (no stickiness: bigorder FAILs) and
// put_chunk_ceiling (the put is judged against the chunk ceiling: bigput FAILs).

#pragma once

#include <windows.h>

namespace coop::dev::bulk_record_drill {

// The drill's thread, spawned by the harness when the row is set; one per process, the role read from the config.
DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::bulk_record_drill
