// ue_wrap/actors/kerfur.h -- engine substrate for the kerfurOmega NPC: the save-key read,
// host-authoritative cosmetic state (command, face), the steps a client's copy needs of its
// BeginPlay, looks and end, and deterministic owned-child teardown. Pure reflection and
// UFunction access; no net or gameplay logic (principle 7).
//
// The pet is kerfurOmega_C plus about twenty skin subclasses. The base and upgraded tiers are
// the same class's sentient, Type and upgrade flags rather than separate classes, so the
// class gate plus the subclass walk covers every tier and skin.
//
// The head-look and body-yaw pose reads live in ue_wrap/actors/puppet.cpp, with the per-tick
// pose stream; this file owns the lifecycle and state substrate the NPC-mirror path needs.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ue_wrap::kerfur {

// kerfurOmega_C-or-descendant gate (live-guarded). Resolves + caches kerfurOmega_C;
// false until the BP class loads. Every other entry point is class-gated through this.
bool IsKerfurActor(void* actor);

// True iff the NPC actor is a SAVE OBJECT -- it has a non-None int_save "Key" (FName
// property). GENERIC over any allowlisted NPC (not kerfur-gated). The EntitySpawn sender
// ships this as the `savePersisted` flag: a save object that the host's world holds is ALSO
// in the save the joining client booted, so the client has a LOCAL TWIN to ADOPT (class-
// match) rather than a duplicate to spawn. NOTE: only the PRESENCE of a key is portable --
// the VALUE is minted RANDOM per load (kerfurOmega::loadData drops the int_save key restore,
// bytecode-proven), so it differs across peers and is useless for matching. In 0.9.0n the
// kerfur is the only save-persisted pet NPC, but the check is class-agnostic.
bool HasSaveKey(void* actor);

// Host read of the kerfur's authoritative command state for the pose stream. Returns false
// (outs untouched) for non-kerfur actors. state = enum_kerfurCommand byte ("State"); face =
// faceMaterialIndex (clamped to a byte). Hot path (per-tick per-NPC) -> offsets are resolved
// ONCE + cached.
bool ReadKerfurState(void* actor, uint8_t& state, uint8_t& face);

// Drive the host-authoritative command onto a PARKED mirror kerfur, by plain field write: the
// mirror runs no AI, so nothing fights it and the AnimBP state machine picks the body
// animation. No-op on a non-kerfur. The face material is deliberately not applied here, since
// it needs the kerfur's own setFace UFunction.
void DriveKerfurState(void* actor, uint8_t state);

// ---- a client's copy of a kerfur ------------------------------------------------------------
//
// A copy's event graph is refused, so its BeginPlay and ReceiveDestroyed do not run; these make their steps.

// Clears the timers a kerfur's own BeginPlay arms, which stopping its ticks leaves running: timer_face, timer_kerf (the
// murder roll), checkDoor and the Asmodena's timerFireball, by K2_ClearTimer, the inverse of the arm. For a twin the
// client's save loaded, which ran its own. False when not a kerfur or a clear did not run. Game thread.
bool ClearOwnTimers(void* actor);

// BeginPlay's `gamemode`. False when not a kerfur, there is no gamemode or the field did not write. Game thread.
bool WriteGamemode(void* actor);

// BeginPlay's head camera: `camera` is the `cam` component's child actor, a prop_camera_good_C, with collision off on
// each of its primitives, `active` and its upd(). False when a step did not run. Game thread.
bool SetUpHeadCamera(void* actor);

// The kerfur's own makeFace: the face actor of its `type`, held in `face`. Game thread.
bool MakeFace(void* actor);

// Destroys the face actor and clears `face`; true when it held none. Game thread.
bool DestroyFace(void* actor);

// The kerfur's own dropObject, when `holdObject` is live; true when it holds nothing. Game thread.
bool DropHeld(void* actor);

// The take branch of the kerfur's own holdObject_kerf(player, object), for an Omega that holds nothing: it makes a copy
// of the object's data in its hand and destroys the object, and reads nothing of the player. True when it holds
// something after. Game thread.
bool TakeObject(void* kerfur, void* player, void* object);

// ---- what a copy holds ----
// The take branch of holdObject_kerf is not run for a copy (it spawns and destroys); these show a held object that
// exists already, and take it out of the hand again.

// The Omega's `holdObject`; null when it holds nothing live or is not an Omega. Game thread.
void* HeldObject(void* actor);

// `copy` holds `object` as the take branch leaves a kerfur: the object at `grabPivot1` with `grabPivot`'s turn and its
// own scale, attached to `grabPivot` where it is and welded, `holdObject` written, the object's end watched
// (bindedHoldObject), the arms up (grabAnimation) and the anim instance's `objectSize`. Nothing is spawned, saved or
// destroyed. Every step runs; false when one did not. Game thread.
bool HoldShown(void* copy, void* object);

// The held object leaves the copy's hand as the Blueprint's `dest` leaves it (the field cleared, the arms down), and the
// object is detached where it is. True when the copy holds nothing after. Game thread.
bool LetGoShown(void* copy);

