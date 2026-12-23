// coop/dev/language_drill_detail.h -- what the language drill's two files share (a private header: src tree, not include/): the
// verdict, a press as a player makes it, and the pick of a language in the game's own menu. Game thread.

#pragma once

#include "coop/session/rig_verdict.h"

#include <string>

namespace coop::dev::language_drill::detail {

// The log tag and the verdict's: a bare "language" would count every line about a language as the drill speaking.
inline constexpr const char* kTag = "language-drill";
// ui_menu_C::switcher_widgets: the first page, the settings screen and the language menu (ui_settings' button_lang opens it).
inline constexpr int kMainPage = 0, kSettingsPage = 1, kLanguagePage = 7;

// The verdict, which ends the drill.
void Finish(coop::rig_verdict::Outcome o, const char* fmt, ...);

// A leg was passed: the time bound, which only says INVALID, counts from here. `where` names the leg in that line.
void Progress(const char* where);

// Whether the drill's cursor is in place, which every press needs; a missing one ends the drill.
bool CursorReady();

// A button pressed as a player presses it: the pointer on it, the press read, the release. True once per click, when the
// release of a press Slate took is posted; the next click waits until the game has handled that one. A button that cannot
// be pressed ends the drill.
bool Press(void* button, const char* what);
// Whether the game has handled that release.
bool Handled();

// Whether the page a press was to open is the one shown. A click the game has handled without it is said at once.
bool PageShown(void* menu, int want, const char* what);

// The slot of `tag` pressed in the game's language menu, reached from whichever page `menu`, a ui_menu_C, shows. True once
// the press has landed; the next call starts another pick.
bool Pick(void* menu, const std::string& tag);
// True once the game runs in `tag`. A handled click that left another language ends the drill.
bool Landed(const std::string& tag);

}  // namespace coop::dev::language_drill::detail

namespace coop::dev::language_drill::live {

// One frame of the `live` arm (language_drill_live.cpp): the standing surfaces' words across picks, at the main menu, or in
// the pause menu of a hosted world.
void Tick(bool pause);

}  // namespace coop::dev::language_drill::live
