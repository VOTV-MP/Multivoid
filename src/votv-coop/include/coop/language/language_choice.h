// coop/language/language_choice.h -- which language the mod speaks: the ui.language row, and under `auto` the language the
// game runs in. It chooses the catalogue (l10n::Choose) at boot and again at each later pick, the row's or the game's own
// language menu, and tells the surfaces that stand when the catalogue changed. MTA changes its language in play the same
// way, by one edge after the click that asked for it, at which each window is made anew
// (reference/mtasa-blue/Client/core/CGUI.cpp:113-135,235-283).
#pragma once

namespace coop::language_choice {

// A standing surface makes its words anew; one that nobody has built does nothing. Called on the game thread, after the
// catalogue has changed, on a drain of its own (never on the stack of the click that asked).
using Listener = void (*)();

// Adds a listener: at boot, before Start, from the harness (harness/language_wiring).
void OnChange(Listener fn);

// Once, from the harness, before the first native screen is built. A named ui.language is chosen before this returns;
// `auto` follows the game, which answers on the game thread alone, so its choice is a task ahead of every task and tick
// that builds a screen. From then on the row and the game's language slot are followed. Any thread.
void Start();

// For the drill: whether the click of the game's language slot is watched. Game thread.
bool Watching();

}  // namespace coop::language_choice
