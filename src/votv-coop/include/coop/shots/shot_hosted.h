// coop/shots/shot_hosted.h -- the hosted rows (shot_rows.h, Kind::Hosted): a shot only the host makes. A client's own is
// never made on its machine (its body cancelled at the gate, its shot actor held hidden until the host's confirm, or its
// body's reach cut), once the host will judge it, and its report is the ask; the judge (shot_judge.h) bounds it as any report (a new number, the row's bucket, the
// shooter alive, the item held, the origin within reach, an aimed row's end in front of its aim), then the host makes it:
//   - a shot actor (the kavotia shot, the Igetis shot, the doohickey's laser) is spawned facing the aim and owned by the
//     shooter's puppet, so its own trace leaves the shooter's body out as the game's own leaves its player out; its begin
//     play traces, damages and blasts on the host, whose creatures and props those are, and its blast is the explosion
//     lane's host blast every peer sees;
//   - the Erie hold's drag-off (erieDrag_C) and a thrown plunger's projectile (plungerProjectile_C, its `vel` the aim at
//     the row's speed) are spawned as their item's own spawn writes them and enrolled in the world-actor lane, which
//     mirrors them to every peer and to a joiner; the plunger the projectile leaves where it lands is the host's prop;
//   - the evil Erie hold's small fireball (fireball_mini_C, a swing at nothing) the same way, owned by the shooter's puppet;
//     its burst's sound and flash reach every peer as the sound relay's and a born cue (coop/world/event_cue_sync);
//   - the sonic gun's blast pushes and damages the host's physics props around the origin as the gun's own left use does.

#pragma once

// It runs inside the asker's requester-feedback scope, so a hint or a 2D sound it makes reaches the asker; a refusal of a
// hosted report plays the deny sound for the asker. The watchers see the shot's flash on the shooter's hand mirror
// (shot_show.h, as a trace row's). Game thread.

#include <cstdint>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::shots {
struct Row;
}  // namespace coop::shots

namespace coop::shots::hosted {

// Store the session and register the client's watch on the reach row's overlap (lib_obj_C::obj_dynphys, refused inside a
// reach body so its sphere overlap finds nothing). Idempotent; every load tick; a watch the gate refuses or settles dead is said once.
void Install(coop::net::Session* s);

// HOST: make the slot's judged shot `seq` of `row` from its origin and its unit aim. Null when it was made, else the refusal's
// reason (a static string): the class not loaded, the spawn refused, no puppet.
const char* Make(uint8_t slot, uint16_t seq, const Row& row, const float origin[3], const float dir[3]);

// CLIENT: this client's own truth that the host will judge its shots: it announced ClientWorldReady for this world and its
// join is over (rig_ready's `world-ready`, then `joined`). A cancel row's body is cancelled and a reach row's overlap cut
// only then; before it the local shot plays untouched, so a shot the host cannot judge is not lost. False on a host.
// Game thread.
bool HostWillJudge();

// CLIENT, a dissolve row: the shot actor born in the shooter's own body is held, not dissolved. It is an INVISIBLE placeholder,
// not a local shot: the shooter sees the host's world-actor mirror, and the placeholder is destroyed at the host's confirm, or
// at its row's lifetime bound when none comes. Every birth under shot `seq` is held, by its object slot's serial, in a list
// that grows as shots come. Game thread.
void HoldLocal(uint16_t seq, void* actor, uint32_t lifeMs);

// CLIENT: the body that held shot `seq` has ended its fire function, so its actor is finished: it is hidden, its tick, physics and
// collision are off, before the engine's first tick of it. A held fireball never ran its begin play, so its tick (which traces
// from where it never read) must not run, and a held projectile is no second one beside the host's mirror. Game thread.
void PrepareHeld(uint16_t seq);

// CLIENT, every tick: a held body no confirm came for within its row's maxLifeMs is destroyed (the host refused and says
// nothing). A bound on the body, not a verdict. Game thread.
void TickHeld();

// CLIENT: the host's confirm for shot `seq` (its judged ShotCue, sent to the shooter too): the held actor is dissolved, and
// the host's own reaches every peer by the world-actor lane. True when a held actor ended; a confirm of no held body (its
// actor ended already, or it was never made here) is nothing to do. Game thread.
bool Confirm(uint16_t seq);

// A world's end or a session's: the held bodies are forgotten, their shot numbers restart. Game thread.
void Forget();

// HOST: whether `actor` is a shot actor this module made for a judged report (kavotia, Igetis, the doohickey's laser), still
// alive. A held actor of the same class that no judged report made (the host's own gun's) is none: the player damage lane
// delivers a puppet's hit to its owner only for the first. Game thread.
bool IsMadeActor(void* actor);

// The [dev] reds of the mechanism (config_registry_rows_dev_shots.inc): a client's cancel body runs, its dissolve shot is
// kept, its reach body's overlap runs; the host judges and cues a hosted shot and makes nothing.
bool CancelOff();
bool DissolveOff();
bool DissolveEarly();
bool HoldVisible();
bool FamilyOff();
bool ReachOff();
bool MakeOff();

}  // namespace coop::shots::hosted
