// ue_wrap/engine/engine_save.h -- the game's own save and travel verbs: loading a slot through its
// entry point, the fresh-game path, and the hook that fires when a save object is ready.
// Engine-wrapper layer (principle 7): each call marshals one UFunction call or one reflected field
// access, with no gameplay, network or coop state. Game thread unless a declaration says
// otherwise. Implementation: src/ue_wrap/engine/engine_save.cpp.

#pragma once

#include <string>
#include <cstdint>
#include <utility>
#include <vector>

namespace ue_wrap::engine {

// The slot name StartFreshGame registers its blank save under: a world that has no save file yet.
inline constexpr const wchar_t* kFreshSlotName = L"coop_client_fresh";

// AmainGamemode_C::transition("/Game/menu"), the game's own travel verb (the short name does not
// resolve); needs no pause and works for a dead player. Hold game_thread::SetTransparentBypass over
// the travel so the detour does not stall the world teardown. Game thread.
bool ReturnToMainMenu();

// Load a save slot through the game's own entry (LoadGameFromSlot, setSaveSlotObject with
// loadObjects=true, then the level the save opens on, ue_wrap/engine/save_level; the save selects the mode).
// `forceGameMode` >= 0 writes that enum_gamemode ordinal instead of deriving it from the slot-name prefix,
// which the coop slot `zcoop_<pid>` lacks. False if the slot is missing or the load cannot dispatch, and
// while the world is still loading; LoadRefused says when it will never come. Game thread.
bool LoadStorySave(const wchar_t* slot, int forceGameMode = -1);

// True once a boot refused the save's level (it names a map the game does not ship, or one the game's loader refuses): the
// reason was logged as an error, and the poll that reads this must stop asking. Cleared by ResetCachedSave. Any thread.
bool LoadRefused();

// Drop the cached USaveGame* and the GameMode latch so a second in-process LoadStorySave re-loads
// from disk. Game thread.
void ResetCachedSave();

// A fresh New Game in `gameMode` (an enum_gamemode ordinal): LoadStorySave with a blank save
// object (CreateSaveGameObject(saveSlot_C)); a fresh client world holds only level-default props,
// so the host's snapshot mirrors onto it with nothing to reconcile away. The blank save has no
// slot file, so the mode is named rather than derived from a prefix. Game thread.
bool StartFreshGame(int gameMode);

// The rules the next StartFreshGame writes into its blank save's localGameRules before the save's
// rules are put in force: (game_rules key, value text) pairs, as game_rules::WriteSavedRule takes
// them. Consumed by the one fresh save that call creates, then cleared; a save loaded from a slot
// is never touched. Set before the call, from the thread that drives the boot; empty clears.
void SetFreshGameRules(const std::vector<std::pair<std::string, std::string>>& rules);

// ---- Save-object-ready hook ----
// Fires once per LoadStorySave / StartFreshGame, on the game thread, with the USaveGame* about to
// be registered: the inventory arrays are present and the world not yet built from them, so the
// game's own load builds the live inventory from what the hook leaves. engine.cpp fires it
// unconditionally; the hook is a no-op unless an inventory is pending. Null disarms.
using SaveObjectReadyHook = void(*)(void* saveSlotObject);

void SetSaveObjectReadyHook(SaveObjectReadyHook hook);

// The game encodes a save's mode only in the slot-name prefix (story "s_", infinite "i_", sandbox
// "b_", halloween "SPOOKY_", ambience "a_", solar "l_"); both functions wrap
// Uui_saveSlots_C::getSavePrefix on the CDO, which resolves lazily (false / -1 until the menu or a
// gameplay transition loads it). enum_gamemode ordinals are not the submenu order (story=0,
// infinite=1, sandbox=4). Game thread.

// The prefix for `mode` (a TEnumAsByte<enum_gamemode::Type>) into `out`.
bool GetSavePrefix(uint8_t mode, std::wstring& out);

// The ordinal of `slot` from its prefix (the longest match wins): 0..7, or -1.
int DeriveModeFromSlot(const wchar_t* slot);

}  // namespace ue_wrap::engine
