// coop/cheats/menu_click.h -- the spawn menu's click as the game makes it: ui_spawnmenu_C::spawn(name) calls the
// gamemode's spawnPropThroughGamemode(prop, transform, 1). What tells that call from the world's own spawns, the row it
// takes, its point and whether the row is a vehicle, for the three that act on a click: the ATV ask
// (coop/interactables/atv_spawn_ask), a guest's click (the host's to make), and the host's Count and Spawn at
// (ui/host_tools/spawn_menu_strip). Game thread.

#pragma once

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>

namespace coop::cheats::menu_click {

// Whether the menu's own spawn() made this call of the gamemode's spawn verb. The function is learnt on first sight and
// asked by name again whenever the learnt one is not the caller, since a class loaded anew is a new function.
bool FromMenu(const ue_wrap::script_gate::Call& call);

// The menu's spawn() once FromMenu has seen it, else null.
void* SpawnFn();

// The row the call spawns, its `prop` parameter. False, said once, when the frame does not carry it.
bool Row(const ue_wrap::script_gate::Call& call, ue_wrap::reflection::FName& out);

// The transform the call spawns at, its `InputPin`: the point the menu's trace chose and the player's turn. False, said
// once, when the frame does not carry it.
bool Pin(const ue_wrap::script_gate::Call& call, ue_wrap::FTransform& out);

// Whether the row's object is an ATV, or the witch broom, its subclass: one vehicle a click, at the player who clicks.
enum class Vehicle : uint8_t { None, Atv, WitchBroom };
Vehicle VehicleOf(const ue_wrap::script_gate::Call& call, const ue_wrap::reflection::FName& row);

// The row's name, as a cheat request names a prop.
std::string RowName(const ue_wrap::reflection::FName& row);

// CLIENT, after the ATV ask and the menu's right (coop/props/prop_spawn_authoring): a click in a menu this mod opened,
// and a creature's or a world actor's in a Sandbox game's own menu by a player who holds the cheats right, are the
// host's to make, one at the point the menu chose. Cancel, with the request sent or the reason said; Run for any other
// click, and while this player is in another map.
ue_wrap::script_gate::Verdict OnGuestClick(const ue_wrap::script_gate::Call& call);

}  // namespace coop::cheats::menu_click
