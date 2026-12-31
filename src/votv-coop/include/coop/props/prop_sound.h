// coop/props/prop_sound.h -- world-space prop interaction sounds for REMOTE players' grabs and
// throws (receiver-side synthesis).
//
// The native cues run ONLY inside the local actor's input chain, so a remote peer never hears
// them: the E-grab click and the throw whoosh are PlaySound2D and actor-only by the game's own
// design, and prop_C.thrown() is a no-op on the base class (uber @465 POP->ret), so driving it
// alone produces no audio at all. The receiver therefore plays the SAME cooked cues at the
// synced edges -- the flashlight-click shape, and MTA's precedent that remote-entity sounds are
// the game's own cues played locally at synced events. Each declaration below names its cue
// and, where the RE recorded them, the native volume, pitch and bytecode offset.
//
// Two deliberate divergences from native, both in the .cpp beside the call that makes them:
// every natively-2D cue is SPATIALIZED through att_default, and the use click plays at 0.5
// rather than the native in-ear 0.25, because a world source rolls off. Game thread only
// (reflection + PlaySoundAtLocation).

#pragma once

#include "ue_wrap/core/types.h"

namespace coop::prop_sound {

// The falloff for a sound only the ones near its source should hear: full within 3 m, silent past 20 m, linear between.
// att_default, the game's own world falloff, is full within 5 m and still audible at 155 m, which on one base is
// everywhere. It serves ONLY the replay of another player's small sound: a desk, a device, a hand's click; the presser's
// own sounds keep the game's falloffs, as in single player. Built once, rooted for the process; null when it could not be
// built (an error, said once and never retried): a caller then leaves its component's own settings as they are, and the
// sound relay plays nothing. Game thread.
void* NearFieldAttenuation();

// The near falloff's two distances, in cm from the source (chosen, not measured; the reasons are in prop_sound.cpp).
inline constexpr float kNearFullCm = 300.f;      // full volume within it
inline constexpr float kNearSilentCm = 2000.f;   // silent past it

// A sound the game plays 2D for its own player, played at `actor`'s place through the near-field falloff, for a peer that
// is not the one who caused it (coop/world/sound_relay's ScopedSuppress2D). False when the actor, the sound or the
// actor's place did not resolve, or the near falloff could not be built (no sound then, rather than one without a falloff).
bool PlaySoundAtActor(void* actor, void* sound, float volume, float pitch);

// The FIXED E-action click (`use`, natively 2D grabber-only at 0.25)
// spatialized at the grabbed prop -- the dominant "I grabbed something"
// feedback every grab plays. Pairs with PlayGrabSound at the GRAB-IN edge.
void PlayUseClick(void* propActor);

// A faucet's click (door0_open, natively PlaySound2D on its presser alone), spatialized at the faucet for the other peers.
// True when the play call was made; false when the faucet, the asset or the faucet's place did not resolve (said).
bool PlayFaucetClick(void* faucet);

// A light switch's click (lightswitch, vol 0.25 / pitch 1.0, att_default -- the lamps' and the spotlight's own action plays
// it at the prop), at a prop another player's press switched (coop/props/prop_act_switch). A missing asset is
// said once a world and asked for again at the next click. True when the play call was made.
bool PlaySwitchClick(void* prop);

// A camera's shutter (digcam, vol 1.0 / pitch 1.0 -- mainGamemode_C::photo plays it 2D on the taker), at the camera's place
// `loc` for the other players (coop/props/photo_flash_sync), spatialized through att_default. `worldCtx` = any live actor in
// the world. A missing asset is treated as the click's. True when the play call was made.
bool PlayShutterAt(void* worldCtx, const ue_wrap::FVector& loc);

// The grabbed prop's per-material pickup cue at the prop's location.
// prop_C reads its cached physSoundData; plain-Actor grabs (the clump)
// resolve root material -> physmat -> the same physSound row. Silent when
// the material has no soft row (native parity).
void PlayGrabSound(void* propActor);

// The native throw whoosh (swing, vol 0.8 / pitch 1.05), spatialized at the
// released prop. Caller applies the throw-vs-drop speed gate.
void PlayThrowWhoosh(void* propActor);

// The material IMPACT "thud" a trash pile makes when it lands / re-piles, spatialized at the
// landed pile (vol 1.0 / pitch 1.0 / att_default -- the flesh_impact PlaySoundAtLocation params
// the chipPile uses for its own impact reaction). The chipPile/clump BP plays NO dedicated land
// sound (shovelDig_Cue is the recycle-to-scrap action, flesh_impact_Cue a damage reaction): the
// native "land thud" is the physics-material IMPACT cue, since lib_C::physSound(physmat)
// returns {step, impact, soft} and this reads the `impact` row -- the sibling of the `soft` row
// PlayGrabSound already uses. Silent when the material has no impact row (native parity, same as
// the grab soft-miss). Receiver side of the host-authoritative kToPile LAND convert, a genuine
// clump->pile edge only and never an idempotent echo.
void PlayLandSound(void* propActor);

// The cue a pried plank plays (prop_pryablePlank_C::crowbarOpen's own: the `damaged` row of its material's physSound,
// vol 1.0 / pitch 1.0, att_default) at the prop. Silent when the material has no such row. For a pry this peer takes
// from the host's state, or runs for a client's ask.
void PlayDamagedSound(void* propActor);

// The inventory-collect BLIP (inventory_Cue -- natively PlaySound2D, 2D and
// collector-only) spatialized at a REMOTE collector's broadcast position
// (vol 1.0 / pitch 1.1, the native @659 values; att_default). Receiver side
// of ReliableKind::InventoryPickup (coop/inventory_pickup_sync). `worldCtx`
// = any live actor in the world (typically the local player).
void PlayInventoryBlipAt(void* worldCtx, const ue_wrap::FVector& loc);

// A spilled liquid's splash (water_splash_Cue, vol 0.5 / pitch 1.25, att_small -- grimeProjectile_C's own at its hit),
// at a spill another peer's flight landed (coop/world/spill_sync). `worldCtx` = any live actor in the world.
void PlaySpillSplashAt(void* worldCtx, const ue_wrap::FVector& loc);

// A beer's or wine's pour (fuel1, vol 0.5 / pitch 1.0, att_default -- prop_snack_beer_C's tick plays it at the bottle
// each time it pours), at a bottle another peer poured (coop/world/spill_sync).
void PlayBottlePourAt(void* worldCtx, const ue_wrap::FVector& loc);

// An MRE's opening (mreOpen_Cue, vol 1.0 / pitch 1.0, att_small -- what prop_food_mre_C plays at its place), heard once
// on the opener when its copy is removed (coop/props/prop_act_request) and once on the host when it rolled the contents
// (coop/props/prop_act_host); no other peer hears it. `worldCtx` = any live actor in the world.
void PlayMreOpenAt(void* worldCtx, const ue_wrap::FVector& loc);

// The game's own save-denied/failed click (button_keypad_deny -- the desk play-screen deny
// @23927 and the keypad deny, vol 0.5 / pitch 1.0), played at the LOCAL player whose action was
// denied, which today is the device-occupancy busy deny. `playerActor` = the denied local
// mainPlayer_C.
void PlayDenyClick(void* playerActor);

}  // namespace coop::prop_sound
