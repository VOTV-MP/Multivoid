// coop/shots/shot_show.h -- a watcher's show of a shot the host cued (a ShotCue): a peer plays the shot for show, and the
// show changes nothing in the world.
//   - A trace row (the pistol, the shotgun, the minigun): the muzzle flash and the shot's sound, played on the shooter's
//     hand mirror, and nothing when that slot has no mirror here. The sound is the mirror's own audio set, played through
//     its own Blueprint function with the mirror's own array and counter; an empty set is said, not worked around.
//   - A shot actor row with a show copy (the rocket, the crossbow's bolt): a copy of its class at the origin, facing the
//     aim, spawned inside prop_echo_suppress::ScopedMirrorSpawn and marked a mirror spawn before it finishes, so no prop
//     lane takes it for a world prop. Right after its finish the copy's tick, physics and collision go off, which removes
//     every world write its Blueprint makes (damage, force, attach, the blast); the lane moves it each tick, the rocket
//     along the aim at its row's speed and the bolt ballistically. It ends on SPENT, at its row's life, when evicted (64
//     copies at most, the oldest first) or when its actor is gone. The sticky launcher's shot has no copy.
// The copies are held as CachedObjRef, by (shooter slot, shot number). A cue is never replayed to a joiner: a copy lives
// seconds. The kinematic red (shots_show_kinematic_off) leaves a copy's own Blueprint running and watches it tick.
// Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
struct ShotCuePayload;
}  // namespace coop::net

namespace coop::shots::show {

// CLIENT: a cue that passed the receive boundary. The refusal (a static string), or null when it was played: a cue of this
// peer's own slot, a spawning cue not newer than the last of its slot (serial arithmetic), a SPENT cue that names no show
// copy.
const char* OnCue(const coop::net::ShotCuePayload& p);

// Play a cue with no receive test: the host's own show of a client's shot, and its SPENT. For a SPENT cue, whether a copy
// was found and ended.
bool Play(const coop::net::ShotCuePayload& p);

// Move the copies, end the ones past their life or gone. Cheap while none is held; every tick.
void Tick();

// A new world: the copies belong to the world that ended, and so does every slot's last cue.
void OnWorldChange();

// Say what the session showed, then forget it all.
void OnDisconnect();

}  // namespace coop::shots::show
