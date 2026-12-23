// coop/dev/language_probe.h -- [dev] what language the game runs in, beside what the mod chose.
//
// Ini ui_language_probe=1 (VOTVCOOP_UI_LANGUAGE_PROBE): one line at boot, on the first game-thread drain after the mod's
// own language is chosen, and one at the first main menu:
//   language_probe: <boot|menu> language=<> locale=<> culture=<> windows=<> catalogue=<>
// The first three are the engine's (ue_wrap/engine/game_language), windows is the Windows display language, which picks
// nothing, and catalogue the locale of the mod's interface ("none" for English). The language drill reads the same values
// through here.
#pragma once

#include <string>

namespace coop::dev::language_probe {

// The five values as the line carries them, "language=ru locale=ru ... catalogue=ru". Game thread.
std::string Values();

// The main menu's widget while the main menu level is up and no travel is under way; null otherwise. Game thread.
void* MainMenu();

// From the harness, after the boot asked for the mod's language: queues the boot line. Any thread; nothing is queued with
// the row off.
void AtBoot();

// Once per pump frame tail: the menu line, once. A latched read with the row off or the line said. Game thread.
void OnFrameTail();

}  // namespace coop::dev::language_probe
