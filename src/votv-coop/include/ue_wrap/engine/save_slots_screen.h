// ue_wrap/engine/save_slots_screen.h -- the game's own Start game slot screen (ui_saveSlots_C) and the Play it runs.
//
// The slot screen lists the saves, holds the selected row, and its Play button runs a Blueprint chain: it sets the game
// instance's slotName, loads the slot into save_gameInst, checks the save's version (a mismatch opens the Launch-anyways panel,
// CanvasPanel_48), and then, after a short delay, calls lib_C::loadLevel. Every level builds a ui_menu_C of its own with its own
// slot screen (the pause menu's); the game itself tells the main menu's by its level name, and so does this module.
// Engine-wrapper layer (principle 7): the game's shapes and calls, no coop state. Game thread unless said.

#pragma once

#include "ue_wrap/core/script_gate.h"

#include <string>

namespace ue_wrap::save_slots_screen {

// The main menu's slot screen: the `umg_saveSlots` of the menu the game holds while its current level is "menu". Null in any
// other level (the pause menu's slot screen is not this one) and while the menu is not up.
void* MainMenuScreen();

// The slot row the screen has selected (its `selected`), by its slotName: the full name the game's Play will set. Empty when
// none is selected or the screen is not readable.
std::wstring SelectedSlot(void* screen);

// What the game instance holds after a Play's first steps: slotName, and save_gameInst, the save the Play loaded (a new object
// per Play, null after the version panel's Back). `read` is false when the game instance or either member did not resolve.
struct PlayState {
    bool         read = false;
    std::wstring slotName;
    void*        save = nullptr;
};
PlayState ReadPlayState();

// Whether the version panel (CanvasPanel_48, the Launch-anyways panel) is open on `screen`: visibility SelfHitTestInvisible; the
// closed panel is Collapsed. False and `read` false when it could not be read.
bool VersionPanelOpen(void* screen, bool& read);

// Presses the screen's Play button the way its delegate does: calls the Play handler stub through ProcessEvent (the stub whose
// name ends `_9_OnButtonClickedEvent...`; found once by name, exactly one match, and remembered). The chain it starts is the
// game's own, unchanged. False, with `why` set, when the stub is not found uniquely or the call was refused. A true return says
// the stub ran to its first latent step, not that a load follows: the caller reads PlayState and VersionPanelOpen.
bool PressPlay(void* screen, std::string& why);

// The full slot name the screen's create-confirm writes for the name typed in its `ETB_slotName`: the game's own getSavePrefix of the
// game instance's `gamemode`, then the typed text, as the Blueprint composes it before DoesSaveGameExist and SaveGameToSlot. Empty
// when the box, the game instance or the prefix did not read, or nothing is typed. Game thread.
std::wstring NewSlotFullName(void* screen);

// The `__WorldContext` of a lib_C::loadLevel call the script gate hands over: the object that asked for the load (the slot screen
// for a Play). Null when the call carries none.
void* LoadLevelWorldContext(const script_gate::Call& call);

}  // namespace ue_wrap::save_slots_screen
