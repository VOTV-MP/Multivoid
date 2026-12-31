// coop/shots/shot_show.h -- a watcher's show of a shot the host cued (a ShotCue): a peer plays the shot for show, and the
// show changes nothing in the world.
//   - A trace row (the pistol, the shotgun, the minigun) and a hosted row (shot_hosted.h): the muzzle flash and the shot's sound, played on the shooter's
//     hand mirror, and nothing when that slot has no mirror here. The sound is the mirror's own audio set, played through
//     its own Blueprint function with the mirror's own array and counter; an empty set is said, not worked around.
//   - A shot actor row with a show copy (the rocket, the crossbow's bolt, or its zeus bolt by the cue's alt bit): a copy at
//     the origin facing the aim, a mirror spawn marked before it finishes, so no prop lane takes it for a world prop. Its
//     tick, physics and collision go off right after, removing every world write its Blueprint makes; one that does not
//     turn off is destroyed at once. An RPG copy follows the shooter's sampled transforms. Other copies advance along
//     the launch aim or the bolt's ballistic path, tracing ahead to stop at a strike. Copies also end on SPENT, at their
//     row's life, when evicted or gone, and an RPG copy after 5 s with no pose. The sticky has no copy.
// Copies are held as CachedObjRef by (shooter slot, shot number). A joiner receives an RPG's current pose while it flies.
// The kinematic red (shots_show_kinematic_off) leaves a copy's own Blueprint running and watches it tick.
// Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
struct ShotCuePayload;
struct RpgRocketPose;
}  // namespace coop::net
namespace coop::shots {
struct Row;
}  // namespace coop::shots
namespace ue_wrap {
struct FVector;
}  // namespace ue_wrap

namespace coop::shots::show {

// CLIENT: a cue that passed the receive boundary. The refusal (a static string), or null when it was played: a cue of this
// peer's own slot, a spawning cue not newer than the last of its slot (serial arithmetic). A SPENT cue that names no show
// copy is no refusal: the lane counts it as spentLate when its copy ended on its own in the last 10 s, else as spentNoCopy.
const char* OnCue(const coop::net::ShotCuePayload& p);

// Play a cue with no receive test: the host's own show of a client's shot, and its SPENT. For a SPENT cue, whether a copy
// was found and ended.
bool Play(const coop::net::ShotCuePayload& p);

// A client shooter's beam, for a row whose fire body draws one (Row::beam) and was cancelled: drawn on its own gun from the
// muzzle along the aim, and counted (beamsOwn). A watcher's is drawn at the cue, on the shooter's hand mirror.
void OwnBeam(const Row& row, void* gun, const ue_wrap::FVector& origin, const ue_wrap::FVector& dir);

// The actual transform sampled on the shooter. RPG copies never run a local trajectory or collision trace.
void ApplyRpgPose(uint8_t shooter, uint32_t sample, const coop::net::RpgRocketPose& pose);
void OnRpgShooterLeft(int slot);
void* RpgCopyForDrill(uint8_t shooter, uint16_t seq);

// Move the copies, end the ones past their life, struck or gone. Cheap while none is held; every tick.
void Tick();

// Whether `actor` is one of this lane's show copies, held now. The censuses and the join sweep ask it to leave a copy alone.
bool IsCopy(void* actor);

// A new world: the copies belong to the world that ended, and so does every slot's last cue.
void OnWorldChange();

// Say what the session showed, then forget it all.
void OnDisconnect();

}  // namespace coop::shots::show
