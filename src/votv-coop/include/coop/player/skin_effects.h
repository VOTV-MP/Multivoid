// coop/player/skin_effects.h -- the native effect rig for builtin kerfur skins.
//
// A census skin is a MESH; the matching kerfur VARIANT ACTOR carries the rest of the look -- the
// animated RT face screen (kerfusFace_C scene-capture), the alive glow (belly point light + 14
// joint-life particles + the 'ag' emissive texture makeSentient sets), mynet's static-electricity
// rig and step bursts, keljoy's squeak footsteps. A player body dressed in the mesh alone shows the
// raw material atlas on the face screen and none of the effects, so after client_model applies a
// builtin skin's mesh this module rebuilds the variant's cosmetic identity on the player body,
// data-driven from the game's own classes.
//
// Rigs are keyed by body actor -- a puppet or the local pawn -- and torn down on a skin change or a
// body destroy. The kerfusFace actor is a separate world actor and MUST be destroyed with its
// owner. Every entry point is game-thread only.

#pragma once

#include "ue_wrap/core/types.h"

#include <array>
#include <cstdint>
#include <string>

namespace coop::skin_effects {

// Build (or rebuild on change) the effect rig for `skinName` on `bodyActor`. Called by
// client_model::ApplySkinToBody after the mesh lands; a non-builtin skin (dr_kel, converter paks)
// tears any previous rig down and builds nothing. Idempotent for an unchanged skin with a live rig.
//
// What it builds:
//   - the base kerfurOmega_C SCS rig plus the variant class's own (ue_wrap/scs_rig: particles,
//     point light, decals, eff_* audio), TEMPLATE-FAITHFUL: a node the game authors dormant -- the
//     makeSentient-only joint-life sparks and lifeLight, bAutoActivate/bVisible false -- stays OFF.
//     Force-enabling them was the "pink blast" regression.
//   - the face: spawn the game's own kerfusFace_C, deferred, with `type` stamped pre-BeginPlay
//     exactly as kerfurOmega.makeFace does, read its `dynmat` (the 256x256 scene-capture RT
//     material its BeginPlay generates) and set it into the mesh's faceMaterialIndex slot. Only for
//     the four omega bodies whose mesh really has the screen slot: fmi=1, Type 0/1/2 =
//     blue/pink/green.
void Apply(void* bodyActor, const std::string& skinName);

// Whether the kerfur class behind this skin (base or variant) is still loading: the skin is then put on whole later, so
// the caller writes nothing and tries again. False for every other skin and for a class that failed to load.
bool Waits(const std::string& skinName);

// The kerfur rigs this process built (the skin rig drill's event).
uint32_t RigsBuilt();

// Tear the rig down before the body actor dies (destroys the face actor;
// components go down with the actor). RemotePlayer::Destroy calls this right
// before DestroyActor.
void OnBodyDestroyed(void* bodyActor);

// Hide/show the rig's scene components -- the ragdoll flop hides the kel
// meshes (peer_ragdoll, plush style), and floating sparks/light over a hidden
// body give the trick away. Audio keeps playing (the peer is still there).
void SetRigVisible(void* bodyActor, bool visible);

// An outfit is a second mesh over the body and posed by it, as the game's updateDrip dresses a kerfur (kerfur_maid's dress);
// Apply puts one on each of the body's two meshes. Here every outfit is hidden and shown with its mesh: sitting, falling,
// noclip, the hide setting, a peer's fall. Once a tick; a body without an outfit costs one compare.
void Tick();

// The outfits on this body: on mesh_playerVisible, then on the character mesh; null where there is none.
std::array<void*, 2> OutfitsOf(void* bodyActor);

// Lets this body's face draw its screen in a paused game too: the face is an actor of its own, whose capture and animation stand
// still there, and a screen never drawn is black. For the preview's mannequin; nothing for a body without a face.
void FaceRunsInPause(void* bodyActor);

// The volume the DEFAULT step (lib_C::step via votv_lib::CharacterStep) should
// run at for this body: `fallback` normally, 0 when a REPLACE-mode rig (mynet)
// is active -- the native mynet passes volume 0 to lib step, muting the
// surface footstep while keeping the trace/water/friction side effects. The
// puppet's step dispatch feeds this straight into CharacterStep.
float DefaultStepVolume(void* bodyActor, float fallback);

// Fire the skin's step FX (footstep sound, mynet burst) for a step that JUST landed -- the caller
// owns the stride gate. Puppets call this from the SAME footsteps_.StepDue verdict that dispatches
// lib_C::step, so the skin sound lands exactly on the native step; two independent accumulators
// drift apart and the audible step doubles. No-op without step FX.
//
// The FX mirror the variant's own step routing. A REPLACE variant (mynet) calls lib_C::step with
// volume 0, which mutes the default surface footstep, and plays its own sound instead -- boltrix at
// the actor location, volume 1, att_default -- plus the eff_mynetEmitterStep burst. An ADDITIVE
// variant (keljoy) declares no step of its own, so the base class's stepped() runs and this layers
// footstepSound over the audible default with the same math: scaled = clamp(MaxWalkSpeed / 400,
// 0.5, 2) * the volume our puppet feeds the library step, attached at scaled/4 volume and
// scaled/2 + 1 pitch.
void OnStep(void* bodyActor, const ue_wrap::FVector& pos);

// Own-body variant WITH the stride gate built in: the LOCAL player's native
// stride lives in mainPlayer's BP tick (EX_CallMath, invisible to hooks), so
// the coop layer runs its own gate over the wire-pose samples. The REPLACE
// sound layer is suppressed here: the game's own default step cannot be muted
// on the local body (EX-invisible), so adding the replacement sound would
// stack the exact double the mode exists to avoid; the visual burst still
// fires. Game thread.
void TickStride(void* bodyActor, const ue_wrap::FVector& pos, float speedCmS,
                bool grounded, bool crouched = false);

}  // namespace coop::skin_effects