// Per frame for a copy that holds: `grabPivot` midway between `grabPivot1` and `grabPivot2`, and the anim instance's
// `grabLoc` and `rVec`, as the graph's tick writes them. A pose has no announcement, hence per frame. Game thread.
void PoseHands(void* copy);

// The glow, voice and hand effect of a sentient kerfur: setStyle(false) for a fresh material, then makeSentient onto
// it. The base setStyle makes a material without the glow, so nothing may run it after that; on kerfurOmega_col_C and
// below setStyle(false) runs once more, whose override writes the glow itself while `sentient` is set. Game thread.
bool ShowSentient(void* actor);

// Whether the kerfur is `sentient`, glowing or not; false when it does not read. Game thread.
bool ReadSentient(void* actor);

// The face's `angy`, which the murder mode sets to 1 on the face's animation instance. Game thread.
bool SetFaceAngry(void* actor);

// The murder mode's StaticMesh1 made visible, as startKill shows it. Game thread.
bool ShowKillMesh(void* actor);

// ---- host-authoritative menu command relay ---------------------------------------------------

// Read the kerfur's `kill` (murderfur-mode) guard. actionName refuses the whole radial menu
// when kill==true; the relay replicates that guard before executing. false if unresolvable.
bool ReadKill(void* actor);

// Execute a radial-menu verb on the host's real kerfur exactly as the BP would: call
// kerfurOmega_C::actionName(playerActor, <zeroed Hit>, name) via ProcessEvent. The BP branch
// sets State + move()/dropObject() and honors its own kill/busy guards. Only take_object and
// equipment read `playerActor` (holdObject_kerf, objectViewer assign); pass a live
// AmainPlayer_C all the same. Returns false if actionName is unresolved. Game thread only.
bool RunActionName(void* kerfurActor, void* playerActor, const wchar_t* name);

// Is `out` the variable the disc insert's player reads write: lib.getMainPlayer's out argument as
// passed from the Omega's ubergraph (`callerFunction`, whose frame is `callerLocals`)? The insert's
// four reads (get_reports, state 4) all write CallFunc_getMainPlayer_AsMain_Player_1; the Omega's
// other getMainPlayer reads -- murder mode, the petting, loadHoldItem (nothing calls it) -- write others.
// False until the class loads, and while this build's class lacks the variable (said once per class
// object). Game thread.
bool IsInsertPlayerRead(void* callerFunction, const uint8_t* callerLocals, const uint8_t* out);

// Whether the Omega holds a disc it took for its reports (`hasFloppy`). False when it is not an Omega or
// the field did not resolve. Game thread.
bool ReadHasFloppy(void* actor, bool& has);

// The gates the Omega's `move` defers a pending task on (the get_reports read happens on a later move while any is
// set): `animation`, `remoteControl`, and whether `server` holds a live object. Each false when it is not an Omega or the
// field did not resolve. Game thread.
bool ReadAnimation(void* actor, bool& set);
bool ReadRemoteControl(void* actor, bool& set);
bool ReadServerValid(void* actor, bool& valid);

// The Omega's `targetActor`, what its last move() went for: its follow sets the player it reads, fix_servers
// the server, a reports task the dish console; patrol and fix_transformers clear it, idle leaves it. Null
// when it is not an Omega, the field did not resolve, or it is unset. Game thread.
void* ReadTargetActor(void* actor);

// Every live kerfurOmega_C on this copy, its skins included: what the ATV's own sit gathers. Game thread.
std::vector<void*> AllKerfurs();

// The kerfur's own ATV functions: tryToOccupyCar (from idle, go to the ATV and sit), sitOnCar (sit now: attached at
// the ATV's `sitarrow`, collision off, the ATV's `sittingKerfuro`, its AnimBP's `isOnAtv`), getOffCar (detached at
// the ATV's `playerHit`, back to idle) and failCar (stop going). False when not a kerfur, unresolved or not
// dispatched. Game thread.
bool TryToOccupyCar(void* kerfur, void* atv);
bool SitOnCar(void* kerfur, void* atv);
bool GetOffCar(void* kerfur);
bool FailCar(void* kerfur);

// A MIRROR kerfur's unseat, getOffCar's own steps in its order without the car read, the teleport, the kill tail, the
// movement mode and move(false): detach, collision on, `state` 0, `occupyCar` null, the AnimBP's `isOnAtv` false, the
// Mesh's `bAbsoluteRotation` true. The mirror stays where it is; its pose and state are the host's stream's. A step
// that does not read or write is said once and the rest still run. False when not a kerfur or any step failed. Game thread.
bool UnseatWithoutCar(void* kerfur);

// The Omega's `occupyCar`, the ATV its own tryToOccupyCar and sitOnCar assigned. Null when it is not an Omega, the field
// did not resolve, it is unset or it is not a live object. Game thread.
void* GetOccupyCar(void* kerfur);

// True when the Omega's `occupyCar` field holds exactly `car`: a pointer compare, `car` is never dereferenced and may be a
// destroyed actor's. False for a null `car`, a non-Omega or an unresolved field. Game thread.
bool OccupiesCar(void* kerfur, void* car);

}  // namespace ue_wrap::kerfur
