// coop/save/join_capture.cpp -- see coop/save/join_capture.h.

#include "coop/save/join_capture.h"

#include "coop/building/building_join.h"  // the building pieces standing at the cut
#include "coop/dev/building_join_drill.h"
#include "coop/dev/building_state_drill.h"
#include "coop/dev/craft_drill.h"  // [dev] the craft drill's host crafts after the cut, on the rejoin
#include "coop/dev/erie_drill.h"  // [dev] the Erie drill's join arms act after the cut
#include "coop/dev/host_keep_drill.h"  // [dev] the host-keeps drill's host ends a hook after the cut, on the rejoin
#include "coop/dev/pile_orphan_drill.h"  // [dev] the orphan drill's host half, right after the capture
#include "coop/dev/pile_twin_drill.h"  // [dev] the twin drill leaves its pair for the joiner at the cut
#include "coop/dev/vending_drill.h"  // [dev] the vending drill's host changes the machine after the cut, on the rejoin
#include "coop/interactables/download_arm_sync.h"  // the armed state at the capture
#include "coop/interactables/meadow_db_sync.h"  // the join-seed multiset snapshot at the blob instant
#include "coop/interactables/signal_sync.h"  // the seed snapshot capture and cancel
#include "coop/items/hook_retrieve.h"  // the hooks' ends kept from the cut on
#include "coop/object_content/content.h"  // the picture revisions standing at the cut
#include "coop/photo/album_host.h"  // the photographs the blob holds
#include "coop/save/join_window_baseline.h"  // the capture instant's baselines and their flush
#include "coop/world/email_sync.h"  // the seed snapshot capture and cancel
#include "coop/world/ground_hose_sync.h"  // the hoses standing at the cut

namespace coop::join_capture {

void TakeAtCut(int peerSlot) {
    coop::join_window_baseline::CaptureForSlot(peerSlot);  // keyed keys + save-time xforms
    coop::dev::pile_orphan_drill::NoteCaptured(peerSlot);  // [dev] the host loses a pile and a clump after the cut (a latched bool read when off)
    coop::dev::pile_twin_drill::NoteCaptured(peerSlot);  // [dev] the laid pair's ids and places (a latched bool read when off)
    coop::hook_retrieve::CaptureJoinHooks(peerSlot);  // the hooks that end from here are kept for the join's removes
    coop::dev::host_keep_drill::NoteCaptured(peerSlot);  // [dev] the host takes a hook down after the cut (a latched read when off)
    coop::building_join::CaptureJoinPieces(peerSlot);  // the walls, nails, posters and rugs this blob holds, for the join's removes
    coop::dev::building_join_drill::NoteCaptured(peerSlot);  // [dev] the host loses a poster after the cut, on the rejoin (a latched bool read when off)
    coop::dev::building_state_drill::NoteCaptured(peerSlot);  // [dev] the host builds and damages a wall after the cut, on the rejoin (a latched read when off)
    coop::dev::craft_drill::NoteCaptured(peerSlot);  // [dev] the host crafts a second recipe after the cut, on the rejoin (a latched enum read when off)
    coop::dev::vending_drill::NoteCaptured(peerSlot);  // [dev] the host changes a vending machine after the cut, on the rejoin (a latched enum read when off)
    coop::dev::erie_drill::NoteCaptured(peerSlot);  // [dev] the Erie drill's join arms act after the cut (latched off)
    // The meadow-DB content-hash multiset; the ready-edge seed diffs it against the
    // then-live store. The stale fallback leaves it invalid, so no seed.
    coop::meadow_db_sync::CaptureJoinSnapshot(peerSlot);
    // The signal and email seeds capture at the same instant.
    coop::signal_sync::CaptureJoinSnapshot(peerSlot);
    coop::email_sync::CaptureJoinSnapshot(peerSlot);
    coop::download_arm_sync::CaptureJoinSnapshot(peerSlot);
    coop::ground_hose_sync::CaptureJoinKeys(peerSlot);  // the garden hoses this blob holds, for the join's gones
    coop::object_content::CaptureJoinSnapshot(peerSlot);  // the boards' revisions this blob holds, for what the joiner is owed
    coop::album_host::CaptureJoinSnapshot(peerSlot);  // which photographs this blob holds, and which are printed
}

void NoteStale(int peerSlot) {
    coop::building_join::ClearJoinPieces(peerSlot);  // a stale join is named no piece gone
    coop::ground_hose_sync::ClearJoinKeys(peerSlot);  // nor a hose
    coop::object_content::NoteStaleJoin(peerSlot);  // its pictures are those of the last disk save, which the stale slot holds
    coop::album_host::NoteStaleJoin(peerSlot);  // its photographs too: the joiner empties its album and is sent all of it
}

}  // namespace coop::join_capture
