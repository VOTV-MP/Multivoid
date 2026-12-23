// ui/language_notice.h -- a pick in the game's language menu is told to the player when the mod would follow it.
//
// The mod's language is chosen once, at start, so a pick made while the game runs changes the game's texts and not the
// mod's. The game's language slot says nothing of it, so its click is watched: when `ui.language` is auto and the picked
// language would load another catalogue, one line goes to the game's hint feed. With a tag named there, a pick changes
// nothing of the mod's and nothing is said.
#pragma once

#include <cstdint>

namespace ui::language_notice {

// Once, at boot, after l10n::Init: watches the slot's click from the moment its class is loaded. Any thread.
void Install();

// For the drill: whether the click is watched now, and how many times this process said the line. Game thread.
bool     Watching();
uint32_t SaidCount();

// The line itself, translated.
const char* Line();

}  // namespace ui::language_notice
