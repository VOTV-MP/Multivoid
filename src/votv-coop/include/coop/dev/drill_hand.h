// coop/dev/drill_hand.h -- a drill's way of putting an item into the local player's hand: the hold slot written,
// then the game's own updateHold, the pair a player's pick of the item runs. A drill that thread-hops (door_drill)
// wraps the call in its own game-thread task; a drill that ticks on the game thread (creature_hit_drill) calls it
// directly.
#pragma once

namespace coop::dev::drill_hand {

// The local hand takes `item` of class `cls` (list_props' row name and its class leaf), or empties with the item
// `L"None"` and no class. False when there is no local player or either write fails. Game thread only: a drill on
// another thread runs it through game_thread::RunAndWait, which itself refuses to be called from the game thread.
// `fuel`, when given, is the amount a gas can in the hand loads with (ue_wrap/actors/inventory::WriteHeldItem).
bool TakeIntoHandNow(const wchar_t* item, const wchar_t* cls, const float* fuel = nullptr);

// The subclasses the held-subclass arms put in a client's hand (explosion_drill=request_rocket_rapid, flood_drill=mend_tape,
// atv_gate_drill=tape_repair), each with nothing of its own beside its parent: the hand-write row, the class and the asset
// path. The rapid launcher is a prop_funGun_rpg_C, the duct tape a prop_toolbox_C.
inline constexpr const wchar_t* kRapidRow = L"fungun_rpg_rapid";
inline constexpr const wchar_t* kRapidCls = L"prop_funGun_rpg_rapid_C";
inline constexpr const wchar_t* kRapidPath = L"/Game/objects/prop_funGun_rpg_rapid.prop_funGun_rpg_rapid_C";
inline constexpr const wchar_t* kTapeRow = L"ducttape";
inline constexpr const wchar_t* kTapeCls = L"prop_ducttape_C";
inline constexpr const wchar_t* kTapePath = L"/Game/objects/prop_ducttape.prop_ducttape_C";

// Whether this peer's object index lists the class named `cls`, loading it by `path` when it does not yet. A host judges
// a client's held class by a class it has loaded and never loads a name a client sends, so a drill that puts a subclass
// in a client's hand has the host call this each tick until it is true (the index lists a loaded class at its next
// drain). Game thread only.
bool ClassListed(const wchar_t* cls, const wchar_t* path);

}  // namespace coop::dev::drill_hand
