// ue_wrap/engine/spawn_menu.h -- open VOTV's sandbox prop-spawn menu, the Q-key menu. The
// engine-wrapper layer (principle 7): no gameplay, network or coop state. WHEN to open it is decided by
// ui/host_tools/spawn_menu_tools.
//
// The game's own Q handler cannot be replayed in story mode. Its open block is guarded on two
// things: activeInterface must be null, so the menu never stacks over another UI, and
// lib_C::isBuoyant must return true. That one is not what its name suggests -- it is a capability
// check, answering `hasWeapon` normally and, when the gamemode is flying, comparing a key file on
// disk against a derived string. In story mode it answers hasWeapon, which is false, so the
// block bails; and its flying branch quits the game when that key file does not match.
//
// So this opens the menu itself, on the widget the game already created: honour the activeInterface
// guard, show the widget through the NATIVE UWidget::SetVisibility, run its own opened(), then set
// GameAndUI input with the cursor. The game's close, on the Q release, sits behind the same guard,
// so whoever opens it here closes it too. No asset edit (RULE 3), and no gamemode flip (weapons, flight, saves).

#pragma once

#include "ue_wrap/core/reflection.h"

#include <vector>

namespace ue_wrap::spawn_menu {

// Open the prop-spawn menu for the given local mainPlayer_C pawn (`localPlayer` -- the caller
// injects it; this engine layer does not resolve the local player, per principle 7). Resolves
// and caches the widget and UFunctions on first call. Returns false, and logs, if `localPlayer`
// is null, if the widget cannot be resolved, or if another interface is already open -- the one
// vanilla guard this reproduces. GAME THREAD ONLY (drives ProcessEvent, UMG and the input
// mode).
bool Open(void* localPlayer);

// Close the spawn menu for `localPlayer`: the INVERSE of Open(). Restores
// SetInputMode_GameOnly + hides the mouse cursor (the load-bearing un-stick -- Open()
// leaves the player in GameAndUI/cursor mode, so without a close the player can no longer
// interact with the world), then collapses the widget (the widget has no closing function of
// its own). Reproduces vanilla's close block (ExecuteUbergraph_mainPlayer @11555) natively.
// Idempotent + safe to call when already closed. GAME THREAD ONLY.
bool Close(void* localPlayer);

// Collapse the widget alone, leaving the input mode and the cursor as they are: for when another surface owns them (the
// pause menu, an interface of the game, a modal). Nothing is owed after it. GAME THREAD ONLY.
void Collapse();

// Whether a click into the menu's search box or a tool's parameters holds the menu up: the game's own release leaves it
// open then (its `searching` and `focusedOnParams`), until opened() runs again. GAME THREAD ONLY.
bool HeldByBox();

// An Open() here has not been followed by a Close(), a Collapse() or the game's own close: the menu this
// layer put up is still up. Any thread. The game's own Q release cannot close it in story mode
// (the same isBuoyant guard as its open), so whoever opens it owes the player a way out while
// this is true. When the game does close it, a watch on the Q release event reads the widget's
// visibility once and ends the debt; a world change ends it too, the widget going with the world.
bool IsOpen();

// Whether the menu is drawn now, whoever opened it, the game's own key included. GAME THREAD ONLY.
bool Visible();

// This world's menu widget, drawn or not; null before the game has made it. GAME THREAD ONLY.
void* Widget();

// The row `menu`'s spawn tool spawns, its toolgunSpawn, into `row`; the name None when nothing is picked. False when the
// member is not found. GAME THREAD ONLY.
bool ReadToolRow(void* menu, ue_wrap::reflection::FName& row);

// Whether `localPlayer` holds Alt, as a catalog slot's click reads it (its input_alt). GAME THREAD ONLY.
bool AltHeld(void* localPlayer);

// Collapse `menu`'s toolgun half, the canvas holding the tool list and the parameters. False when it was not found.
// GAME THREAD ONLY.
bool HideToolHalf(void* menu);
// Whether that half of `menu` is drawn, in `shown`. False when the half was not found. GAME THREAD ONLY.
bool ReadToolHalf(void* menu, bool& shown);

// The catalog slots of `menu` (its own `slots` array) whose row name `pick` accepts, appended to `out`. GAME THREAD ONLY.
void CollectSlots(void* menu, bool (*pick)(const wchar_t* row), std::vector<void*>& out);

// Whether `localPlayer` has another interface up, the first guard of the game's own open: its activeInterface is valid.
// False for a null player or a member that does not resolve. GAME THREAD ONLY.
bool InterfaceUp(void* localPlayer);

// Whether the menu's own spawn(name) can be driven: its widget stands in this world (the game's propProcessor
// creates it while the world starts) and carries the function. GAME THREAD ONLY.
bool SpawnReady();

// The menu's own spawn(name), the function a click on a catalog slot calls: it traces from the camera, makes a
// transform at the hit and calls the gamemode's spawnPropThroughGamemode(name, transform, 1). The menu need not be
// open: the function reads no visibility. False when SpawnReady is not true or the call fails. GAME THREAD ONLY.
bool SpawnRow(const ue_wrap::reflection::FName& row);

}  // namespace ue_wrap::spawn_menu
