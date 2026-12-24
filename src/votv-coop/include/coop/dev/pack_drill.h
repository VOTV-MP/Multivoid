// coop/dev/pack_drill.h -- [dev] the drill of the backpack hand-over (coop/props/pack_handover), pack_drill=<arm> on every
// peer of a fresh host world, which it mutates. The host stands a backpack holding a drive and a gem box of three floppies
// before the first guest's puppet; the guest walks to it and uses it by the pack's own option 0xC. The host judges, the
// guests report over the lobby chat, and every verdict is 'rig: VERDICT pack PASS|FAIL|INVALID -- <arm>: ...'. A time
// bound only says INVALID; evidence lines are '[PACK-DRILL] ...'. Each arm below carries its mp.py argument list.

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::dev::pack_drill {

enum class Arm : uint8_t {
    Off,
    // Granted, filed, covered; no pack of that key on either peer; the guest wears it with the whole fill; rejoined: worn,
    // same key, same fill, and the stored profile holds exactly one pack.
    //   smoke --host-fresh --duration 480 --stall-limit 120 --config pack_drill=wear --rejoin
    //     --rejoin-marker "[PACK-DRILL] CLIENT LIFE DONE" --rejoin-env VOTVCOOP_PACK_DRILL_LIFE=2
    //     --done-marker "rig: VERDICT pack PASS" --fail-marker "rig: VERDICT pack FAIL"
    //     --dead-marker "rig: VERDICT pack INVALID"
    // The same with the news refused twice (the third send is filed): that line plus --host-config pack_news_fail=2
    Wear,
    // Life 1 ends on the feature's 'pack_handover: held profile answered' line; rejoined: the pack is in the guest's
    // inventory list with the whole fill, none in the world.
    //   smoke --host-fresh --duration 480 --stall-limit 120 --config pack_drill=held --client-config pack_hold_profile=1
    //     --rejoin --rejoin-marker "[PACK-DRILL] CLIENT LIFE DONE" --rejoin-env VOTVCOOP_PACK_DRILL_LIFE=2
    //     --done-marker "rig: VERDICT pack PASS" --fail-marker "rig: VERDICT pack FAIL"
    //     --dead-marker "rig: VERDICT pack INVALID"
    // Red (the pack is gone: FAIL): that line plus --host-config pack_stale_ok=1
    Held,
    // The guest's filing refuses: the pack is kept and covered; rejoined without the row, it is in the list with its fill.
    //   smoke --host-fresh --duration 480 --stall-limit 120 --config pack_drill=kept --client-config pack_file_fail=1
    //     --rejoin --rejoin-marker "[PACK-DRILL] CLIENT LIFE DONE" --rejoin-env VOTVCOOP_PACK_DRILL_LIFE=2
    //     --rejoin-env VOTVCOOP_PACK_FILE_FAIL=0 --done-marker "rig: VERDICT pack PASS"
    //     --fail-marker "rig: VERDICT pack FAIL" --dead-marker "rig: VERDICT pack INVALID"
    // Red (the pack is gone: FAIL): that line plus --client-config pack_file_fail_drop=1
    Kept,
    // Two guests use the pack at one instant, the second guest's sends lagged 400 ms by the drill; one wears it, the other
    // hears "gone" or its copy ends before its ask; one pack over the world and all three players' lists.
    //   smoke --host-fresh --duration 480 --stall-limit 120 --clients 2 --config pack_drill=race
    //     --done-marker "rig: VERDICT pack PASS" --fail-marker "rig: VERDICT pack FAIL"
    //     --dead-marker "rig: VERDICT pack INVALID"
    // Red (two packs: FAIL): that line plus --client-config pack_gate_off=1
    Race,
    // Every equipment slot of the guest is taken: the game's hint, no ask, the pack stays.
    //   smoke --host-fresh --duration 480 --stall-limit 120 --config pack_drill=full
    //     --done-marker "rig: VERDICT pack PASS" --fail-marker "rig: VERDICT pack FAIL"
    //     --dead-marker "rig: VERDICT pack INVALID"
    Full,
    // The host holds the filled pack in its own grab and the guest uses it with the run key down: refused as not now for
    // the grab, with its line, no news, the pack in the host's hand with its fill, nothing stored. The host lets go, the
    // guest uses it again: granted, worn whole, one pack.
    //   smoke --host-fresh --duration 480 --stall-limit 120 --config pack_drill=refused
    //     --done-marker "rig: VERDICT pack PASS" --fail-marker "rig: VERDICT pack FAIL"
    //     --dead-marker "rig: VERDICT pack INVALID"
    // Red (granted out of the host's hand: FAIL): that line plus --host-config pack_holder_off=1
    Refused,
    // Worn, taken off by the game's RemoveEquipment with drop, the fill read from the pack the host then has in its world;
    // put on again, the pockets filled, taken off without drop, the same read. One pack on both peers.
    //   smoke --host-fresh --duration 600 --stall-limit 120 --config pack_drill=putdown
    //     --done-marker "rig: VERDICT pack PASS" --fail-marker "rig: VERDICT pack FAIL"
    //     --dead-marker "rig: VERDICT pack INVALID"
    PutDown,
};

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the client's steps start over. The host keeps its fixture once it stands, so the rejoin meets it.
void OnDisconnect();

}  // namespace coop::dev::pack_drill
