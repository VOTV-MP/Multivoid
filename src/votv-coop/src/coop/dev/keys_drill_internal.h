// coop/dev/keys_drill_internal.h -- what the keys drill's two files share: keys_drill.cpp (the script, the world arm and
// the verdict) and keys_drill_menu.cpp (the main-menu arm). Nothing else includes it. Game thread.

#pragma once

#include "coop/session/rig_verdict.h"

#include <cstdint>

namespace coop::dev::keys_drill::detail {

constexpr const char* kTag = "keys-drill";

// The state both arms move, defined in keys_drill.cpp.
extern int      g_step;
extern bool     g_posted;    // this step's key or click has been sent
extern uint32_t g_fill;
extern int      g_presses;

// ---- what both arms use (keys_drill.cpp) -----------------------------------------------------------------------------
bool Red(const char* arm);
void SetCheats(bool on);
void SaveKeys();
void Finish(coop::rig_verdict::Outcome o, const char* fmt, ...);
bool Post(unsigned vk);
bool Drained();
bool Click(void* widget, const char* what);
bool CheatRowsAre(bool listed);
bool LeaveSettingsOf(void* menu);

// ---- the main-menu arm's steps (keys_drill_menu.cpp) -----------------------------------------------------------------
bool MenuReady();
bool MenuOpen();
bool MenuClose();
bool MenuCheatKey();
bool OpenMainSettings();
bool LeaveMainSettings();
bool CheatsOnInMenu();
bool CheatRowsListed();
bool MenuPass();

}  // namespace coop::dev::keys_drill::detail
