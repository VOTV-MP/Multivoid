// ui/mod_settings/mod_settings_binds_detail.h -- what the files of the Binds screen's rows share (a private header: src tree, not
// include/). The mod's keys as rows of the game's own Binds screen: the key table, the rows built into the screen's
// list, and the script-gate hold and watches that exist only while that screen is shown. Game thread.

#pragma once

#include "mod_settings_detail.h"

#include "coop/config/config_registry.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace ui::mod_settings::detail::binds {

inline constexpr size_t kRowCount = 10;

// The key table (mod_settings_binds_keys.cpp): the engine's key names against the Windows key codes the key rows hold, one
// table read both ways.
// The key code of an engine key name ("LeftMouseButton", "SpaceBar", "G"), 0 when the table does not hold it.
int VkOfKeyName(const std::string& keyName);
// The engine key name of a key code, null when the table does not hold it.
const char* KeyNameOfVk(int vk);
// A row's token as the engine key name its widget shows: "None" for an empty token, null when the token names no key of the table.
const char* KeyNameOfToken(const std::string& token);
size_t KeyTableSize();

// The rows (mod_settings_binds_rows.cpp).
// The rows are listed in the screen: made once per screen, found again when the game's gen() has rebuilt its list, each showing
// the key its config row holds. False, with why, when the screen did not take them.
bool EnsureRows(void* keybinds, const char** why);
// The game's gen() has run in this screen: the rows are found in its list, and made again when they are not.
void OnListRebuilt(void* keybinds);
// The mod's language changed: the standing area's heading and the rows' names are written again. Nothing without an area.
void Relabel();
// Which of our rows this slot widget is, or -1; and which row of the table a config row is, or -1.
int RowOfSlot(void* slot);
int IndexOfConfigRow(const coop::config_registry::Row* row);
// The engine key name of a row's default, and the row's config key (for logs).
std::string DefaultKeyNameOf(size_t row);
const char* RowKeyOf(size_t row);
// A key given to a row: the row's config row is written when the key can be held, and the row shows what the config holds
// afterwards. `fromCapture` says a player pressed it, which refuses a key the mod owns and Escape, with the reason beside the
// row's name.
void ApplyKey(size_t row, const std::string& keyName, bool fromCapture);
// A row's own reset: its config row goes back to its default, through the writer.
void ResetKey(size_t row);         // one row's reset: refused when another function or a bound event holds the default
void ResetKeyOfPage(size_t row);   // the row's part of the game's Reset of the whole page: no two defaults listen together alike
// The lines that stand only under a condition, and the notes, judged again while the rows are listed.
void RefreshShown();
bool RowShown(size_t row);         // the row stands in the list, not collapsed; for the drill
// What the game's own ui_keybinds::setBind does after a capture and its cancelled body leaves undone: the row's selection image and
// capture overlay put back, the focus cleared.
void EndCapture(void* slot);
// The widgets of a row and the screen, for the drill; the key a row's button shows.
void* BindButton(size_t row);
void* ResetButton(size_t row);
bool  ShownKey(size_t row, std::wstring& out);
bool ShownName(size_t row, std::wstring& out);
bool  Listed();
void* ScrollWidget();
void* ScreenWidget();

// The hold and the watches (mod_settings_binds_gate.cpp).
enum class GateState : uint8_t { Pending, Live, Dead };
// Registers the watches not registered yet, each settled at its registration: Live when every one is, Dead (with the first dead
// one named) when one was refused or judged dead, Pending while the gate is not installed. Once a second from the observers' install.
GateState DriveGate(const char** deadWhich);
// The Binds button of the settings screen was pressed (the game's handler has run): the hold is taken and the rows are listed.
// `observerMissing` is the watch's own first observer that is not live (null when all are): the watch owns its observers, so it
// says, and this module never reaches back into it.
void OnBindsOpened(const char* observerMissing);
// The Binds screen's own Back was pressed.
void OnBindsExit();
// The game's own Reset handler of the Binds screen has run (it rebuilds the list with gen()).
void OnGameReset();
// The settings screen came up again, or went (its Back): the Binds screen is not the one shown.
void OnSettingsMoved(const char* why);

}  // namespace ui::mod_settings::detail::binds
