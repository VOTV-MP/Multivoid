// ue_wrap/world/save_refusal.h -- why the game's own save would end without writing the world, and the gamemode's disableSave.
//
// Engine-wrapper layer (principle 7): reads of the game's state, no network or coop state; the local player is handed in.
// The game's save (mainGamemode::save with bypassEvent off) runs its tests in a fixed order (mainGamemode.cpp, the save
// ubergraph at label 67457): dreaming returns silently, the Custom mode shows "invalid mode", a player not walking shows
// "Cannot save in mid air", then the event test; and saveSlot_C::save gathers and writes only while the gamemode's
// disableSave is off (saveSlot.cpp:1030). Each reader answers a literal string naming the refusing test, null when none
// refuses, and a test that cannot be read is named, not passed. GAME THREAD: every one reads live objects.

#pragma once

namespace ue_wrap::save_refusal {

// The tests that run before the game's event test (dreaming, the Custom mode, mid air). `localPlayer` is this machine's
// player pawn.
const char* Earlier(void* localPlayer);

// Earlier, then the event test, then disableSave: why the game's save, called now, would not write.
const char* Now(void* localPlayer);

// mainGamemode_C.disableSave of `gamemode`, read and written as the bit a Blueprint bool is. False when the object is null
// or the member does not resolve (said once). A write is memory only: it holds off the game's save cycle while it stays set.
bool ReadDisableSave(void* gamemode, bool& on);
bool SetDisableSave(void* gamemode, bool on);

}  // namespace ue_wrap::save_refusal
