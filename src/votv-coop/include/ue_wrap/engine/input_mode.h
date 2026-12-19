// ue_wrap/engine/input_mode.h -- who owns the keyboard and the mouse cursor of the local player: the engine's input
// mode (WidgetBlueprintLibrary::SetInputMode_UIOnlyEx / SetInputMode_GameOnly) and the controller's bShowMouseCursor.
//
// Engine-wrapper layer (principle 7): no coop state. The input mode is a call and the cursor a bit of the controller;
// a surface that takes the player's input over free play sets both and gives both back. Game thread only.

#pragma once

namespace ue_wrap::input_mode {

// GameplayStatics::GetPlayerController(world context, 0): the local controller, which exists at the menu too. Null when
// it does not resolve.
void* LocalPlayerController();

// SetInputMode_UIOnlyEx(pc, focus, DoNotLock): the game's input goes to the UI, with `focus` (a widget, may be null)
// given the keyboard focus. False when the controller is null, the function does not resolve or the dispatch failed.
bool SetUiOnly(void* playerController, void* focusWidget);

// SetInputMode_GameOnly(pc): the game's input goes back to the world. Same refusals.
bool SetGameOnly(void* playerController);

// The controller's bShowMouseCursor bit, written and read through its reflected byte and mask. False when the property
// does not resolve.
bool SetCursorShown(void* playerController, bool shown);
bool CursorShown(void* playerController, bool& shown);

}  // namespace ue_wrap::input_mode
