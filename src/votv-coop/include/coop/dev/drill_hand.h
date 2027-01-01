// coop/dev/drill_hand.h -- a drill's way of putting an item into the local player's hand: the hold slot written,
// then the game's own updateHold, the pair a player's pick of the item runs. A drill that thread-hops (door_drill)
// wraps the call in its own game-thread task; a drill that ticks on the game thread (creature_hit_drill) calls it
// directly.
#pragma once

#include "ue_wrap/core/types.h"

namespace coop::dev::drill_hand {

// The local hand takes `item` of class `cls` (list_props' row name and its class leaf), or empties with the item
// `L"None"` and no class. False when there is no local player or either write fails. Game thread only: a drill on
// another thread runs it through game_thread::RunAndWait, which itself refuses to be called from the game thread.
// `fuel`, when given, is the amount a gas can in the hand loads with (ue_wrap/actors/inventory::WriteHeldItem).
// `key`, when given, is the key the item in the hand carries: the host can name it, and count what it holds (item_contents::dev::
// SeedStaged) as it would have counted the take of an item a player picked up.
bool TakeIntoHandNow(const wchar_t* item, const wchar_t* cls, const float* fuel = nullptr, const wchar_t* key = nullptr);

// The held-subclass arms' items (explosion_drill=request_rocket_rapid, flood_drill=mend_tape, atv_gate_drill=tape_repair): each
// has nothing of its own beside its parent, so the constants are the hand-write row and the class, and for the rapid launcher
// the asset path its leg resolves by. The rapid launcher is a prop_funGun_rpg_C, the duct tape a prop_toolbox_C.
inline constexpr const wchar_t* kRapidRow = L"fungun_rpg_rapid";
inline constexpr const wchar_t* kRapidCls = L"prop_funGun_rpg_rapid_C";
inline constexpr const wchar_t* kRapidPath = L"/Game/objects/prop_funGun_rpg_rapid.prop_funGun_rpg_rapid_C";
inline constexpr const wchar_t* kTapeRow = L"ducttape";
inline constexpr const wchar_t* kTapeCls = L"prop_ducttape_C";

// The host says whether its object index lists the class named `cls`: one line, `held-class: <cls> listed on the host:
// yes|no`. The arms put a subclass in a client's hand and stage nothing for the host (item classes are hard imports of
// the game's list_props, loaded at boot on every peer); a "no" here is the finding. Game thread only.
void SayListedOnHost(const wchar_t* cls);

// The end of a held item's swing as the game's attack makes it: `target`'s addDamage at `at`, the local player the damager,
// with damage past any crowbar's so the host's ceiling decides it. False when the call did not run. Game thread only.
bool SwingAt(void* target, const ue_wrap::FVector& at);

// The fire key's press as the input system delivers it: the player's own handler throws what it grips (traceThrow,
// throwShit, thrown, dropGrabObject), and with an item in the hand and nothing in reach uses it, as a gun's shot. False
// when the handler did not run. Game thread only.
bool PressFire(void* player);

// The fire key's release, which ends a held use: an automatic gun stops. False when the handler did not run.
bool ReleaseFire(void* player);

}  // namespace coop::dev::drill_hand
