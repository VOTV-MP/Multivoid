// ue_wrap/world/profile.h -- the player's own profile save, mainGamemode.save_main (a save_main_C): the
// days its player has lived through and its achievements, which every machine keeps for its own player
// and the day's rollover writes. Engine-wrapper layer (principle 7): no network or gameplay logic.

#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace ue_wrap::profile {

// save_main.stats' days_total on the running world's gamemode. False while there is no gamemode or
// profile, or when a member does not resolve (said once). Game thread.
bool ReadDaysTotal(int32_t& out);

// days_total += n, as the rollover adds one a midnight. Game thread.
bool AddDaysTotal(int32_t n);

// save_main.stats' signals_found, the signals this machine's player has found, which a catch in the renderer's
// gatherSignal adds to on the machine that rolled it (spaceRenderer.cpp:843-849). False as ReadDaysTotal is. Game
// thread.
bool ReadSignalsFound(int32_t& out);

// signals_found += n. Game thread.
bool AddSignalsFound(int32_t n);

// save_main.stats' signals_processed, the signals this machine's player has refined to the last level, which the
// refiner's completion adds to on the machine that decoded it (analogDScreenTest ubergraph @71094). False as
// ReadDaysTotal is. Game thread.
bool ReadSignalsProcessed(int32_t& out);

// The stat named as its stats member begins (days_total, signals_found, signals_processed) += n. False for any
// other name, or as ReadDaysTotal is. Game thread.
bool AddStat(std::wstring_view name, int32_t n);

// The key this machine's player bound to the input setting `name` (as "coord_ping"), as the game displays it:
// save_main.keybinds_keys at the index `name` has in keybindsNames, the pair the game fills together
// (mainGamemode.cpp:1757-1765). False when `name` is not bound or a member does not resolve. Game thread.
bool KeybindDisplayName(const wchar_t* name, std::wstring& out);

// save_main.settings' autoGetup, the setting the game copies into every player's AutoRagdollGetup each time it applies the
// settings (lib_C::setSettings, mainGamemode at a load and at a viewport change; mainPlayer.cpp:3986). A write here is memory
// only: it holds against a re-copy and is never saved by us, so a caller that wrote it gives the value back. False when there
// is no profile or a member does not resolve (said once). Game thread.
bool ReadSettingsAutoGetup(bool& on);
bool SetSettingsAutoGetup(bool on);

// save_main.settings' hidePlayermodel, which the settings apply turns into the visibility of both body meshes of every
// mainPlayer (mainPlayer.cpp:3990). A write is memory only, as autoGetup's is. False when there is no profile or a
// member does not resolve (said once). Game thread.
bool ReadSettingsHidePlayermodel(bool& on);
bool SetSettingsHidePlayermodel(bool on);

// save_main.settings' autoscreenshot, the setting the game's own save reads to store a screenshot as the slot's preview
// (saveSlot_C::save stores `preview` only when it is on). A write is memory only, as autoGetup's is, EXCEPT that the game's own
// save_main_C::save, which runs right after a world save in the same Blueprint flow (mainGamemode.cpp:1203-1210), writes the
// profile to disk with whatever the setting holds then: a caller that turned it on for one save gives it back from the
// world-save written notice (save_to_slot_hook), which fires BEFORE that profile write. False when there is no profile or a
// member does not resolve (said once). Game thread.
bool ReadSettingsAutoscreenshot(bool& on);
bool SetSettingsAutoscreenshot(bool on);

// save_main.settings' enablePopups, which lib_C::addHint reads first and returns at once on when it is off (lib.cpp:1629): a hint
// raised while it is off shows nothing. A write is memory only, as autoGetup's is: a caller that turned it off gives it back. False
// when there is no profile or a member does not resolve (said once). Game thread.
bool ReadSettingsEnablePopups(bool& on);
bool SetSettingsEnablePopups(bool on);

// save_main.settings' mirrorMode, which the orange wisp's touch sets before it applies the settings (the screen is
// mirrored). A write is memory only, as autoGetup's is: a caller that wants the player's own value kept gives it back.
// False when there is no profile or a member does not resolve (said once). Game thread.
bool ReadSettingsMirrorMode(bool& on);
bool SetSettingsMirrorMode(bool on);

// save_main.settings' S_master, the game's Master volume as a share (1 at 100%). lib_C::setSettings multiplies it into the volume of each
// category's sound class (lib.cpp:767..1455) and sets no class of the whole mix, so a sound outside those categories takes it from here.
// A write is memory only, as autoGetup's is. False when there is no profile or the member does not resolve (said once). Game thread.
bool ReadSettingsMasterVolume(float& share);
bool SetSettingsMasterVolume(float share);

// `player`'s `isMirror`, the mirrored controls the settings' mirrorMode turns on when the game applies them. False when
// `player` is not live or declares no such member. Game thread.
bool ReadPlayerIsMirror(void* player, bool& on);

// save_main_C::progressAchievement(name, popup = true, autosave), which lib_C's own entry forwards to:
// the achievement progresses on this machine's profile, with its popup. False when it does not resolve.
// Game thread.
bool ProgressAchievement(const wchar_t* name, bool autosave = false);

}  // namespace ue_wrap::profile
