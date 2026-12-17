// ui/game_text.h -- the game's own names (a rule's label, a rules category, an enum rule's value, a game mode)
// shown in the player's language through OUR catalogue, keyed by the English text the game gave us.
//
// The game's Russian locres has none of the rule labels and one heading of seven, so reading its FText back
// would show English in a localised window; one mechanism serves every game-data name. A name absent from
// the table (ui/game_text_msgids.inc) comes back as it was given. Game thread, like the screens that draw them.

#pragma once

#include <string>

namespace ui::game_text {

// Each returns the wide text a native text block takes: the translation, or `english` itself on a miss.
std::wstring Rule(const std::string& english);        // context "game rule"
std::wstring Group(const std::string& english);       // context "game rule group"
std::wstring Value(const std::string& english);       // context "game rule value"
std::wstring Mode(const std::wstring& english);       // context "game mode"; ue_wrap/world/game_mode's own names

}  // namespace ui::game_text
