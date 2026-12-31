// coop/shots/shot_fire_body.h -- a gun's fire body, watched on both roles. Each body the local player's gun runs is a
// numbered shot: its row, a shot number, the origin and direction the gun reads for itself, and the shot actors born
// while it ran (shot_registry.h). A host's body is cued at its POST (shot_cue.h); a client's is reported.
//   - The body is found at the script gate (the base fun gun's fireBulletPrimary and the overrides of it, the witch car's
//     left mouse input, the fireball gun's override, the hosted items' uses). PRE opens the shot, POST closes it; the gate's scope says it runs.
//   - A launcher's damage is its blast: a body of the rpg, the sticky launcher or the witch car reports only when it
//     spawned a rocket or a sticky bomb, and the blast ask the explosion lane makes later names the shot by SeqOf. Its
//     report's origin is the first projectile's place. A client sends a RETIRE for a sticky bomb that died with no blast.
//   - A client claims the addDamage calls of the shot through hit_intent's router (its gun's inside the body, a registered
//     shot actor's later): one entry per target counts the hits, sums damage and impulse, keeps the first point and the last
//     swing a prop minted. The POST sends the report with five entries, the rest as ShotHits.
//   - A hosted row's shot is the host's (shot_hosted.h): a client's cancel body is cancelled and reported at its PRE, a
//     dissolve body's shot actor held hidden until the confirm, a reach body's overlap refused; the latter two report at the POST.
//   - A body whose PRE found no POST is closed on the next tick, and what it collected is sent. A deferred spawn of a shot
//     actor class while a body runs is the shot's actor (OnBirth, fed by the explosion lane's spawn seam). Game thread.

#pragma once

#include <cstdint>

namespace ue_wrap { struct FVector; }
namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::shots {

// Store the session and register the body watches; idempotent, called every load tick. A watch the gate refuses is
// retried once a second, at most 30 times, then said once.
void Install(coop::net::Session* s);

// Close the bodies that began and never ended, retire the sticky bombs that died without a blast, and close the receive
// boundary's refusal window (coop/shots/shot_wire.h); then the host's own rockets still unspent. The RPG's poses
// (rpg_sync.h) and the show copies (shot_copies.h) are ticked after it, in that order. Game thread, every tick.
void Tick();

// Every Blueprint deferred spawn: `sourceObject` is the spawning Blueprint, `born` the unfinished actor. A shot actor
// class born inside a running body is recorded under that body's shot. True when the birth is a client's own hosted shot
// of a dissolve row, which the caller dissolves as it dissolves a client's explosion (coop/world/explosion_sync).
bool OnBirth(void* sourceObject, void* born);

// Whether a body of a reach row (the sonic gun's left use) of this peer runs now: its overlap's object types are
// refused inside it on a client (coop/shots/shot_hosted.h).
bool HostedReachBodyActive();

// The shot number a shot actor of this peer's own gun was recorded under, or 0 for an actor no body of this peer spawned (a
// host's copy, a world's). The explosion lane names a blast by it.
uint16_t SeqOf(void* actor);

// The number of the latest shot this peer's own gun body opened, 0 before the first of the session: a drill reads it before
// and after a press to learn which numbers the press made.
uint16_t LastSeq();

// [dev] The hardening drill's rotation arm: an RPG body that made `rocket` and read the aim `dir`, settled as a body's end
// settles it. The origin and the end (its launch rotation) the cue would carry; false when the origin does not read.
bool RpgLaunchForDrill(void* rocket, const ue_wrap::FVector& dir, ue_wrap::FVector& origin, ue_wrap::FVector& end);

// A new world: the held shot actors and the open bodies belong to the world that ended.
void OnWorldChange();

// Say what the session saw, then forget it all, the shot numbering included.
void OnDisconnect();

}  // namespace coop::shots
