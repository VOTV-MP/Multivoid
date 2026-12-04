// coop/shots/shot_hosted.h -- the hosted rows (shot_rows.h, Kind::Hosted): a shot only the host makes. A client's own is
// never made on its machine (its body cancelled at the gate, its shot actor dissolved at its birth, or its body's reach
// cut) and its report is the ask; the judge (shot_judge.h) bounds it as any report (a new number, the row's bucket, the
// shooter alive, the item held, the origin within reach, an aimed row's end in front of its aim), then the host makes it:
//   - a shot actor (the kavotia shot, the Igetis shot, the doohickey's laser) is spawned facing the aim and owned by the
//     shooter's puppet, so its own trace leaves the shooter's body out as the game's own leaves its player out; its begin
//     play traces, damages and blasts on the host, whose creatures and props those are, and its blast is the explosion
//     lane's host blast every peer sees;
//   - the Erie hold's drag-off (erieDrag_C) and a thrown plunger's projectile (plungerProjectile_C, its `vel` the aim at
//     the row's speed) are spawned as their item's own spawn writes them and enrolled in the world-actor lane, which
//     mirrors them to every peer and to a joiner; the plunger the projectile leaves where it lands is the host's prop;
//   - the sonic gun's blast pushes and damages the host's physics props around the origin as the gun's own left use does.
// It runs inside the asker's requester-feedback scope, so a hint or a 2D sound it makes reaches the asker; a refusal of a
// hosted report plays the deny sound for the asker. The watchers see the shot's flash on the shooter's hand mirror
// (shot_show.h, as a trace row's). Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::shots {
struct Row;
}  // namespace coop::shots

namespace coop::shots::hosted {

// Store the session and register the client's watch on the reach row's overlap (lib_obj_C::obj_dynphys, refused inside a
// reach body so its sphere overlap finds nothing). Idempotent; every load tick, retried once a second, 30 tries at most.
void Install(coop::net::Session* s);

// HOST: make the slot's judged shot of `row` from its origin and its unit aim. Null when it was made, else the refusal's
// reason (a static string): the class not loaded, the spawn refused, no puppet.
const char* Make(uint8_t slot, const Row& row, const float origin[3], const float dir[3]);

// The [dev] reds of the mechanism (config_registry_rows_dev_shots.inc): a client's cancel body runs, its dissolve shot is
// kept, its reach body's overlap runs; the host judges and cues a hosted shot and makes nothing.
bool CancelOff();
bool DissolveOff();
bool ReachOff();
bool MakeOff();

}  // namespace coop::shots::hosted
